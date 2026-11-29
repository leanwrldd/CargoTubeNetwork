#pragma once

#include "CoreMinimal.h"

/**
 * Lets the hoverpack draw power from cargo tubes the way it does from railroad tracks.
 *
 * Vanilla (AFGHoverPack, read from the 1.2 shipping DLL): ConnectToNearestPowerConnection gives tracks a special
 * case, measuring range to the closest point on the track's spline and drawing from GetThirdRail(); every other
 * buildable is measured to the power connection component's own location. GetPowerConnectionStatus does the range
 * test (horizontal distance and |dz| both within mPowerConnectionSearchRadius) and UpdateCurrentConnectionLocation
 * places the cable end. Both take the track as a typed AFGBuildableRailroadTrack, so a tube cannot pass as one.
 *
 * These hooks add the same treatment for ACargoTubeBuildable::GetThirdRail(): range and cable end follow the tube's
 * spline, and when vanilla finds nothing, the nearest powered tube in range is connected. Needs the AFGHoverPack
 * friend in Config/AccessTransformers.ini. Game builds only (editor FactoryGame functions are unpatchable stubs).
 */
class FCargoTubeHoverPower
{
public:
	static void RegisterHooks();
};
