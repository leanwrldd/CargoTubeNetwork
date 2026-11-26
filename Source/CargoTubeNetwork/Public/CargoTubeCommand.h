#pragma once

#include "CoreMinimal.h"
#include "Command/ChatCommandInstance.h"
#include "CargoTubeCommand.generated.h"

/**
 * Chat fallback for the station window. Acts on the nearest cargo tube station within 20 m.
 *   /ct info
 *   /ct supply              (takes whatever its belt brings; an item name is accepted and ignored)
 *   /ct request <target> <item name>
 *   /ct off
 *   /ct pods [on|off]   (world-wide: highlights every pod on compass and map, with a marker beam; no argument toggles)
 * Item names match the display name ("Iron Plate") or the class ("Desc_IronPlate_C").
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeCommand : public AChatCommandInstance
{
	GENERATED_BODY()

public:
	ACargoTubeCommand();

	virtual EExecutionStatus ExecuteCommand_Implementation(UCommandSender* Sender, const TArray<FString>& Arguments, const FString& Label) override;
};
