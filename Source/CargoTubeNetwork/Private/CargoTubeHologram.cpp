#include "CargoTubeHologram.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"

ACargoTubeHologram::ACargoTubeHologram()
{
	// Vanilla Holo_PipeHyper values (bend 300, 2D bend 199, min bend 75), scaled with the tube.
	mBendRadius = 300.f * CargoTube::ScaleVsHypertube;
	mBendRadius2D = 199.f * CargoTube::ScaleVsHypertube;
	mMinBendRadius = 75.f * CargoTube::ScaleVsHypertube;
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

void ACargoTubeHologram::UpdateSplineComponent()
{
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
