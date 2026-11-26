#pragma once

#include "CoreMinimal.h"
#include "CargoTubeStationModule.h"
#include "CargoTubeFluidStationModule.generated.h"

class UFGPipeConnectionFactory;

/**
 * Fluid Tube Station Module: the station module for a Fluid Tube Station. Same frame, stacking, extra slots and extra pod;
 * its one port is a pipe port (SOCKET_PipeIn1) instead of the belt port, and it only stacks on fluid stations or fluid
 * modules (ACargoTubeStationModuleHologram checks the kind). The fluid station moves fluid through this port.
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeFluidStationModule : public ACargoTubeStationModule
{
	GENERATED_BODY()

public:
	ACargoTubeFluidStationModule(const FObjectInitializer& ObjectInitializer);

	virtual bool IsFluidModule() const override { return true; }

	UFGPipeConnectionFactory* GetPipePort() const { return mPipePort; }
	/** Where the module's pipe port sits, module-local (SOCKET_PipeIn1). */
	static FVector PipePortLocation();

private:
	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<UFGPipeConnectionFactory> mPipePort;
};
