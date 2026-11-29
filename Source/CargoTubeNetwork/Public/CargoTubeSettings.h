#pragma once

#include "CoreMinimal.h"
#include "Configuration/ModConfiguration.h"
#include "CargoTubeSettings.generated.h"

/**
 * In-game mod settings (Mods > CargoTube Network > gear icon). Built entirely in C++, no Blueprint asset.
 * Values are account-wide, not per save. In multiplayer the host's values decide pod motion, capacity,
 * inventories and power; the server reads them.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeConfiguration : public UModConfiguration
{
	GENERATED_BODY()

public:
	UCargoTubeConfiguration(const FObjectInitializer& ObjectInitializer);
};

/** A snapshot of the settings in game units, with the defaults used when the config cannot be read. */
struct CARGOTUBENETWORK_API FCargoTubeSettings
{
	// Pods
	float PodMaxSpeedCmPerSec = 2777.8f;       // 100 km/h
	float PodSecondsToTopSpeed = 30.f;         // the setting; acceleration follows from it
	float PodAccelCmPerSec2 = 2777.8f / 30.f;  // = PodMaxSpeedCmPerSec / PodSecondsToTopSpeed
	float PodDecelCmPerSec2 = 1300.f;
	int32 PodCapacityStacks = 1;               // a pod carries this many stacks of its item
	float PodTransferSeconds = 30.f;           // rest at every stop, after loading and after unloading (transfers are instant)
	float PodDockSeconds = 1.5f;               // moving through the hatch, each way

	// Stations
	int32 StationInventorySlots = 24;
	int32 StationModuleInventorySlots = 24;    // added by each stacked station module
	float StationPowerMW = 100.f;              // drawn by an active station; idle stations draw nothing
	float StationModulePowerMW = 10.f;         // added for each active module (one whose pod is out working)

	// MAM research levels (0 to CargoTube::ResearchUpgradeLevels), already applied to the values above
	int32 SpeedLevel = 0;
	int32 AccelLevel = 0;
	int32 PodCapacityLevel = 0;
	int32 BrakingLevel = 0;
	int32 RestLevel = 0;

	/**
	 * Current settings with the purchased MAM upgrades applied. Re-read from the config manager at most once a second and cached, so it is cheap to call
	 * every frame. Game thread only (not from Factory_Tick).
	 */
	static const FCargoTubeSettings& Get(const UObject* worldContext);
};
