#include "CargoPod.h"

#include "Camera/CameraComponent.h"
#include "CargoPassengerHud.h"
#include "CargoTubeRouting.h"
#include "FGCharacterPlayer.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeJunction.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStation.h"
#include "CargoTubeSound.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "FGActorRepresentationManager.h"
#include "FGMapCompassSettings.h"
#include "FGInventoryComponent.h"
#include "CargoTubeSettings.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "Resources/FGItemDescriptor.h"

namespace
{
	constexpr float IdleCheckSeconds = 2.f;
	/** Clients: how fast the drawn position catches up with the extrapolated server position (1/s). */
	constexpr float ClientCatchUpRate = 6.f;
	/** Clients: further off than this along the tube and the pod snaps instead of catching up. */
	constexpr float ClientSnapDistanceCm = 3000.f;

	/** Highlight colour: compass/map icon and the marker beam. */
	const FLinearColor HighlightColor(1.f, 0.42f, 0.f);
	// Base-game UI assets, loaded by path at runtime.
	const TCHAR* HighlightIconPath = TEXT("/Game/FactoryGame/Interface/UI/Assets/Map/MapCompass_Icon_pod.MapCompass_Icon_pod");
	const TCHAR* HighlightCompassMaterialPath = TEXT("/Game/FactoryGame/Interface/UI/Minimap/IconMaterials/MI_CompassIcon_Moving.MI_CompassIcon_Moving");

	/**
	 * Facing inside a station: along the station's own X (the way of `forward` closest to it), level. The tube's
	 * tangent at the dock is not enough: a station built on a curve or slope (allowed before placement required a
	 * straight tube) is level and square to the tube at one point only, so pods kept the tube's tilt in the bays.
	 */
	FQuat StationFacing(const AActor* station, const FVector& forward)
	{
		const FVector x = station->GetActorForwardVector();
		return FRotationMatrix::MakeFromXZ(FVector::DotProduct(forward, x) >= 0.f ? x : -x, station->GetActorUpVector()).ToQuat();
	}

	const TCHAR* StateName(ECargoPodState s)
	{
		switch (s)
		{
		case ECargoPodState::IdleAtHome: return TEXT("docked at home");
		case ECargoPodState::ToSupplier: return TEXT("to supplier");
		case ECargoPodState::Loading: return TEXT("loading");
		case ECargoPodState::ToHome: return TEXT("to home");
		case ECargoPodState::Unloading: return TEXT("unloading");
		case ECargoPodState::Docking: return TEXT("docking");
		case ECargoPodState::Undocking: return TEXT("undocking");
		case ECargoPodState::WaitingForDock: return TEXT("waiting for dock");
		case ECargoPodState::Parking: return TEXT("lift up to its bay");
		case ECargoPodState::Unparking: return TEXT("lift down to the dock");
		case ECargoPodState::PassengerBoarding: return TEXT("passenger boarding");
		case ECargoPodState::PassengerRide: return TEXT("passenger ride");
		case ECargoPodState::PassengerArrived: return TEXT("passenger arrived");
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
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	// Clients place the pod themselves from mNet (extrapolated along the spline), which stays smooth at
	// 300 km/h where 30 Hz replicated movement would step 2.8 m per update.
	SetReplicatingMovement(false);
	SetNetUpdateFrequency(20.f);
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
	DOREPLIFETIME(ACargoPod, mNet);
	DOREPLIFETIME(ACargoPod, mHighlighted);
	DOREPLIFETIME(ACargoPod, mPassengerTrip);
	DOREPLIFETIME(ACargoPod, mPassenger);
	DOREPLIFETIME(ACargoPod, mPassengerDestination);
	DOREPLIFETIME(ACargoPod, mPassengerEta);
	DOREPLIFETIME(ACargoPod, mPassengerProgress);
	DOREPLIFETIME(ACargoPod, mPassengerExit);
	DOREPLIFETIME(ACargoPod, mPassengerExitYaw);
}

void ACargoPod::EndPlay(const EEndPlayReason::Type reason)
{
	// A passenger pod going away with the pioneer still aboard (world shutting down, or a bug): never leave them hidden
	// and stuck. Server steps them out; every machine ends its local view of the ride.
	if (HasAuthority() && mPassenger && reason != EEndPlayReason::EndPlayInEditor && reason != EEndPlayReason::Quit)
	{
		const ACargoTubeStation* at = mPassengerDestination ? mPassengerDestination.Get() : mPassengerOrigin.Get();
		UnboardPassenger(at ? PassengerExitFor(at, mPassenger) : FTransform(FRotator(0.f, GetActorRotation().Yaw, 0.f), GetActorLocation()));
	}
	if (ACharacter* rider = mLocalRider.Get()) EndLocalRide(rider);
	FinishStepOut();   // no tick left to turn movement back on
	if (HasAuthority() && mHighlighted) RemoveAsRepresentation();
	if (mTravelLoopPlaying) CargoTubeSound::PlayOn(this, CargoTubeSound::TravelLoopStop);
	mTravelLoopPlaying = false;
	ReleaseDock();
	ReleaseJunction();
	if (HasAuthority())
		if (ACargoTubeStation* home = mHome.Get()) home->LeaveBayColumn(this);
	Super::EndPlay(reason);
}

void ACargoPod::RestoreCargo(const FInventoryStack& stack)
{
	if (!HasAuthority() || !stack.HasItems()) return;
	mCargoItem = stack.Item.GetItemClass();
	mCargoCount = stack.NumItems;
	UE_LOG(LogCargoTube, Log, TEXT("%s: restored %d %s from the save"), *GetName(), mCargoCount, *GetNameSafe(mCargoItem));
}

void ACargoPod::InitHome(ACargoTubeStation* home, int32 bay)
{
	ReleaseDock();
	ReleaseJunction();
	mHome = home;
	mBay = bay;
	mLegs.Reset();
	mLegIndex = 0;
	mSpeed = 0.f;
	mPlannedLoad = 0;
	if (!home) return;
	// Parked inside the station, square to it, facing whichever way along the tube it last faced.
	const FRotator rotation = StationFacing(home, GetActorForwardVector()).Rotator();
	// Only a pod whose bay is the dock itself (one pod, no modules) holds the dock while it waits.
	if (home->BayHoldsDock(mBay) && home->ClaimDock(this)) mDockStation = home;
	// Highlight is a world-wide toggle: a new pod joins it if the others are lit.
	if (!mHighlighted)
		for (TActorIterator<ACargoPod> it(GetWorld()); it; ++it)
			if (*it != this && it->IsHighlighted()) { SetHighlighted(true); break; }
	SetActorLocationAndRotation(home->GetBayLocation(mBay), rotation);
	SetState(ECargoPodState::IdleAtHome);
	UpdateNetMotion();
}

void ACargoPod::SetBay(int32 bay)
{
	if (bay == mBay) return;
	mBay = bay;
	ACargoTubeStation* home = mHome.Get();
	// Only a pod waiting in (or riding up to) its bay follows at once, so the whole column moves together. One
	// leaving or coming home is not in the column; a bay that is the dock needs the dock first (TickIdle).
	if (!home || bay == NoBay || (mState != ECargoPodState::IdleAtHome && mState != ECargoPodState::Parking) || home->BayHoldsDock(bay)) return;
	const FVector to = home->GetBayLocation(bay);
	if (!GetActorLocation().Equals(to, 5.f)) BeginLift(to, ECargoPodState::Parking, ECargoPodState::IdleAtHome);
}

bool ACargoPod::AddAsRepresentation()
{
	AFGActorRepresentationManager* manager = AFGActorRepresentationManager::Get(this);
	return manager && manager->CreateAndAddNewRepresentation(this);
}

bool ACargoPod::UpdateRepresentation()
{
	AFGActorRepresentationManager* manager = AFGActorRepresentationManager::Get(this);
	return manager && manager->UpdateRepresentationOfActor(this);
}

bool ACargoPod::RemoveAsRepresentation()
{
	AFGActorRepresentationManager* manager = AFGActorRepresentationManager::Get(this);
	return manager && manager->RemoveRepresentationOfActor(this);
}

UTexture2D* ACargoPod::GetActorRepresentationTexture()
{
	return LoadObject<UTexture2D>(nullptr, HighlightIconPath);
}

UMaterialInterface* ACargoPod::GetActorRepresentationCompassMaterial()
{
	return LoadObject<UMaterialInterface>(nullptr, HighlightCompassMaterialPath);
}

FText ACargoPod::GetActorRepresentationText()
{
	const ACargoTubeStation* home = mHome.Get();
	return FText::FromString(home ? FString::Printf(TEXT("Cargo Pod (%s)"), *home->GetStationName()) : TEXT("Cargo Pod"));
}

FLinearColor ACargoPod::GetActorRepresentationColor()
{
	return HighlightColor;
}

void ACargoPod::SetHighlighted(bool highlighted)
{
	if (!HasAuthority() || mHighlighted == highlighted) return;
	mHighlighted = highlighted;
	if (highlighted) AddAsRepresentation();
	else RemoveAsRepresentation();
	UpdateHighlightBeam();   // listen server / single player: no OnRep on the authority
}

int32 ACargoPod::SetAllHighlighted(UWorld* world, bool highlighted)
{
	int32 count = 0;
	for (TActorIterator<ACargoPod> it(world); it; ++it)
	{
		it->SetHighlighted(highlighted);
		++count;
	}
	return count;
}

void ACargoPod::OnRep_Highlighted()
{
	UpdateHighlightBeam();
}

void ACargoPod::UpdateHighlightBeam()
{
	if (IsNetMode(NM_DedicatedServer)) return;
	if (!mHighlighted)
	{
		if (mBeamMesh) mBeamMesh->DestroyComponent();
		if (mBeamFX) mBeamFX->DestroyComponent();
		mBeamMesh = nullptr;
		mBeamFX = nullptr;
		return;
	}
	if (mBeamMesh || mBeamFX) return;

	// Same assets the game uses for a highlighted map marker. Kept upright while the pod banks and turns.
	const UFGMapCompassSettings* settings = UFGMapCompassSettings::Get();
	if (UStaticMesh* mesh = settings ? settings->GetHighlightedMarkerMesh() : nullptr)
	{
		mBeamMesh = NewObject<UStaticMeshComponent>(this, TEXT("HighlightBeam"));
		mBeamMesh->SetStaticMesh(mesh);
		mBeamMesh->SetMobility(EComponentMobility::Movable);
		mBeamMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		mBeamMesh->SetCastShadow(false);
		mBeamMesh->SetUsingAbsoluteRotation(true);
		mBeamMesh->SetUsingAbsoluteScale(true);
		mBeamMesh->SetWorldRotation(FRotator::ZeroRotator);
		mBeamMesh->SetWorldScale3D(settings->mHighlightMarkerMeshScale.IsNearlyZero() ? FVector::OneVector : settings->mHighlightMarkerMeshScale);
		if (UMaterialInterface* material = settings->GetHighlightedMarkerMaterial())
		{
			UMaterialInstanceDynamic* mid = UMaterialInstanceDynamic::Create(material, mBeamMesh);
			mid->SetVectorParameterValue(TEXT("Color"), HighlightColor);
			mBeamMesh->SetMaterial(0, mid);
		}
		mBeamMesh->SetupAttachment(RootComponent);
		mBeamMesh->RegisterComponent();
	}
	if (UNiagaraSystem* fx = settings ? settings->GetHighlightedMarkerNiagaraSystem() : nullptr)
	{
		mBeamFX = UNiagaraFunctionLibrary::SpawnSystemAttached(fx, RootComponent, NAME_None, FVector::ZeroVector, FRotator::ZeroRotator,
			EAttachLocation::KeepRelativeOffset, false);
		if (mBeamFX)
		{
			mBeamFX->SetUsingAbsoluteRotation(true);
			mBeamFX->SetWorldRotation(FRotator::ZeroRotator);
			mBeamFX->SetVariableLinearColor(TEXT("Color"), HighlightColor);
		}
	}
}

void ACargoPod::SetState(ECargoPodState state)
{
	if (mState != state)
		UE_LOG(LogCargoTube, Log, TEXT("%s: %s -> %s (cargo %d %s)"), *GetName(), StateName(mState), StateName(state), mCargoCount,
			mCargoItem ? *mCargoItem->GetName() : TEXT("-"));
	const ECargoPodState previous = mState;
	mState = state;
	mTimer = 0.f;
	if (state != ECargoPodState::Loading) mLoadedAtSupplier = false;   // left the supplier's dock, rested or aborted
	if (previous != state) PlayStateSound(previous, state);
}

void ACargoPod::OnRep_State(ECargoPodState previous)
{
	if (previous != mState) PlayStateSound(previous, mState);
}

void ACargoPod::PlayStateSound(ECargoPodState from, ECargoPodState to)
{
	switch (to)
	{
	case ECargoPodState::Undocking: CargoTubeSound::PlayOn(this, CargoTubeSound::HatchOpen); break;
	case ECargoPodState::Docking: CargoTubeSound::PlayOn(this, CargoTubeSound::Docking); break;
	case ECargoPodState::Loading: CargoTubeSound::PlayOn(this, CargoTubeSound::Load); break;
	case ECargoPodState::Unloading: CargoTubeSound::PlayOn(this, CargoTubeSound::Unload); break;
	default: break;
	}
	if (from == ECargoPodState::Undocking && IsRidingState(to))
	{
		CargoTubeSound::PlayOn(this, CargoTubeSound::HatchClose);
		CargoTubeSound::PlayOn(this, CargoTubeSound::Depart);   // launch whoosh as it starts to accelerate
	}
	if (from == ECargoPodState::Docking) CargoTubeSound::PlayOn(this, CargoTubeSound::HatchClose);

	// Travel loop while it rides the tube (started on departure, stopped when it stops for a dock or docks).
	const bool travelling = IsRidingState(to);
	if (travelling && !mTravelLoopPlaying)
	{
		CargoTubeSound::PlayOn(this, CargoTubeSound::TravelLoop);
		mTravelLoopPlaying = true;
	}
	else if (!travelling && mTravelLoopPlaying)
	{
		CargoTubeSound::PlayOn(this, CargoTubeSound::TravelLoopStop);
		mTravelLoopPlaying = false;
	}
}

void ACargoPod::Tick(float dt)
{
	Super::Tick(dt);
	if (mPassengerTrip)
	{
		UpdateLocalRider();   // polls too: the pawn may replicate after the pod
		TickRideCamera(dt);
		TickStepOut(dt);
	}
	if (!HasAuthority())
	{
		TickClient(dt);
		return;
	}
	if (mPassengerTrip)
	{
		TickPassenger(dt);
		UpdateNetMotion();
		return;
	}

	ACargoTubeStation* home = mHome.Get();
	if (!home)
	{
		Destroy();
		return;
	}

	// Rest after unloading counts down only once the pod sits parked in its bay, so the lift up into the bay does not
	// eat into it (it did, leaving ~1.5 s of a 3 s rest visible). Check for work the moment it ends.
	const bool resting = mState == ECargoPodState::IdleAtHome;
	const bool justRested = resting && mCooldownLeft > 0.f && mCooldownLeft <= dt;
	if (resting) mCooldownLeft = FMath::Max(0.f, mCooldownLeft - dt);

	switch (mState)
	{
	case ECargoPodState::IdleAtHome:
		mTimer += dt;
		if (mTimer >= IdleCheckSeconds || justRested)
		{
			mTimer = 0.f;
			TickIdle();
		}
		break;

	case ECargoPodState::ToSupplier:
		if (TickTravel(dt))
		{
			if (ACargoTubeStation* supplier = mSupplier.Get()) TryDock(supplier, ECargoPodState::Loading);
			else HeadHome();   // supplier dismantled on the way
		}
		break;

	case ECargoPodState::WaitingForDock:
	{
		ACargoTubeStation* target = mDockStation.Get();
		if (!target)
		{
			mDockStation = nullptr;
			HeadHome();
		}
		else if (target->ClaimDock(this))
		{
			BeginDock(target, mAfterDock);
		}
		break;
	}

	case ECargoPodState::Docking:
		if (TickDockMove(dt)) SetState(mAfterDock);
		break;

	case ECargoPodState::Parking:
		if (TickDockMove(dt))
		{
			if (!home->BayHoldsDock(mBay)) ReleaseDock();
			SetState(ECargoPodState::IdleAtHome);
		}
		break;

	case ECargoPodState::Unparking:
		if (TickDockMove(dt))
		{
			if (mAfterDock == ECargoPodState::Unloading) SetState(ECargoPodState::Unloading);
			else BeginUndock(mAfterDock);
		}
		break;

	case ECargoPodState::Undocking:
		if (TickDockMove(dt))
		{
			ReleaseDock();
			mLegIndex = 0;
			mLegDistance = mLegs.Num() ? mLegs[0].From : 0.f;
			mSpeed = 0.f;
			SetState(mAfterDock);
		}
		break;

	case ECargoPodState::Loading:
		// Loaded already: rest in the supplier's dock (user decision 2026-11-28: a rest at every stop), then head home.
		// A supplier dismantled meanwhile cuts the rest short.
		if (mLoadedAtSupplier)
		{
			mCooldownLeft = FMath::Max(0.f, mCooldownLeft - dt);
			if (mCooldownLeft <= 0.f || !mSupplier.IsValid())
			{
				mCooldownLeft = 0.f;
				mLoadedAtSupplier = false;
				ContinueTrip();
			}
			break;
		}
		// Instant (user decision 2026-11-23), followed by a rest in the dock. A supplier without power holds the pod
		// in its dock until power returns (a dismantled one falls through to load nothing).
		if (ACargoTubeStation* supplier = mSupplier.Get(); !supplier || supplier->RequestTransferPower())
		{
			// The supplier may have been dismantled while we sat in it: then nothing is loaded.
			UFGInventoryComponent* from = supplier ? supplier->GetStationInventory() : nullptr;
			const TSubclassOf<UFGItemDescriptor> item = home->GetItem();
			int32 take = 0;
			// A top-up only adds to cargo of the same item (the request may have changed on the way).
			if (from && item && supplier->GetMode() == ECargoStationMode::Supply && (mCargoCount <= 0 || mCargoItem == item))
			{
				const int32 capacity = UFGItemDescriptor::GetStackSize(item) * FCargoTubeSettings::Get(this).PodCapacityStacks;
				// What the station still lacks once the other pods' loads arrive (this pod's own plan not counted), less
				// what this pod picked up at earlier stops. The first stop takes at least 1, as before.
				const int32 stillShort = home->GetShortageFor(this) - FMath::Max(0, mCargoCount);
				const int32 want = FMath::Min(capacity - FMath::Max(0, mCargoCount), mCargoCount > 0 ? stillShort : FMath::Max(stillShort, 1));
				take = FMath::Clamp(from->GetNumItems(item), 0, FMath::Max(0, want));
				if (take > 0)
				{
					from->Remove(item, take);
					mCargoItem = item;
					mCargoCount = FMath::Max(0, mCargoCount) + take;
					supplier->RecordSentToPod(take);
				}
			}
			mPlannedLoad = 0;   // loaded: the cargo counts now, and this supplier's stock is no longer held for us
			// Rest only after an actual transfer; arriving to find nothing moves straight on.
			mCooldownLeft = supplier && take > 0 ? FCargoTubeSettings::Get(this).PodTransferSeconds : 0.f;
			if (mCooldownLeft > 0.f) mLoadedAtSupplier = true;
			else ContinueTrip();
		}
		break;

	case ECargoPodState::ToHome:
		if (TickTravel(dt)) TryDock(home, ECargoPodState::Unloading);
		break;

	case ECargoPodState::Unloading:
		// Instant; without power the pod holds the dock until power returns.
		if (home->RequestTransferPower())
		{
			UFGInventoryComponent* to = home->GetStationInventory();
			int32 delivered = 0;
			if (to && mCargoItem && mCargoCount > 0)
			{
				delivered = to->AddStack(FInventoryStack(mCargoCount, mCargoItem), true);
				mCargoCount -= delivered;
			}
			home->NotifyTripCompleted(this, delivered);
			mPlannedLoad = 0;
			if (mCargoCount <= 0)
			{
				mCargoCount = 0;
				mCargoItem = nullptr;
			}
			// Leftovers (station full or item changed) stay aboard and are offered again next cycle.
			// Rests before it may go out again (the old transfer time). Back up into the bottom bay, pushing the pods
			// above up one, freeing the dock for the next pod at once (unless the bay is the dock).
			mCooldownLeft = FCargoTubeSettings::Get(this).PodTransferSeconds;
			home->EnterBayColumn(this);
			if (home->BayHoldsDock(mBay)) SetState(ECargoPodState::IdleAtHome);
			else BeginLift(home->GetBayLocation(mBay), ECargoPodState::Parking, ECargoPodState::IdleAtHome);
		}
		break;
	}
	UpdateNetMotion();
}

void ACargoPod::TickIdle()
{
	ACargoTubeStation* home = mHome.Get();
	if (mBay == NoBay) home->EnterBayColumn(this);   // idle but not in the column (should not happen): take the bottom
	// Bays move when modules are added or removed (and bay 0 swaps between the dock and the station's ceiling):
	// ride the lift to where this pod's bay is now. A bay that is the dock needs the dock first.
	const FVector bay = home->GetBayLocation(mBay);
	// Also re-lifts in place a pod parked at a tilt (saved before pods squared up with the station).
	if (!GetActorLocation().Equals(bay, 5.f) || !GetActorQuat().Equals(StationFacing(home, GetActorForwardVector()), 0.001f))
	{
		if (home->BayHoldsDock(mBay) && !ClaimHomeDock()) return;
		BeginLift(bay, ECargoPodState::Parking, ECargoPodState::IdleAtHome);
		return;
	}
	// Resting pods stay put. The pod nearest the dock goes first, but a rested pod may go past resting ones between it
	// and the dock (user decision 2026-11-23: the newest pod always lands next to the dock and would block the rest).
	// The pods further out drop down a bay each time one leaves.
	if (IsCoolingDown() || !home->CanLeaveBayColumn(this)) return;
	if (mCargoCount > 0)
	{
		if (ClaimHomeDock())
		{
			home->LeaveBayColumn(this);
			LeaveBayThen(ECargoPodState::Unloading);
		}
		return;
	}
	// A module went away and the station owns too many pods: stay docked so UpdatePods (1 Hz) can retire one. Without
	// this a pod back from a trip, already rested, leaves again before the cull sees it idle, and the surplus never goes.
	if (home->HasSurplusPods()) return;
	// Counting what the other pods carry or are already fetching, so several pods never chase one shortage.
	const int32 shortage = home->GetShortageFor(this);
	const TSubclassOf<UFGItemDescriptor> item = home->GetItem();
	if (shortage <= 0 || !item || !home->GetTube()) return;

	// The linked supplier, else the Supply station bringing the most items per second of round trip, counting only
	// stock no other pod is already on its way for (ACargoTubeStation::ChooseSupplier).
	TArray<FCargoTubeLeg> bestLegs;
	float bestLength = -1.f;
	ACargoTubeStation* best = home->ChooseSupplier(/*mustHoldItem*/ true, &bestLegs, &bestLength, this);
	if (!best || bestLegs.IsEmpty()) return;
	// One pod through the hatch at a time: if another pod is using it, try again at the next check.
	if (!ClaimHomeDock()) return;

	const int32 capacity = UFGItemDescriptor::GetStackSize(item) * FCargoTubeSettings::Get(this).PodCapacityStacks;
	// Plan (and hold at the supplier) only what it can spare: the rest of the shortage stays open for another pod to
	// fetch elsewhere at the same time, or for this one to top up on the way back.
	const int32 spare = FMath::Max(1, best->GetStockOf(item) - best->GetReservedStock(item, this));
	const int32 planned = FMath::Min3(capacity, shortage, spare);
	UE_LOG(LogCargoTube, Log, TEXT("%s (bay %d): %s short %d, fetching %d from %s (%d spare there, %.0f m away, %d legs)"), *GetName(), mBay,
		*home->GetName(), shortage, planned, *best->GetName(), spare, bestLength / 100.f, bestLegs.Num());
	UE_LOG(LogCargoTube, Log, TEXT("%s route: %s"), *GetName(), *CargoTubeRouting::DescribeLegs(bestLegs));
	ReleaseJunction();
	mSupplier = best;
	mLegs = MoveTemp(bestLegs);
	mPlannedLoad = planned;
	mSupplierStops = 1;
	home->NotifyTripStarted(this);
	home->LeaveBayColumn(this);   // the pods above drop down behind it
	LeaveBayThen(ECargoPodState::ToSupplier);
}

bool ACargoPod::ClaimHomeDock()
{
	ACargoTubeStation* home = mHome.Get();
	if (!home || !home->ClaimDock(this)) return false;
	mDockStation = home;
	return true;
}

void ACargoPod::LeaveBayThen(ECargoPodState after)
{
	ACargoTubeStation* home = mHome.Get();
	if (!home) return;
	if (!GetActorLocation().Equals(home->GetDockLocation(), 5.f))
	{
		BeginLift(home->GetDockLocation(), ECargoPodState::Unparking, after);
		return;
	}
	if (after == ECargoPodState::Unloading) SetState(ECargoPodState::Unloading);
	else BeginUndock(after);
}

void ACargoPod::BeginLift(const FVector& to, ECargoPodState state, ECargoPodState after)
{
	mAfterDock = after;
	mMoveFrom = GetActorLocation();
	mMoveMid = mMoveFrom;
	mMoveTo = to;
	mRotFrom = GetActorQuat();
	// Square with the station on the way (pods parked before docking turned them, see BeginDock).
	mRotTo = mHome.IsValid() ? StationFacing(mHome.Get(), GetActorForwardVector()) : mRotFrom;
	mMoveStraight = true;
	SetState(state);
}

void ACargoPod::HeadHome()
{
	ACargoTubeStation* home = mHome.Get();
	if (!home) return;
	mPlannedLoad = 0;   // loaded (the cargo counts now) or nothing to load
	ACargoTubeBuildable* fromTube = mLegs.Num() ? mLegs.Last().Tube.Get() : nullptr;
	const float fromDistance = mLegs.Num() ? mLegs.Last().To : 0.f;
	TArray<FCargoTubeLeg> legs;
	const float length = fromTube ? CargoTubeRouting::FindPath(fromTube, fromDistance, home->GetTube(), home->GetTubeDistance(), &legs) : -1.f;
	if (length < 0.f || legs.IsEmpty())
	{
		AbortToHome(TEXT("no route home"));
		return;
	}
	UE_LOG(LogCargoTube, Log, TEXT("%s heading home (%.0f m, %d legs): %s"), *GetName(), length / 100.f, legs.Num(),
		*CargoTubeRouting::DescribeLegs(legs));
	ReleaseJunction();
	mLegs = MoveTemp(legs);
	// Docked at the supplier (even one dismantled meanwhile): slide back out into the lane first.
	if (mState == ECargoPodState::Loading) BeginUndock(ECargoPodState::ToHome);
	else
	{
		ReleaseDock();
		mLegIndex = 0;
		mLegDistance = mLegs[0].From;
		SetState(ECargoPodState::ToHome);
	}
}

int32 ACargoPod::GetPendingPickupAt(const ACargoTubeStation* supplier, TSubclassOf<UFGItemDescriptor> item) const
{
	if (mPlannedLoad <= 0 || !supplier || mSupplier.Get() != supplier || mPassengerTrip) return 0;
	const ACargoTubeStation* home = mHome.Get();
	return home && home->GetItem() == item ? mPlannedLoad : 0;
}

void ACargoPod::ContinueTrip()
{
	ACargoTubeStation* home = mHome.Get();
	if (!home) return;
	const TSubclassOf<UFGItemDescriptor> item = home->GetItem();
	// Top-ups: automatic requesters only (a link means that station alone), while the pod has room, the station still
	// needs more than the pod carries, and stops are left.
	if (item && mSupplierStops < CargoTube::PodMaxSupplierStops && !home->GetLinkedSupplier()
		&& home->GetMode() == ECargoStationMode::Request && (mCargoCount <= 0 || mCargoItem == item) && mLegs.Num())
	{
		const int32 capacity = UFGItemDescriptor::GetStackSize(item) * FCargoTubeSettings::Get(this).PodCapacityStacks;
		const int32 want = FMath::Min(capacity - FMath::Max(0, mCargoCount), home->GetShortageFor(this) - FMath::Max(0, mCargoCount));
		ACargoTubeStation* current = mSupplier.Get();
		TArray<FCargoTubeLeg> legs;
		ACargoTubeStation* next = want > 0
			? home->ChooseTopUpSupplier(mLegs.Last().Tube.Get(), mLegs.Last().To, current, want, this, legs)
			: nullptr;
		if (next && legs.Num())
		{
			const int32 spare = FMath::Max(1, next->GetStockOf(item) - next->GetReservedStock(item, this));
			UE_LOG(LogCargoTube, Log, TEXT("%s: carrying %d, %s still short %d, topping up %d at %s (stop %d)"), *GetName(), mCargoCount,
				*home->GetName(), want, FMath::Min(want, spare), *next->GetName(), mSupplierStops + 1);
			UE_LOG(LogCargoTube, Log, TEXT("%s route: %s"), *GetName(), *CargoTubeRouting::DescribeLegs(legs));
			ReleaseJunction();
			mSupplier = next;
			mLegs = MoveTemp(legs);
			mPlannedLoad = FMath::Min(want, spare);
			++mSupplierStops;
			// Docked at the last supplier: slide out into the lane first (as HeadHome).
			if (mState == ECargoPodState::Loading) BeginUndock(ECargoPodState::ToSupplier);
			else
			{
				ReleaseDock();
				mLegIndex = 0;
				mLegDistance = mLegs[0].From;
				SetState(ECargoPodState::ToSupplier);
			}
			return;
		}
	}
	HeadHome();
}

void ACargoPod::TryDock(ACargoTubeStation* station, ECargoPodState after)
{
	mAfterDock = after;
	mDockStation = station;
	mSpeed = 0.f;
	if (station->ClaimDock(this)) BeginDock(station, after);
	else SetState(ECargoPodState::WaitingForDock);   // retried every tick; first come first served
}

void ACargoPod::BeginDock(ACargoTubeStation* station, ECargoPodState after)
{
	mDockStation = station;
	mAfterDock = after;
	mMoveFrom = GetActorLocation();
	mMoveTo = station->GetDockLocation();
	// Turns from the tube's tangent to square with the station while it slides in (a no-op on a straight tube);
	// lifts into the module bays keep this. Undocking turns back to the tube's pose.
	mRotFrom = GetActorQuat();
	mRotTo = StationFacing(station, GetActorForwardVector());
	// The hatch is centred on the tube axis, between the two tiers: first ease from the tier to axis height
	// in the lane, then slide sideways in.
	const float tier = FMath::Lerp(CargoTube::PodTierOffsetCm, -CargoTube::PodTierOffsetCm, FMath::SmoothStep(0.f, 1.f, mTierProgress));
	mMoveMid = mMoveFrom - GetActorUpVector() * tier;
	mMoveVerticalFirst = true;
	mMoveStraight = false;
	SetState(ECargoPodState::Docking);
}

void ACargoPod::BeginUndock(ECargoPodState after)
{
	mAfterDock = after;
	mMoveFrom = GetActorLocation();
	mRotFrom = GetActorQuat();
	FVector lane = mMoveFrom;
	FRotator rotation = GetActorRotation();
	// Out into the top tier: a departing pod starts slow. The hatch is centred on the tube axis, so the
	// move eases up from hatch height to the tier while it slides out.
	mTierProgress = 0.f;
	mBottomTier = false;
	mTierHeadingBottom = false;
	mOvertakeTier = -1;
	if (mLegs.Num()) PoseAt(mLegs[0], mLegs[0].From, 0.f, lane, rotation);
	mMoveTo = lane;
	mRotTo = rotation.Quaternion();
	// Slide out at axis (hatch) height, then ease up into the top tier.
	mMoveMid = lane - mRotTo.GetUpVector() * CargoTube::PodTierOffsetCm;
	mMoveVerticalFirst = false;
	mMoveStraight = false;
	SetState(ECargoPodState::Undocking);
}

bool ACargoPod::TickDockMove(float dt)
{
	mTimer += dt;
	const float alpha = FMath::Clamp(mTimer / FCargoTubeSettings::Get(this).PodDockSeconds, 0.f, 1.f);
	if (mMoveStraight)
	{
		const float eased = FMath::InterpEaseInOut(0.f, 1.f, alpha, 2.f);
		SetActorLocationAndRotation(FMath::Lerp(mMoveFrom, mMoveTo, eased), FQuat::Slerp(mRotFrom, mRotTo, eased));
		return alpha >= 1.f;
	}
	// Two eased legs: the vertical one takes VerticalShare of the time.
	constexpr float VerticalShare = 0.4f;
	const float split = mMoveVerticalFirst ? VerticalShare : 1.f - VerticalShare;
	const bool first = alpha < split;
	const float sub = first ? alpha / split : (alpha - split) / (1.f - split);
	const float eased = FMath::InterpEaseInOut(0.f, 1.f, sub, 2.f);
	const FVector location = first ? FMath::Lerp(mMoveFrom, mMoveMid, eased) : FMath::Lerp(mMoveMid, mMoveTo, eased);
	SetActorLocationAndRotation(location, FQuat::Slerp(mRotFrom, mRotTo, FMath::InterpEaseInOut(0.f, 1.f, alpha, 2.f)));
	return alpha >= 1.f;
}

void ACargoPod::ReleaseDock()
{
	if (ACargoTubeStation* station = mDockStation.Get()) station->ReleaseDock(this);
	mDockStation = nullptr;
}

namespace
{
	/** Same rule as ACargoPod::CruiseLimit, for any route position: top speed everywhere, bends included. */
	float CruiseLimitOn(const FCargoTubeSettings& settings, const TArray<FCargoTubeLeg>&, int32, float)
	{
		return settings.PodMaxSpeedCmPerSec;
	}
}

float ACargoPod::GetSpeedScale() const { return mPassengerTrip ? CargoTube::PassengerSpeedScale : 1.f; }
float ACargoPod::GetMaxSpeed() const { return FCargoTubeSettings::Get(this).PodMaxSpeedCmPerSec * GetSpeedScale(); }
float ACargoPod::GetAccel() const { return FCargoTubeSettings::Get(this).PodAccelCmPerSec2 * GetSpeedScale(); }
float ACargoPod::GetDecel() const { return FCargoTubeSettings::Get(this).PodDecelCmPerSec2 * GetSpeedScale(); }

float ACargoPod::EstimateTravelSeconds(const UObject* worldContext, const TArray<FCargoTubeLeg>& legs, float speedScale)
{
	if (legs.IsEmpty()) return 0.f;
	FCargoTubeSettings settings = FCargoTubeSettings::Get(worldContext);
	settings.PodMaxSpeedCmPerSec *= speedScale;
	settings.PodAccelCmPerSec2 *= speedScale;
	settings.PodDecelCmPerSec2 *= speedScale;
	constexpr float Dt = 0.1f;
	constexpr int32 MaxSteps = 200000;   // 5.5 hours of travel; a broken route never loops forever
	int32 index = 0;
	float distance = legs[0].From;
	float speed = 0.f;
	float seconds = 0.f;
	for (int32 step = 0; step < MaxSteps && index < legs.Num(); ++step)
	{
		float remaining = FMath::Abs(legs[index].To - distance);
		for (int32 i = index + 1; i < legs.Num(); ++i) remaining += FMath::Abs(legs[i].To - legs[i].From);
		const float target = FMath::Min(CruiseLimitOn(settings, legs, index, distance), FMath::Sqrt(2.f * settings.PodDecelCmPerSec2 * remaining));
		speed = speed < target ? FMath::Min(target, speed + settings.PodAccelCmPerSec2 * Dt) : FMath::Max(target, speed - settings.PodDecelCmPerSec2 * Dt);
		speed = FMath::Max(speed, CargoTube::PodMinSpeedCmPerSec);
		float move = speed * Dt;
		seconds += Dt;
		while (index < legs.Num())
		{
			const float legLeft = FMath::Abs(legs[index].To - distance);
			if (move < legLeft)
			{
				distance += FMath::Sign(legs[index].To - legs[index].From) * move;
				break;
			}
			move -= legLeft;
			if (++index < legs.Num()) distance = legs[index].From;
		}
	}
	return seconds;
}

float ACargoPod::RemainingRouteDistance() const
{
	if (mLegIndex >= mLegs.Num()) return 0.f;
	float remaining = FMath::Abs(mLegs[mLegIndex].To - mLegDistance);
	for (int32 i = mLegIndex + 1; i < mLegs.Num(); ++i) remaining += FMath::Abs(mLegs[i].To - mLegs[i].From);
	return remaining;
}

bool ACargoPod::RoutePoint(float ahead, FVector& out) const
{
	float distance = mLegDistance;
	for (int32 i = mLegIndex; i < mLegs.Num(); ++i)
	{
		const FCargoTubeLeg& leg = mLegs[i];
		const float start = i == mLegIndex ? distance : leg.From;
		const float left = FMath::Abs(leg.To - start);
		if (ahead <= left)
		{
			FVector dir;
			return LegPoint(leg, start + FMath::Sign(leg.To - leg.From) * ahead, out, dir);
		}
		ahead -= left;
	}
	return false;
}

bool ACargoPod::GetLanePosition(const ACargoTubeBuildable*& outTube, float& outDistance, int8& outDirection, bool& outBottomTier) const
{
	if ((!IsRidingState(mState) && mState != ECargoPodState::WaitingForDock)
		|| !mLegs.IsValidIndex(mLegIndex) || !mLegs[mLegIndex].Tube.IsValid())
		return false;
	const FCargoTubeLeg& leg = mLegs[mLegIndex];
	outTube = leg.Tube.Get();
	outDistance = mLegDistance;
	outDirection = leg.To >= leg.From ? 1 : -1;
	outBottomTier = mBottomTier;
	return true;
}

namespace
{
	/**
	 * Server: which pods ride each tube, rebuilt once per frame by the first pod that asks (one pass over all pods). A
	 * pod then only looks at the pods on its own tube, instead of every pod in the world (was O(pods^2) per tick).
	 * Membership can lag one frame for a pod that changed tube earlier in the same frame; positions are read live.
	 */
	struct FLaneIndex
	{
		TWeakObjectPtr<UWorld> World;
		uint64 Frame = MAX_uint64;
		TMap<const ACargoTubeBuildable*, TArray<TWeakObjectPtr<const ACargoPod>>> ByTube;
	};
	FLaneIndex GLaneIndex;

	/** Height of a pod's centre above the tube axis for a tier progress, as PoseAt draws it. */
	float TierHeight(float progress)
	{
		return FMath::Lerp(CargoTube::PodTierOffsetCm, -CargoTube::PodTierOffsetCm, FMath::SmoothStep(0.f, 1.f, progress));
	}

	/** Two pods in one lane share space when their drawn heights are closer than a pod is tall (plus a hair). */
	bool TiersOverlap(float progressA, float progressB)
	{
		return FMath::Abs(TierHeight(progressA) - TierHeight(progressB)) < CargoTube::PodDiameterCm + 20.f;
	}
}

void ACargoPod::ForEachPodOnTube(UWorld* world, const ACargoTubeBuildable* tube, TFunctionRef<void(const ACargoPod*, float, int8, bool)> visit)
{
	if (!world || !tube) return;
	if (GLaneIndex.World.Get() != world || GLaneIndex.Frame != GFrameCounter)
	{
		GLaneIndex.World = world;
		GLaneIndex.Frame = GFrameCounter;
		GLaneIndex.ByTube.Reset();
		for (TActorIterator<ACargoPod> it(world); it; ++it)
		{
			const ACargoTubeBuildable* on = nullptr;
			float distance = 0.f;
			int8 direction = 1;
			bool bottom = false;
			if (it->GetLanePosition(on, distance, direction, bottom)) GLaneIndex.ByTube.FindOrAdd(on).Add(*it);
		}
	}
	const TArray<TWeakObjectPtr<const ACargoPod>>* pods = GLaneIndex.ByTube.Find(tube);
	if (!pods) return;
	for (const TWeakObjectPtr<const ACargoPod>& weak : *pods)
	{
		const ACargoPod* pod = weak.Get();
		const ACargoTubeBuildable* on = nullptr;
		float distance = 0.f;
		int8 direction = 1;
		bool bottom = false;
		if (pod && pod->GetLanePosition(on, distance, direction, bottom) && on == tube) visit(pod, distance, direction, bottom);
	}
}

float ACargoPod::FollowLimit(bool& outBlocked) const
{
	outBlocked = false;
	const ACargoTubeBuildable* myTube = nullptr;
	float myDistance = 0.f;
	int8 myDirection = 1;
	bool myBottom = false;
	if (!GetLanePosition(myTube, myDistance, myDirection, myBottom)) return TNumericLimits<float>::Max();
	// Same tube only: the nearest pods ahead in this lane whose drawn height overlaps ours set how fast we may close in.
	// Measured on the drawn heights, not the tier flags: a pod that has just started to climb (or descend) still fills
	// the tier it is leaving, so a cruising pod never runs through it (was purely visual, but visible).
	const float decel = GetDecel();
	float limit = TNumericLimits<float>::Max();
	ForEachPodOnTube(GetWorld(), myTube, [&](const ACargoPod* other, float distance, int8 direction, bool bottom)
	{
		if (other == this || direction != myDirection || !TiersOverlap(mTierProgress, other->mTierProgress)) return;
		const float ahead = (distance - myDistance) * myDirection;
		if (ahead <= 0.f) return;
		const float gap = ahead - CargoTube::PodLengthCm - CargoTube::PodFollowGapCm;
		if (gap <= 0.f)
		{
			outBlocked = outBlocked || other->mSpeed <= mSpeed;
			limit = FMath::Min(limit, other->mSpeed);
			return;
		}
		limit = FMath::Min(limit, FMath::Sqrt(FMath::Square(other->mSpeed) + 2.f * decel * gap));
	});
	return limit;
}

ACargoPod::FTierScan ACargoPod::ScanTier(float tierProgress, float desiredSpeed) const
{
	FTierScan scan;
	const ACargoTubeBuildable* myTube = nullptr;
	float myDistance = 0.f;
	int8 myDirection = 1;
	bool myBottom = false;
	if (!GetLanePosition(myTube, myDistance, myDirection, myBottom)) return scan;
	const float side = CargoTube::PodLengthCm + CargoTube::PodFollowGapCm;   // centre to centre, nearer than this is beside us
	ForEachPodOnTube(GetWorld(), myTube, [&](const ACargoPod* other, float distance, int8 direction, bool)
	{
		if (other == this || direction != myDirection || !TiersOverlap(tierProgress, other->mTierProgress)) return;
		const float ahead = (distance - myDistance) * myDirection;
		if (FMath::Abs(ahead) < side) scan.SideClear = false;
		if (ahead > 0.f)
		{
			// Only a pod slower than we want to go is in the way; a faster one pulls away.
			if (other->mSpeed >= desiredSpeed * 0.98f) return;
			const float gap = ahead - CargoTube::PodLengthCm;
			if (gap < scan.AheadGap)
			{
				scan.AheadGap = gap;
				scan.AheadSpeed = other->mSpeed;
			}
			return;
		}
		// Behind: one closing on us (another pioneer) needs its braking distance on top of the following gap.
		const float closing = other->mSpeed > mSpeed
			? (FMath::Square(other->mSpeed) - FMath::Square(mSpeed)) / (2.f * other->GetDecel()) : 0.f;
		if (-ahead < side + closing) scan.SideClear = false;
	});
	return scan;
}

void ACargoPod::UpdateOvertake(float desiredSpeed)
{
	if (!mPassengerTrip)
	{
		mOvertakeTier = -1;
		return;
	}
	// Tiers are only tracked on tubes (a junction's conflict table ignores them): decide again on the exit tube.
	const ACargoTubeBuildable* onTube = nullptr;
	float onDistance = 0.f;
	int8 onDirection = 1;
	bool onBottom = false;
	if (!GetLanePosition(onTube, onDistance, onDirection, onBottom)) return;
	// The speed rule moved to the tier we are passing in: nothing left to undo.
	if (mOvertakeTier >= 0 && (mOvertakeTier == 1) == mBottomTier) mOvertakeTier = -1;
	// Decided from the tier we are really in (a switch the speed rule wants may be held back, TickTravel).
	const bool bottom = mTierHeadingBottom;
	const float here = bottom ? 1.f : 0.f;
	// Mid-switch: finish it first, so the pod never dithers between tiers.
	if (mTierProgress != here) return;
	// A slow pod this close ahead is worth passing: just before we would have to start braking for it, plus the switch.
	const float decel = GetDecel();
	auto passReach = [&](float speedAhead)
	{
		return CargoTube::PodFollowGapCm + FMath::Max(0.f, FMath::Square(desiredSpeed) - FMath::Square(speedAhead)) / (2.f * decel)
			+ CargoTube::PodTierTransitionCm + CargoTube::PodOvertakeMarginCm;
	};
	const FTierScan there = ScanTier(1.f - here, desiredSpeed);
	if (mOvertakeTier >= 0)
	{
		// Passing: back to the speed rule's tier once it is clear beside and behind us and nothing slow is close ahead.
		if (there.SideClear && there.AheadGap > passReach(there.AheadSpeed))
		{
			mOvertakeTier = -1;
			UE_LOG(LogCargoTube, Verbose, TEXT("%s: overtake done, back to the %s tier"), *GetName(), mBottomTier ? TEXT("bottom") : TEXT("top"));
		}
		return;
	}
	const FTierScan ahead = ScanTier(here, desiredSpeed);
	if (ahead.AheadGap > passReach(ahead.AheadSpeed)) return;
	// Only into a tier that is clear beside and behind us, and only if it gets us further than staying put.
	if (!there.SideClear || there.AheadGap <= ahead.AheadGap + CargoTube::PodLengthCm + CargoTube::PodFollowGapCm) return;
	mOvertakeTier = bottom ? 0 : 1;
	UE_LOG(LogCargoTube, Verbose, TEXT("%s: overtaking a pod at %.0f km/h, %.0f m ahead, in the %s tier"), *GetName(),
		ahead.AheadSpeed * 0.036f, ahead.AheadGap / 100.f, bottom ? TEXT("top") : TEXT("bottom"));
}

bool ACargoPod::EnterJunction(const FCargoTubeLeg& leg)
{
	ACargoTubeJunction* junction = leg.Junction.Get();
	if (!junction) return true;   // gone: TickTravel aborts on the leg itself
	// One junction at a time: the one we are leaving is released before we may book the next.
	if (mHeldJunction.IsValid() && mHeldJunction.Get() != junction) ReleaseJunction();
	if (!junction->IsBookedBy(this)) junction->Book(this, leg.InPort, leg.OutPort, 0.f, mSpeed, !mBottomTier);
	mHeldJunction = junction;
	// The safety rule: no pod inside on a conflicting path short of its release point, and room on the exit tube.
	const bool exitRoom = junction->HasExitRoom(leg.InPort, leg.OutPort, mSpeed, GetDecel());
	if (!exitRoom || !junction->CanEnter(this, leg.InPort, leg.OutPort))
	{
		if (!mJunctionWaitLogged)
		{
			UE_LOG(LogCargoTube, Log, TEXT("%s: stopped at %s port %d (path %d->%d %s)"), *GetName(), *junction->GetName(), leg.InPort,
				leg.InPort, leg.OutPort, exitRoom ? TEXT("crosses a pod inside") : TEXT("exit tube full"));
			mJunctionWaitLogged = true;
		}
		return false;
	}
	if (mJunctionWaitLogged)
		UE_LOG(LogCargoTube, Log, TEXT("%s: %s clear, crossing %d -> %d"), *GetName(), *junction->GetName(), leg.InPort, leg.OutPort);
	mJunctionWaitLogged = false;
	junction->MarkInside(this, 0.f, mSpeed);
	return true;
}

void ACargoPod::ReleaseJunction()
{
	if (ACargoTubeJunction* junction = mHeldJunction.Get()) junction->Unbook(this);
	mHeldJunction = nullptr;
	mJunctionWaitLogged = false;
}

float ACargoPod::JunctionLimit()
{
	if (!mLegs.IsValidIndex(mLegIndex)) return TNumericLimits<float>::Max();
	const FCargoTubeLeg& current = mLegs[mLegIndex];
	const float decel = GetDecel();
	if (current.IsJunction())
	{
		// Inside: report progress so the junction knows when crossing paths may go. Pods never stop in a junction
		// (TickTravel keeps them creeping), but they keep their distance to the pod ahead on the exit tube.
		ACargoTubeJunction* junction = current.Junction.Get();
		if (!junction) return TNumericLimits<float>::Max();
		junction->MarkInside(this, mLegDistance, mSpeed);
		return junction->GetExitFollowLimit(current.OutPort, FMath::Abs(current.To - mLegDistance), decel);
	}
	float ahead = FMath::Abs(current.To - mLegDistance);   // to the entry of the next junction
	for (int32 i = mLegIndex + 1; i < mLegs.Num(); ++i)
	{
		const FCargoTubeLeg& leg = mLegs[i];
		if (!leg.IsJunction())
		{
			ahead += leg.Length();
			continue;
		}
		ACargoTubeJunction* junction = leg.Junction.Get();
		if (!junction) return TNumericLimits<float>::Max();
		// Book well ahead: within stopping distance, a margin, and JunctionBookingLookaheadSeconds of travel. Pods take
		// ~30 s to reach top speed, so a yield is only cheap when spread over a long approach.
		const float stopDistance = FMath::Square(mSpeed) / (2.f * decel);
		const float horizon = stopDistance + CargoTube::JunctionReserveMarginCm + mSpeed * CargoTube::JunctionBookingLookaheadSeconds;
		if (ahead > horizon && !junction->IsBookedBy(this)) return TNumericLimits<float>::Max();
		if (mHeldJunction.IsValid() && mHeldJunction.Get() != junction) ReleaseJunction();
		junction->Book(this, leg.InPort, leg.OutPort, ahead, mSpeed, !mBottomTier);
		mHeldJunction = junction;

		// Keep a following distance through the crossing to the pod ahead on the exit tube (smooth, like on a tube: no
		// braking to a stop for a pod that will long have moved on by the time we get there).
		const float follow = junction->GetExitFollowLimit(leg.OutPort, ahead + leg.Length(), decel);
		double delay = 0.0;
		const double planned = junction->GetPlannedEntry(this, &delay);
		if (planned >= TNumericLimits<double>::Max()) return FMath::Min(follow, FMath::Sqrt(2.f * decel * ahead));   // stop at the port
		// The slot is no later than we could get there anyway: no cap at all. (Capping at ahead / wait here held pods
		// still accelerating to their average speed, and cruising ones a hair under top speed, which put them in the
		// accelerating tier at every junction.)
		if (delay <= CargoTube::JunctionSlotToleranceSeconds) return follow;
		const double wait = planned - GetWorld()->GetTimeSeconds();
		if (wait <= 0.01) return follow;
		// Early for the slot. If holding our speed already gets us there no sooner, just stop accelerating for now: we
		// accelerate again once the full ramp would make us late, so we arrive on time with as much speed as possible.
		// Otherwise ease off to the speed that arrives just in time, rather than stopping.
		if (ahead / FMath::Max(mSpeed, CargoTube::PodMinSpeedCmPerSec) >= wait) return FMath::Min(follow, mSpeed);
		return FMath::Min(follow, FMath::Max(0.f, static_cast<float>(ahead / wait)));
	}
	return TNumericLimits<float>::Max();
}

float ACargoPod::CruiseLimit() const
{
	// User decision 2026-11-22: bends never slow a pod. Only the pod ahead and the stop at the end of the route do.
	return GetMaxSpeed();
}

bool ACargoPod::TickTravel(float dt)
{
	const float remaining = RemainingRouteDistance();
	const float cruise = CruiseLimit();
	// Stop exactly at the end (v^2 = 2 a d), or at the entry of a junction another pod holds.
	const float stopCap = FMath::Min(FMath::Sqrt(2.f * GetDecel() * remaining), JunctionLimit());
	bool blocked = false;
	const float follow = FollowLimit(blocked);
	const float target = FMath::Min3(cruise, stopCap, follow);
	mSpeed = mSpeed < target ? FMath::Min(target, mSpeed + GetAccel() * dt)
		: FMath::Max(target, mSpeed - GetDecel() * dt);
	if (blocked) mSpeed = 0.f;
	else mSpeed = FMath::Max(mSpeed, CargoTube::PodMinSpeedCmPerSec);   // creep the last centimetres instead of never arriving

	// Tier: bottom only at full line speed (PodMaxSpeedCmPerSec), top otherwise, with hysteresis. Measured against the
	// absolute max, not the current limit: a curve-limited pod at its bend speed is not cruising, and comparing to the
	// moving limit made pods bob between tiers on curved routes (seen in game 2026-11-22).
	const float full = GetMaxSpeed();
	if (!mBottomTier && mSpeed >= CargoTube::PodTierDownFraction * full && stopCap > full * 1.05f) mBottomTier = true;
	else if (mBottomTier && (mSpeed < CargoTube::PodTierUpFraction * full || stopCap < full)) mBottomTier = false;
	// Pioneer pods may ride the other tier for a while to pass a slower pod (UpdateOvertake).
	UpdateOvertake(FMath::Min(cruise, stopCap));
	const bool want = mOvertakeTier >= 0 ? mOvertakeTier == 1 : mBottomTier;
	if (want != mTierHeadingBottom)
	{
		// Starting a switch: only into a tier that is clear beside and behind us, else stay put and try again next tick
		// (following still works, it goes by drawn heights). Turning back mid-switch is always fine: we still fill the
		// tier we are leaving, so every pod behind in it is already keeping its distance to us.
		const bool settled = mTierProgress == (mTierHeadingBottom ? 1.f : 0.f);
		if (!settled || ScanTier(want ? 1.f : 0.f, 0.f).SideClear) mTierHeadingBottom = want;
	}

	float step = mSpeed * dt;
	// Ease between tiers over PodTierTransitionCm of travel (a function of distance, not time).
	mTierProgress = FMath::Clamp(mTierProgress + (mTierHeadingBottom ? 1.f : -1.f) * step / CargoTube::PodTierTransitionCm, 0.f, 1.f);
	while (mLegIndex < mLegs.Num())
	{
		const FCargoTubeLeg& leg = mLegs[mLegIndex];
		if (leg.IsJunction() ? !leg.Junction.IsValid() : !leg.Tube.IsValid())
		{
			AbortToHome(leg.IsJunction() ? TEXT("junction removed under the pod") : TEXT("tube removed under the pod"));
			return false;
		}
		const float legRemaining = FMath::Abs(leg.To - mLegDistance);
		if (step < legRemaining)
		{
			mLegDistance += FMath::Sign(leg.To - leg.From) * step;
			PlaceAt(leg, mLegDistance, mTierProgress);
			return false;
		}
		step -= legRemaining;
		PlaceAt(leg, leg.To, mTierProgress);
		mLegDistance = leg.To;
		if (leg.IsJunction()) ReleaseJunction();   // out through the far port
		// Never into a junction another pod holds: wait at its entry, retried every tick.
		if (mLegs.IsValidIndex(mLegIndex + 1) && mLegs[mLegIndex + 1].IsJunction() && !EnterJunction(mLegs[mLegIndex + 1]))
		{
			mSpeed = 0.f;
			return false;
		}
		if (++mLegIndex < mLegs.Num()) mLegDistance = mLegs[mLegIndex].From;
	}
	// Arrived. Keep the index on the last leg so HeadHome/RemainingRouteDistance see where we are.
	mLegIndex = FMath::Max(0, mLegs.Num() - 1);
	mLegDistance = mLegs.Num() ? mLegs.Last().To : 0.f;
	mSpeed = 0.f;
	return true;
}

void ACargoPod::PoseAt(const FCargoTubeLeg& leg, float distance, float tierProgress, FVector& outLocation, FRotator& outRotation) const
{
	FVector location, direction, right;
	if (leg.IsJunction())
	{
		// The junction turns the lane smoothly where its crossing meets a vertical tube (bottom port, upright junction).
		const ACargoTubeJunction* junction = leg.Junction.Get();
		if (!junction) return;
		junction->GetLaneFrame(leg.InPort, leg.OutPort, distance, location, direction, right);
	}
	else
	{
		if (!LegPoint(leg, distance, location, direction)) return;
		// The tube's own cross-section, twist included (ACargoTubeBuildable::GetLaneRightAtDistance).
		right = leg.Tube.IsValid() ? leg.Tube->GetLaneRightAtDistance(distance, direction) : ACargoTubeBuildable::LaneRight(direction);
	}
	const FVector up = FVector::CrossProduct(direction, right).GetSafeNormal();
	const float tier = FMath::Lerp(CargoTube::PodTierOffsetCm, -CargoTube::PodTierOffsetCm, FMath::SmoothStep(0.f, 1.f, tierProgress));
	outLocation = location + right * LaneOffsetCm + up * tier;
	// Same as direction.Rotation() wherever the lane's right is level; on vertical runs it also keeps the pod's roll
	// matched to its lane instead of snapping to roll 0.
	outRotation = FRotationMatrix::MakeFromXZ(direction, up).Rotator();
}

bool ACargoPod::LegPoint(const FCargoTubeLeg& leg, float distance, FVector& outLocation, FVector& outDirection)
{
	if (leg.IsJunction())
	{
		const ACargoTubeJunction* junction = leg.Junction.Get();
		if (!junction) return false;
		junction->GetCrossingPoint(leg.InPort, leg.OutPort, distance, outLocation, outDirection);
		return true;
	}
	const ACargoTubeBuildable* tube = leg.Tube.Get();
	if (!tube) return false;
	tube->GetPointAtDistance(distance, outLocation, outDirection);
	if (leg.To < leg.From) outDirection = -outDirection;
	return true;
}

void ACargoPod::PlaceAt(const FCargoTubeLeg& leg, float distance, float tierProgress)
{
	FVector location = GetActorLocation();
	FRotator rotation = GetActorRotation();
	PoseAt(leg, distance, tierProgress, location, rotation);
	SetActorLocationAndRotation(location, rotation);
}

void ACargoPod::AbortToHome(const TCHAR* why)
{
	if (mPassengerTrip)
	{
		EjectPassenger(why);
		return;
	}
	ACargoTubeStation* home = mHome.Get();
	UE_LOG(LogCargoTube, Warning, TEXT("%s: trip aborted (%s), returning to %s"), *GetName(), why, home ? *home->GetName() : TEXT("?"));
	// No safe route back: snap home, into its bay. Cargo stays aboard and is unloaded there.
	if (home) home->NotifyTripCompleted(this, 0);
	InitHome(home, home ? home->EnterBayColumn(this) : 0);
}

void ACargoPod::UpdateNetMotion()
{
	const bool travelling = IsRidingState(mState) || mState == ECargoPodState::WaitingForDock;
	const bool onTube = travelling && mLegs.IsValidIndex(mLegIndex) && mLegs[mLegIndex].Tube.IsValid();
	const bool inJunction = travelling && mLegs.IsValidIndex(mLegIndex) && mLegs[mLegIndex].Junction.IsValid();
	mNet.Junction = inJunction ? mLegs[mLegIndex].Junction.Get() : nullptr;
	mNet.InPort = inJunction ? static_cast<int8>(mLegs[mLegIndex].InPort) : -1;
	mNet.OutPort = inJunction ? static_cast<int8>(mLegs[mLegIndex].OutPort) : -1;
	if (onTube || inJunction)
	{
		const FCargoTubeLeg& leg = mLegs[mLegIndex];
		mNet.Tube = leg.Tube.Get();
		mNet.Distance = mLegDistance;
		mNet.Direction = leg.To >= leg.From ? 1 : -1;
		mNet.Speed = mState == ECargoPodState::WaitingForDock ? 0.f : mSpeed;
		mNet.TierProgress = mTierProgress;
	}
	else
	{
		mNet.Tube = nullptr;
		mNet.Speed = 0.f;
	}
	mNet.FreeLocation = GetActorLocation();
	mNet.FreeRotation = GetActorRotation();
}

void ACargoPod::TickClient(float dt)
{
	ACargoTubeBuildable* tube = mNet.Tube.Get();
	ACargoTubeJunction* junction = tube ? nullptr : mNet.Junction.Get();
	if (!tube && !junction)
	{
		// Docking / docked / undocking: slow moves, so easing towards the replicated pose is smooth enough.
		const float alpha = FMath::Clamp(dt * ClientCatchUpRate * 2.f, 0.f, 1.f);
		SetActorLocationAndRotation(FMath::Lerp(GetActorLocation(), FVector(mNet.FreeLocation), alpha),
			FQuat::Slerp(GetActorQuat(), mNet.FreeRotation.Quaternion(), alpha));
		mClientTube = nullptr;
		mClientJunction = nullptr;
		return;
	}
	// Extrapolate along the tube (or the junction crossing) at the replicated speed, and pull towards the server's distance.
	if (mClientTube.Get() != tube || mClientJunction.Get() != junction || mClientInPort != mNet.InPort
		|| FMath::Abs(mClientDistance - mNet.Distance) > ClientSnapDistanceCm)
	{
		mClientTube = tube;
		mClientJunction = junction;
		mClientInPort = mNet.InPort;
		mClientDistance = mNet.Distance;
	}
	mClientDistance += mNet.Direction * mNet.Speed * dt;
	mNet.Distance += mNet.Direction * mNet.Speed * dt;   // our copy of the server value moves on until the next update
	mClientDistance = FMath::Lerp(mClientDistance, mNet.Distance, FMath::Clamp(dt * ClientCatchUpRate, 0.f, 1.f));
	mClientTier = FMath::Lerp(mClientTier, mNet.TierProgress, FMath::Clamp(dt * ClientCatchUpRate, 0.f, 1.f));
	const FCargoTubeLeg leg = junction ? FCargoTubeLeg::Crossing(junction, mNet.InPort, mNet.OutPort)
		: FCargoTubeLeg::OnTube(tube, mNet.Direction > 0 ? 0.f : 1.f, mNet.Direction > 0 ? 1.f : 0.f);
	PlaceAt(leg, mClientDistance, mClientTier);
}
