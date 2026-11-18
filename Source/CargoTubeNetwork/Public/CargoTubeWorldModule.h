#pragma once

#include "CoreMinimal.h"
#include "Module/GameWorldModule.h"
#include "CargoTubeWorldModule.generated.h"

class UFGRecipe;
class UFGSchematic;

/**
 * Root world module. Unlocks the cargo tube together with the vanilla Hypertube: it finds the
 * schematic that unlocks Recipe_PipeHyper and adds the cargo tube and station recipes to the same unlock, and
 * grants the recipe directly on saves that already bought that schematic.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeWorldModule : public UGameWorldModule
{
	GENERATED_BODY()

public:
	UCargoTubeWorldModule();

	virtual void DispatchLifecycleEvent(ELifecyclePhase phase) override;

private:
	/** Returns the schematic that unlocks the Hypertube, after adding our recipe to it. */
	TSubclassOf<UFGSchematic> PatchHypertubeSchematic();

	/** Kept referenced so the loaded classes are not garbage collected. */
	UPROPERTY()
	TArray<TSubclassOf<UFGRecipe>> mRecipes;

	UPROPERTY()
	TSubclassOf<UFGRecipe> mHypertubeRecipe;
};
