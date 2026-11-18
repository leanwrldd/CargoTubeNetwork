#pragma once

#include "CoreMinimal.h"

/**
 * Every size the cargo tube derives from. Change OuterDiameterCm here and rerun
 * Scripts/create_assets.ps1 (the mesh script reads this file) to resize the tube.
 */
namespace CargoTube
{
	/** Outer diameter of the tube (user decision 2026-11-18: 16 m; was 6 m). See DESIGN.md. */
	constexpr float OuterDiameterCm = 1600.f;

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

	/**
	 * Pods and lanes scale with the tube. Two lanes side by side, split by the vertical divider in the
	 * mesh; a pod rides centred in the lane to the right of its travel direction.
	 * At 16 m: lane centre 3.7 m off the axis, pod 6.7 m long and 4.3 m across.
	 */
	constexpr float LaneOffsetCm = OuterDiameterCm * 0.233f;
	constexpr float PodLengthCm = OuterDiameterCm * 0.417f;
	constexpr float PodDiameterCm = OuterDiameterCm * 0.267f;

	/**
	 * Station footprint, on the 8 m foundation grid: one tube diameter long and tall, one foundation
	 * deep. Its floor is level with the tube's underside, so the tube's centre is half a diameter up.
	 */
	constexpr float StationLengthCm = OuterDiameterCm;
	constexpr float StationDepthCm = 800.f;
	constexpr float StationHeightCm = OuterDiameterCm;
	constexpr float StationGapCm = 10.f;

	/**
	 * Support pole heights (pole base to tube centre). The art's cradle hangs 10.1 m below the tube
	 * centre on a pole standing on a 0.8 m base, so the lowest support is its 12 m design height
	 * (tube underside 4 m off the ground); the rest step up by half a diameter. One mesh per height,
	 * assembled by Art/build_support_meshes.py.
	 */
	constexpr float SupportMinHeightCm = 1200.f;
	constexpr float SupportHeightStepCm = OuterDiameterCm * 0.5f;
	constexpr int32 SupportVariationCount = 5;
	constexpr float SupportColumnWidthCm = 200.f;

	/** How far a station may sit from the tube's centre line and still link to it. */
	constexpr float StationAttachToleranceCm = OuterDiameterCm * 0.4f;

	/** Spline sanity limits for the hologram. Vanilla routing makes well under this many points. */
	constexpr int32 MaxSplinePoints = 64;
	constexpr double MaxSplineChordLengthCm = 4.0 * MaxSplineLengthCm;
}
