#pragma once

#include "CoreMinimal.h"
#include "Module/GameWorldModule.h"
#include "CargoTubeWorldModule.generated.h"

/** Root world module. For now it only logs its lifecycle, to prove SML instantiated it. */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeWorldModule : public UGameWorldModule
{
	GENERATED_BODY()

public:
	UCargoTubeWorldModule();

	virtual void DispatchLifecycleEvent(ELifecyclePhase phase) override;
};
