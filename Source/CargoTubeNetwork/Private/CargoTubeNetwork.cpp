#include "CargoTubeNetwork.h"
#include "CargoTubeHoverPower.h"

DEFINE_LOG_CATEGORY(LogCargoTube)

void FCargoTubeNetworkModule::StartupModule()
{
	UE_LOG(LogCargoTube, Log, TEXT("CargoTubeNetwork: module started"));
	// Native hooks only in game builds: editor FactoryGame functions are link stubs too short to patch, which
	// kills the editor and Alpakit's cook. RegisterHooks has the #if !WITH_EDITOR inside.
	FCargoTubeHoverPower::RegisterHooks();
}

IMPLEMENT_MODULE(FCargoTubeNetworkModule, CargoTubeNetwork)
