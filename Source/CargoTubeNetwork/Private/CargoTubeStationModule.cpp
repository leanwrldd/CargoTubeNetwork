#include "CargoTubeStationModule.h"

#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStation.h"
#include "CargoTubeStationModuleHologram.h"
#include "EngineUtils.h"
#include "FGFactoryConnectionComponent.h"
#include "Net/UnrealNetwork.h"

namespace
{
	/** A broken save could loop the chain; no real stack gets near this. */
	constexpr int32 MaxStackWalk = 4096;
	/** ResolveBelowByLocation: how far our floor may sit from a stack top and still count as standing on it. */
	constexpr float StackSnapToleranceCm = 50.f;
}

FVector ACargoTubeStationModule::Footprint()
{
	return FVector(CargoTube::StationLengthCm, CargoTube::StationDepthCm, CargoTube::StationModuleHeightCm);
}

float ACargoTubeStationModule::StackHeightOf(const AActor* actor)
{
	if (Cast<ACargoTubeStation>(actor)) return CargoTube::StationHeightCm;
	if (Cast<ACargoTubeStationModule>(actor)) return CargoTube::StationModuleHeightCm;
	return 0.f;
}

FVector ACargoTubeStationModule::PortHomeLocation()
{
	return FVector(-CargoTube::StationModulePortXCm, CargoTube::StationDepthCm * 0.5f, CargoTube::StationModulePortZCm);
}

void ACargoTubeStationModule::ApplyPortDirections(ECargoStationMode mode)
{
	const FVector home = PortHomeLocation();
	ACargoTubeStation::ApplySharedPortDirection(mInput, mode == ECargoStationMode::Supply, EFactoryConnectionDirection::FCD_INPUT, &home);
	ACargoTubeStation::ApplySharedPortDirection(mOutput, mode == ECargoStationMode::Request, EFactoryConnectionDirection::FCD_OUTPUT, &home);
}

bool ACargoTubeStationModule::IsFluidPart(const AActor* part)
{
	if (const ACargoTubeStation* station = Cast<ACargoTubeStation>(part)) return station->IsFluidStation();
	if (const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(part)) return module->IsFluidModule();
	return false;
}

ACargoTubeStationModule::ACargoTubeStationModule(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	mHologramClass = ACargoTubeStationModuleHologram::StaticClass();
	// Ticks only until it has registered with its station: on a client the module below may replicate its own link
	// after this one, so the first try can find no station.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickInterval = 1.f;

	// One port on the outer face (+Y), facing out, centred on the face (SOCKET_ConveyorIn1): an input and an
	// output component at the same spot; ApplyPortDirections parks the one the station's mode does not use.
	// Optional subobjects: the fluid module's initializer skips them, and CreateOptionalDefaultSubobject returns null then.
	mInput = CreateOptionalDefaultSubobject<UFGFactoryConnectionComponent>(TEXT("Input1"));
	if (mInput)
	{
		mInput->SetupAttachment(RootComponent);
		mInput->SetMobility(EComponentMobility::Movable);   // parked at runtime
		mInput->SetRelativeLocationAndRotation(PortHomeLocation(), FRotator(0.f, 90.f, 0.f));
		mInput->SetDirection(EFactoryConnectionDirection::FCD_INPUT);
	}
	mOutput = CreateOptionalDefaultSubobject<UFGFactoryConnectionComponent>(TEXT("Output1"));
	if (mOutput)
	{
		mOutput->SetupAttachment(RootComponent);
		mOutput->SetMobility(EComponentMobility::Movable);
		mOutput->SetRelativeLocationAndRotation(PortHomeLocation(), FRotator(0.f, 90.f, 0.f));
		mOutput->SetDirection(EFactoryConnectionDirection::FCD_OUTPUT);
		mOutput->SetForwardPeekAndGrabToBuildable(false);
	}
}

void ACargoTubeStationModule::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACargoTubeStationModule, mBelow);
	DOREPLIFETIME(ACargoTubeStationModule, mHangsBelow);
}

void ACargoTubeStationModule::BeginPlay()
{
	Super::BeginPlay();
	// mBelow is saved, so arriving here without it means a fresh build whose hologram did not know the snap.
	if (HasAuthority() && !IsValid(mBelow))
	{
		ResolveBelowByLocation();
		InheritStationColour();
	}
	Register();
}

void ACargoTubeStationModule::InheritStationColour()
{
	if (const ACargoTubeStation* station = GetStation())
		SetCustomizationData_Native(station->GetCustomizationData_Native());
}

void ACargoTubeStationModule::Tick(float dt)
{
	Super::Tick(dt);
	Register();
	if (mRegisteredWith.IsValid()) SetActorTickEnabled(false);
}

void ACargoTubeStationModule::OnRep_Below()
{
	Register();
}

void ACargoTubeStationModule::Register()
{
	ACargoTubeStation* station = GetStation();
	if (station == mRegisteredWith.Get()) return;
	if (ACargoTubeStation* old = mRegisteredWith.Get()) old->UnregisterModule(this);
	mRegisteredWith = station;
	if (station) station->RegisterModule(this);
	else if (HasAuthority() && HasActorBegunPlay()) UE_LOG(LogCargoTube, Warning, TEXT("%s stands on no station; it does nothing"), *GetName());
}

void ACargoTubeStationModule::EndPlay(const EEndPlayReason::Type reason)
{
	if (ACargoTubeStation* station = mRegisteredWith.Get()) station->UnregisterModule(this);
	mRegisteredWith = nullptr;
	Super::EndPlay(reason);
}

void ACargoTubeStationModule::ResolveBelowByLocation()
{
	const FVector floor = GetActorLocation();
	const FVector roof = floor + GetActorUpVector() * CargoTube::StationModuleHeightCm;
	AFGBuildable* best = nullptr;
	bool bestHangs = false;
	float bestDistSq = FMath::Square(StackSnapToleranceCm);
	auto consider = [&](AFGBuildable* part)
	{
		if (part == this || IsFluidPart(part) != IsFluidModule()) return;
		// Standing on it: its top is our floor. Hanging under it: its floor is our roof.
		const FVector top = part->GetActorLocation() + part->GetActorUpVector() * StackHeightOf(part);
		const float onDistSq = FVector::DistSquared(top, floor);
		const float underDistSq = FVector::DistSquared(part->GetActorLocation(), roof);
		if (onDistSq < bestDistSq) { bestDistSq = onDistSq; best = part; bestHangs = false; }
		if (underDistSq < bestDistSq) { bestDistSq = underDistSq; best = part; bestHangs = true; }
	};
	for (TActorIterator<ACargoTubeStation> it(GetWorld()); it; ++it) consider(*it);
	for (TActorIterator<ACargoTubeStationModule> it(GetWorld()); it; ++it) consider(*it);
	mBelow = best;
	mHangsBelow = bestHangs;
	UE_LOG(LogCargoTube, Log, TEXT("%s: found what it %s by position: %s"), *GetName(), bestHangs ? TEXT("hangs under") : TEXT("stands on"), *GetNameSafe(best));
}

bool ACargoTubeStationModule::Factory_PeekOutput_Implementation(const UFGFactoryConnectionComponent* connection, TArray<FInventoryItem>& out_items, TSubclassOf<UFGItemDescriptor> type) const
{
	const ACargoTubeStation* station = GetStation();
	return station && station->PeekOutputLocked(out_items, type);
}

bool ACargoTubeStationModule::Factory_GrabOutput_Implementation(UFGFactoryConnectionComponent* connection, FInventoryItem& out_item, float& out_OffsetBeyond, TSubclassOf<UFGItemDescriptor> type)
{
	out_OffsetBeyond = 0.f;
	ACargoTubeStation* station = GetStation();
	return station && station->GrabOutputLocked(out_item, type);
}

ACargoTubeStation* ACargoTubeStationModule::GetStation() const
{
	const AActor* part = mBelow;
	for (int32 i = 0; i < MaxStackWalk && IsValid(part); ++i)
	{
		if (const ACargoTubeStation* station = Cast<ACargoTubeStation>(part)) return const_cast<ACargoTubeStation*>(station);
		const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(part);
		if (!module || module == this) return nullptr;
		part = module->mBelow;
	}
	return nullptr;
}

int32 ACargoTubeStationModule::GetStackIndex() const
{
	int32 index = 1;
	const AActor* part = mBelow;
	for (int32 i = 0; i < MaxStackWalk && IsValid(part); ++i, ++index)
	{
		if (Cast<ACargoTubeStation>(part)) return mHangsBelow ? -index : index;
		const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(part);
		if (!module || module == this) return 0;
		part = module->mBelow;
	}
	return 0;
}

AFGBuildable* ACargoTubeStationModule::FindTopOfStack(AActor* part)
{
	ACargoTubeStation* station = Cast<ACargoTubeStation>(part);
	if (!station)
		if (const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(part)) station = module->GetStation();
	if (!station) return nullptr;
	const TArray<ACargoTubeStationModule*> modules = station->GetModules();   // bottom first
	return modules.Num() && !modules.Last()->HangsBelow() ? static_cast<AFGBuildable*>(modules.Last()) : station;
}

AFGBuildable* ACargoTubeStationModule::FindBottomOfStack(AActor* part)
{
	ACargoTubeStation* station = Cast<ACargoTubeStation>(part);
	if (!station)
		if (const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(part)) station = module->GetStation();
	if (!station) return nullptr;
	const TArray<ACargoTubeStationModule*> modules = station->GetModules();   // bottom first
	return modules.Num() && modules[0]->HangsBelow() ? static_cast<AFGBuildable*>(modules[0]) : station;
}

void ACargoTubeStationModule::GetChildDismantleActors_Implementation(TArray<AActor*>& out_ChildDismantleActors) const
{
	Super::GetChildDismantleActors_Implementation(out_ChildDismantleActors);
	ACargoTubeStation* station = GetStation();
	if (!station) return;
	// Everything further from the station on our side: above us on top, below us underneath.
	const int32 mine = GetStackIndex();
	for (ACargoTubeStationModule* module : station->GetModules())
	{
		const int32 other = module->GetStackIndex();
		if (module != this && mine != 0 && (mine > 0 ? other > mine : other < mine)) out_ChildDismantleActors.AddUnique(module);
	}
}
