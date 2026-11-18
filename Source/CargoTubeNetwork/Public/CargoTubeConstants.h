#pragma once

#include "CoreMinimal.h"

/**
 * Every size the cargo tube derives from. Change OuterDiameterCm here and rerun
 * Scripts/create_assets.ps1 (the mesh script reads this file) to resize the tube.
 */
namespace CargoTube
{
	/** Outer diameter of the tube. Working value: 4x the vanilla hypertube's 1.5 m clearance (DESIGN.md). */
	constexpr float OuterDiameterCm = 600.f;

	/** Length of one mesh segment along the spline. Must match the generated mesh. */
	constexpr float MeshSegmentLengthCm = 400.f;

	/** Half-width of the clearance box vanilla AFGBuildablePipeBase::CreateClearanceData builds (read from the 1.2 DLL). */
	constexpr float VanillaPipeClearanceHalfExtentCm = 75.f;

	/** A vanilla hypertube's clearance width, the size its hologram's bend radii were tuned for. */
	constexpr float VanillaHypertubeDiameterCm = 2.f * VanillaPipeClearanceHalfExtentCm;

	/** How much bigger than a hypertube the tube is. Bend radii scale by this. */
	constexpr float ScaleVsHypertube = OuterDiameterCm / VanillaHypertubeDiameterCm;

	/** Longest single tube piece, as the hologram's mMaxSplineLength. Same as a vanilla hypertube. */
	constexpr float MaxSplineLengthCm = 10000.f;

	/** Spline sanity limits for the hologram. Vanilla routing makes well under this many points. */
	constexpr int32 MaxSplinePoints = 64;
	constexpr double MaxSplineChordLengthCm = 4.0 * MaxSplineLengthCm;
}
