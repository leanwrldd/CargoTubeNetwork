#pragma once

#include "CoreMinimal.h"
#include "Command/ChatCommandInstance.h"
#include "CargoTubeCommand.generated.h"

/**
 * Stand-in for a station UI until one exists. Acts on the nearest cargo tube station within 20 m.
 *   /ct info
 *   /ct supply <item name>
 *   /ct request <target> <item name>
 *   /ct off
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
