#include "CargoTubeJunction.h"

#include "CargoPod.h"
#include "CargoTubeBuildable.h"
#include "CargoTubeConnectionComponent.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeSettings.h"
#include "CargoTubeJunctionHologram.h"
#include "Algo/Reverse.h"
#include "FGBuildableSubsystem.h"
#include "FGDismantleInterface.h"

ACargoTubeJunction::ACargoTubeJunction()
{
	// Grid placement like any factory building, or onto a tube (spliced in) or a free tube end: CargoTubeJunctionHologram.
	mHologramClass = ACargoTubeJunctionHologram::StaticClass();

	// Same setup as the station's tube snap points: plain children of the root at a fixed relative transform, each
	// facing outward (a pipe connection's normal is its forward vector), so a tube built from one runs away from us.
	auto make = [this](const TCHAR* name, int32 k)
	{
		UCargoTubeConnectionComponent* port = CreateDefaultSubobject<UCargoTubeConnectionComponent>(name);
		port->SetupAttachment(RootComponent);
		port->SetRelativeLocationAndRotation(PortLocal(k), FRotator(0.f, 90.f * k, 0.f));
		return port;
	};
	mPort0 = make(TEXT("TubePort0"), 0);
	mPort1 = make(TEXT("TubePort1"), 1);
	mPort2 = make(TEXT("TubePort2"), 2);
	mPort3 = make(TEXT("TubePort3"), 3);
}

ACargoTubeJunctionBottom::ACargoTubeJunctionBottom()
{
	mPortCount = MaxPorts;
	mPort4 = CreateDefaultSubobject<UCargoTubeConnectionComponent>(TEXT("TubePort4"));
	mPort4->SetupAttachment(RootComponent);
	// Forward -Z (out of the junction), up -X: the bottom collar's cross-section in the art (axis_frame "ZY").
	mPort4->SetRelativeLocationAndRotation(PortLocal(BottomPort), FRotationMatrix::MakeFromXZ(-FVector::UpVector, -FVector::ForwardVector).Rotator());
	mPort5 = CreateDefaultSubobject<UCargoTubeConnectionComponent>(TEXT("TubePort5"));
	mPort5->SetupAttachment(RootComponent);
	// Forward +Z, up -X: the top collar's cross-section (axis_frame "ZY", the frame a tube built straight up gets).
	mPort5->SetRelativeLocationAndRotation(PortLocal(TopPort), FRotationMatrix::MakeFromXZ(FVector::UpVector, -FVector::ForwardVector).Rotator());
}

FVector ACargoTubeJunction::PortNormalLocal(int32 port)
{
	if (port == BottomPort) return -FVector::UpVector;
	if (port == TopPort) return FVector::UpVector;
	const float angle = HALF_PI * port;
	return FVector(FMath::Cos(angle), FMath::Sin(angle), 0.f);
}

FVector ACargoTubeJunction::PortLocal(int32 port)
{
	return FVector(0.f, 0.f, CargoTube::JunctionPortHeightCm) + PortNormalLocal(port) * CargoTube::JunctionPortOffsetCm;
}

void ACargoTubeJunction::BeginPlay()
{
	Super::BeginPlay();
	// Same repair as the tube's: a port must only ever be linked to a cargo tube end (vanilla SetConnection does not ask
	// CanConnectTo, and a fluid network reaching us would crash the pipe subsystem's rebuild).
	for (int32 k = 0; k < GetPortCount(); ++k)
	{
		UCargoTubeConnectionComponent* port = GetPort(k);
		UFGPipeConnectionComponentBase* other = IsValid(port) ? port->GetConnection() : nullptr;
		if (!other)
		{
			UE_LOG(LogCargoTube, Log, TEXT("%s port %d at %s: free"), *GetName(), k, *GetPortWorldLocation(k).ToCompactString());
			continue;
		}
		const bool allowed = other->IsA<UCargoTubeConnectionComponent>() && Cast<ACargoTubeBuildable>(other->GetOwner());
		UE_LOG(LogCargoTube, Log, TEXT("%s port %d at %s linked to %s on %s%s"), *GetName(), k, *GetPortWorldLocation(k).ToCompactString(),
			*other->GetName(), *GetNameSafe(other->GetOwner()), allowed ? TEXT("") : TEXT(" -> NOT ALLOWED, clearing"));
		if (!allowed) port->ClearConnection();
	}
}

void ACargoTubeJunction::EndPlay(const EEndPlayReason::Type reason)
{
	for (const FBooking& booking : mBookings)
		if (booking.Inside && booking.Pod.IsValid())
			UE_LOG(LogCargoTube, Log, TEXT("%s removed while %s was crossing"), *GetName(), *GetNameSafe(booking.Pod.Get()));
	mBookings.Reset();
	Super::EndPlay(reason);
}

void ACargoTubeJunction::Dismantle_Implementation()
{
	// Read the ports before Super destroys them.
	TWeakObjectPtr<ACargoTubeBuildable> a, b;
	int32 aEnd = -1, bEnd = -1;
	if (HasAuthority())
	{
		ACargoTubeBuildable* tubes[MaxPorts] = {};
		int32 ends[MaxPorts];
		int32 count = 0;
		for (int32 k = 0; k < GetPortCount(); ++k)
			if ((tubes[k] = GetTubeAtPort(k, ends[k])) != nullptr) ++count;
		// Opposite pairs: 2 / 0 and 3 / 1 (the -X / -Y side first, so the joined tube runs the way a splice cut it), and
		// bottom / top on the vertical junction.
		constexpr int32 pairs[3][2] = { { 2, 0 }, { 3, 1 }, { BottomPort, TopPort } };
		for (const auto& pair : pairs)
		{
			const int32 from = pair[0], to = pair[1];
			if (count != 2 || to >= GetPortCount()) continue;
			if (tubes[from] && tubes[to] && tubes[from] != tubes[to])
			{
				a = tubes[from];
				aEnd = ends[from];
				b = tubes[to];
				bEnd = ends[to];
			}
		}
	}

	// Every tube on a port, so their ends can untwist once the ports are gone.
	TArray<TWeakObjectPtr<ACargoTubeBuildable>> linked;
	for (int32 k = 0; k < GetPortCount(); ++k)
	{
		int32 end;
		if (ACargoTubeBuildable* tube = GetTubeAtPort(k, end)) linked.Add(tube);
	}

	Super::Dismantle_Implementation();

	if (a.IsValid() && b.IsValid())
	{
		if (ACargoTubeBuildable* joined = JoinTubes(a.Get(), aEnd, b.Get(), bEnd))
			UE_LOG(LogCargoTube, Log, TEXT("%s dismantled: rejoined its two tubes into %s"), *GetName(), *joined->GetName());
	}
	for (const TWeakObjectPtr<ACargoTubeBuildable>& weak : linked)
	{
		ACargoTubeBuildable* tube = weak.Get();
		if (!IsValid(tube)) continue;   // rejoined (dismantled) above
		for (int32 end = 0; end < 2; ++end)
		{
			UFGPipeConnectionComponentBase* conn = tube->GetTubeConnection(end);
			if (conn && conn->GetConnection() && conn->GetConnection()->GetOwner() == this) conn->ClearConnection();
		}
		tube->RefreshEndRolls();
	}
}

ACargoTubeBuildable* ACargoTubeJunction::JoinTubes(ACargoTubeBuildable* a, int32 aEnd, ACargoTubeBuildable* b, int32 bEnd)
{
	if (!IsValid(a) || !IsValid(b) || a == b || !a->HasAuthority()) return nullptr;
	UWorld* world = a->GetWorld();
	AFGBuildableSubsystem* subsystem = world ? AFGBuildableSubsystem::Get(world) : nullptr;
	if (!subsystem) return nullptr;

	// World-space points, reversed where needed so `a` ends at the gap and `b` starts there.
	auto worldPoints = [](const ACargoTubeBuildable* tube, bool reverse)
	{
		const FTransform xf = tube->GetActorTransform();
		TArray<FSplinePointData> points;
		for (const FSplinePointData& p : tube->GetSplinePointData())
		{
			FSplinePointData w = p;
			w.Location = xf.TransformPosition(p.Location);
			w.ArriveTangent = xf.TransformVector(p.ArriveTangent);
			w.LeaveTangent = xf.TransformVector(p.LeaveTangent);
			if (reverse)
			{
				const FVector arrive = w.ArriveTangent;
				w.ArriveTangent = -w.LeaveTangent;
				w.LeaveTangent = -arrive;
			}
			points.Add(w);
		}
		if (reverse) Algo::Reverse(points);
		return points;
	};
	TArray<FSplinePointData> points = worldPoints(a, aEnd == 0);
	const TArray<FSplinePointData> second = worldPoints(b, bEnd == 1);
	if (points.Num() < 2 || second.Num() < 2) return nullptr;

	// The gap: leave `a` and enter `b` along their own end directions, one chord long (straight when they line up).
	const int32 last = points.Num() - 1;
	const float gap = FVector::Dist(points[last].Location, second[0].Location);
	const FVector leaveA = points[last].ArriveTangent.GetSafeNormal();
	const FVector enterB = second[0].LeaveTangent.GetSafeNormal();
	points[last].LeaveTangent = (leaveA.IsNearlyZero() ? (second[0].Location - points[last].Location).GetSafeNormal() : leaveA) * gap;
	points.Append(second);
	points[last + 1].ArriveTangent = (enterB.IsNearlyZero() ? (points[last + 1].Location - points[last].Location).GetSafeNormal() : enterB) * gap;

	// Remember the outer links, then free every end of both pieces before they go.
	UFGPipeConnectionComponentBase* outerA = a->GetTubeConnection(1 - aEnd) ? a->GetTubeConnection(1 - aEnd)->GetConnection() : nullptr;
	UFGPipeConnectionComponentBase* outerB = b->GetTubeConnection(1 - bEnd) ? b->GetTubeConnection(1 - bEnd)->GetConnection() : nullptr;

	const FTransform xf(a->GetActorRotation(), points[0].Location);
	for (FSplinePointData& p : points)
	{
		p.Location = xf.InverseTransformPosition(p.Location);
		p.ArriveTangent = xf.InverseTransformVector(p.ArriveTangent);
		p.LeaveTangent = xf.InverseTransformVector(p.LeaveTangent);
	}

	ACargoTubeBuildable* joined = Cast<ACargoTubeBuildable>(subsystem->BeginSpawnBuildable(a->GetClass(), xf));
	if (!joined) return nullptr;
	*joined->GetMutableSplinePointData() = points;
	joined->SetBuiltWithRecipe(a->GetBuiltWithRecipe());
	joined->SetCustomizationData_Native(a->GetCustomizationData_Native());

	const FString aName = a->GetName(), bName = b->GetName();
	for (ACargoTubeBuildable* piece : {a, b})
	{
		for (int32 end = 0; end < 2; ++end)
			if (UFGPipeConnectionComponentBase* conn = piece->GetTubeConnection(end)) conn->ClearConnection();
		IFGDismantleInterface::Execute_Dismantle(piece);
	}

	joined->FinishSpawning(xf);

	auto relink = [](UFGPipeConnectionComponentBase* mine, UFGPipeConnectionComponentBase* partner)
	{
		if (IsValid(mine) && IsValid(partner) && !partner->IsConnected()) mine->SetConnection(partner);
	};
	relink(joined->GetTubeConnection(0), outerA);
	relink(joined->GetTubeConnection(1), outerB);
	UE_LOG(LogCargoTube, Log, TEXT("Joined tubes %s and %s into %s (%d points, %.0f cm, gap %.0f cm; outer links %s / %s)"),
		*aName, *bName, *joined->GetName(), points.Num(), joined->GetTubeLength(), gap,
		outerA ? *GetNameSafe(outerA->GetOwner()) : TEXT("none"), outerB ? *GetNameSafe(outerB->GetOwner()) : TEXT("none"));
	return joined;
}

UCargoTubeConnectionComponent* ACargoTubeJunction::GetPort(int32 port) const
{
	switch (port)
	{
	case 0: return mPort0;
	case 1: return mPort1;
	case 2: return mPort2;
	case 3: return mPort3;
	case 4: return mPortCount > BottomPort ? mPort4.Get() : nullptr;
	case 5: return mPortCount > TopPort ? mPort5.Get() : nullptr;
	default: return nullptr;
	}
}

int32 ACargoTubeJunction::FindPort(const UFGPipeConnectionComponentBase* connection) const
{
	if (!connection) return -1;
	for (int32 k = 0; k < GetPortCount(); ++k)
		if (GetPort(k) == connection) return k;
	return -1;
}

ACargoTubeBuildable* ACargoTubeJunction::GetTubeAtPort(int32 port, int32& out_tubeEnd) const
{
	out_tubeEnd = -1;
	const UCargoTubeConnectionComponent* mine = GetPort(port);
	const UFGPipeConnectionComponentBase* other = mine ? mine->GetConnection() : nullptr;
	ACargoTubeBuildable* tube = other ? Cast<ACargoTubeBuildable>(other->GetOwner()) : nullptr;
	if (!tube) return nullptr;
	out_tubeEnd = tube->GetTubeConnection(0) == other ? 0 : 1;
	return tube;
}

FVector ACargoTubeJunction::GetPortWorldLocation(int32 port) const
{
	return GetActorTransform().TransformPosition(PortLocal(port));
}

FVector ACargoTubeJunction::GetPortWorldNormal(int32 port) const
{
	return GetActorTransform().TransformVectorNoScale(PortNormalLocal(port)).GetSafeNormal();
}

FVector ACargoTubeJunction::GetCentreWorldLocation() const
{
	return GetActorTransform().TransformPosition(FVector(0.f, 0.f, CargoTube::JunctionPortHeightCm));
}

namespace
{
	/** Ports at right angles (neighbouring side ports, or a vertical port and any side port): a quarter circle. Opposite: straight. */
	bool IsTurn(const FVector& nIn, const FVector& nOut)
	{
		return FMath::Abs(FVector::DotProduct(nIn, nOut)) < 0.5f;
	}

	/** A pod's body, grown by the conflict margin: centre, unit axes (travel, lane right, up), half extents along them. */
	struct FPodBox
	{
		FVector Centre;
		FVector Axis[3];
		FVector Half;
		float Radius;   // bounding sphere, for a quick reject
	};

	/** Separating-axis test for two oriented boxes in 3D. */
	bool Overlaps(const FPodBox& a, const FPodBox& b)
	{
		const FVector delta = b.Centre - a.Centre;
		if (delta.SizeSquared() > FMath::Square(a.Radius + b.Radius)) return false;
		auto separated = [&](const FVector& axis)
		{
			if (axis.SizeSquared() < 1e-6f) return false;
			const FVector n = axis.GetUnsafeNormal();
			float ra = 0.f, rb = 0.f;
			for (int32 i = 0; i < 3; ++i)
			{
				ra += a.Half[i] * FMath::Abs(FVector::DotProduct(a.Axis[i], n));
				rb += b.Half[i] * FMath::Abs(FVector::DotProduct(b.Axis[i], n));
			}
			return FMath::Abs(FVector::DotProduct(delta, n)) > ra + rb;
		};
		for (int32 i = 0; i < 3; ++i)
			if (separated(a.Axis[i]) || separated(b.Axis[i])) return false;
		for (int32 i = 0; i < 3; ++i)
			for (int32 j = 0; j < 3; ++j)
				if (separated(FVector::CrossProduct(a.Axis[i], b.Axis[j]))) return false;
		return true;
	}

	constexpr int32 PathSlots = ACargoTubeJunction::MaxPorts * ACargoTubeJunction::MaxPorts;
}

float ACargoTubeJunction::CrossingLengthOf(int32 inPort, int32 outPort)
{
	return IsTurn(PortNormalLocal(inPort), PortNormalLocal(outPort)) ? HALF_PI * CargoTube::JunctionPortOffsetCm
		: 2.f * CargoTube::JunctionPortOffsetCm;
}

float ACargoTubeJunction::GetCrossingLength(int32 inPort, int32 outPort) const
{
	return CrossingLengthOf(inPort, outPort);
}

void ACargoTubeJunction::CrossingLocal(int32 inPort, int32 outPort, float distance, FVector& out_location, FVector& out_direction)
{
	const float length = CrossingLengthOf(inPort, outPort);
	const float d = FMath::Clamp(distance, 0.f, length);
	const FVector pIn = PortLocal(inPort), pOut = PortLocal(outPort);
	const FVector nIn = PortNormalLocal(inPort), nOut = PortNormalLocal(outPort);
	if (!IsTurn(nIn, nOut))
	{
		out_location = FMath::Lerp(pIn, pOut, d / length);
		out_direction = (pOut - pIn).GetSafeNormal();
		return;
	}
	// Quarter circle of radius R round the corner A = centre + (nIn + nOut) R, in the plane of the two port normals
	// (level for two side ports, vertical with a vertical port): starts at the in-port heading -nIn, ends at the
	// out-port heading nOut. Stays well inside the 8 m tube radius through the collars (about 1 m off their axis where
	// they meet the housing).
	const float r = CargoTube::JunctionPortOffsetCm;
	const FVector corner = FVector(0.f, 0.f, CargoTube::JunctionPortHeightCm) + (nIn + nOut) * r;
	const float theta = d / r;
	out_location = corner - (nOut * FMath::Cos(theta) + nIn * FMath::Sin(theta)) * r;
	out_direction = (nOut * FMath::Sin(theta) - nIn * FMath::Cos(theta)).GetSafeNormal();
}

void ACargoTubeJunction::GetCrossingPoint(int32 inPort, int32 outPort, float distance, FVector& out_location, FVector& out_direction) const
{
	FVector local, dir;
	CrossingLocal(inPort, outPort, distance, local, dir);
	out_location = GetActorTransform().TransformPosition(local);
	out_direction = GetActorTransform().TransformVectorNoScale(dir);
}

void ACargoTubeJunction::GetLaneFrame(int32 inPort, int32 outPort, float distance, FVector& out_location, FVector& out_direction,
	FVector& out_right) const
{
	GetCrossingPoint(inPort, outPort, distance, out_location, out_direction);
	const float length = CrossingLengthOf(inPort, outPort);
	const FVector upIn = GetPortFrameUp(inPort);
	const FVector upOut = GetPortFrameUp(outPort);
	FVector up = upIn;
	if (FVector::DotProduct(upIn, upOut) < 0.9999f)
	{
		const float t = FMath::SmoothStep(0.f, 1.f, FMath::Clamp(distance / length, 0.f, 1.f));
		up = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(upIn, upOut), t).RotateVector(upIn);
	}
	up -= out_direction * FVector::DotProduct(up, out_direction);
	const FVector right = FVector::CrossProduct(up.GetSafeNormal(), out_direction).GetSafeNormal();
	out_right = right.IsNearlyZero() ? ACargoTubeBuildable::LaneRight(out_direction) : right;
}

FVector ACargoTubeJunction::GetPortFrameUp(int32 port) const
{
	const UCargoTubeConnectionComponent* component = GetPort(port);
	if (!component) return GetActorUpVector();
	const FVector up = component->GetUpVector();
	int32 end;
	const ACargoTubeBuildable* tube = GetTubeAtPort(port, end);
	if (!tube) return up;
	const FVector tubeUp = tube->GetUpAtDistance(end == 0 ? 0.f : tube->GetTubeLength());
	return FVector::DotProduct(tubeUp, up) < 0.f ? -up : up;
}

int32 ACargoTubeJunction::GetFlipMask() const
{
	int32 mask = 0;
	for (int32 k = 0; k < GetPortCount(); ++k)
		if (const UCargoTubeConnectionComponent* component = GetPort(k))
			if (FVector::DotProduct(GetPortFrameUp(k), component->GetUpVector()) < 0.f) mask |= 1 << k;
	return mask;
}

void ACargoTubeJunction::BuildReleaseTable() const
{
	// Pod bodies along every path, where they really ride: LaneOffsetCm to the right of travel (GetLaneFrame), in world
	// space, since a pitched junction's lanes follow world up, not the junction's. Tiers are not tracked (a pod may change
	// tier mid-crossing), so each box is tall enough for both. Level junctions get the same table as the old top-down one.
	const double start = FPlatformTime::Seconds();
	const int32 ports = GetPortCount();
	TArray<TArray<FPodBox>> samples;
	samples.SetNum(PathSlots);
	const FVector half(CargoTube::PodLengthCm * 0.5f + CargoTube::JunctionConflictMarginCm,
		CargoTube::PodDiameterCm * 0.5f + CargoTube::JunctionConflictMarginCm,
		CargoTube::PodDiameterCm * 0.5f + CargoTube::PodTierOffsetCm + CargoTube::JunctionConflictMarginCm);
	for (int32 in = 0; in < ports; ++in)
	{
		for (int32 out = 0; out < ports; ++out)
		{
			if (in == out) continue;
			const float length = CrossingLengthOf(in, out);
			const int32 count = FMath::CeilToInt(length / CargoTube::JunctionSampleStepCm);
			for (int32 i = 0; i <= count; ++i)
			{
				FVector location, direction, right;
				GetLaneFrame(in, out, length * i / count, location, direction, right);
				FPodBox box;
				box.Centre = location + right * CargoTube::LaneOffsetCm;
				box.Axis[0] = direction.GetSafeNormal();
				box.Axis[1] = right;
				box.Axis[2] = FVector::CrossProduct(box.Axis[0], right).GetSafeNormal();
				box.Half = half;
				box.Radius = half.Size();
				samples[PathIndex(in, out)].Add(box);
			}
		}
	}
	mReleaseTable.Init(-1.f, PathSlots * PathSlots);
	mReleaseFlipMask = GetFlipMask();
	// Under the following distance pods already keep on the tube in front (centres PodLength + PodFollowGap apart),
	// so a queue of cruising pods flows through without anyone braking; bodies on one line clear at a pod length.
	const float followRelease = CargoTube::PodLengthCm + CargoTube::PodFollowGapCm * 0.5f;
	int32 conflicts = 0;
	for (int32 a = 0; a < PathSlots; ++a)
	{
		if (samples[a].IsEmpty()) continue;
		const float lengthA = CrossingLengthOf(a / MaxPorts, a % MaxPorts);
		const float stepA = lengthA / (samples[a].Num() - 1);
		for (int32 b = 0; b < PathSlots; ++b)
		{
			if (samples[b].IsEmpty()) continue;
			// The last sample on A that overlaps any position on B: once A is past it, B can never touch A.
			int32 last = -1;
			for (int32 i = samples[a].Num() - 1; i >= 0 && last < 0; --i)
				for (const FPodBox& other : samples[b])
					if (Overlaps(samples[a][i], other)) { last = i; break; }
			if (last < 0) continue;
			float release = FMath::Min((last + 1) * stepA, lengthA);
			// Same entry port: B starts right behind A on the same line and only ever follows it, so A only has to be a
			// pod length and a following gap in (paths that share an entry fan out, never cross back).
			if (a / MaxPorts == b / MaxPorts) release = FMath::Min(release, followRelease);
			mReleaseTable[a * PathSlots + b] = release;
			++conflicts;
		}
	}
	// The full table once per session per port count (the same for every level junction); a summary line per junction.
	static bool GLoggedTable[MaxPorts + 1] = {};
	if (!GLoggedTable[ports])
	{
		GLoggedTable[ports] = true;
		for (int32 a = 0; a < PathSlots; ++a)
		{
			if (samples[a].IsEmpty()) continue;
			FString line;
			for (int32 b = 0; b < PathSlots; ++b)
			{
				if (samples[b].IsEmpty()) continue;
				const float r = mReleaseTable[a * PathSlots + b];
				line += r < 0.f ? FString::Printf(TEXT(" %d->%d:free"), b / MaxPorts, b % MaxPorts)
					: FString::Printf(TEXT(" %d->%d:%.0fm"), b / MaxPorts, b % MaxPorts, r / 100.f);
			}
			UE_LOG(LogCargoTube, Log, TEXT("Junction conflicts (%s), path %d->%d (%.0f m) releases:%s"), *GetName(), a / MaxPorts,
				a % MaxPorts, CrossingLengthOf(a / MaxPorts, a % MaxPorts) / 100.f, *line);
		}
	}
	UE_LOG(LogCargoTube, Log, TEXT("%s: conflict table for %d ports (pitch %.1f, roll %.1f) built in %.1f ms, %d conflicting path pairs"),
		*GetName(), ports, GetActorRotation().Pitch, GetActorRotation().Roll, (FPlatformTime::Seconds() - start) * 1000.0, conflicts);
}

float ACargoTubeJunction::GetReleaseDistance(int32 pathA, int32 pathB) const
{
	// Lanes depend on which way the tubes on the ports twisted; check that once per frame.
	if (mReleaseTable.IsEmpty() || (mFlipCheckedFrame != GFrameCounter && GetFlipMask() != mReleaseFlipMask))
		BuildReleaseTable();
	mFlipCheckedFrame = GFrameCounter;
	if (pathA < 0 || pathB < 0 || pathA >= PathSlots || pathB >= PathSlots) return -1.f;
	return mReleaseTable[pathA * PathSlots + pathB];
}

ACargoTubeJunction::FBooking* ACargoTubeJunction::FindBooking(const ACargoPod* pod)
{
	return mBookings.FindByPredicate([pod](const FBooking& b) { return b.Pod.Get() == pod; });
}

const ACargoTubeJunction::FBooking* ACargoTubeJunction::FindBooking(const ACargoPod* pod) const
{
	return mBookings.FindByPredicate([pod](const FBooking& b) { return b.Pod.Get() == pod; });
}

bool ACargoTubeJunction::IsBookedBy(const ACargoPod* pod) const
{
	return pod && FindBooking(pod) != nullptr;
}

void ACargoTubeJunction::Book(ACargoPod* pod, int32 inPort, int32 outPort, float distanceToEntry, float speed, bool unsteady)
{
	if (!pod) return;
	const double now = GetWorld()->GetTimeSeconds();
	// The EARLIEST the pod could arrive: accelerating from its speed now up to top speed. Not distance / current speed:
	// a pod slows to arrive on its slot (ACargoPod::JunctionLimit targets ahead / wait), and with arrival taken at the
	// current speed the slot can never be sooner than that speed allows, so a pod that once slowed for another never
	// sped up again and crawled the whole approach (seen in game 2026-11-29).
	const double top = FMath::Max(pod->GetMaxSpeed(), CargoTube::PodMinSpeedCmPerSec);
	const double v0 = FMath::Clamp<double>(speed, CargoTube::PodMinSpeedCmPerSec, top);
	const double accel = pod->GetAccel();
	double travel;
	double entrySpeed = v0;
	if (accel <= KINDA_SMALL_NUMBER) travel = distanceToEntry / v0;
	else
	{
		const double rampDistance = (top * top - v0 * v0) / (2.0 * accel);
		if (distanceToEntry <= rampDistance)
		{
			entrySpeed = FMath::Sqrt(v0 * v0 + 2.0 * accel * distanceToEntry);
			travel = (entrySpeed - v0) / accel;
		}
		else
		{
			entrySpeed = top;
			travel = (top - v0) / accel + (distanceToEntry - rampDistance) / top;
		}
	}
	const double arrival = now + travel;
	FBooking* booking = FindBooking(pod);
	if (!booking)
	{
		booking = &mBookings.AddDefaulted_GetRef();
		booking->Pod = pod;
		booking->Key = arrival;
	}
	else
	{
		// Planning order follows the pods: one that fell behind (held up by the pod ahead, a stop) lets the others go
		// first instead of making them wait for it. A deadband keeps two pods arriving together from swapping every frame,
		// and a pod that can no longer stop before the port keeps its place (nobody may be planned in front of it).
		const double decel = FMath::Max<double>(pod->GetDecel(), KINDA_SMALL_NUMBER);
		const bool committed = distanceToEntry <= v0 * v0 / (2.0 * decel) + CargoTube::JunctionReserveMarginCm;
		if (!committed && FMath::Abs(arrival - booking->Key) > CargoTube::JunctionReorderSeconds) booking->Key = arrival;
	}
	booking->Path = PathIndex(inPort, outPort);
	booking->Arrival = arrival;
	booking->EntrySpeed = static_cast<float>(entrySpeed);
	booking->DistanceToEntry = distanceToEntry;
	booking->Speed = speed;
	booking->Unsteady = unsteady;
	booking->Inside = false;
}

void ACargoTubeJunction::MarkInside(ACargoPod* pod, float distance, float speed)
{
	if (FBooking* booking = FindBooking(pod))
	{
		booking->Inside = true;
		booking->Distance = distance;
		booking->Speed = speed;
		booking->DistanceToEntry = 0.f;
	}
}

void ACargoTubeJunction::Unbook(const ACargoPod* pod)
{
	mBookings.RemoveAll([pod](const FBooking& b) { return b.Pod.Get() == pod; });
}

bool ACargoTubeJunction::CanEnter(const ACargoPod* pod, int32 inPort, int32 outPort) const
{
	const int32 path = PathIndex(inPort, outPort);
	for (const FBooking& other : mBookings)
	{
		if (!other.Inside || other.Pod.Get() == pod || !other.Pod.IsValid()) continue;
		const float release = GetReleaseDistance(other.Path, path);
		if (release >= 0.f && other.Distance < release) return false;
	}
	return true;
}

void ACargoTubeJunction::Plan()
{
	mBookings.RemoveAll([](const FBooking& b) { return !b.Pod.IsValid(); });
	const double now = GetWorld()->GetTimeSeconds();
	// Pods on one entry are in a queue and cannot pass each other, but their earliest arrivals ignore that (a pod stuck
	// behind a slow one predicts as if the tube were empty). Make the order key rise along each queue, nearest the port
	// first, so a leader is never planned behind the pod following it.
	TArray<int32> order;
	for (int32 i = 0; i < mBookings.Num(); ++i) order.Add(i);
	order.Sort([this](int32 x, int32 y)
	{
		const FBooking& a = mBookings[x];
		const FBooking& b = mBookings[y];
		if (a.Path / MaxPorts != b.Path / MaxPorts) return a.Path / MaxPorts < b.Path / MaxPorts;
		if (a.Inside != b.Inside) return a.Inside;
		return a.DistanceToEntry < b.DistanceToEntry;
	});
	for (int32 k = 0; k < order.Num(); ++k)
	{
		FBooking& me = mBookings[order[k]];
		me.OrderKey = me.Key;
		if (k > 0 && !me.Inside)
		{
			const FBooking& ahead = mBookings[order[k - 1]];
			if (!ahead.Inside && ahead.Path / MaxPorts == me.Path / MaxPorts) me.OrderKey = FMath::Max(me.OrderKey, ahead.OrderKey + 1e-3);
		}
	}
	// Inside first (they hold their paths already), then by earliest arrival.
	order.Sort([this](int32 x, int32 y)
	{
		const FBooking& a = mBookings[x];
		const FBooking& b = mBookings[y];
		if (a.Inside != b.Inside) return a.Inside;
		return a.OrderKey < b.OrderKey;
	});
	for (int32 k = 0; k < order.Num(); ++k)
	{
		FBooking& me = mBookings[order[k]];
		if (me.Inside)
		{
			me.Planned = now;
			continue;
		}
		double planned = me.Arrival;
		for (int32 e = 0; e < k; ++e)
		{
			const FBooking& other = mBookings[order[e]];
			const float release = GetReleaseDistance(other.Path, me.Path);
			if (release < 0.f) continue;
			// When the earlier pod passes its release point: from where it is (inside) or from its own planned entry, at
			// the speed it will cross at. Not its speed now: a pod still accelerating crosses much faster than it goes
			// now, and taking its current speed made pods wait for crossings long since over. Held up for its own slot,
			// it crosses at no less than its average speed to the port (ACargoPod::JunctionLimit holds or eases off).
			double speed;
			double releaseAt;
			if (other.Inside)
			{
				speed = FMath::Max(other.Speed, CargoTube::PodMinSpeedCmPerSec);
				releaseAt = now + FMath::Max(0.f, release - other.Distance) / speed;
			}
			else
			{
				speed = FMath::Max(other.EntrySpeed, CargoTube::PodMinSpeedCmPerSec);
				if (other.Planned - other.Arrival > CargoTube::JunctionSlotToleranceSeconds && other.Planned > now + 0.01)
					speed = FMath::Min(speed, FMath::Max<double>(other.DistanceToEntry / (other.Planned - now), CargoTube::PodMinSpeedCmPerSec));
				releaseAt = other.Planned + release / speed;
			}
			// Pods from the same entry are spaced by following already (and by the release distance); no time margin, or
			// every pod in a cruising queue would have to brake.
			const bool sameEntry = other.Path / MaxPorts == me.Path / MaxPorts;
			const double margin = sameEntry ? 0.0 : CargoTube::JunctionTimeMarginSeconds
				+ ((other.Unsteady || me.Unsteady) ? CargoTube::JunctionUnsteadyMarginSeconds : 0.f);
			planned = FMath::Max(planned, releaseAt + margin);
		}
		me.Planned = planned;
	}
}

double ACargoTubeJunction::GetPlannedEntry(const ACargoPod* pod, double* out_delay)
{
	if (mPlannedFrame != GFrameCounter)
	{
		mPlannedFrame = GFrameCounter;
		Plan();
	}
	const FBooking* booking = FindBooking(pod);
	if (out_delay) *out_delay = booking ? FMath::Max(0.0, booking->Planned - booking->Arrival) : 0.0;
	return booking ? booking->Planned : TNumericLimits<double>::Max();
}

float ACargoTubeJunction::GetExitFollowLimit(int32 outPort, float distanceToExit, float decel) const
{
	int32 end;
	const ACargoTubeBuildable* tube = GetTubeAtPort(outPort, end);
	if (!tube) return TNumericLimits<float>::Max();
	// Leaving through tube end 0 means travelling towards +distance, through end 1 towards -distance.
	const int8 direction = end == 0 ? 1 : -1;
	const float portDistance = end == 0 ? 0.f : tube->GetTubeLength();
	// The same rule as ACargoPod::FollowLimit, measured along the route through the port: close in no faster than we can
	// still brake to the other pod's speed a following gap behind it.
	float limit = TNumericLimits<float>::Max();
	ACargoPod::ForEachPodOnTube(GetWorld(), tube, [&](const ACargoPod* other, float distance, int8 otherDirection, bool)
	{
		if (otherDirection != direction) return;
		const float past = (distance - portDistance) * direction;
		if (past < 0.f) return;
		const float otherSpeed = other->GetSpeedCmPerSec();
		const float gap = FMath::Max(0.f, distanceToExit) + past - CargoTube::PodLengthCm - CargoTube::PodFollowGapCm;
		limit = FMath::Min(limit, gap <= 0.f ? otherSpeed : FMath::Sqrt(FMath::Square(otherSpeed) + 2.f * decel * gap));
	});
	return limit;
}

bool ACargoTubeJunction::HasExitRoom(int32 inPort, int32 outPort, float speed, float decel) const
{
	// A pod at the port that obeyed GetExitFollowLimit on the approach is at or under it; a little slack for the pod
	// ahead having braked since last frame (inside, the pod keeps following and brakes too).
	return speed <= GetExitFollowLimit(outPort, GetCrossingLength(inPort, outPort), decel) * 1.02f + 10.f;
}
