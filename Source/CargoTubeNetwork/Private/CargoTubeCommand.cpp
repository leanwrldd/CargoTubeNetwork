#include "CargoTubeCommand.h"

#include "CargoPod.h"
#include "CargoTubeStation.h"
#include "Command/CommandSender.h"
#include "EngineUtils.h"
#include "FGPlayerController.h"
#include "GameFramework/Character.h"
#include "ItemAmount.h"
#include "Resources/FGItemDescriptor.h"
#include "UObject/UObjectIterator.h"

namespace
{
	constexpr float StationReachCm = 2000.f;

	FString Squash(const FString& s) { return s.Replace(TEXT(" "), TEXT("")).ToLower(); }

	TSubclassOf<UFGItemDescriptor> FindItem(const FString& query)
	{
		const FString q = Squash(query);
		for (TObjectIterator<UClass> it; it; ++it)
		{
			UClass* cls = *it;
			if (!cls->IsChildOf(UFGItemDescriptor::StaticClass()) || cls->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists)
				|| cls->GetName().StartsWith(TEXT("SKEL_")) || cls->GetName().StartsWith(TEXT("REINST_")))
				continue;
			const FString name = cls->GetName().ToLower();
			if (name == q || name == q + TEXT("_c") || name == TEXT("desc_") + q + TEXT("_c")
				|| Squash(UFGItemDescriptor::GetItemName(cls).ToString()) == q)
				return cls;
		}
		return nullptr;
	}

	FString ItemLabel(TSubclassOf<UFGItemDescriptor> item)
	{
		return item ? UFGItemDescriptor::GetItemName(item).ToString() : TEXT("nothing");
	}

	const TCHAR* PortLabel(ECargoPortState p)
	{
		switch (p)
		{
		case ECargoPortState::BeltIn: return TEXT("belt flows into the station");
		case ECargoPortState::BeltOut: return TEXT("belt flows out of the station");
		case ECargoPortState::Both: return TEXT("belts both in and out");
		default: return TEXT("no belt");
		}
	}

	FString HeldLabel(const ACargoTubeStation* station)
	{
		TArray<FItemAmount> held;
		station->GetHeldItems(held);
		if (held.IsEmpty()) return TEXT("nothing");
		TArray<FString> parts;
		for (const FItemAmount& a : held) parts.Add(FString::Printf(TEXT("%d %s"), a.Amount, *ItemLabel(a.ItemClass)));
		return FString::Join(parts, TEXT(", "));
	}

	const TCHAR* ModeLabel(ECargoStationMode m)
	{
		return m == ECargoStationMode::Supply ? TEXT("Supply") : m == ECargoStationMode::Request ? TEXT("Request") : TEXT("Off");
	}
}

ACargoTubeCommand::ACargoTubeCommand()
{
	CommandName = TEXT("ct");
	Aliases = {TEXT("cargotube")};
	MinNumberOfArguments = 1;
	Usage = FText::FromString(TEXT("/ct info | /ct supply | /ct request <target> <item> | /ct link <station name> | /ct link auto | /ct off | /ct pods [on|off] | /ct eject"));
}

EExecutionStatus ACargoTubeCommand::ExecuteCommand_Implementation(UCommandSender* Sender, const TArray<FString>& Arguments, const FString& Label)
{
	// World-wide, no station needed: /ct pods [on|off] (no argument toggles).
	if (Arguments[0].Equals(TEXT("pods"), ESearchCase::IgnoreCase) || Arguments[0].Equals(TEXT("highlight"), ESearchCase::IgnoreCase))
	{
		UWorld* world = GetWorld();
		bool anyLit = false;
		for (TActorIterator<ACargoPod> it(world); it; ++it)
			if (it->IsHighlighted()) { anyLit = true; break; }
		bool on = !anyLit;
		if (Arguments.Num() > 1)
		{
			const FString arg = Arguments[1].ToLower();
			if (arg == TEXT("on")) on = true;
			else if (arg == TEXT("off")) on = false;
			else { PrintCommandUsage(Sender); return EExecutionStatus::BAD_ARGUMENTS; }
		}
		const int32 count = ACargoPod::SetAllHighlighted(world, on);
		Sender->SendChatMessage(on
			? FString::Printf(TEXT("Highlighting %d cargo pod%s (compass, map and beam). /ct pods off to clear."), count, count == 1 ? TEXT("") : TEXT("s"))
			: TEXT("Cargo pod highlight cleared."));
		return EExecutionStatus::COMPLETED;
	}

	AFGPlayerController* pc = Sender ? Sender->GetPlayer() : nullptr;
	APawn* pawn = pc ? pc->GetPawn() : nullptr;

	// Pioneer transport escape hatch: steps a riding pioneer out at once (at the destination). No station needed.
	if (Arguments[0].Equals(TEXT("eject"), ESearchCase::IgnoreCase))
	{
		ACargoPod* ride = ACargoPod::FindRideOf(Cast<ACharacter>(pawn));
		if (!ride)
		{
			Sender->SendChatMessage(TEXT("You are not riding a pod."), FLinearColor::Red);
			return EExecutionStatus::UNCOMPLETED;
		}
		ride->EjectPassenger(TEXT("/ct eject"));
		Sender->SendChatMessage(TEXT("Stepped out of the pod."));
		return EExecutionStatus::COMPLETED;
	}

	if (!pawn)
	{
		Sender->SendChatMessage(TEXT("Run this as a player standing next to a cargo tube station."), FLinearColor::Red);
		return EExecutionStatus::UNCOMPLETED;
	}

	ACargoTubeStation* station = nullptr;
	float bestSq = FMath::Square(StationReachCm);
	for (TActorIterator<ACargoTubeStation> it(pawn->GetWorld()); it; ++it)
	{
		const float d = FVector::DistSquared(it->GetActorLocation(), pawn->GetActorLocation());
		if (d < bestSq) { bestSq = d; station = *it; }
	}
	if (!station)
	{
		Sender->SendChatMessage(TEXT("No cargo tube station within 20 m."), FLinearColor::Red);
		return EExecutionStatus::UNCOMPLETED;
	}

	const FString verb = Arguments[0].ToLower();
	if (verb == TEXT("info"))
	{
		const ACargoPod* pod = station->GetPod();
		const float trip = station->GetTripSeconds();
		const FString flow = station->GetMode() == ECargoStationMode::Request
			? FString::Printf(TEXT(", %.1f items/min%s, %s"), station->GetThroughputPerMin(), station->IsThroughputMeasured() ? TEXT("") : TEXT(" (est.)"),
				trip < 0.f ? TEXT("trip time unknown") : *FString::Printf(TEXT("%s %d:%02d"), station->IsPodOut() ? TEXT("back in") : TEXT("trip"),
					FMath::FloorToInt(trip / 60.f), FMath::FloorToInt(trip) % 60))
			: station->GetMode() == ECargoStationMode::Supply ? FString::Printf(TEXT(", %.1f items/min to pods"), station->GetThroughputPerMin()) : FString();
		const FString what = station->GetMode() == ECargoStationMode::Request
			? FString::Printf(TEXT("%s, stock %d, target %d"), *ItemLabel(station->GetItem()), station->GetStock(), station->GetTarget())
			: FString::Printf(TEXT("holds %s"), *HeldLabel(station));
		const ACargoTubeStation* linked = station->GetLinkedSupplier();
		const FString supplier = station->GetMode() == ECargoStationMode::Request
			? FString::Printf(TEXT(", supplier %s"), linked ? *FString::Printf(TEXT("'%s' (linked)"), *linked->GetStationName()) : TEXT("automatic"))
			: FString();
		const FString whatFlow = what + supplier + flow;
		Sender->SendChatMessage(FString::Printf(TEXT("%s (%s): %s, %s, %d module(s), %d slots, %d pod(s) (%d out), port: %s, power: %s (%.1f MW now), tube %s, pod %s"),
			*station->GetStationName(), *station->GetName(), ModeLabel(station->GetMode()), *whatFlow, station->GetModuleCount(),
			station->GetInventorySlots(), station->GetPodCount(), station->GetPodsOut(),
			PortLabel(station->GetPortState()), station->HasStationPower() ? TEXT("ok") : TEXT("NONE"), station->GetCurrentPowerDrawMW(),
			station->GetTube() ? TEXT("linked") : TEXT("NOT linked"),
			pod ? *FString::Printf(TEXT("state %d, carrying %d, %.0f km/h"), static_cast<int32>(pod->GetState()), pod->GetCargoCount(),
				pod->GetSpeedCmPerSec() * 0.036f) : TEXT("none")));
		return EExecutionStatus::COMPLETED;
	}
	if (verb == TEXT("off"))
	{
		station->Configure(ECargoStationMode::Off, station->GetItem(), station->GetTargetSetting());
		Sender->SendChatMessage(TEXT("Station off."));
		return EExecutionStatus::COMPLETED;
	}

	if (verb == TEXT("link"))
	{
		// The requester picks its supplier; the supply station itself does not change.
		const FString query = FString::Join(TArrayView<const FString>(Arguments).RightChop(1), TEXT(" ")).TrimStartAndEnd();
		if (query.IsEmpty())
		{
			PrintCommandUsage(Sender);
			return EExecutionStatus::BAD_ARGUMENTS;
		}
		if (query.Equals(TEXT("auto"), ESearchCase::IgnoreCase) || query.Equals(TEXT("none"), ESearchCase::IgnoreCase))
		{
			station->SetLinkedSupplier(nullptr);
			Sender->SendChatMessage(TEXT("Supplier: automatic (nearest supply station holding the item)."));
			return EExecutionStatus::COMPLETED;
		}
		// Exact name first, then the only station whose name contains the query.
		ACargoTubeStation* exact = nullptr;
		TArray<ACargoTubeStation*> partial;
		for (TActorIterator<ACargoTubeStation> it(pawn->GetWorld()); it; ++it)
		{
			if (*it == station) continue;
			if (it->GetStationName().Equals(query, ESearchCase::IgnoreCase)) { exact = *it; break; }
			if (it->GetStationName().Contains(query)) partial.Add(*it);
		}
		ACargoTubeStation* supplier = exact ? exact : partial.Num() == 1 ? partial[0] : nullptr;
		if (!supplier)
		{
			Sender->SendChatMessage(partial.Num() > 1 ? FString::Printf(TEXT("'%s' matches %d stations; use the full name."), *query, partial.Num())
				: FString::Printf(TEXT("No other station is named '%s'."), *query), FLinearColor::Red);
			return EExecutionStatus::BAD_ARGUMENTS;
		}
		station->SetLinkedSupplier(supplier);
		Sender->SendChatMessage(FString::Printf(TEXT("Supplier linked: %s%s."), *supplier->GetStationName(),
			supplier->GetMode() == ECargoStationMode::Supply ? TEXT("") : TEXT(" (not in Supply mode yet: the pod waits until it is)")));
		return EExecutionStatus::COMPLETED;
	}

	if (verb == TEXT("supply"))
	{
		// Supply takes whatever its belt brings; an item argument (old syntax) is accepted and ignored.
		station->Configure(ECargoStationMode::Supply, station->GetItem(), station->GetTargetSetting());
		Sender->SendChatMessage(TEXT("Station supplies whatever its input belt brings."));
		return EExecutionStatus::COMPLETED;
	}

	const bool request = verb == TEXT("request");
	if (!request)
	{
		PrintCommandUsage(Sender);
		return EExecutionStatus::BAD_ARGUMENTS;
	}
	int32 target = 0;
	const int32 nameStart = request ? 2 : 1;
	if (Arguments.Num() <= nameStart || (request && !LexTryParseString(target, *Arguments[1])) || target < 0)
	{
		PrintCommandUsage(Sender);
		return EExecutionStatus::BAD_ARGUMENTS;
	}
	const FString query = FString::Join(TArrayView<const FString>(Arguments).RightChop(nameStart), TEXT(" "));
	const TSubclassOf<UFGItemDescriptor> item = FindItem(query);
	if (!item)
	{
		Sender->SendChatMessage(FString::Printf(TEXT("Unknown item '%s'."), *query), FLinearColor::Red);
		return EExecutionStatus::BAD_ARGUMENTS;
	}

	station->Configure(request ? ECargoStationMode::Request : ECargoStationMode::Supply, item, target);
	Sender->SendChatMessage(request
		? FString::Printf(TEXT("Station requests %s, target %d."), *ItemLabel(item), target)
		: FString::Printf(TEXT("Station supplies %s."), *ItemLabel(item)));
	return EExecutionStatus::COMPLETED;
}
