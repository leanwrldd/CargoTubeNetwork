#include "CargoTubeBuildable.h"

#include "CargoTubeConnectionComponent.h"
#include "CargoTubeConstants.h"
#include "CargoTubeHologram.h"
#include "CargoTubeJunction.h"
#include "FGClearanceData.h"
#include "CargoTubeNetwork.h"
#include "FGSplineCollisionComponent.h"
#include "Net/UnrealNetwork.h"

ACargoTubeBuildable::ACargoTubeBuildable()
{
	// Movable, not Static: AFGBuildablePipeBase::BeginPlay -> SetupConnections places the two ends with
	// SetRelativeLocationAndRotation (conn0 at the spline start facing -tangent, conn1 at the end facing +tangent),
	// and a registered Static component in a game world refuses to move. With Static both ends stayed at the actor
	// origin (the spline start) facing the actor's +X, so the far end could not be found and the start end
	// pointed along the tube (seen in game 2026-11-20).
	mConnection0 = CreateDefaultSubobject<UCargoTubeConnectionComponent>(TEXT("CargoTubeConnection0"));
	mConnection0->SetMobility(EComponentMobility::Movable);
	mConnection0->SetupAttachment(RootComponent);
	mConnection1 = CreateDefaultSubobject<UCargoTubeConnectionComponent>(TEXT("CargoTubeConnection1"));
	mConnection1->SetMobility(EComponentMobility::Movable);
	mConnection1->SetupAttachment(RootComponent);

	mMeshLength = CargoTube::MeshSegmentLengthCm;
	mHologramClass = ACargoTubeHologram::StaticClass();
}

void ACargoTubeBuildable::BeginPlay()
{
	// Before Super: vanilla builds the spline component (and from it the meshes) from mSplineData. Runs on server
	// and clients alike, so the result matches everywhere; the server's copy is saved repaired.
	if (const int32 fixed = CargoTube::RepairSplineTangents(mSplineData))
	{
		UE_LOG(LogCargoTube, Log, TEXT("%s: rescaled %d spline tangent(s) out of proportion to their segment (folded mesh at the ends)"),
			*GetName(), fixed);
	}
	Super::BeginPlay();
	AlignTubeConnections();
	// Before the collision, which follows the twist. Saved rolls already drew the mesh right; this only catches links
	// made while the tube was not loaded, and new tubes built onto a rolled port.
	if (HasAuthority()) RefreshEndRolls();
	AddTubeCollision();
	// Repair: a cargo tube end must only ever be linked to another cargo tube or a snap-only support.
	// Vanilla SetConnection links both sides without asking our CanConnectTo, so a save can hold a link
	// to something else, and a fluid pipe network reaching a tube crashes the pipe subsystem's rebuild.
	// BeginPlay runs before that subsystem's first rebuild after loading.
	for (int32 end = 0; end < 2; ++end)
	{
		UFGPipeConnectionComponentBase* mine = GetTubeConnection(end);
		UFGPipeConnectionComponentBase* other = IsValid(mine) ? mine->GetConnection() : nullptr;
		if (!other) continue;
		const AActor* owner = other->GetOwner();
		const bool allowed = UCargoTubeConnectionComponent::IsAllowedPartner(other);
		UE_LOG(LogCargoTube, Log, TEXT("%s end %d linked to %s (%s) on %s (%s)%s"), *GetName(), end, *other->GetName(),
			*other->GetClass()->GetName(), owner ? *owner->GetName() : TEXT("?"), owner ? *owner->GetClass()->GetName() : TEXT("?"),
			allowed ? TEXT("") : TEXT(" -> NOT ALLOWED, clearing"));
		if (!allowed) mine->ClearConnection();
	}
}

void ACargoTubeBuildable::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACargoTubeBuildable, mStartRoll);
	DOREPLIFETIME(ACargoTubeBuildable, mEndRoll);
}

void ACargoTubeBuildable::ConventionFrame(const FVector& dir, FVector& out_right, FVector& out_up)
{
	// Same maths and threshold as SPLINE_BEND_HLSL: Y = cross(Z, X), (0, 1, 0) when that is under 1e-4 squared.
	const FVector x = dir.GetSafeNormal();
	out_right = FVector::CrossProduct(FVector::UpVector, x);
	out_right = out_right.SizeSquared() < 1e-4 ? FVector::RightVector : out_right.GetUnsafeNormal();
	out_up = FVector::CrossProduct(x, out_right);
}

FVector ACargoTubeBuildable::RollUp(const FVector& dir, float roll)
{
	FVector right, up;
	ConventionFrame(dir, right, up);
	return up * FMath::Cos(roll) - right * FMath::Sin(roll);
}

float ACargoTubeBuildable::RollToMatchUp(const FVector& dir, const FVector& up)
{
	FVector right, conventionUp;
	ConventionFrame(dir, right, conventionUp);
	return FMath::Atan2(-FVector::DotProduct(up, right), FVector::DotProduct(up, conventionUp));
}

float ACargoTubeBuildable::GetRollAtDistance(float distance) const
{
	if (mStartRoll == 0.f && mEndRoll == 0.f) return 0.f;
	const float length = GetTubeLength();
	const float twist = FMath::Min(CargoTube::TubeEndTwistLengthCm, length * 0.5f);
	if (twist <= KINDA_SMALL_NUMBER) return mStartRoll;
	const float leaving = FMath::SmoothStep(0.f, 1.f, FMath::Clamp(distance / twist, 0.f, 1.f));
	const float arriving = FMath::SmoothStep(0.f, 1.f, FMath::Clamp((distance - (length - twist)) / twist, 0.f, 1.f));
	return mStartRoll * (1.f - leaving) + mEndRoll * arriving;
}

FVector ACargoTubeBuildable::GetUpAtDistance(float distance) const
{
	FVector location, direction;
	GetPointAtDistance(distance, location, direction);
	return RollUp(direction, GetRollAtDistance(distance));
}

FVector ACargoTubeBuildable::GetLaneRightAtDistance(float distance, const FVector& direction) const
{
	const FVector right = FVector::CrossProduct(GetUpAtDistance(distance), direction).GetSafeNormal();
	return right.IsNearlyZero() ? LaneRight(direction) : right;
}

void ACargoTubeBuildable::RefreshEndRolls()
{
	if (!HasAuthority() || !IsValid(mSplineComponent) || mSplineComponent->GetNumberOfSplinePoints() < 2) return;
	const float length = GetTubeLength();
	float rolls[2] = {0.f, 0.f};
	for (int32 end = 0; end < 2; ++end)
	{
		const UFGPipeConnectionComponentBase* mine = GetTubeConnection(end);
		const UFGPipeConnectionComponentBase* partner = mine ? mine->GetConnection() : nullptr;
		if (!partner || !Cast<ACargoTubeJunction>(partner->GetOwner())) continue;
		FVector location, direction;
		GetPointAtDistance(end == 0 ? 0.f : length, location, direction);
		float roll = RollToMatchUp(direction, partner->GetUpVector());
		// The cross-section looks the same turned half a turn: never twist more than a quarter.
		if (roll > HALF_PI) roll -= PI;
		else if (roll < -HALF_PI) roll += PI;
		rolls[end] = roll;
	}
	if (FMath::IsNearlyEqual(rolls[0], mStartRoll, 1e-3f) && FMath::IsNearlyEqual(rolls[1], mEndRoll, 1e-3f)) return;
	UE_LOG(LogCargoTube, Log, TEXT("%s: end rolls %.1f / %.1f deg (were %.1f / %.1f), rebuilding the mesh"), *GetName(),
		FMath::RadiansToDegrees(rolls[0]), FMath::RadiansToDegrees(rolls[1]), FMath::RadiansToDegrees(mStartRoll),
		FMath::RadiansToDegrees(mEndRoll));
	mStartRoll = rolls[0];
	mEndRoll = rolls[1];
	// From BeginPlay too: Super::BeginPlay has already added the pieces untwisted.
	if (HasActorBegunPlay() || IsActorBeginningPlay()) RebuildTubeInstances();
}

void ACargoTubeBuildable::OnRep_EndRolls()
{
	if (HasActorBegunPlay()) RebuildTubeInstances();
}

void ACargoTubeBuildable::RebuildTubeInstances()
{
	// The pieces carry their roll in per-instance data written by SetupAbstractInstances, so they must be re-added.
	// The collision keeps the twist it was built with until the next load (vanilla gives no way to clear it).
#if !WITH_EDITOR
	RemoveInstances_Native();
	SetupInstances_Native();
#endif
}

void ACargoTubeBuildable::AlignTubeConnections()
{
	// Vanilla SetupConnections (called from Super::BeginPlay) should already have done this; check, fix and log,
	// so tubes from older builds (Static connections that never moved) are repaired too.
	if (!IsValid(mSplineComponent) || mSplineComponent->GetNumberOfSplinePoints() < 2) return;
	const int32 last = mSplineComponent->GetNumberOfSplinePoints() - 1;
	for (int32 end = 0; end < 2; ++end)
	{
		UFGPipeConnectionComponentBase* conn = GetTubeConnection(end);
		if (!IsValid(conn)) continue;
		const int32 point = end == 0 ? 0 : last;
		const FVector location = mSplineComponent->GetLocationAtSplinePoint(point, ESplineCoordinateSpace::World);
		FVector outward = mSplineComponent->GetTangentAtSplinePoint(point, ESplineCoordinateSpace::World).GetSafeNormal();
		if (end == 0) outward = -outward;
		if (outward.IsNearlyZero()) continue;
		const double offBy = FVector::Dist(conn->GetComponentLocation(), location);
		const double dot = FVector::DotProduct(conn->GetConnectorNormal(), outward);
		if (offBy > 1.0 || dot < 0.999)
		{
			if (conn->Mobility != EComponentMobility::Movable) conn->SetMobility(EComponentMobility::Movable);
			conn->SetWorldLocationAndRotation(location, outward.ToOrientationQuat());
			UE_LOG(LogCargoTube, Log, TEXT("%s: realigned end %d (%s): was %.0f cm off, normal dot %.2f; now at %s facing %s"),
				*GetName(), end, *conn->GetName(), offBy, dot, *conn->GetComponentLocation().ToCompactString(),
				*conn->GetConnectorNormal().ToCompactString());
		}
	}
}

void ACargoTubeBuildable::AddTubeCollision()
{
	// AFGBuildablePipeBase::BeginPlay builds its collision from the hard-coded COLLISION_EXTENT (40 x 80 x 80 cm)
	// with variable steps, which on a straight run leaves boxes only near the ends (seen in game 2026-11-19: traces
	// went straight through the middle of a 60 m tube, so stations could not snap to it and players fell through).
	// Add evenly spaced sections, in world space like the vanilla ones (the vanilla builder reads the spline in
	// ESplineCoordinateSpace::World and hands the result to the same AddBoxes). Each section is a ring of thin slabs
	// approximating the round tube (one square box per section felt square, 2026-11-22), plus a small box per
	// outer electric rod so players can stand on them.
	if (!IsValid(mCollisionComponent) || !IsValid(mSplineComponent)) return;
	const float length = mSplineComponent->GetSplineLength();
	if (length <= KINDA_SMALL_NUMBER) return;
	const int32 count = FMath::Max(1, FMath::CeilToInt(length / CargoTube::CollisionStepCm));
	const float step = length / count;
	// A little overlap so bends leave no gaps between neighbouring sections.
	const float halfLength = step * 0.5f + CargoTube::CollisionOverlapCm;

	const int32 sides = CargoTube::CollisionShellSides;
	const float radius = CargoTube::OuterDiameterCm * 0.5f;
	const float thickness = CargoTube::CollisionShellThicknessCm;
	// Half the width of one facet at the outer radius (circumscribed polygon), plus a hair so facets meet.
	const float halfChord = radius * FMath::Tan(PI / sides) + 2.f;

	// Outer rods: (right, up) offsets from the axis in the tube's frame, at the pod tier heights.
	const float rodZ = CargoTube::PodTierOffsetCm;
	const float rodY = FMath::Sqrt(FMath::Square(CargoTube::OuterRodAxisDistanceCm) - FMath::Square(rodZ));
	const float rodHalf = CargoTube::OuterRodRadiusCm;

	TArray<FCachedCollisionBoxInfo> boxes;
	boxes.Reserve(count * (sides + 4));
	for (int32 i = 0; i < count; ++i)
	{
		const float mid = (i + 0.5f) * step;
		const FVector location = mSplineComponent->GetLocationAtDistanceAlongSpline(mid, ESplineCoordinateSpace::World);
		const FVector forward = mSplineComponent->GetDirectionAtDistanceAlongSpline(mid, ESplineCoordinateSpace::World);
		// The mesh is drawn with world up plus the end twist (see SetupAbstractInstances), so build the cross-section
		// frame the same way rather than from the spline's own up vector.
		const FVector up = RollUp(forward, GetRollAtDistance(mid)).GetSafeNormal();
		const FVector right = FVector::CrossProduct(up, forward).GetSafeNormal();

		for (int32 s = 0; s < sides; ++s)
		{
			// s = 0 points straight up, so the top facet is flat to walk on.
			const float angle = 2.f * PI * s / sides;
			const FVector radial = up * FMath::Cos(angle) + right * FMath::Sin(angle);
			const FVector centre = location + radial * (radius - thickness * 0.5f);
			const FRotator rotation = FRotationMatrix::MakeFromXZ(forward, radial).Rotator();
			boxes.Add({FVector3f(centre), FVector3f(halfLength, halfChord, thickness * 0.5f), FRotator3f(rotation)});
		}

		const FRotator frame = FRotationMatrix::MakeFromXZ(forward, up).Rotator();
		for (const float side : {-1.f, 1.f})
		{
			for (const float tier : {-1.f, 1.f})
			{
				const FVector centre = location + right * (side * rodY) + up * (tier * rodZ);
				boxes.Add({FVector3f(centre), FVector3f(halfLength, rodHalf, rodHalf), FRotator3f(frame)});
			}
		}
	}
	mCollisionComponent->AddBoxes(boxes);
	UE_LOG(LogCargoTube, Log, TEXT("%s: added %d collision boxes (%d sections) over %.0f cm"), *GetName(), boxes.Num(), count, length);
}

ACargoTubeBuildable* ACargoTubeBuildable::GetNeighbour(int32 end, int32& out_theirEnd) const
{
	out_theirEnd = -1;
	const UFGPipeConnectionComponentBase* mine = GetTubeConnection(end);
	const UFGPipeConnectionComponentBase* other = mine ? mine->GetConnection() : nullptr;
	ACargoTubeBuildable* tube = other ? Cast<ACargoTubeBuildable>(other->GetOwner()) : nullptr;
	if (!tube) return nullptr;
	out_theirEnd = tube->GetTubeConnection(0) == other ? 0 : 1;
	return tube;
}

FCargoTubeEndLink ACargoTubeBuildable::GetEndLink(int32 end) const
{
	FCargoTubeEndLink link;
	const UFGPipeConnectionComponentBase* mine = GetTubeConnection(end);
	const UFGPipeConnectionComponentBase* other = mine ? mine->GetConnection() : nullptr;
	if (!other) return link;
	if (ACargoTubeBuildable* tube = Cast<ACargoTubeBuildable>(other->GetOwner()))
	{
		link.Tube = tube;
		link.TubeEnd = tube->GetTubeConnection(0) == other ? 0 : 1;
	}
	else if (ACargoTubeJunction* junction = Cast<ACargoTubeJunction>(other->GetOwner()))
	{
		link.Port = junction->FindPort(other);
		if (link.Port >= 0) link.Junction = junction;
	}
	return link;
}

float ACargoTubeBuildable::GetTubeLength() const
{
	return mSplineComponent ? mSplineComponent->GetSplineLength() : 0.f;
}

void ACargoTubeBuildable::GetPointAtDistance(float distance, FVector& out_location, FVector& out_direction) const
{
	const float d = FMath::Clamp(distance, 0.f, GetTubeLength());
	out_location = mSplineComponent->GetLocationAtDistanceAlongSpline(d, ESplineCoordinateSpace::World);
	out_direction = mSplineComponent->GetDirectionAtDistanceAlongSpline(d, ESplineCoordinateSpace::World);
}

#if !WITH_EDITOR
// Shipping only: returning TArray<FInstanceData> fails to link against the SML editor stubs (FInstanceData::~FInstanceData
// unresolved, 2026-11-22), and the editor never draws built tubes anyway.
TArray<FInstanceData> ACargoTubeBuildable::SetupAbstractInstances(const FFactoryCustomizationData& CustomizationData) const
{
	if (IsValid(mSplineComponent))
	{
		const FVector before = mSplineComponent->GetDefaultUpVector(ESplineCoordinateSpace::World);
		if (!before.Equals(FVector::UpVector, 1e-3))
		{
			mSplineComponent->SetDefaultUpVector(FVector::UpVector, ESplineCoordinateSpace::World);
			UE_LOG(LogCargoTube, Log, TEXT("%s: spline up vector was %s, set to world up"), *GetName(), *before.ToCompactString());
		}
		// Same tangent repair as BeginPlay, on the component, in case the instances are built before BeginPlay ran.
		const int32 count = mSplineComponent->GetNumberOfSplinePoints();
		TArray<FSplinePointData> points;
		points.Reserve(count);
		for (int32 i = 0; i < count; ++i)
		{
			FSplinePointData p;
			p.Location = mSplineComponent->GetLocationAtSplinePoint(i, ESplineCoordinateSpace::Local);
			p.ArriveTangent = mSplineComponent->GetArriveTangentAtSplinePoint(i, ESplineCoordinateSpace::Local);
			p.LeaveTangent = mSplineComponent->GetLeaveTangentAtSplinePoint(i, ESplineCoordinateSpace::Local);
			points.Add(p);
		}
		if (const int32 fixed = CargoTube::RepairSplineTangents(points))
		{
			for (int32 i = 0; i < count; ++i)
			{
				mSplineComponent->SetTangentsAtSplinePoint(i, points[i].ArriveTangent, points[i].LeaveTangent, ESplineCoordinateSpace::Local, false);
			}
			mSplineComponent->UpdateSpline();
			UE_LOG(LogCargoTube, Log, TEXT("%s: rescaled %d spline component tangent(s) before building meshes"), *GetName(), fixed);
		}
	}
	TArray<FInstanceData> instances = Super::SetupAbstractInstances(CustomizationData);
	// End twist: every segment piece gets its roll at its start and end (radians) in custom floats 33 / 34, after
	// vanilla's 33 (spline segment data from 20, scale at 32). SPLINE_BEND_HLSL rolls the cross-section by them.
	// Always written, so all tube pieces share one custom data layout; zero when the tube is untwisted.
	{
		constexpr int32 RollIndex = 33;
		const bool twisted = mStartRoll != 0.f || mEndRoll != 0.f;
		auto rollAt = [this](float x, float y, float z)
		{
			const float key = mSplineComponent->FindInputKeyClosestToWorldLocation(FVector(x, y, z));
			return GetRollAtDistance(mSplineComponent->GetDistanceAlongSplineAtSplineInputKey(key));
		};
		for (FInstanceData& data : instances)
		{
			if (data.StaticMesh != mMesh) continue;
			TArray<float>& floats = data.DefaultPerInstanceCustomData;
			const bool hasSegment = floats.Num() >= 29;
			const float r0 = twisted && hasSegment ? rollAt(floats[20], floats[21], floats[22]) : 0.f;
			const float r1 = twisted && hasSegment ? rollAt(floats[26], floats[27], floats[28]) : 0.f;
			if (floats.Num() < RollIndex + 2) floats.SetNumZeroed(RollIndex + 2);
			floats[RollIndex] = r0;
			floats[RollIndex + 1] = r1;
			data.NumCustomDataFloats = FMath::Max<int32>(data.NumCustomDataFloats, RollIndex + 2);
		}
	}
	// No draw distance cap on the pieces: far tubes must stay visible, just cheap. That is the segment mesh's LODs
	// (Scripts/create_assets.py LOD_STEPS, down to 6%), not a cull. (A 600 m cull here, 2026-11-23, made far tubes
	// vanish while pods stayed visible; removed 2026-11-25.)
	// Plain shadow: the segment pieces stop casting, and a solid shadow-only cylinder per piece casts instead. The
	// copy keeps the piece's transform, draw distance and per-instance custom data, so it bends along the spline
	// with the same material function. (A first try on 2026-11-22 looked like it made tubes invisible; the real
	// cause was the bend shader treating world-space segment data as instance-local, fixed in create_assets.py.)
	if (mShadowProxyMesh && mMesh)
	{
		const int32 count = instances.Num();
		instances.Reserve(count * 2);
		for (int32 i = 0; i < count; ++i)
		{
			if (instances[i].StaticMesh != mMesh) continue;
			instances[i].bCastShadows = false;
			instances[i].bCastDistanceFieldShadows = false;
			FInstanceData proxy = instances[i];
			proxy.StaticMesh = mShadowProxyMesh;
			proxy.OverridenMaterials.Reset();   // its own M_CT_ShadowOnly
			proxy.bUseBatchedCollision = false;
			proxy.CollisionProfileName = TEXT("NoCollision");
			proxy.bUseAkGeometry = false;
			proxy.bCastShadows = true;
			proxy.bCastDistanceFieldShadows = true;
			instances.Add(MoveTemp(proxy));
		}
	}
	// Vanilla bends the rigid 1 m pieces in the material: BuildLightweightSplineMeshes writes each piece's segment
	// (start pos, start tangent, end pos, end tangent, scale) into per-instance custom data from
	// mSplineInstanceStartDataIndex (20), and the M_CT_* materials read it back (Scripts/create_assets.py,
	// add_instanced_spline_bend). Log the first pieces so the layout the materials assume can be checked in game.
	static int32 logged = 0;
	if (logged < 4)
	{
		++logged;
		for (int32 i = 0; i < FMath::Min(3, instances.Num()); ++i)
		{
			const FInstanceData& data = instances[i];
			FString floats;
			for (int32 f = 0; f < data.DefaultPerInstanceCustomData.Num(); ++f)
			{
				floats += FString::Printf(TEXT("%s%d=%.1f"), f ? TEXT(" ") : TEXT(""), f, data.DefaultPerInstanceCustomData[f]);
			}
			UE_LOG(LogCargoTube, Log, TEXT("%s instance %d/%d: mesh %s, rel %s, %d custom floats: %s"), *GetName(), i,
				instances.Num(), *GetNameSafe(data.StaticMesh), *data.RelativeTransform.ToString(), data.NumCustomDataFloats, *floats);
		}
	}
	return instances;
}
#endif

void ACargoTubeBuildable::GenerateCachedClearanceData(TArray<FFGClearanceData>& out_clearanceData)
{
	Super::GenerateCachedClearanceData(out_clearanceData);
	CargoTube::WidenPipeClearance(out_clearanceData);
}

int32 CargoTube::RepairSplineTangents(TArray<FSplinePointData>& spline)
{
	constexpr double MinRatio = 0.45, MaxRatio = 2.5;
	int32 changed = 0;
	const auto fix = [&](FVector& tangent, const FVector& chordVec)
	{
		const double chord = chordVec.Size();
		if (chord < 1.0) return;
		const double size = tangent.Size();
		if (size >= MinRatio * chord && size <= MaxRatio * chord) return;
		FVector dir = tangent.GetSafeNormal();
		if (dir.IsNearlyZero() || FVector::DotProduct(dir, chordVec) <= 0.0) dir = chordVec / chord;
		tangent = dir * chord;
		++changed;
	};
	for (int32 i = 0; i + 1 < spline.Num(); ++i)
	{
		const FVector chordVec = spline[i + 1].Location - spline[i].Location;
		fix(spline[i].LeaveTangent, chordVec);
		fix(spline[i + 1].ArriveTangent, chordVec);
	}
	return changed;
}

void CargoTube::WidenPipeClearance(TArray<FFGClearanceData>& clearance)
{
	const double half = OuterDiameterCm * 0.5;
	for (FFGClearanceData& data : clearance)
	{
		FBox& box = data.ClearanceBox;
		// Vanilla boxes are centred on the spline in Y/Z; keep that centre and set the half-extent.
		const double cy = (box.Min.Y + box.Max.Y) * 0.5;
		const double cz = (box.Min.Z + box.Max.Z) * 0.5;
		box.Min.Y = cy - half; box.Max.Y = cy + half;
		box.Min.Z = cz - half; box.Max.Z = cz + half;
	}
}
