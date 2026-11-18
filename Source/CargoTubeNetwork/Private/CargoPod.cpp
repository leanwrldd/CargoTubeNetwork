#include "CargoPod.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStation.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "FGInventoryComponent.h"
#include "Net/UnrealNetwork.h"
#include "Resources/FGItemDescriptor.h"

namespace
{
	constexpr float IdleCheckSeconds = 2.f;

	const TCHAR* StateName(ECargoPodState s)
	{
		switch (s)
		{
		case ECargoPodState::IdleAtHome: return TEXT("idle");
		case ECargoPodState::ToSupplier: return TEXT("to supplier");
		case ECargoPodState::Loading: return TEXT("loading");
		case ECargoPodState::ToHome: return TEXT("to home");
		case ECargoPodState::Unloading: return TEXT("unloading");
		}
		return TEXT("?");
	}
}

ACargoPod::ACargoPod()
{
	mMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	mMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	mMesh->SetMobility(EComponentMobility::Movable);
	RootComponent = mMesh;

	LaneOffsetCm = CargoTube::LaneOffsetCm;
	SpeedCmPerSec = 2000.f;
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	SetReplicatingMovement(true);
	SetNetUpdateFrequency(30.f);
	bAlwaysRelevant = false;
	SetNetCullDistanceSquared(FMath::Square(300000.f));
}

void ACargoPod::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	if (mPodMesh) mMesh->SetStaticMesh(mPodMesh);
}

void ACargoPod::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACargoPod, mState);
	DOREPLIFETIME(ACargoPod, mCargoItem);
	DOREPLIFETIME(ACargoPod, mCargoCount);
}

void ACargoPod::InitHome(ACargoTubeStation* home)
{
	mHome = home;
	SetState(ECargoPodState::IdleAtHome);
	if (home && home->GetTube())
	{
		// Park in the lane on the station's side: pick the travel direction whose right-hand lane faces it.
		const float d = home->GetTubeDistance();
		FVector point, dir;
		home->GetTube()->GetPointAtDistance(d, point, dir);
		const FVector right = FVector::CrossProduct(FVector::UpVector, dir);
		const bool forward = FVector::DotProduct(right, home->GetActorLocation() - point) >= 0.f;
		PlaceAt({home->GetTube(), d, forward ? d + 1.f : d - 1.f}, d);
	}
}

void ACargoPod::SetState(ECargoPodState state)
{
	if (mState != state)
		UE_LOG(LogCargoTube, Log, TEXT("%s: %s -> %s (cargo %d %s)"), *GetName(), StateName(mState), StateName(state), mCargoCount,
			mCargoItem ? *mCargoItem->GetName() : TEXT("-"));
	mState = state;
	mTimer = 0.f;
}

void ACargoPod::Tick(float dt)
{
	Super::Tick(dt);
	if (!HasAuthority()) return;

	ACargoTubeStation* home = mHome.Get();
	if (!home)
	{
		Destroy();
		return;
	}

	switch (mState)
	{
	case ECargoPodState::IdleAtHome:
		mTimer += dt;
		if (mTimer >= IdleCheckSeconds)
		{
			mTimer = 0.f;
			TickIdle();
		}
		break;

	case ECargoPodState::ToSupplier:
		if (TickTravel(dt)) SetState(ECargoPodState::Loading);
		break;

	case ECargoPodState::Loading:
		mTimer += dt;
		if (mTimer >= LoadSeconds)
		{
			ACargoTubeStation* supplier = mSupplier.Get();
			UFGInventoryComponent* from = supplier ? supplier->GetStorageInventory() : nullptr;
			const TSubclassOf<UFGItemDescriptor> item = home->GetItem();
			if (from && item && supplier->GetItem() == item)
			{
				const int32 capacity = UFGItemDescriptor::GetStackSize(item);
				const int32 want = FMath::Min(capacity, FMath::Max(home->GetShortage(), 1));
				const int32 take = FMath::Min(want, from->GetNumItems(item));
				if (take > 0)
				{
					from->Remove(item, take);
					mCargoItem = item;
					mCargoCount = take;
				}
			}
			const float length = CargoTubeRouting::FindPath(mLegs.Num() ? mLegs.Last().Tube.Get() : nullptr,
				mLegs.Num() ? mLegs.Last().To : 0.f, home->GetTube(), home->GetTubeDistance(), &mLegs);
			if (length < 0.f)
			{
				AbortToHome(TEXT("no route home"));
				break;
			}
			mLegIndex = 0;
			mLegDistance = mLegs[0].From;
			SetState(ECargoPodState::ToHome);
		}
		break;

	case ECargoPodState::ToHome:
		if (TickTravel(dt)) SetState(ECargoPodState::Unloading);
		break;

	case ECargoPodState::Unloading:
		mTimer += dt;
		if (mTimer >= LoadSeconds)
		{
			UFGInventoryComponent* to = home->GetStorageInventory();
			if (to && mCargoItem && mCargoCount > 0)
				mCargoCount -= to->AddStack(FInventoryStack(mCargoCount, mCargoItem), true);
			if (mCargoCount <= 0)
			{
				mCargoCount = 0;
				mCargoItem = nullptr;
			}
			// Leftovers (station full or item changed) stay aboard and are offered again next cycle.
			SetState(ECargoPodState::IdleAtHome);
		}
		break;
	}
}

void ACargoPod::TickIdle()
{
	ACargoTubeStation* home = mHome.Get();
	if (mCargoCount > 0)
	{
		SetState(ECargoPodState::Unloading);
		return;
	}
	const int32 shortage = home->GetShortage();
	if (shortage <= 0 || !home->GetTube()) return;

	// Nearest Supply station with stock of our item, by route length along the tubes.
	ACargoTubeStation* best = nullptr;
	float bestLength = TNumericLimits<float>::Max();
	TArray<FCargoTubeLeg> bestLegs, legs;
	for (TActorIterator<ACargoTubeStation> it(GetWorld()); it; ++it)
	{
		ACargoTubeStation* s = *it;
		if (s == home || s->GetMode() != ECargoStationMode::Supply || s->GetItem() != home->GetItem() || s->GetStock() <= 0 || !s->GetTube())
			continue;
		const float length = CargoTubeRouting::FindPath(home->GetTube(), home->GetTubeDistance(), s->GetTube(), s->GetTubeDistance(), &legs);
		if (length >= 0.f && length < bestLength)
		{
			bestLength = length;
			best = s;
			bestLegs = legs;
		}
	}
	if (!best) return;

	UE_LOG(LogCargoTube, Log, TEXT("%s: %s short %d, fetching from %s (%.0f m away, %d legs)"), *GetName(), *home->GetName(),
		shortage, *best->GetName(), bestLength / 100.f, bestLegs.Num());
	mSupplier = best;
	mLegs = MoveTemp(bestLegs);
	mLegIndex = 0;
	mLegDistance = mLegs[0].From;
	SetState(ECargoPodState::ToSupplier);
}

bool ACargoPod::TickTravel(float dt)
{
	float step = SpeedCmPerSec * dt;
	while (mLegIndex < mLegs.Num())
	{
		const FCargoTubeLeg& leg = mLegs[mLegIndex];
		if (!leg.Tube.IsValid())
		{
			AbortToHome(TEXT("tube removed under the pod"));
			return false;
		}
		const float remaining = FMath::Abs(leg.To - mLegDistance);
		if (step < remaining)
		{
			mLegDistance += FMath::Sign(leg.To - leg.From) * step;
			PlaceAt(leg, mLegDistance);
			return false;
		}
		step -= remaining;
		PlaceAt(leg, leg.To);
		if (++mLegIndex < mLegs.Num()) mLegDistance = mLegs[mLegIndex].From;
	}
	return true;
}

void ACargoPod::PlaceAt(const FCargoTubeLeg& leg, float distance)
{
	ACargoTubeBuildable* tube = leg.Tube.Get();
	if (!tube) return;
	FVector location, direction;
	tube->GetPointAtDistance(distance, location, direction);
	if (leg.To < leg.From) direction = -direction;
	FVector right = FVector::CrossProduct(FVector::UpVector, direction).GetSafeNormal();
	if (right.IsNearlyZero()) right = FVector::RightVector;   // vertical run
	SetActorLocationAndRotation(location + right * LaneOffsetCm, direction.Rotation());
}

void ACargoPod::AbortToHome(const TCHAR* why)
{
	ACargoTubeStation* home = mHome.Get();
	UE_LOG(LogCargoTube, Warning, TEXT("%s: trip aborted (%s), returning to %s"), *GetName(), why, home ? *home->GetName() : TEXT("?"));
	mLegs.Reset();
	mLegIndex = 0;
	// No safe route back: snap home. Cargo stays aboard and is unloaded there.
	InitHome(home);
}
