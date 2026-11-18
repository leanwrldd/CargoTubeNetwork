#include "CargoTubeWorldModule.h"

#include "CargoTubeCommand.h"
#include "CargoTubeNetwork.h"
#include "FGRecipe.h"
#include "FGRecipeManager.h"
#include "FGSchematic.h"
#include "FGSchematicManager.h"
#include "Unlocks/FGUnlockRecipe.h"

static const TCHAR* RecipePaths[] = {
	TEXT("/CargoTubeNetwork/Recipe_CargoTube.Recipe_CargoTube_C"),
	TEXT("/CargoTubeNetwork/Recipe_CargoTubeStation.Recipe_CargoTubeStation_C"),
	TEXT("/CargoTubeNetwork/Recipe_CargoTubeSupport.Recipe_CargoTubeSupport_C"),   // the tube hologram spawns it as its start pole
};
static const TCHAR* HypertubeRecipePath = TEXT("/Game/FactoryGame/Recipes/Buildings/Recipe_PipeHyper.Recipe_PipeHyper_C");

UCargoTubeWorldModule::UCargoTubeWorldModule()
{
	// Without this SML never instantiates a native module, and silently so.
	bRootModule = true;
	mChatCommands.Add(ACargoTubeCommand::StaticClass());
}

void UCargoTubeWorldModule::DispatchLifecycleEvent(ELifecyclePhase phase)
{
	Super::DispatchLifecycleEvent(phase);

	UWorld* world = GetWorld();
	const TCHAR* netMode = !world ? TEXT("no world")
		: world->GetNetMode() == NM_Client ? TEXT("client")
		: world->GetNetMode() == NM_DedicatedServer ? TEXT("dedicated server")
		: TEXT("host/standalone");
	UE_LOG(LogCargoTube, Log, TEXT("CargoTubeNetwork world module loaded: phase %d (%s)"), static_cast<int32>(phase), netMode);

	if (phase != ELifecyclePhase::POST_INITIALIZATION) return;

	// Runs on clients too, so their HUB lists the tube among the milestone's unlocks.
	const TSubclassOf<UFGSchematic> schematic = PatchHypertubeSchematic();
	if (!schematic || !world || world->GetNetMode() == NM_Client) return;

	// A save that bought the milestone before this mod was installed never ran the patched
	// unlock, so grant the recipe here. Adding an already-available recipe does nothing.
	AFGSchematicManager* schematics = AFGSchematicManager::Get(world);
	AFGRecipeManager* recipes = AFGRecipeManager::Get(world);
	if (!schematics || !recipes || !schematics->IsSchematicPurchased(schematic)) return;
	for (const TSubclassOf<UFGRecipe>& recipe : mRecipes)
	{
		if (recipes->IsRecipeAvailable(recipe)) continue;
		recipes->AddAvailableRecipe(recipe);
		UE_LOG(LogCargoTube, Log, TEXT("%s already purchased, granted %s"), *schematic->GetName(), *recipe->GetName());
	}
}

TSubclassOf<UFGSchematic> UCargoTubeWorldModule::PatchHypertubeSchematic()
{
	mRecipes.Reset();
	for (const TCHAR* path : RecipePaths)
	{
		if (TSubclassOf<UFGRecipe> recipe = LoadClass<UFGRecipe>(nullptr, path)) mRecipes.Add(recipe);
		else UE_LOG(LogCargoTube, Error, TEXT("Could not load recipe %s"), path);
	}
	mHypertubeRecipe = LoadClass<UFGRecipe>(nullptr, HypertubeRecipePath);
	if (mRecipes.IsEmpty() || !mHypertubeRecipe)
	{
		UE_LOG(LogCargoTube, Error, TEXT("Recipes missing: ours=%d hypertube=%d"), mRecipes.Num(), mHypertubeRecipe != nullptr);
		return nullptr;
	}

	AFGSchematicManager* schematics = AFGSchematicManager::Get(GetWorld());
	if (!schematics)
	{
		UE_LOG(LogCargoTube, Error, TEXT("No schematic manager in this world"));
		return nullptr;
	}

	// UFGUnlockRecipe::AddRecipe is editor-only, so write mRecipes through reflection.
	FArrayProperty* recipesProp = FindFProperty<FArrayProperty>(UFGUnlockRecipe::StaticClass(), TEXT("mRecipes"));
	if (!recipesProp)
	{
		UE_LOG(LogCargoTube, Error, TEXT("UFGUnlockRecipe::mRecipes not found"));
		return nullptr;
	}

	TArray<TSubclassOf<UFGSchematic>> all;
	schematics->GetAllSchematics(all);
	for (const TSubclassOf<UFGSchematic>& schematic : all)
	{
		if (!schematic) continue;
		for (UFGUnlock* unlock : UFGSchematic::GetUnlocks(schematic))
		{
			UFGUnlockRecipe* recipeUnlock = Cast<UFGUnlockRecipe>(unlock);
			if (!recipeUnlock) continue;

			TArray<TSubclassOf<UFGRecipe>>* list = recipesProp->ContainerPtrToValuePtr<TArray<TSubclassOf<UFGRecipe>>>(recipeUnlock);
			if (!list->Contains(mHypertubeRecipe)) continue;

			for (const TSubclassOf<UFGRecipe>& recipe : mRecipes)
			{
				if (list->Contains(recipe)) continue;
				list->Add(recipe);
				UE_LOG(LogCargoTube, Log, TEXT("Added %s to %s (unlocks the Hypertube)"), *recipe->GetName(), *schematic->GetName());
			}
			return schematic;
		}
	}

	UE_LOG(LogCargoTube, Error, TEXT("No schematic among %d unlocks Recipe_PipeHyper; the cargo tube stays locked"), all.Num());
	return nullptr;
}
