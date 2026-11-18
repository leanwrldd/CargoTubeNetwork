#include "CargoTubeCommand.h"

#include "CargoPod.h"
#include "CargoTubeStation.h"
#include "Command/CommandSender.h"
#include "EngineUtils.h"
#include "FGPlayerController.h"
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
	Usage = FText::FromString(TEXT("/ct info | /ct supply <item> | /ct request <target> <item> | /ct off"));
}

EExecutionStatus ACargoTubeCommand::ExecuteCommand_Implementation(UCommandSender* Sender, const TArray<FString>& Arguments, const FString& Label)
{
	AFGPlayerController* pc = Sender ? Sender->GetPlayer() : nullptr;
	APawn* pawn = pc ? pc->GetPawn() : nullptr;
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
		Sender->SendChatMessage(FString::Printf(TEXT("%s: %s, %s, stock %d, target %d, tube %s, pod %s"),
			*station->GetName(), ModeLabel(station->GetMode()), *ItemLabel(station->GetItem()), station->GetStock(),
			station->GetTarget(), station->GetTube() ? TEXT("linked") : TEXT("NOT linked"),
			pod ? *FString::Printf(TEXT("state %d, carrying %d"), static_cast<int32>(pod->GetState()), pod->GetCargoCount()) : TEXT("none")));
		return EExecutionStatus::COMPLETED;
	}
	if (verb == TEXT("off"))
	{
		station->Configure(ECargoStationMode::Off, station->GetItem(), 0);
		Sender->SendChatMessage(TEXT("Station off."));
		return EExecutionStatus::COMPLETED;
	}

	const bool request = verb == TEXT("request");
	if (!request && verb != TEXT("supply"))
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
