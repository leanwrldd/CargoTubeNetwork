#pragma once

#include "CoreMinimal.h"
#include "FGConstructDisqualifier.h"
#include "Hologram/FGFactoryHologram.h"
#include "CargoTubeJunctionHologram.generated.h"

class ACargoTubeBuildable;

/** The tube under the junction slopes more than CargoTube::JunctionMaxTubeSlopeDeg (the junction pitches up to that). */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeCDJunctionTubeLevel : public UFGConstructDisqualifier
{
	GENERATED_BODY()

public:
	UCargoTubeCDJunctionTubeLevel();
};

/** The tube is too short to cut a junction into and leave a piece on both sides. */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeCDJunctionTubeShort : public UFGConstructDisqualifier
{
	GENERATED_BODY()

public:
	UCargoTubeCDJunctionTubeShort();
};

/**
 * Junction hologram (both the 4-way and the bottom entry junction). Anywhere else it places like a factory building on
 * the grid; the bottom entry one is lifted so its bottom port sits on the aimed surface. Aimed at a cargo tube:
 * - mid-tube: centres on the tube, port 0 pointing along it and pitched with its slope. Building it cuts the stretch
 *   between ports 2 and 0 out of the tube (AFGBuildablePipeBase::Splice, like a vanilla hypertube junction) and links
 *   the two cut ends to those ports. Bottom entry junction on a tube within JunctionBottomSnapMaxTiltDeg of vertical:
 *   it stands upright on the tube instead and the cut ends go to ports 4 (below) and 5 (above).
 * - near a free tube end: sits just beyond that end, port 2 on it (pitched with the end), and links the end to port 2.
 *   Bottom entry junction, at an end that points up (within JunctionBottomSnapMaxTiltDeg): port 4 on it instead, the
 *   junction's up along the tube, its yaw from the player's view; at an end that points down, port 5 on it.
 * Sizes and tolerances: CargoTubeConstants.h, "Junction placement on tubes" and "Bottom entry junction".
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeJunctionHologram : public AFGFactoryHologram
{
	GENERATED_BODY()

public:
	virtual bool IsValidHitResult(const FHitResult& hitResult) const override;
	virtual bool TrySnapToActor(const FHitResult& hitResult) override;
	virtual void CheckValidPlacement() override;
	virtual void CheckValidFloor() override;
	virtual void SetHologramLocationAndRotation(const FHitResult& hitResult) override;
	virtual void GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const override;

protected:
	virtual void ConfigureComponents(class AFGBuildable* inBuildable) const override;

private:
	enum class ESnap : uint8 { None, OnTube, OnTubeVertical, AtEnd, AtEndBottom, AtEndTop };

	void ClearSnap();
	/** Building the bottom entry junction (ports 4 and 5). */
	bool BuildsBottomPort() const;
	/** Places the actor so its crossing centre is at `centre` with `rotation`. */
	void PlaceCentre(const FVector& centre, const FRotator& rotation);

	ESnap mSnap = ESnap::None;
	TWeakObjectPtr<ACargoTubeBuildable> mSnappedTube;
	/** OnTube: distance along the tube of the junction centre. */
	float mSpliceAt = 0.f;
	/** AtEnd: which end of the tube (0 start, 1 end). */
	int32 mSnappedEnd = -1;
	bool mTubeTooShort = false;
	bool mTubeStraight = true;
	float mTubeSlopeDeg = 0.f;
	/** OnTubeVertical: the tube runs downward here, so the piece before the cut is above the junction (port 5). */
	bool mTubeRunsDown = false;
};
