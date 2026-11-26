#include "CargoTubeConnectionComponent.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeHologram.h"
#include "FGPipeHyperInterface.h"
#include "FGPipeConnectionComponent.h"
#include "Buildables/FGBuildablePipeBase.h"
#include "Hologram/FGPipelineHologram.h"
#include "Hologram/FGPipeAttachmentHologram.h"

bool UCargoTubeConnectionComponent::IsCargoTubeSupport(const AActor* actor)
{
	for (const UClass* c = actor ? actor->GetClass() : nullptr; c; c = c->GetSuperClass())
	{
		if (c->GetName().StartsWith(TEXT("Build_CargoTubeSupport"))) return true;
	}
	return false;
}

bool UCargoTubeConnectionComponent::IsAllowedPartner(const UFGPipeConnectionComponentBase* otherConnection)
{
	// Whitelist: another cargo tube end, or a snap-only base connection (support poles, wall supports).
	// Never a fluid UFGPipeConnectionComponent or a hypertube connection: if a fluid pipe network can
	// reach a cargo tube, AFGPipeSubsystem::RebuildPipeNetwork stores a non-integrant and crashes in
	// GetFirstFluidIntegrant (seen 2026-11-18 on save load).
	if (!IsValid(otherConnection)) return false;
	if (otherConnection->IsA<UCargoTubeConnectionComponent>()) return true;
	// Our own supports (Build_CargoTubeSupport, a Blueprint on the vanilla hypertube support) carry a hypertube
	// class snap point, which the plain-base test below refuses (seen in game 2026-11-23: "not an allowed partner"
	// on every SnapOnly0). Any non-fluid connection on one of them is fine: a support is no fluid integrant, and pods
	// only follow links to other tubes.
	if (IsCargoTubeSupport(otherConnection->GetOwner()) && !otherConnection->IsA<UFGPipeConnectionComponent>()) return true;
	if (otherConnection->GetClass() != UFGPipeConnectionComponentBase::StaticClass()) return false;
	const AActor* owner = otherConnection->GetOwner();
	if (!owner) return false;
	if (owner->GetClass()->ImplementsInterface(UFGPipeHyperInterface::StaticClass())) return false;
	if (owner->IsA<AFGBuildablePipeBase>() && !owner->IsA<ACargoTubeBuildable>()) return false;
	if (owner->IsA<AFGPipelineHologram>() && !owner->IsA<ACargoTubeHologram>()) return false;
	if (owner->IsA<AFGPipeAttachmentHologram>()) return false;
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
