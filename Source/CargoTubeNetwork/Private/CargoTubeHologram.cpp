#include "CargoTubeHologram.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeConnectionComponent.h"
#include "CargoTubeJunction.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStation.h"
#include "EngineUtils.h"
#include "FGPipeConnectionComponent.h"
#include "Buildables/FGBuildable.h"
#include "FGRecipe.h"
#include "Hologram/FGPipelinePoleHologram.h"
#include "Hologram/FGWallAttachmentHologram.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineComponent.h"

namespace
{
	/**
	 * Snap reach for continuing a tube. Vanilla AFGPipelineHologram::TrySnapToActor calls
	 * FindCompatibleOverlappingConnection with a 350 cm radius around the hit point (float at 0x1812f96ac in the
	 * CL 520140 DLL), sized for 1.5 m hypertubes. On a 16 m tube the hit lands on the surface, up to 8 m from the
	 * end's connection on the centre line, so vanilla never finds it.
	 */
	constexpr float TubeHitEndSnapRadiusCm = CargoTube::OuterDiameterCm;

	/** A tube end counts as resting on a support when it is this close to one of the support's snap points. */
	constexpr float SupportEndSnapToleranceCm = CargoTube::OuterDiameterCm * 0.25f;

	/** No reach limit: aimed anywhere at a support or a station, snap to its own point. */
	constexpr double AnywhereOnActorCm = 1.0e7;
}

#define LOCTEXT_NAMESPACE "CargoTubeNetwork"

UCargoTubeCDSupportTooShort::UCargoTubeCDSupportTooShort()
{
	mDisqfualifyingText = FText::Format(LOCTEXT("SupportTooShort", "Too high above the ground: cargo tube supports reach up to {0} m!"),
		FText::AsNumber(FMath::RoundToInt(CargoTube::SupportMaxHeightCm / 100.f)));
}

#undef LOCTEXT_NAMESPACE

void ACargoTubeHologram::CheckValidPlacement()
{
	Super::CheckValidPlacement();
	if (mSplineData.Num() < 2) return;

	// Each pole variation is one fixed-height mesh. When the tube end is higher above the ground than the tallest
	// one, vanilla leaves the pole standing on the ground at its tallest and the tube floats above it (seen in
	// game 2026-11-28 with a 44 m cap). Refuse that instead of building a support that holds nothing.
	constexpr float ToleranceCm = 100.f;
	for (int32 i = 0; i < 2; ++i)
	{
		const AFGPipelinePoleHologram* pole = mChildPoleHologram[i];
		if (!IsValid(pole) || pole->IsDisabled()) continue;
		const FVector tubeEnd = GetActorTransform().TransformPosition(i == 0 ? mSplineData[0].Location : mSplineData.Last().Location);
		const float poleTop = pole->GetActorLocation().Z + pole->GetPoleHeight();
		if (tubeEnd.Z - poleTop > ToleranceCm)
		{
			AddConstructDisqualifier(UCargoTubeCDSupportTooShort::StaticClass());
			const double now = FPlatformTime::Seconds();
			if (now - mLastSupportShortLogTime > 2.0)
			{
				UE_LOG(LogCargoTube, Log, TEXT("Support: pole %d tops out at %.0f cm (height %.0f) but the tube end is at %.0f cm; refused"),
					i, poleTop, pole->GetPoleHeight(), tubeEnd.Z);
				mLastSupportShortLogTime = now;
			}
			return;
		}
	}
}

ACargoTubeHologram::ACargoTubeHologram()
{
	// Vanilla Holo_PipeHyper is bend 300, 2D bend 199, min bend 75; see CargoTubeConstants.h for ours.
	mBendRadius = CargoTube::BendRadiusCm;
	mBendRadius2D = CargoTube::BendRadius2DCm;
	mMinBendRadius = CargoTube::MinBendRadiusCm;
	mMaxSplineLength = CargoTube::MaxSplineLengthCm;
}

void ACargoTubeHologram::SpawnChildren(AActor* hologramOwner, FVector spawnLocation, APawn* hologramInstigator)
{
	static const TCHAR* SupportRecipePath = TEXT("/CargoTubeNetwork/Recipe_CargoTubeSupport.Recipe_CargoTubeSupport_C");
	UClass* const before = mDefaultPipelineSupportRecipe.Get();
	UClass* const ours = LoadClass<UFGRecipe>(nullptr, SupportRecipePath);
	if (!ours)
	{
		UE_LOG(LogCargoTube, Error, TEXT("Support: could not load %s; tube poles stay %s"), SupportRecipePath, *GetNameSafe(before));
	}
	else if (before != ours)
	{
		mDefaultPipelineSupportRecipe = ours;
		UE_LOG(LogCargoTube, Warning, TEXT("Support: %s had support recipe %s, forced to %s"), *GetName(), *GetNameSafe(before), *ours->GetName());
	}
	else
	{
		UE_LOG(LogCargoTube, Verbose, TEXT("Support: %s already uses %s"), *GetName(), *ours->GetName());
	}

	Super::SpawnChildren(hologramOwner, spawnLocation, hologramInstigator);
	if (!ours) return;

	// The ConstructionPreferences mod (2.1.1) hooks pipe hologram child spawning and swaps every pipeline's pole
	// children for its own vanilla pipe supports (seen 2026-11-28: children Holo_PipelineSupport_C, built
	// Build_PipelineSupport_C, although our recipe was set). Put ours back: same child name, disabled like vanilla.
	for (int32 i = 0; i < 2; ++i)
	{
		AFGPipelinePoleHologram* old = mChildPoleHologram[i];
		if (old && old->GetRecipe() == ours) continue;

		const FString oldDesc = old ? FString::Printf(TEXT("%s (recipe %s)"), *old->GetClass()->GetName(), *GetNameSafe(old->GetRecipe().Get())) : TEXT("none");
		FName childName = NAME_None;
		if (old)
		{
			if (const FName* key = mChildrenNameLookupMap.FindKey(old)) childName = *key;
			mChildrenNameLookupMap.Remove(childName);
			mChildren.Remove(old);
			old->Destroy();
		}
		if (childName.IsNone()) childName = *FString::Printf(TEXT("CargoTubeSupport%d"), i);

		AFGHologram* spawned = SpawnChildHologramFromRecipe(this, childName, ours, hologramOwner, spawnLocation);
		AFGPipelinePoleHologram* pole = Cast<AFGPipelinePoleHologram>(spawned);
		if (!pole)
		{
			UE_LOG(LogCargoTube, Error, TEXT("Support: %s could not spawn %s as pole child %d (got %s)"),
				*GetName(), *ours->GetName(), i, *GetNameSafe(spawned));
			if (spawned) spawned->Destroy();
			mChildPoleHologram[i] = nullptr;
			continue;
		}
		pole->SetDisabled(true);
		pole->SetPoleHeight(CargoTube::SupportMinHeightCm);
		mChildPoleHologram[i] = pole;
		UE_LOG(LogCargoTube, Log, TEXT("Support: %s pole child %d was %s, replaced with %s"),
			*GetName(), i, *oldDesc, *pole->GetClass()->GetName());
	}
}

const TCHAR* ACargoTubeHologram::ValidateSpline(const TArray<FSplinePointData>& spline) const
{
	if (spline.Num() < 2) return TEXT("fewer than 2 points");
	if (spline.Num() > CargoTube::MaxSplinePoints) return TEXT("too many points");
	double chord = 0.0;
	for (int32 i = 0; i < spline.Num(); ++i)
	{
		const FSplinePointData& p = spline[i];
		if (p.Location.ContainsNaN() || p.ArriveTangent.ContainsNaN() || p.LeaveTangent.ContainsNaN())
			return TEXT("NaN in spline");
		if (i > 0) chord += FVector::Dist(spline[i - 1].Location, p.Location);
	}
	if (chord > CargoTube::MaxSplineChordLengthCm) return TEXT("spline far too long");
	return nullptr;
}

void ACargoTubeHologram::StraightenStartStub()
{
	// Vanilla GenerateAndUpdateSpline (steps 0 and 1) routes the stub as start -> start + n * 200 cm through
	// AutoRouteSpline. That adds a connector-clearance leg of at least 100 cm at each end, so the middle leg
	// it then tries to make straight has zero length. At an axis-aligned rotation the gap is exactly zero and
	// the stub stays straight (3 points); at any other yaw float noise gives it a random direction,
	// BuildStraightSpline3D's 0.998 dot test fails and BuildBendStraightBendSpline3D bends with mMinBendRadius:
	// 75 cm on a hypertube (invisible), 8 m on ours (two big crossing loops). Rebuild it as one straight piece
	// from vanilla's own start and end points, whatever vanilla made of the middle.
	const ESplineHologramBuildStep step = mBuildStep;
	if (step != ESplineHologramBuildStep::SHBS_FindStart && step != ESplineHologramBuildStep::SHBS_AdjustStartingPole) return;
	if (mSplineData.Num() < 2) return;
	const FVector start = mSplineData[0].Location;
	FVector dir = mSplineData.Last().Location - start;
	float length = dir.Size();
	if (length < 1.f)
	{
		dir = mSplineData[0].LeaveTangent;
		length = 2.f * CargoTube::MeshSegmentLengthCm;
	}
	const FVector vanillaFirst = start;
	const FVector vanillaLast = mSplineData.Last().Location;

	// On a free support, aim the stub along the support actor's own axis instead of vanilla's end point.
	// Vanilla (GenerateAndUpdateSpline, steps 0/1) takes the stub direction as -GetConnectorNormal() of the
	// pole's mSnapConnection (pole + 0x850), and AFGPipelinePoleHologram::UpdatePoleMesh sets that component's
	// RELATIVE rotation to (Pitch = mVerticalAngle, Yaw 0, Roll 0) every update (SetRelativeRotation call at
	// 0x180af6b1d). Rotate Yaw turns the pole ACTOR (AFGBuildableHologram::SetHologramLocationAndRotation ->
	// ApplyScrollRotationTo -> SetActorLocationAndRotation), so the connection only follows if it inherits the
	// actor's rotation. In game it did not (2026-11-20: support turned 90 degrees, stub and our earlier
	// snap-connection-based fix both stayed put), so the connection's world rotation is not a usable source.
	// The pole actor's own forward axis is: the snap connection's relative yaw is 0, so the tube runs along the
	// actor's X, and vanilla's stub leaves along -X (the negated connector normal).
	// mSplineData is in this actor's space (AutoRouteSpline inverse-transforms by the root component), and the
	// actor is placed at the start with zero rotation, but convert anyway. Level: our support has no tilt.
	// Snapped to a tube end, keep vanilla's direction and that end's slope.
	// Snapped to a built tube end: continue along that end's outward normal (vanilla's own start normal in this
	// case), keeping its slope. Correct now that the built tube's connections are placed (see ACargoTubeBuildable).
	if (const UFGPipeConnectionComponentBase* snapped = mSnappedConnectionComponents[0])
	{
		const FVector outward = GetActorTransform().InverseTransformVectorNoScale(snapped->GetConnectorNormal());
		if (!outward.IsNearlyZero()) dir = outward;
	}
	const AFGPipelinePoleHologram* pole = mChildPoleHologram[0];
	const bool usePole = !mSnappedConnectionComponents[0] && IsValid(pole) && !pole->IsDisabled();
	if (!mSnappedConnectionComponents[0])
	{
		if (usePole)
		{
			FVector poleDir = GetActorTransform().InverseTransformVectorNoScale(-pole->GetActorForwardVector());
			poleDir.Z = 0.f;
			if (poleDir.Normalize()) dir = poleDir;
		}
		dir.Z = 0.f;
	}
	if (!dir.Normalize()) dir = FVector::ForwardVector;
	const FVector tangent = dir * length;
	mSplineData.SetNum(2);
	mSplineData[0] = FSplinePointData(start, tangent);
	mSplineData[1] = FSplinePointData(start + tangent, tangent);

	LogStubDiagnostics(vanillaFirst, vanillaLast, dir, usePole);
}

void ACargoTubeHologram::LogStubDiagnostics(const FVector& vanillaFirst, const FVector& vanillaLast, const FVector& finalDir, bool usedPole)
{
	const double now = FPlatformTime::Seconds();
	if (now - mLastStubLogTime < 1.0) return;
	mLastStubLogTime = now;

	const UFGPipeConnectionComponentBase* own = mConnectionComponents[0];
	const FString ownNormal = IsValid(own) ? own->GetConnectorNormal().ToCompactString() : FString(TEXT("none"));
	FString poleText = TEXT("no pole");
	if (const AFGPipelinePoleHologram* pole = mChildPoleHologram[0])
	{
		const UFGPipeConnectionComponentBase* snap = pole->GetSnapConnection();
		const UStaticMeshComponent* mesh = pole->GetPoleMesh();
		poleText = FString::Printf(TEXT("pole %s disabled %d yaw %.1f scroll %d fwd %s | snap world rot %s rel rot %s absRot %d parent %s normal %s | pole mesh world yaw %s"),
			*pole->GetName(), pole->IsDisabled() ? 1 : 0, pole->GetActorRotation().Yaw, pole->GetScrollRotateValue(),
			*pole->GetActorForwardVector().ToCompactString(),
			IsValid(snap) ? *snap->GetComponentRotation().ToCompactString() : TEXT("none"),
			IsValid(snap) ? *snap->GetRelativeRotation().ToCompactString() : TEXT("none"),
			IsValid(snap) && snap->IsUsingAbsoluteRotation() ? 1 : 0,
			IsValid(snap) ? *GetNameSafe(snap->GetAttachParent()) : TEXT("none"),
			IsValid(snap) ? *snap->GetConnectorNormal().ToCompactString() : TEXT("none"),
			IsValid(mesh) ? *FString::Printf(TEXT("%.1f"), mesh->GetComponentRotation().Yaw) : TEXT("none"));
	}
	const AFGWallAttachmentHologram* wallPole = mChildWallPoleHologram[0];
	UE_LOG(LogCargoTube, Log, TEXT("Stub: step %d actor yaw %.1f scroll %d snappedStart %s wallPole %s | own conn0 normal %s | %s | vanilla first %s last %s (local) | final dir %s (local, %s)"),
		static_cast<int32>(mBuildStep), GetActorRotation().Yaw, GetScrollRotateValue(),
		*GetNameSafe(mSnappedConnectionComponents[0].Get()),
		wallPole ? (wallPole->IsDisabled() ? TEXT("disabled") : TEXT("ENABLED")) : TEXT("none"),
		*ownNormal, *poleText, *vanillaFirst.ToCompactString(), *vanillaLast.ToCompactString(),
		*finalDir.ToCompactString(), usedPole ? TEXT("from pole actor") : (mSnappedConnectionComponents[0] ? TEXT("from snapped end normal") : TEXT("from vanilla")));
}

void ACargoTubeHologram::UpdateSplineComponent()
{
	StraightenStartStub();
	// New tubes get the same tangent repair as loaded ones, so the preview matches what is built.
	CargoTube::RepairSplineTangents(mSplineData);
	if (const TCHAR* reason = ValidateSpline(mSplineData))
	{
		const double now = FPlatformTime::Seconds();
		if (now - mLastRejectLogTime > 2.0)
		{
			UE_LOG(LogCargoTube, Warning, TEXT("Rejected routed spline (%s, %d points); %s"), reason, mSplineData.Num(),
				mLastValidSplineData.Num() ? TEXT("keeping the last good one") : TEXT("no good one yet, passing it on"));
			mLastRejectLogTime = now;
		}
		if (mLastValidSplineData.Num()) mSplineData = mLastValidSplineData;
	}
	else
	{
		mLastValidSplineData = mSplineData;
	}
	AFGPipelineHologram::UpdateSplineComponent();
	KeepCrossSectionUpright();
	HideStrayPreviewMeshes();
	if (mBuildStep == ESplineHologramBuildStep::SHBS_FindStart || mBuildStep == ESplineHologramBuildStep::SHBS_AdjustStartingPole)
	{
		LogSplineComponentDiagnostics();
		LogPrimitiveDump();
	}
}

void ACargoTubeHologram::KeepCrossSectionUpright()
{
	// Vanilla AFGPipelineHologram::UpdateSplineComponent ends by giving each spline mesh SetSplineUpDir(
	// normalize(cross(endTangent, startTangent))), the bend-plane normal, or world X/Z on a straight piece (0x180af7a36).
	// Round pipes do not care; on our tube a bend in a vertical plane (a slope change) gets a horizontal up vector,
	// so the side rails show up top and bottom. Use the same upright frame as the built tube's lightweight instances
	// (MakeFromXZ(chord, spline up) in BuildLightweightSplineMeshes) and the pod lanes (ACargoPod: right = Z x dir,
	// up = dir x right, world Y as right on a vertical run).
	for (USplineMeshComponent* mesh : mSplineMeshes)
	{
		if (!IsValid(mesh)) continue;
		const FTransform& xf = mesh->GetComponentTransform();
		FVector dir = xf.TransformVectorNoScale(mesh->GetEndPosition() - mesh->GetStartPosition()).GetSafeNormal();
		if (dir.IsNearlyZero()) dir = xf.TransformVectorNoScale(mesh->GetStartTangent()).GetSafeNormal();
		if (dir.IsNearlyZero()) continue;
		FVector right = FVector::CrossProduct(FVector::UpVector, dir).GetSafeNormal();
		if (right.IsNearlyZero()) right = FVector::RightVector;
		const FVector up = FVector::CrossProduct(dir, right).GetSafeNormal();
		mesh->SetSplineUpDir(xf.InverseTransformVectorNoScale(up), true);
	}
}

void ACargoTubeHologram::HideStrayPreviewMeshes()
{
	// The primitive dump (2026-11-22) showed two plain StaticMeshComponents with SM_CargoTube_Segment on this
	// hologram besides the spline meshes, always at world rotation 0 and laid along +X from the start. They are
	// the ring that "did not rotate" before the first click while the spline meshes did. They are not spline
	// meshes and nothing re-places them, so hide them; the spline meshes draw the tube.
	TInlineComponentArray<UStaticMeshComponent*> meshes(this);
	for (UStaticMeshComponent* mesh : meshes)
	{
		if (!IsValid(mesh) || mesh->IsA<USplineMeshComponent>() || mesh->IsA<UInstancedStaticMeshComponent>()) continue;
		if (mesh == mConnectionArrowComponent) continue;
		if (!mMesh || mesh->GetStaticMesh() != mMesh) continue;
		if (!mesh->IsVisible() && mesh->bHiddenInGame) continue;
		mesh->SetVisibility(false);
		mesh->SetHiddenInGame(true);
		UE_LOG(LogCargoTube, Log, TEXT("Hologram: hid stray preview mesh %s (%s, world rot %s)"), *mesh->GetName(),
			*GetNameSafe(mesh->GetStaticMesh()), *mesh->GetComponentRotation().ToCompactString());
	}
}

void ACargoTubeHologram::LogPrimitiveDump()
{
	const double now = FPlatformTime::Seconds();
	if (now - mLastPrimitiveDumpTime < 2.0) return;
	mLastPrimitiveDumpTime = now;
	const AActor* actors[] = { this, mChildPoleHologram[0].Get(), mChildWallPoleHologram[0].Get() };
	const TCHAR* labels[] = { TEXT("tube"), TEXT("pole"), TEXT("wallpole") };
	for (int32 a = 0; a < 3; ++a)
	{
		const AActor* actor = actors[a];
		if (!IsValid(actor)) continue;
		TInlineComponentArray<UPrimitiveComponent*> prims(actor);
		UE_LOG(LogCargoTube, Log, TEXT("Prims %s %s (%s): actor yaw %.1f, hidden %d, %d primitive(s)"), labels[a], *actor->GetName(),
			*actor->GetClass()->GetName(), actor->GetActorRotation().Yaw, actor->IsHidden() ? 1 : 0, prims.Num());
		for (const UPrimitiveComponent* prim : prims)
		{
			if (!IsValid(prim)) continue;
			FString extra;
			if (const USplineMeshComponent* sm = Cast<USplineMeshComponent>(prim))
			{
				extra = FString::Printf(TEXT(" spline start %s tan %s end %s"), *sm->GetStartPosition().ToCompactString(),
					*sm->GetStartTangent().ToCompactString(), *sm->GetEndPosition().ToCompactString());
			}
			if (const UStaticMeshComponent* mc = Cast<UStaticMeshComponent>(prim))
			{
				extra += FString::Printf(TEXT(" mesh %s"), *GetNameSafe(mc->GetStaticMesh()));
			}
			const FBoxSphereBounds b = prim->Bounds;
			UE_LOG(LogCargoTube, Log, TEXT("  %s %s: visible %d hiddenInGame %d registered %d, bounds centre %s extent %s, world rot %s, rel rot %s, parent %s%s"),
				*prim->GetClass()->GetName(), *prim->GetName(), prim->IsVisible() ? 1 : 0, prim->bHiddenInGame ? 1 : 0,
				prim->IsRegistered() ? 1 : 0, *b.Origin.ToCompactString(), *b.BoxExtent.ToCompactString(),
				*prim->GetComponentRotation().ToCompactString(), *prim->GetRelativeRotation().ToCompactString(),
				*GetNameSafe(prim->GetAttachParent()), *extra);
		}
	}
}

void ACargoTubeHologram::LogSplineComponentDiagnostics()
{
	const double now = FPlatformTime::Seconds();
	if (now - mLastSplineCompLogTime < 1.0) return;
	mLastSplineCompLogTime = now;
	FString points;
	if (IsValid(mSplineComponent))
	{
		for (int32 i = 0; i < mSplineComponent->GetNumberOfSplinePoints(); ++i)
		{
			points += FString::Printf(TEXT(" [%d] world %s tan %s"), i,
				*mSplineComponent->GetLocationAtSplinePoint(i, ESplineCoordinateSpace::World).ToCompactString(),
				*mSplineComponent->GetTangentAtSplinePoint(i, ESplineCoordinateSpace::World).ToCompactString());
		}
		points += FString::Printf(TEXT(" length %.0f, comp world rot %s, attach %s"), mSplineComponent->GetSplineLength(),
			*mSplineComponent->GetComponentRotation().ToCompactString(), *GetNameSafe(mSplineComponent->GetAttachParent()));
	}
	FString meshes = FString::Printf(TEXT("%d mesh(es)"), mSplineMeshes.Num());
	if (mSplineMeshes.Num() && IsValid(mSplineMeshes[0]))
	{
		const USplineMeshComponent* m = mSplineMeshes[0];
		meshes += FString::Printf(TEXT(", [0] start %s tan %s end %s tan %s, world rot %s, mobility %d, visible %d, attach %s, owner %s"),
			*m->GetStartPosition().ToCompactString(), *m->GetStartTangent().ToCompactString(),
			*m->GetEndPosition().ToCompactString(), *m->GetEndTangent().ToCompactString(),
			*m->GetComponentRotation().ToCompactString(), static_cast<int32>(m->Mobility.GetValue()), m->IsVisible() ? 1 : 0,
			*GetNameSafe(m->GetAttachParent()), *GetNameSafe(m->GetOwner()));
	}
	UE_LOG(LogCargoTube, Log, TEXT("StubComp: spline component%s | %s"), *points, *meshes);
}

void ACargoTubeHologram::GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const
{
	Super::GetIgnoredClearanceActors(ignoredActors);
	// A tube starting or ending at a junction port runs into the junction's collar.
	for (int32 end = 0; end < 2; ++end)
		if (const UFGPipeConnectionComponentBase* snapped = mSnappedConnectionComponents[end])
			if (ACargoTubeJunction* junction = Cast<ACargoTubeJunction>(snapped->GetOwner())) ignoredActors.Add(junction);
	// A station hugs its tube and its clamp arms wrap it, so a tube rebuilt through a station must not be blocked
	// by it. Ignore every station whose tube line this tube runs along (its centre within the attach tolerance).
	if (!IsValid(mSplineComponent) || mSplineComponent->GetNumberOfSplinePoints() < 2) return;
	const FBox bounds = mSplineComponent->Bounds.GetBox().ExpandBy(CargoTube::OuterDiameterCm);
	for (TActorIterator<ACargoTubeStation> it(GetWorld()); it; ++it)
	{
		const FVector attach = it->GetActorTransform().TransformPosition(ACargoTubeStation::TubeAttachLocal());
		if (!bounds.IsInside(attach)) continue;
		const FVector onSpline = mSplineComponent->FindLocationClosestToWorldLocation(attach, ESplineCoordinateSpace::World);
		if (FVector::DistSquared(onSpline, attach) <= FMath::Square(CargoTube::StationAttachToleranceCm)) ignoredActors.Add(*it);
	}
}

void ACargoTubeHologram::UpdateClearanceData()
{
	AFGPipelineHologram::UpdateClearanceData();
	CargoTube::WidenPipeClearance(mClearanceData);
}

bool ACargoTubeHologram::IsConnectionSnapStep(int32& out_end) const
{
	// Vanilla snaps mSnappedConnectionComponents[0] in SHBS_FindStart and [1] in SHBS_PlacePoleOrSnapEnding,
	// and skips both while snapping to guidelines (mSnapToGuideLines, the 0x378 test in TrySnapToActor).
	if (mSnapToGuideLines) return false;
	if (mBuildStep == ESplineHologramBuildStep::SHBS_FindStart) { out_end = 0; return true; }
	if (mBuildStep == ESplineHologramBuildStep::SHBS_PlacePoleOrSnapEnding) { out_end = 1; return true; }
	return false;
}

UFGPipeConnectionComponentBase* ACargoTubeHologram::FindFreeTubeEnd(const FHitResult& hitResult, int32 end, FString& out_info) const
{
	out_info.Reset();
	AActor* hitActor = hitResult.GetActor();
	if (!hitActor || !hitActor->IsA<AFGBuildable>()) return nullptr;
	UFGPipeConnectionComponentBase* own = mConnectionComponents[end];
	// The end must never snap back onto the tube end the start is already snapped to.
	const UFGPipeConnectionComponentBase* exclude = end == 1 ? mSnappedConnectionComponents[0].Get() : nullptr;

	UFGPipeConnectionComponentBase* best = nullptr;
	double bestDistSq = TNumericLimits<double>::Max();
	double nearestFreeDistSq = TNumericLimits<double>::Max();
	// The nearest end within reach that was turned down, and why, so a miss says which test failed.
	double nearestRejectedDistSq = TNumericLimits<double>::Max();
	FString nearestRejectedWhy;
	// ownPoint: a support's or station's own snap point. Vanilla CanSnapTo refuses those (seen in game 2026-11-22:
	// "CanSnapTo refused" on every support SnapOnly0 and station TubeSnapPoint), so only our whitelist applies to them.
	auto consider = [&](UFGPipeConnectionComponentBase* candidate, const FVector& origin, double radius, bool ownPoint = false)
	{
		if (!IsValid(candidate) || candidate == exclude) return;
		const double distSq = FVector::DistSquared(candidate->GetConnectorLocation(), origin);
		const TCHAR* why = nullptr;
		FString whyText;
		const UFGPipeConnectionComponentBase* partner = candidate->GetConnection();
		// Free means no partner, or only a snap-only support connection (a plain UFGPipeConnectionComponentBase
		// on a support); ConfigureComponents clears that link when the new tube is built so the two tubes link.
		if (partner && partner->IsA<UCargoTubeConnectionComponent>()) why = TEXT("linked to another tube");
		else if (partner && !UCargoTubeConnectionComponent::IsAllowedPartner(partner)) why = TEXT("linked to a non-support connection");
		else if (candidate->IsSnappingToDisallowed()) why = TEXT("snapping disallowed (mDisallowSnappingTo)");
		else if (ownPoint && !UCargoTubeConnectionComponent::IsAllowedPartner(candidate)) { whyText = FString::Printf(TEXT("not an allowed partner (%s)"), *candidate->GetClass()->GetName()); why = *whyText; }
		else if (!ownPoint && own && !own->CanSnapTo(candidate)) why = TEXT("CanSnapTo refused");
		if (why)
		{
			if (distSq <= radius * radius && distSq < nearestRejectedDistSq)
			{
				nearestRejectedDistSq = distSq;
				nearestRejectedWhy = FString::Printf(TEXT("%s of %s %.0f cm away: %s%s%s"), *candidate->GetName(),
					*GetNameSafe(candidate->GetOwner()), FMath::Sqrt(distSq), why,
					partner ? TEXT(", partner ") : TEXT(""), partner ? *FString::Printf(TEXT("%s on %s"), *partner->GetName(), *GetNameSafe(partner->GetOwner())) : TEXT(""));
			}
			return;
		}
		nearestFreeDistSq = FMath::Min(nearestFreeDistSq, distSq);
		if (distSq <= radius * radius && distSq < bestDistSq)
		{
			best = candidate;
			bestDistSq = distSq;
		}
	};

	double limit = 0.0;
	if (ACargoTubeJunction* junction = Cast<ACargoTubeJunction>(hitActor))
	{
		// Aimed anywhere at a junction: its free port nearest the aim. The ports are cargo tube connections, so only
		// our whitelist applies (like a station's snap points; vanilla CanSnapTo is not asked).
		limit = AnywhereOnActorCm;
		for (int32 k = 0; k < junction->GetPortCount(); ++k) consider(junction->GetPort(k), hitResult.Location, limit, true);
	}
	else if (ACargoTubeBuildable* tube = Cast<ACargoTubeBuildable>(hitActor))
	{
		// Aimed at the tube itself: either of its own free ends, measured from the hit point.
		limit = TubeHitEndSnapRadiusCm;
		for (int32 i = 0; i < 2; ++i) consider(tube->GetTubeConnection(i), hitResult.Location, limit);
	}
	else
	{
		// Aimed at something else, e.g. the support under a tube's end: use the supports' own snap points (at the
		// tube's centre line). Anything without a pipe connection (foundations, walls) costs nothing here.
		TInlineComponentArray<UFGPipeConnectionComponentBase*> points(hitActor);
		if (points.IsEmpty()) return nullptr;
		limit = SupportEndSnapToleranceCm;
		for (TActorIterator<ACargoTubeBuildable> it(GetWorld()); it; ++it)
		{
			for (int32 i = 0; i < 2; ++i)
			{
				for (const UFGPipeConnectionComponentBase* point : points)
				{
					if (IsValid(point)) consider(it->GetTubeConnection(i), point->GetComponentLocation(), limit);
				}
			}
		}
	}

	// Nothing to continue from: start (or end) on the support or the station itself.
	if (!best)
	{
		if (const ACargoTubeStation* station = Cast<ACargoTubeStation>(hitActor))
		{
			// A station still beside a tube passes the tube; its points are only for rebuilding a missing one.
			if (!station->IsLinkedToTube())
			{
				// Each point faces into the station. Starting: the end nearest the aim, so the tube runs from there
				// through the station. Ending: the end farther from the tube's start, so the tube arrives through the
				// station; the two points are symmetric about the station, so that is the one nearest the start
				// mirrored through the station's centre.
				FVector origin = hitResult.Location;
				if (end == 1 && mSplineData.Num())
				{
					const FVector start = GetActorTransform().TransformPosition(mSplineData[0].Location);
					const FVector centre = (station->GetTubeSnapPoint(0)->GetComponentLocation() + station->GetTubeSnapPoint(1)->GetComponentLocation()) * 0.5;
					origin = 2.0 * centre - start;
				}
				limit = AnywhereOnActorCm;
				for (int32 i = 0; i < 2; ++i) consider(station->GetTubeSnapPoint(i), origin, limit, true);
			}
		}
		else if (UCargoTubeConnectionComponent::IsCargoTubeSupport(hitActor))
		{
			// A bare support: its own snap point, like vanilla does for a pipe support (vanilla only searches
			// 350 cm around the hit, and the point is at the tube's centre line, metres above the pole you aim at).
			TInlineComponentArray<UFGPipeConnectionComponentBase*> points(hitActor);
			limit = AnywhereOnActorCm;
			for (UFGPipeConnectionComponentBase* point : points) consider(point, hitResult.Location, limit, true);
		}
	}

	if (!best)
	{
		out_info = nearestFreeDistSq < TNumericLimits<double>::Max()
			? FString::Printf(TEXT("nearest free end %.0f cm away, limit %.0f cm"), FMath::Sqrt(nearestFreeDistSq), limit)
			: FString(TEXT("no free end"));
		if (!nearestRejectedWhy.IsEmpty()) out_info += FString::Printf(TEXT("; in reach but rejected: %s"), *nearestRejectedWhy);
		// Only report a miss on a tube or on something a tube could rest on, not on every support in the world.
		if (!hitActor->IsA<ACargoTubeBuildable>() && nearestRejectedWhy.IsEmpty() && nearestFreeDistSq > FMath::Square(CargoTube::OuterDiameterCm * 4.0)) out_info.Reset();
	}
	return best;
}

bool ACargoTubeHologram::IsValidHitResult(const FHitResult& hitResult) const
{
	if (Super::IsValidHitResult(hitResult)) return true;
	// Vanilla only accepts mValidHitClasses and whatever the child poles accept. Accept a built tube or support
	// too when it has a free end for us, or TrySnapToActor below is never asked.
	int32 end = 0;
	if (!IsConnectionSnapStep(end)) return false;
	FString info;
	return FindFreeTubeEnd(hitResult, end, info) != nullptr;
}

bool ACargoTubeHologram::TrySnapToActor(const FHitResult& hitResult)
{
	int32 end = 0;
	if (IsConnectionSnapStep(end))
	{
		FString info;
		if (UFGPipeConnectionComponentBase* target = FindFreeTubeEnd(hitResult, end, info))
		{
			// Exactly what vanilla's TrySnapToActor does when its own search finds a connection: clear the
			// passthrough snap for this end, store the connection, return true. GenerateAndUpdateSpline then starts
			// (or ends) the spline at that connection and DoMultiStepPlacement skips the support step.
			if (mSnappedPassthroughs.IsValidIndex(end)) mSnappedPassthroughs[end] = nullptr;
			if (end == 0) mPassthroughSnapDirection = FVector::ZeroVector;
			mSnappedConnectionComponents[end] = target;
			const AActor* owner = target->GetOwner();
			const UFGPipeConnectionComponentBase* partner = target->GetConnection();
			LogSnap(FString::Printf(TEXT("Snapped %s to free end %s of %s (aimed at %s, %.0f cm from the hit; %s)"),
				end == 0 ? TEXT("start") : TEXT("end"), *target->GetName(), owner ? *owner->GetName() : TEXT("?"),
				*GetNameSafe(hitResult.GetActor()), FVector::Dist(target->GetConnectorLocation(), hitResult.Location),
				partner ? *FString::Printf(TEXT("end rests on support link %s of %s, cleared on build"), *partner->GetName(), *GetNameSafe(partner->GetOwner()))
					: TEXT("end had no link")));
			return true;
		}
		if (!info.IsEmpty())
		{
			LogSnap(FString::Printf(TEXT("No free tube end to snap %s to on %s (%s); vanilla snapping"),
				end == 0 ? TEXT("start") : TEXT("end"), *GetNameSafe(hitResult.GetActor()), *info));
		}
	}
	return Super::TrySnapToActor(hitResult);
}

void ACargoTubeHologram::LogSnap(const FString& text)
{
	// Once per change of outcome, at most one line a second, and a reminder every 5 s while it holds.
	const double now = FPlatformTime::Seconds();
	const bool changed = text != mLastSnapLog;
	if ((changed && now - mLastSnapLogTime > 1.0) || now - mLastSnapLogTime > 5.0)
	{
		UE_LOG(LogCargoTube, Log, TEXT("%s"), *text);
		mLastSnapLog = text;
		mLastSnapLogTime = now;
	}
}

void ACargoTubeHologram::ConfigureComponents(AFGBuildable* inBuildable) const
{
	// A built tube end we snapped to may still be linked to the snap-only connection of the support under it.
	// UFGPipeConnectionComponentBase::SetConnection (disassembled, CL 520140) only logs a warning and returns
	// when either side already has mConnectedComponent, so the new tube would stay unlinked from the old one.
	// Drop that support link first; vanilla then links the two tube ends in its own ConfigureComponents.
	for (int32 end = 0; end < 2; ++end)
	{
		UFGPipeConnectionComponentBase* snapped = mSnappedConnectionComponents[end];
		if (!IsValid(snapped) || !snapped->IsA<UCargoTubeConnectionComponent>()) continue;
		UFGPipeConnectionComponentBase* partner = snapped->GetConnection();
		if (!partner || partner->IsA<UCargoTubeConnectionComponent>()) continue;
		UE_LOG(LogCargoTube, Log, TEXT("Build: clearing support link %s of %s from tube end %s of %s so the new tube can link to it"),
			*partner->GetName(), *GetNameSafe(partner->GetOwner()), *snapped->GetName(), *GetNameSafe(snapped->GetOwner()));
		snapped->ClearConnection();
	}
	Super::ConfigureComponents(inBuildable);
	if (const ACargoTubeBuildable* tube = Cast<ACargoTubeBuildable>(inBuildable))
	{
		for (int32 end = 0; end < 2; ++end)
		{
			const UFGPipeConnectionComponentBase* mine = tube->GetTubeConnection(end);
			const UFGPipeConnectionComponentBase* other = mine ? mine->GetConnection() : nullptr;
			if (mSnappedConnectionComponents[end] || other)
			{
				UE_LOG(LogCargoTube, Log, TEXT("Build: new tube end %d snapped to %s, now linked to %s on %s"), end,
					*GetNameSafe(mSnappedConnectionComponents[end].Get()), *GetNameSafe(other), other ? *GetNameSafe(other->GetOwner()) : TEXT("-"));
			}
		}
	}
}
