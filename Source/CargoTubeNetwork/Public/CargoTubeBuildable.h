#pragma once

#include "CoreMinimal.h"
#include "Buildables/FGBuildablePipeBase.h"
#include "CargoTubeBuildable.generated.h"

struct FFGClearanceData;
class ACargoTubeJunction;

/** What is connected at one end of a tube: another tube, a junction port, or nothing. */
struct FCargoTubeEndLink
{
	ACargoTubeBuildable* Tube = nullptr;
	int32 TubeEnd = -1;
	ACargoTubeJunction* Junction = nullptr;
	int32 Port = -1;
};

/**
 * Greybox cargo tube: a spline buildable on the same base as pipes and hypertubes, but neither of
 * them, so it carries no fluid and players cannot ride it. Placed with ACargoTubeHologram.
 *
 * The Blueprint subclass (Build_CargoTube, made by Scripts/create_assets.py) sets mMesh,
 * mHologramClass and the display name.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeBuildable : public AFGBuildablePipeBase
{
	GENERATED_BODY()

public:
	ACargoTubeBuildable();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** End connection 0 or 1 (spline start / end). */
	UFGPipeConnectionComponentBase* GetTubeConnection(int32 end) const { return end == 0 ? mConnection0 : mConnection1; }

	/** The tube connected at end 0 or 1, and which of its ends that is. Null if nothing is connected. */
	ACargoTubeBuildable* GetNeighbour(int32 end, int32& out_theirEnd) const;

	/** What is connected at end 0 or 1: another tube, a junction port, or nothing. */
	FCargoTubeEndLink GetEndLink(int32 end) const;

	/**
	 * Right-hand side of travel `direction`, where a pod's lane is: world Z x direction. On an exactly vertical run that
	 * is undefined, so it is world +Y going up and -Y going down (the mesh's divider lies in the XZ plane there:
	 * ACargoTubeHologram::KeepCrossSectionUpright), which keeps the two directions in opposite lanes.
	 */
	static FVector LaneRight(const FVector& direction)
	{
		const FVector right = FVector::CrossProduct(FVector::UpVector, direction).GetSafeNormal();
		if (!right.IsNearlyZero()) return right;
		return direction.Z >= 0.f ? FVector::RightVector : -FVector::RightVector;
	}

	/** Length of the tube along its spline. */
	float GetTubeLength() const;

	/**
	 * The bend shader's cross-section frame for spline direction `dir` (unit): right = world Z x dir, up = dir x right,
	 * and world +Y as right on an exactly vertical run. Must match SPLINE_BEND_HLSL in Scripts/create_assets.py.
	 */
	static void ConventionFrame(const FVector& dir, FVector& out_right, FVector& out_up);
	/** ConventionFrame's up turned by `roll` radians about `dir` (positive turns up away from right). */
	static FVector RollUp(const FVector& dir, float roll);
	/** The roll that turns ConventionFrame's up onto `up` (projected square to `dir`). */
	static float RollToMatchUp(const FVector& dir, const FVector& up);

	/** Cross-section roll (radians) at a distance: the end rolls eased out over CargoTube::TubeEndTwistLengthCm. */
	float GetRollAtDistance(float distance) const;
	/** Cross-section up (world) at a distance along the spline, twist included. */
	FVector GetUpAtDistance(float distance) const;
	/** Right-hand side of travel `direction` at a distance: where a pod's lane is. Same as LaneRight where untwisted. */
	FVector GetLaneRightAtDistance(float distance, const FVector& direction) const;

	/**
	 * Server: sets each end's roll to match the junction port it is linked to (0 for anything else) and, if that
	 * changed, rebuilds the mesh pieces. Call after linking or unlinking an end. BeginPlay calls it too.
	 */
	void RefreshEndRolls();

	/** World location and travel direction at a distance along the spline. */
	void GetPointAtDistance(float distance, FVector& out_location, FVector& out_direction) const;

protected:
	/**
	 * Shadow stand-in (SM_CargoTube_ShadowProxy, set on Build_CargoTube by create_assets.py): a solid 1 m
	 * cylinder whose material only draws in the shadow pass. When set, the segment mesh casts no shadow and one
	 * of these per piece casts a plain one instead of the lattice's stripes. Null keeps vanilla shadows.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Cargo Tube")
	TObjectPtr<UStaticMesh> mShadowProxyMesh;

	/** End rolls in radians (CargoTube::TubeEndTwistLengthCm). Saved, so the mesh is right before anything links on load. */
	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_EndRolls)
	float mStartRoll = 0.f;
	UPROPERTY(SaveGame, ReplicatedUsing = OnRep_EndRolls)
	float mEndRoll = 0.f;
	UFUNCTION()
	void OnRep_EndRolls();
	/** Removes and re-adds the mesh pieces, so a new twist shows. */
	void RebuildTubeInstances();

	/** Adds tube-sized collision boxes along the spline; the vanilla pipe ones are hypertube-sized and sparse. */
	void AddTubeCollision();

	/** Puts end 0 at the spline start facing out (-tangent) and end 1 at the end facing out (+tangent), logging any fix. */
	void AlignTubeConnections();

	/** Vanilla builds 1.5 m clearance boxes along the spline; widen them to the tube's size. */
	virtual void GenerateCachedClearanceData(TArray<FFGClearanceData>& out_clearanceData) override;

	/**
	 * Forces the spline's up vector to world up before vanilla builds the mesh instances from it.
	 * AFGBuildablePipeBase::PopulateSplineComponentFromSplinePointsData sets DefaultUpVector to a normal of the
	 * spline's bend plane, and BuildLightweightSplineMeshes frames every mesh piece with MakeFromXZ(dir, that up).
	 * On a straight sloped run the plane is arbitrary (seen in game: (0.78, -0.62, 0.04), rolled ~88 deg), so
	 * linked tubes met with their rails twisted. Harmless on round hypertubes, visible on ours.
	 */
#if !WITH_EDITOR
	virtual TArray<FInstanceData> SetupAbstractInstances(const FFactoryCustomizationData& CustomizationData) const override;
#endif
};

namespace CargoTube
{
	/** Sets the Y/Z (cross-section) extents of vanilla pipe clearance boxes to the cargo tube's diameter. */
	void WidenPipeClearance(TArray<FFGClearanceData>& clearance);

	/**
	 * Rescales inner tangents that are far out of proportion to their segment's chord (outside 0.45x .. 2.5x)
	 * to exactly the chord, keeping their direction. Returns how many tangents it changed.
	 *
	 * Why (seen in game 2026-11-22): a 333 m two-point tube had 6 m inner tangents. Its speed along the curve then
	 * varies ~80x inside one segment, so USplineComponent's distance table (a few samples per segment) puts the
	 * piece at "distance 100 cm" only ~18 cm from the end. Vanilla (UFGSplineMeshGenerationLibrary) gives every
	 * mesh piece tangents one piece length long, and a Hermite piece with tangents over 3x its chord folds back on
	 * itself: the cross-section flips and every rail is drawn straight across the open end. The outer end tangents
	 * (arrive at the first point, leave at the last) are vanilla's unit stubs and are left alone.
	 */
	int32 RepairSplineTangents(TArray<FSplinePointData>& spline);
}
