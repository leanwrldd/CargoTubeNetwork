#include "CargoTubeRemoteCallObject.h"

#include "CargoPod.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStationDirectory.h"
#include "FGChatManager.h"
#include "FGCharacterPlayer.h"
#include "FGInventoryComponent.h"
#include "FGInventoryLibrary.h"
#include "FGPlayerController.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "Resources/FGItemDescriptor.h"

namespace
{
	/** A player configuring a station must stand this close to it (the station is 16 m long). */
	constexpr float MaxConfigureDistanceCm = 5000.f;
}

void UCargoTubeRemoteCallObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UCargoTubeRemoteCallObject, mForceNetField_UCargoTubeRemoteCallObject);
}

void UCargoTubeRemoteCallObject::Server_ConfigureStation_Implementation(ACargoTubeStation* station, ECargoStationMode mode,
	TSubclassOf<UFGItemDescriptor> item, int32 target)
{
	AFGPlayerController* pc = GetOwnerPlayerController();
	const APawn* pawn = pc ? pc->GetPawn() : nullptr;
	if (!IsValid(station) || !pawn)
	{
		UE_LOG(LogCargoTube, Warning, TEXT("RCO: configure request dropped (station %s, pawn %s)"),
			IsValid(station) ? TEXT("ok") : TEXT("invalid"), pawn ? TEXT("ok") : TEXT("none"));
		return;
	}
	const float dist = FVector::Dist(pawn->GetActorLocation(), station->GetActorLocation());
	if (dist > MaxConfigureDistanceCm)
	{
		UE_LOG(LogCargoTube, Warning, TEXT("RCO: %s is %.0f m from %s, too far to configure it"), *pc->GetName(), dist / 100.f, *station->GetName());
		return;
	}
	station->Configure(mode, item, target);
}

bool UCargoTubeRemoteCallObject::RequestConfigure(APlayerController* pc, ACargoTubeStation* station, ECargoStationMode mode,
	TSubclassOf<UFGItemDescriptor> item, int32 target)
{
	if (!IsValid(station)) return false;
	if (station->HasAuthority())
	{
		station->Configure(mode, item, target);
		return true;
	}
	AFGPlayerController* fgpc = Cast<AFGPlayerController>(pc);
	UCargoTubeRemoteCallObject* rco = fgpc ? fgpc->GetRemoteCallObjectOfClass<UCargoTubeRemoteCallObject>() : nullptr;
	if (!rco)
	{
		UE_LOG(LogCargoTube, Error, TEXT("No CargoTube remote call object on %s; is UCargoTubeGameInstanceModule loaded on the server?"),
			pc ? *pc->GetName() : TEXT("no player controller"));
		return false;
	}
	rco->Server_ConfigureStation(station, mode, item, target);
	return true;
}

namespace
{
	UCargoTubeRemoteCallObject* RcoOf(APlayerController* pc)
	{
		AFGPlayerController* fgpc = Cast<AFGPlayerController>(pc);
		return fgpc ? fgpc->GetRemoteCallObjectOfClass<UCargoTubeRemoteCallObject>() : nullptr;
	}

	bool InReach(const APlayerController* pc, const ACargoTubeStation* station)
	{
		const APawn* pawn = pc ? pc->GetPawn() : nullptr;
		return IsValid(station) && pawn && FVector::Dist(pawn->GetActorLocation(), station->GetActorLocation()) <= MaxConfigureDistanceCm;
	}
}

void UCargoTubeRemoteCallObject::Server_SetStationName_Implementation(ACargoTubeStation* station, const FString& name)
{
	if (InReach(GetOwnerPlayerController(), station)) station->SetStationName(name);
}

void UCargoTubeRemoteCallObject::Server_RenameStation_Implementation(ACargoTubeStation* origin, int32 stationId, const FString& name)
{
	// Only the window's station needs to be in reach; the renamed one can be anywhere on the network.
	if (!InReach(GetOwnerPlayerController(), origin)) return;
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(origin);
	if (ACargoTubeStation* station = directory ? directory->Resolve(stationId) : nullptr) station->SetStationName(name);
}

bool UCargoTubeRemoteCallObject::RequestRenameStation(APlayerController* pc, ACargoTubeStation* origin, int32 stationId, const FString& name)
{
	if (!IsValid(origin) || stationId == 0) return false;
	if (origin->HasAuthority())
	{
		ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(origin);
		ACargoTubeStation* station = directory ? directory->Resolve(stationId) : nullptr;
		if (!station) return false;
		station->SetStationName(name);
		return true;
	}
	UCargoTubeRemoteCallObject* rco = RcoOf(pc);
	if (!rco) return false;
	rco->Server_RenameStation(origin, stationId, name.Left(ACargoTubeStation::NameMaxLength * 2));
	return true;
}

void UCargoTubeRemoteCallObject::Server_LinkSupplier_Implementation(ACargoTubeStation* station, int32 supplierId)
{
	// Only the requester needs to be in reach; the supplier can be anywhere on the network.
	if (!InReach(GetOwnerPlayerController(), station)) return;
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(station);
	ACargoTubeStation* supplier = supplierId != 0 && directory ? directory->Resolve(supplierId) : nullptr;
	if (supplierId != 0 && !supplier) return;   // dismantled meanwhile: keep the link it had rather than going automatic
	station->SetLinkedSupplier(supplier);
}

bool UCargoTubeRemoteCallObject::RequestLinkSupplier(APlayerController* pc, ACargoTubeStation* station, int32 supplierId)
{
	if (!IsValid(station)) return false;
	if (station->HasAuthority())
	{
		ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(station);
		ACargoTubeStation* supplier = supplierId != 0 && directory ? directory->Resolve(supplierId) : nullptr;
		if (supplierId != 0 && !supplier) return false;
		station->SetLinkedSupplier(supplier);
		return true;
	}
	UCargoTubeRemoteCallObject* rco = RcoOf(pc);
	if (!rco) return false;
	rco->Server_LinkSupplier(station, supplierId);
	return true;
}

bool UCargoTubeRemoteCallObject::RequestLinkSupplier(APlayerController* pc, ACargoTubeStation* station, ACargoTubeStation* supplier)
{
	if (!supplier) return RequestLinkSupplier(pc, station, 0);
	if (IsValid(station) && station->HasAuthority())
	{
		station->SetLinkedSupplier(supplier);
		return true;
	}
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(station);
	const FCargoStationDirEntry* e = directory ? directory->Find(supplier) : nullptr;
	return e && RequestLinkSupplier(pc, station, e->Id);
}

void UCargoTubeRemoteCallObject::Server_MoveStack_Implementation(ACargoTubeStation* station, UFGInventoryComponent* from, int32 fromIndex,
	UFGInventoryComponent* to)
{
	MoveStack(GetOwnerPlayerController(), station, from, fromIndex, to);
}

bool UCargoTubeRemoteCallObject::RequestSetName(APlayerController* pc, ACargoTubeStation* station, const FString& name)
{
	if (!IsValid(station)) return false;
	if (station->HasAuthority())
	{
		station->SetStationName(name);
		return true;
	}
	UCargoTubeRemoteCallObject* rco = RcoOf(pc);
	if (!rco) return false;
	rco->Server_SetStationName(station, name.Left(ACargoTubeStation::NameMaxLength * 2));
	return true;
}

bool UCargoTubeRemoteCallObject::RequestMoveStack(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from, int32 fromIndex,
	UFGInventoryComponent* to)
{
	if (!IsValid(station)) return false;
	if (station->HasAuthority()) return MoveStack(pc, station, from, fromIndex, to);
	UCargoTubeRemoteCallObject* rco = RcoOf(pc);
	if (!rco) return false;
	rco->Server_MoveStack(station, from, fromIndex, to);
	return true;
}

bool UCargoTubeRemoteCallObject::MoveStack(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from, int32 fromIndex,
	UFGInventoryComponent* to)
{
	if (!InReach(pc, station) || !IsValid(from) || !IsValid(to) || from == to) return false;
	const AFGCharacterPlayer* character = Cast<AFGCharacterPlayer>(pc->GetPawn());
	UFGInventoryComponent* player = character ? character->GetInventory() : nullptr;
	UFGInventoryComponent* storage = station->GetStationInventory();
	// Only between this station and this player's own inventory.
	if (!player || !storage || !((from == storage && to == player) || (from == player && to == storage)))
	{
		UE_LOG(LogCargoTube, Warning, TEXT("%s: move refused (not between this station and the player's inventory)"), *station->GetName());
		return false;
	}
	FInventoryStack stack;
	if (!from->GetStackFromIndex(fromIndex, stack) || !stack.HasItems()) return false;
	// Raw fluid never goes into a player's inventory (the inventory itself would take it).
	if (to == player && UFGItemDescriptor::GetForm(stack.Item.GetItemClass()) != EResourceForm::RF_SOLID) return false;
	// AddStack honours the target's slot filters: in Request mode the station only takes its requested item
	// (Supply: anything). Taking out is always allowed.
	const int32 added = to->AddStack(stack, /*allowPartialAdd*/ true);
	if (added > 0) from->RemoveFromIndex(fromIndex, added);
	UE_LOG(LogCargoTube, Log, TEXT("%s: moved %d of %d %s %s"), *station->GetName(), added, stack.NumItems,
		*GetNameSafe(stack.Item.GetItemClass()), from == storage ? TEXT("to the player") : TEXT("into the station"));
	return added > 0;
}

void UCargoTubeRemoteCallObject::Server_MoveAllOfType_Implementation(ACargoTubeStation* station, UFGInventoryComponent* from,
	UFGInventoryComponent* to, TSubclassOf<UFGItemDescriptor> item)
{
	MoveAllOfType(GetOwnerPlayerController(), station, from, to, item);
}

bool UCargoTubeRemoteCallObject::RequestMoveAllOfType(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from,
	UFGInventoryComponent* to, TSubclassOf<UFGItemDescriptor> item)
{
	if (!IsValid(station) || !item) return false;
	if (station->HasAuthority()) return MoveAllOfType(pc, station, from, to, item);
	UCargoTubeRemoteCallObject* rco = RcoOf(pc);
	if (!rco) return false;
	rco->Server_MoveAllOfType(station, from, to, item);
	return true;
}

bool UCargoTubeRemoteCallObject::MoveAllOfType(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from,
	UFGInventoryComponent* to, TSubclassOf<UFGItemDescriptor> item)
{
	if (!InReach(pc, station) || !IsValid(from) || !IsValid(to) || from == to || !item) return false;
	const AFGCharacterPlayer* character = Cast<AFGCharacterPlayer>(pc->GetPawn());
	UFGInventoryComponent* player = character ? character->GetInventory() : nullptr;
	UFGInventoryComponent* storage = station->GetStationInventory();
	if (!player || !storage || !((from == storage && to == player) || (from == player && to == storage))) return false;
	if (to == player && UFGItemDescriptor::GetForm(item) != EResourceForm::RF_SOLID) return false;   // no raw fluid for players
	// The vanilla double-click path (Widget_UseableBase -> BP_RemoteCallObject.Server_GrabAllItemsFromInventory)
	// ends in this native call; it honours the target's slot filters (Request: only the requested item).
	const int32 before = to->GetNumItems(item);
	UFGInventoryLibrary::GrabAllItemsFromInventory(from, to, item);
	const int32 moved = to->GetNumItems(item) - before;
	UE_LOG(LogCargoTube, Log, TEXT("%s: moved all %s, %d item(s) %s"), *station->GetName(), *GetNameSafe(item), moved,
		from == storage ? TEXT("to the player") : TEXT("into the station"));
	return moved > 0;
}

// ------------------------------------------------------------------------------------------------ pioneer transport

void UCargoTubeRemoteCallObject::Server_RequestPassengerTrip_Implementation(ACargoTubeStation* origin, int32 destinationId)
{
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(this);
	ACargoTubeStation* destination = directory ? directory->Resolve(destinationId) : nullptr;
	const FString error = !IsValid(origin) || !destination ? FString(TEXT("That station is gone."))
		: ACargoPod::StartPassengerTrip(GetOwnerPlayerController(), origin, destination);
	if (!error.IsEmpty())
	{
		UE_LOG(LogCargoTube, Log, TEXT("RCO: passenger trip refused: %s"), *error);
		Client_PassengerTripRefused(error);
	}
}

void UCargoTubeRemoteCallObject::Client_PassengerTripRefused_Implementation(const FString& reason)
{
	ShowLocalMessage(GetOwnerPlayerController(), FString::Printf(TEXT("Pioneer transport: %s"), *reason));
}

bool UCargoTubeRemoteCallObject::RequestPassengerTrip(APlayerController* pc, ACargoTubeStation* origin, int32 destinationId, FString& outError)
{
	outError.Reset();
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(origin);
	if (!IsValid(origin) || !directory || !directory->Find(destinationId))
	{
		outError = TEXT("That station is gone.");
		return false;
	}
	if (origin->HasAuthority()) return RequestPassengerTrip(pc, origin, directory->Resolve(destinationId), outError);
	UCargoTubeRemoteCallObject* rco = RcoOf(pc);
	if (!rco)
	{
		outError = TEXT("Could not reach the server.");
		return false;
	}
	rco->Server_RequestPassengerTrip(origin, destinationId);
	return true;
}

bool UCargoTubeRemoteCallObject::RequestPassengerTrip(APlayerController* pc, ACargoTubeStation* origin, ACargoTubeStation* destination, FString& outError)
{
	outError.Reset();
	if (!IsValid(origin) || !IsValid(destination))
	{
		outError = TEXT("That station is gone.");
		return false;
	}
	if (origin->HasAuthority())
	{
		outError = ACargoPod::StartPassengerTrip(pc, origin, destination);
		return outError.IsEmpty();
	}
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(origin);
	const FCargoStationDirEntry* e = directory ? directory->Find(destination) : nullptr;
	if (!e)
	{
		outError = TEXT("That station is gone.");
		return false;
	}
	return RequestPassengerTrip(pc, origin, e->Id, outError);
}

void UCargoTubeRemoteCallObject::ShowLocalMessage(const UObject* worldContext, const FString& text)
{
	UWorld* world = worldContext ? worldContext->GetWorld() : nullptr;
	AFGChatManager* chat = world ? AFGChatManager::Get(world) : nullptr;
	if (!chat) return;
	FChatMessageStruct message;
	message.MessageText = FText::FromString(text);
	message.MessageType = EFGChatMessageType::CMT_SystemMessage;
	chat->AddChatMessageToReceived(message);
}
