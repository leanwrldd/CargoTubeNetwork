#include "CargoTubeConnectionComponent.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeHologram.h"
#include "FGPipeHyperInterface.h"
#include "Buildables/FGBuildablePipeBase.h"
#include "Hologram/FGPipelineHologram.h"
#include "Hologram/FGPipeAttachmentHologram.h"

bool UCargoTubeConnectionComponent::IsAllowedPartner(const UFGPipeConnectionComponentBase* otherConnection)
{
	if (!otherConnection) return false;
	if (otherConnection->IsA<UCargoTubeConnectionComponent>()) return true;

	const AActor* owner = otherConnection->GetOwner();
	if (!owner) return false;
	// Hypertubes, entrances and junctions (built), and the holograms of tubes and attachments.
	if (owner->GetClass()->ImplementsInterface(UFGPipeHyperInterface::StaticClass())) return false;
	if (owner->IsA<AFGBuildablePipeBase>() && !owner->IsA<ACargoTubeBuildable>()) return false;
	if (owner->IsA<AFGPipelineHologram>() && !owner->IsA<ACargoTubeHologram>()) return false;
	if (owner->IsA<AFGPipeAttachmentHologram>()) return false;
	// Supports and wall supports (placeholder auto-supports for now).
	return true;
}

bool UCargoTubeConnectionComponent::CanSnapTo(UFGPipeConnectionComponentBase* otherConnection) const
{
	return IsAllowedPartner(otherConnection) && Super::CanSnapTo(otherConnection);
}

bool UCargoTubeConnectionComponent::CanConnectTo(const UFGPipeConnectionComponentBase* otherConnection) const
{
	return IsAllowedPartner(otherConnection) && Super::CanConnectTo(otherConnection);
}
