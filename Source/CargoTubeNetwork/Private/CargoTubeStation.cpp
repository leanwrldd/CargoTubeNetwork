#include "CargoTubeStation.h"

#include "CargoPod.h"
#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStationHologram.h"
#include "EngineUtils.h"
#include "FGFactoryConnectionComponent.h"
#include "FGInventoryComponent.h"
#include "Net/UnrealNetwork.h"
#include "Resources/FGItemDescriptor.h"

namespace
{
	/** Items pulled from each input belt per factory tick at most (a Mk.6 belt is under 20 items/s). */
	constexpr int32 MaxGrabsPerTick = 4;
}

FVector ACargoTubeStation::Footprint() { return FVector(CargoTube::StationLengthCm, CargoTube::StationDepthCm, CargoTube::StationHeightCm); }
float ACargoTubeStation::SideOffsetCm() { return CargoTube::OuterDiameterCm * 0.5f + Footprint().Y * 0.5f + CargoTube::StationGapCm; }
FVector ACargoTubeStation::TubeAttachLocal() { return FVector(0.f, -SideOffsetCm(), CargoTube::OuterDiameterCm * 0.5f); }

ACargoTubeStation::ACargoTubeStation()
{
	mHologramClass = ACargoTubeStationHologram::StaticClass();
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickInterval = 1.f;
	// Conveyor input is collected in Factory_Tick, like vanilla storage.
	mFactoryTickFunction.bCanEverTick = true;
	mInventory = CreateDefaultSubobject<UFGInventoryComponent>(TEXT("StationInventory"));
	mIdleOutputInventory = CreateDefaultSubobject<UFGInventoryComponent>(TEXT("IdleOutputInventory"));
}

void ACargoTubeStation::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACargoTubeStation, mMode);
	DOREPLIFETIME(ACargoTubeStation, mItem);
	DOREPLIFETIME(ACargoTubeStation, mTarget);
}

void ACargoTubeStation::BeginPlay()
{
	Super::BeginPlay();

	mInputs.Reset();
	mOutputs.Reset();
	TArray<UFGFactoryConnectionComponent*> connections;
	GetComponents<UFGFactoryConnectionComponent>(connections);
	for (UFGFactoryConnectionComponent* connection : connections)
	{
		if (!IsValid(connection)) continue;
		if (connection->GetDirection() == EFactoryConnectionDirection::FCD_INPUT) mInputs.Add(connection);
		else if (connection->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT) mOutputs.Add(connection);
	}

	if (!HasAuthority()) return;
	if (IsValid(mInventory) && mInventory->GetSizeLinear() != InventorySlots) mInventory->Resize(InventorySlots);
	if (IsValid(mIdleOutputInventory) && mIdleOutputInventory->GetSizeLinear() != 1) mIdleOutputInventory->Resize(1);
	ResolveTube();
	ApplyMode();
	UE_LOG(LogCargoTube, Log, TEXT("%s ready: %d input(s), %d output(s), inventory %s, mode %d"), *GetName(), mInputs.Num(),
		mOutputs.Num(), IsValid(mInventory) ? TEXT("ok") : TEXT("MISSING"), static_cast<int32>(mMode));
}

void ACargoTubeStation::EndPlay(const EEndPlayReason::Type reason)
{
	if (IsValid(mPod)) mPod->Destroy();
	mPod = nullptr;
	Super::EndPlay(reason);
}

void ACargoTubeStation::Tick(float dt)
{
	Super::Tick(dt);
	if (!HasAuthority()) return;

	// The tube may be built after the station or rebuilt under it: keep looking until linked.
	if (!mTube.IsValid() && FPlatformTime::Seconds() >= mNextResolveTime)
	{
		ResolveTube();
		mNextResolveTime = FPlatformTime::Seconds() + 5.0;
	}

	if (mMode == ECargoStationMode::Request && !IsValid(mPod) && mTube.IsValid() && mPodClass)
	{
		FActorSpawnParameters params;
		params.Owner = this;
		params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		mPod = GetWorld()->SpawnActor<ACargoPod>(mPodClass, GetActorTransform(), params);
		if (mPod)
		{
			mPod->InitHome(this);
			UE_LOG(LogCargoTube, Log, TEXT("%s spawned pod %s"), *GetName(), *mPod->GetName());
		}
	}
	else if (mMode != ECargoStationMode::Request && IsValid(mPod) && mPod->IsIdleAtHome())
	{
		mPod->Destroy();
		mPod = nullptr;
	}
}

void ACargoTubeStation::Factory_Tick(float dt)
{
	Super::Factory_Tick(dt);
	// Factory tick runs on a worker thread, never alongside actor Tick (where pods move items),
	// so touching the inventory here is the same pattern vanilla storage uses.
	if (mMode != ECargoStationMode::Supply || !mItem || !IsValid(mInventory)) return;
	const FInventoryStack one(1, mItem);
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak : mInputs)
	{
		UFGFactoryConnectionComponent* input = weak.Get();
		if (!input || !input->IsConnected()) continue;
		for (int32 n = 0; n < MaxGrabsPerTick && mInventory->HasEnoughSpaceForStack(one); ++n)
		{
			FInventoryItem item;
			float offset = 0.f;
			// Only the configured item is taken; anything else stays on the belt and blocks it.
			if (!input->Factory_GrabOutput(item, offset, mItem)) break;
			mInventory->AddStack(FInventoryStack(1, item.GetItemClass()), false);
		}
	}
}

void ACargoTubeStation::GetDismantleInventoryReturns(TArray<FInventoryStack>& out_returns) const
{
	Super::GetDismantleInventoryReturns(out_returns);
	if (!IsValid(mInventory)) return;
	TArray<FInventoryStack> stacks;
	mInventory->GetInventoryStacks(stacks);
	out_returns.Append(stacks);
}

void ACargoTubeStation::ResolveTube()
{
	const FVector attach = GetActorTransform().TransformPosition(TubeAttachLocal());
	ACargoTubeBuildable* best = nullptr;
	float bestDistSq = FMath::Square(CargoTube::StationAttachToleranceCm);
	float bestAlong = 0.f;
	for (TActorIterator<ACargoTubeBuildable> it(GetWorld()); it; ++it)
	{
		USplineComponent* spline = it->GetSplineComponent();
		if (!IsValid(spline)) continue;
		const float key = spline->FindInputKeyClosestToWorldLocation(attach);
		const FVector onSpline = spline->GetLocationAtSplineInputKey(key, ESplineCoordinateSpace::World);
		const float distSq = FVector::DistSquared(onSpline, attach);
		if (distSq < bestDistSq)
		{
			bestDistSq = distSq;
			best = *it;
			bestAlong = spline->GetDistanceAlongSplineAtSplineInputKey(key);
		}
	}
	if (best != mTube.Get())
	{
		mTube = best;
		mTubeDistance = bestAlong;
		UE_LOG(LogCargoTube, Log, TEXT("%s linked to tube %s at %.0f cm (off by %.0f cm)"), *GetName(),
			best ? *best->GetName() : TEXT("none (no cargo tube beside it)"), bestAlong, best ? FMath::Sqrt(bestDistSq) : 0.f);
	}
}

void ACargoTubeStation::Configure(ECargoStationMode mode, TSubclassOf<UFGItemDescriptor> item, int32 target)
{
	if (!HasAuthority()) return;
	mMode = mode;
	mItem = item;
	mTarget = FMath::Max(0, target);
	ApplyMode();
	UE_LOG(LogCargoTube, Log, TEXT("%s configured: mode %d, item %s, target %d"), *GetName(), static_cast<int32>(mMode),
		mItem ? *mItem->GetName() : TEXT("none"), mTarget);
}

void ACargoTubeStation::ApplyMode()
{
	if (!IsValid(mInventory))
	{
		UE_LOG(LogCargoTube, Warning, TEXT("%s has no inventory; skipping mode setup"), *GetName());
		return;
	}
	// Only the configured item may enter the station.
	for (int32 i = 0; i < mInventory->GetSizeLinear(); ++i)
		mInventory->SetAllowedItemOnIndex(i, mItem);

	// The output port reads straight from an inventory; give it an empty one unless requesting.
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak : mOutputs)
		if (UFGFactoryConnectionComponent* output = weak.Get())
			output->SetInventory(mMode == ECargoStationMode::Request ? mInventory.Get() : mIdleOutputInventory.Get());
}

int32 ACargoTubeStation::GetStock() const
{
	return IsValid(mInventory) && mItem ? mInventory->GetNumItems(mItem) : 0;
}

int32 ACargoTubeStation::GetShortage() const
{
	return mMode == ECargoStationMode::Request && mItem ? FMath::Max(0, mTarget - GetStock()) : 0;
}
