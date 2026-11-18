#include "CargoTubeNetwork.h"

DEFINE_LOG_CATEGORY(LogCargoTube)

void FCargoTubeNetworkModule::StartupModule()
{
	UE_LOG(LogCargoTube, Log, TEXT("CargoTubeNetwork: module started"));
	// Native hooks go here later, inside #if !WITH_EDITOR (editor builds have link stubs that
	// are too short to patch, which kills the editor and Alpakit's cook).
}

IMPLEMENT_MODULE(FCargoTubeNetworkModule, CargoTubeNetwork)
