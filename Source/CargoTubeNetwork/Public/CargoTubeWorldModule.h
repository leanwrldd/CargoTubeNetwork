#pragma once

#include "CoreMinimal.h"
#include "Module/GameWorldModule.h"
#include "CargoTubeWorldModule.generated.h"

/**
 * Root world module. Registers the CargoTube Network MAM research tree (Scripts/create_research.py), which unlocks the
 * cargo tube buildings and holds the pod and station upgrades. The tree opens once the Hypertube milestone is bought.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeWorldModule : public UGameWorldModule
{
	GENERATED_BODY()

public:
	UCargoTubeWorldModule();

	virtual void DispatchLifecycleEvent(ELifecyclePhase phase) override;

private:
	/** Loads the research tree and its schematics into mResearchTrees / mSchematics for SML to register. */
	void LoadResearch();
};
