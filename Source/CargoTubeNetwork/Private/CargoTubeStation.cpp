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

FVector ACargoTubeStation::Footprint() { return FVector(CargoTube::StationLengthCm, CargoTube::StationDepthCm, CargoTube::StationHeightCm); }
float ACargoTubeStation::SideOffsetCm() { return CargoTube::OuterDiameterCm * 0.5f + Footprint().Y * 0.5f + CargoTube::StationGapCm; }
FVector ACargoTubeStation::TubeAttachLocal() { return FVector(0.f, -SideOffsetCm(), CargoTube::OuterDiameterCm * 0.5f); }

ACargoTubeStation::ACargoTubeStation()
{
	mHologramClass = ACargoTubeStationHologram::StaticClass();
	mInventorySizeX = 6;
	mInventorySizeY = 4;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickInterval = 1.f;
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
	if (!HasAuthority()) return;
	mIdleOutputInventory->Resize(1);
	ResolveTube();
	ApplyMode();
}

void ACargoTubeStation::EndPlay(const EEndPlayReason::Type reason)
{
	if (mPod)
	{
		mPod->Destroy();
		mPod = nullptr;
	}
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

	if (mMode == ECargoStationMode::Request && !mPod && mTube.IsValid() && mPodClass)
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
	else if (mMode != ECargoStationMode::Request && mPod && mPod->IsIdleAtHome())
	{
		mPod->Destroy();
		mPod = nullptr;
	}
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
		if (!spline) continue;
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
			best ? *best->GetName() : TEXT("none"), bestAlong, best ? FMath::Sqrt(bestDistSq) : 0.f);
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
	UFGInventoryComponent* inventory = GetStorageInventory();
	if (!inventory) return;
	// Only the configured item may enter the station (also stops a supply belt feeding junk).
	for (int32 i = 0; i < inventory->GetSizeLinear(); ++i)
		inventory->SetAllowedItemOnIndex(i, mItem);

	// The output port reads straight from an inventory; give it an empty one unless requesting.
	TArray<UFGFactoryConnectionComponent*> connections;
	GetComponents<UFGFactoryConnectionComponent>(connections);
	for (UFGFactoryConnectionComponent* connection : connections)
		if (connection->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT)
			connection->SetInventory(mMode == ECargoStationMode::Request ? inventory : mIdleOutputInventory.Get());
}

void ACargoTubeStation::Factory_CollectInput_Implementation()
{
	// Factory tick (worker thread): only the vanilla storage collection, and only in Supply mode.
	if (mMode == ECargoStationMode::Supply && mItem)
		Super::Factory_CollectInput_Implementation();
}

int32 ACargoTubeStation::GetStock() const
{
	UFGInventoryComponent* inventory = const_cast<ACargoTubeStation*>(this)->GetStorageInventory();
	return inventory && mItem ? inventory->GetNumItems(mItem) : 0;
}

int32 ACargoTubeStation::GetShortage() const
{
	return mMode == ECargoStationMode::Request && mItem ? FMath::Max(0, mTarget - GetStock()) : 0;
}
