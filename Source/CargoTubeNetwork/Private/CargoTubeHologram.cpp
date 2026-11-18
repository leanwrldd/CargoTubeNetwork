#include "CargoTubeHologram.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "Hologram/FGPipelinePoleHologram.h"
#include "Hologram/FGWallAttachmentHologram.h"

ACargoTubeHologram::ACargoTubeHologram()
{
	// Vanilla Holo_PipeHyper is bend 300, 2D bend 199, min bend 75; see CargoTubeConstants.h for ours.
	mBendRadius = CargoTube::BendRadiusCm;
	mBendRadius2D = CargoTube::BendRadius2DCm;
	mMinBendRadius = CargoTube::MinBendRadiusCm;
	mMaxSplineLength = CargoTube::MaxSplineLengthCm;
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

void ACargoTubeHologram::SetHologramLocationAndRotation(const FHitResult& hitResult)
{
	Super::SetHologramLocationAndRotation(hitResult);
	DisableSupportChildren();
}

bool ACargoTubeHologram::TrySnapToActor(const FHitResult& hitResult)
{
	const bool snapped = Super::TrySnapToActor(hitResult);
	DisableSupportChildren();
	return snapped;
}

void ACargoTubeHologram::CheckValidPlacement()
{
	DisableSupportChildren();
	Super::CheckValidPlacement();
}

void ACargoTubeHologram::DisableSupportChildren()
{
	for (int32 i = 0; i < 2; ++i)
	{
		if (AFGHologram* pole = mChildPoleHologram[i]; pole && !pole->IsDisabled()) pole->SetDisabled(true);
		if (AFGHologram* wall = mChildWallPoleHologram[i]; wall && !wall->IsDisabled()) wall->SetDisabled(true);
	}
}

void ACargoTubeHologram::StraightenStartStub()
{
	const ESplineHologramBuildStep step = GetCurrentBuildStep();
	if (step != ESplineHologramBuildStep::SHBS_FindStart && step != ESplineHologramBuildStep::SHBS_AdjustStartingPole) return;
	if (mSplineData.Num() != 2) return;
	// Keep vanilla's stub length and heading in the actor's horizontal plane; drop any tilt or roll.
	FVector dir = mSplineData[1].Location - mSplineData[0].Location;
	const float length = FMath::Max(dir.Size(), 1.f);
	dir.Z = 0.f;
	if (!dir.Normalize()) dir = FVector::ForwardVector;
	const FVector tangent = dir * length;
	mSplineData[1].Location = mSplineData[0].Location + dir * length;
	for (FSplinePointData& p : mSplineData) { p.ArriveTangent = tangent; p.LeaveTangent = tangent; }
}

void ACargoTubeHologram::UpdateSplineComponent()
{
	StraightenStartStub();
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
}

void ACargoTubeHologram::UpdateClearanceData()
{
	AFGPipelineHologram::UpdateClearanceData();
	CargoTube::WidenPipeClearance(mClearanceData);
}
