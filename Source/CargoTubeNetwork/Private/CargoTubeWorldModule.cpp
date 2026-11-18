#include "CargoTubeWorldModule.h"

#include "CargoTubeNetwork.h"

UCargoTubeWorldModule::UCargoTubeWorldModule()
{
	// Without this SML never instantiates a native module, and silently so.
	bRootModule = true;
}

void UCargoTubeWorldModule::DispatchLifecycleEvent(ELifecyclePhase phase)
{
	Super::DispatchLifecycleEvent(phase);

	const UWorld* world = GetWorld();
	const TCHAR* netMode = !world ? TEXT("no world")
		: world->GetNetMode() == NM_Client ? TEXT("client")
		: world->GetNetMode() == NM_DedicatedServer ? TEXT("dedicated server")
		: TEXT("host/standalone");
	UE_LOG(LogCargoTube, Log, TEXT("CargoTubeNetwork world module loaded: phase %d (%s)"), static_cast<int32>(phase), netMode);
}
