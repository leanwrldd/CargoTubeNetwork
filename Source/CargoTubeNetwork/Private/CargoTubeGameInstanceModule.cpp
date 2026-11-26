#include "CargoTubeGameInstanceModule.h"

#include "CargoTubeNetwork.h"
#include "CargoTubeRemoteCallObject.h"
#include "CargoTubeSettings.h"

UCargoTubeGameInstanceModule::UCargoTubeGameInstanceModule()
{
	// Without this SML never instantiates a native module, and silently so.
	bRootModule = true;
	RemoteCallObjects.Add(UCargoTubeRemoteCallObject::StaticClass());
	ModConfigurations.Add(UCargoTubeConfiguration::StaticClass());
}

void UCargoTubeGameInstanceModule::DispatchLifecycleEvent(ELifecyclePhase phase)
{
	Super::DispatchLifecycleEvent(phase);
	UE_LOG(LogCargoTube, Log, TEXT("CargoTubeNetwork game instance module: phase %d, %d remote call object(s)"),
		static_cast<int32>(phase), RemoteCallObjects.Num());
}
