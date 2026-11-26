#pragma once

#include "CoreMinimal.h"
#include "FGPipeConnectionComponentHyper.h"
#include "CargoTubeConnectionComponent.generated.h"

/**
 * End connection of a cargo tube. It is a hyper connection so the vanilla hypertube supports
 * (placeholder auto-supports) still attach, but it refuses hypertubes, hypertube entrances and
 * junctions: a cargo tube only joins other cargo tubes.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class CARGOTUBENETWORK_API UCargoTubeConnectionComponent : public UFGPipeConnectionComponentHyper
{
	GENERATED_BODY()

public:
	virtual bool CanSnapTo(UFGPipeConnectionComponentBase* otherConnection) const override;
	virtual bool CanConnectTo(const UFGPipeConnectionComponentBase* otherConnection) const override;

	/** False for anything hypertube-like that is not part of the cargo tube network. */
	static bool IsAllowedPartner(const UFGPipeConnectionComponentBase* otherConnection);

	/** True for a built cargo tube support (Build_CargoTubeSupport or a subclass). */
	static bool IsCargoTubeSupport(const AActor* actor);
};
