#include "CargoTubeWorldModule.h"

#include "CargoTubeCommand.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStationDirectory.h"
#include "FGResearchTree.h"
#include "FGSchematic.h"

// Made by Scripts/create_research.py. The upgrade lines are read back by FCargoTubeSettings::Get.
static const TCHAR* ResearchTreePath = TEXT("/CargoTubeNetwork/Research/ResearchTree_CargoTube.ResearchTree_CargoTube_C");
static const TCHAR* ResearchNodes[] = { TEXT("Network"), TEXT("StationModules") };
static const TCHAR* ResearchUpgradeLines[] = { TEXT("Speed"), TEXT("Acceleration"), TEXT("PodCapacity"), TEXT("Braking"), TEXT("RestTime") };

UCargoTubeWorldModule::UCargoTubeWorldModule()
{
	// Without this SML never instantiates a native module, and silently so.
	bRootModule = true;
	mChatCommands.Add(ACargoTubeCommand::StaticClass());
	// Every station for every client: on a client, TActorIterator only finds the stations near that player.
	ModSubsystems.Add(ACargoTubeStationDirectory::StaticClass());
}

void UCargoTubeWorldModule::DispatchLifecycleEvent(ELifecyclePhase phase)
{
	// SML registers mSchematics and mResearchTrees in the CONSTRUCTION phase, so they must be filled before Super.
	if (phase == ELifecyclePhase::CONSTRUCTION) LoadResearch();
	Super::DispatchLifecycleEvent(phase);

	UWorld* world = GetWorld();
	const TCHAR* netMode = !world ? TEXT("no world")
		: world->GetNetMode() == NM_Client ? TEXT("client")
		: world->GetNetMode() == NM_DedicatedServer ? TEXT("dedicated server")
		: TEXT("host/standalone");
	UE_LOG(LogCargoTube, Log, TEXT("CargoTubeNetwork world module loaded: phase %d (%s)"), static_cast<int32>(phase), netMode);
}

void UCargoTubeWorldModule::LoadResearch()
{
	auto load = [this](const FString& name)
	{
		const FString path = FString::Printf(TEXT("/CargoTubeNetwork/Research/%s.%s_C"), *name, *name);
		if (const TSubclassOf<UFGSchematic> schematic = LoadClass<UFGSchematic>(nullptr, *path)) mSchematics.AddUnique(schematic);
		else UE_LOG(LogCargoTube, Error, TEXT("Could not load research %s"), *path);
	};
	for (const TCHAR* node : ResearchNodes) load(FString::Printf(TEXT("Research_CargoTube_%s"), node));
	for (const TCHAR* line : ResearchUpgradeLines)
		for (int32 level = 1; level <= CargoTube::ResearchUpgradeLevels; ++level)
			load(FString::Printf(TEXT("Research_CargoTube_%s%d"), line, level));

	if (const TSubclassOf<UFGResearchTree> tree = LoadClass<UFGResearchTree>(nullptr, ResearchTreePath)) mResearchTrees.AddUnique(tree);
	else UE_LOG(LogCargoTube, Error, TEXT("Could not load %s; the cargo tubes cannot be unlocked"), ResearchTreePath);
	UE_LOG(LogCargoTube, Log, TEXT("Registering %d research schematics and %d research tree(s)"), mSchematics.Num(), mResearchTrees.Num());
}
