#pragma once

#include "CoreMinimal.h"

class ACargoTubeBuildable;
class ACargoTubeJunction;

/**
 * One stretch of a trip. A tube leg runs along one tube from one spline distance to another. A junction leg crosses a
 * junction from InPort to OutPort; its distances run from 0 to the crossing length (ACargoTubeJunction::GetCrossingLength).
 */
struct FCargoTubeLeg
{
	TWeakObjectPtr<ACargoTubeBuildable> Tube;
	float From = 0.f;
	float To = 0.f;
	TWeakObjectPtr<ACargoTubeJunction> Junction;
	int32 InPort = -1;
	int32 OutPort = -1;

	/** True for a junction leg, also once the junction is gone (InPort stays set). */
	bool IsJunction() const { return InPort >= 0; }
	float Length() const { return FMath::Abs(To - From); }
	/** The same stretch ridden the other way. */
	FCargoTubeLeg Reversed() const;

	static FCargoTubeLeg OnTube(ACargoTubeBuildable* tube, float from, float to);
	static FCargoTubeLeg Crossing(ACargoTubeJunction* junction, int32 inPort, int32 outPort);
};

namespace CargoTubeRouting
{
	/**
	 * Shortest route along connected tubes and junctions from (startTube, startDistance) to (goalTube, goalDistance).
	 * Returns the route length in cm, or a negative value when the two points are not connected.
	 *
	 * Expected legs (check against the "fetching from ... (N m away, K legs)" log line):
	 * 1. Both stations on one tube: 1 leg (tube).
	 * 2. Tubes 1 and 2 on opposite ports of one junction: 3 legs (tube 1, straight crossing, tube 2).
	 * 3. Same on neighbouring ports: 3 legs, the crossing a quarter circle (about 25 m instead of 32 m).
	 * 4. Two junctions in a row, linked by tube 3: 5 legs (tube 1, crossing, tube 3, crossing, tube 2).
	 * A pod never turns back inside a junction (in-port and out-port always differ).
	 */
	float FindPath(ACargoTubeBuildable* startTube, float startDistance, ACargoTubeBuildable* goalTube, float goalDistance,
		TArray<FCargoTubeLeg>* out_legs = nullptr);

	/** "tube Build_CargoTube_C_12 0->3400 cm" / "junction Build_CargoTubeJunction_C_3 port 0->2" for logs. */
	FString DescribeLegs(const TArray<FCargoTubeLeg>& legs);
}
