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

	/**
	 * Length of one mesh segment along the spline. Must match the generated mesh. Keep it at the
	 * vanilla pipe/hypertube value: AFGPipelineHologram caches the buildable's mMeshLength in
	 * BeginPlay, rejects anything shorter than half of it as "Pipe is too short!" (ValidateMinLength),
	 * and tiles the hologram's spline meshes by it. The pre-click stub is only 200 cm long, so a 400 cm
	 * segment made the tube unplaceable and curled the mesh around the start pole.
	 */
	constexpr float MeshSegmentLengthCm = 100.f;

	/** Half-width of the clearance box vanilla AFGBuildablePipeBase::CreateClearanceData builds (read from the 1.2 DLL). */
	constexpr float VanillaPipeClearanceHalfExtentCm = 75.f;

	/** A vanilla hypertube's clearance width, the size its hologram's bend radii were tuned for. */
	constexpr float VanillaHypertubeDiameterCm = 2.f * VanillaPipeClearanceHalfExtentCm;

	/** How much bigger than a hypertube the tube is. */
	constexpr float ScaleVsHypertube = OuterDiameterCm / VanillaHypertubeDiameterCm;

	/**
	 * Hologram bend radii. Below the tube's own radius the mesh pinches on the inside of a bend, so
	 * the minimum is the radius; the routing radius is one diameter. Scaling vanilla's 300 cm by the
	 * full 4x (1200 cm) routed short pieces into loops.
	 */
	constexpr float BendRadiusCm = OuterDiameterCm;
	constexpr float BendRadius2DCm = OuterDiameterCm * (199.f / 300.f);   // vanilla's 2D/3D ratio
	constexpr float MinBendRadiusCm = OuterDiameterCm * 0.5f;

	/** Longest single tube piece, as the hologram's mMaxSplineLength. Same as a vanilla hypertube. */
	constexpr float MaxSplineLengthCm = 10000.f;

	/** Spline sanity limits for the hologram. Vanilla routing makes well under this many points. */
	constexpr int32 MaxSplinePoints = 64;
	constexpr double MaxSplineChordLengthCm = 4.0 * MaxSplineLengthCm;
}
