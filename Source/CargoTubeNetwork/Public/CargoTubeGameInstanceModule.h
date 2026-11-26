#pragma once

#include "CoreMinimal.h"
#include "Module/GameInstanceModule.h"
#include "CargoTubeGameInstanceModule.generated.h"

/**
 * Root game instance module. Only registers the station UI's remote call object, so SML gives every
 * player controller one (RCOs must be registered before the game mode starts, which a world module is too late for).
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeGameInstanceModule : public UGameInstanceModule
{
	GENERATED_BODY()

public:
	UCargoTubeGameInstanceModule();

	virtual void DispatchLifecycleEvent(ELifecyclePhase phase) override;
};
