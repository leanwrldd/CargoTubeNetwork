#pragma once

#include "CoreMinimal.h"

class ACargoTubeBuildable;

/** One stretch of a trip: along one tube, from one spline distance to another. */
struct FCargoTubeLeg
{
	TWeakObjectPtr<ACargoTubeBuildable> Tube;
	float From = 0.f;
	float To = 0.f;
};

namespace CargoTubeRouting
{
	/**
	 * Shortest route along connected tubes from (startTube, startDistance) to (goalTube, goalDistance).
	 * Returns the route length in cm, or a negative value when the two points are not connected.
	 * Handles any graph of tube-to-tube connections (no junction buildables exist yet).
	 */
	float FindPath(ACargoTubeBuildable* startTube, float startDistance, ACargoTubeBuildable* goalTube, float goalDistance,
		TArray<FCargoTubeLeg>* out_legs = nullptr);
}
