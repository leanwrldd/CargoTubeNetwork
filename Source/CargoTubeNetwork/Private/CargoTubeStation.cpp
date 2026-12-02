#include "CargoTubeStation.h"

#include "CargoPod.h"
#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStationHologram.h"
#include "CargoTubeStationDisplay.h"
#include "CargoTubeStationModule.h"
#include "CargoTubeStationWidget.h"
#include "CargoTubeRouting.h"
#include "EngineUtils.h"
#include "FGFactoryConnectionComponent.h"
#include "FGGameState.h"
#include "FGInventoryComponent.h"
#include "FGPowerCircuit.h"
#include "FGPowerConnectionComponent.h"
#include "FGPowerInfoComponent.h"
#include "FGPipeConnectionComponent.h"
#include "CargoTubeSettings.h"
#include "ItemAmount.h"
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

float ACargoTubeStation::TubePitchFor(const FVector& tubeDir, const FRotator& stationRotation)
{
	const FVector local = stationRotation.UnrotateVector(tubeDir.GetSafeNormal());
	const float along = FMath::Abs(local.X);
	if (along < KINDA_SMALL_NUMBER) return 0.f;   // tube across the station (cannot happen when snapped): no pitch
	// Pointing the tube toward +X first makes both of its directions give the same answer.
	return FMath::RadiansToDegrees(FMath::Atan2(local.X >= 0.f ? local.Z : -local.Z, along));
}

void ACargoTubeStation::PoseClamp(AActor* owner, float pitchDeg)
{
	if (!owner) return;
	// Found by its mesh, not its component name: the hologram copies the Blueprint's components under its own names.
	TArray<UStaticMeshComponent*> meshes;
	owner->GetComponents<UStaticMeshComponent>(meshes);
	for (UStaticMeshComponent* mesh : meshes)
	{
		const UStaticMesh* asset = mesh ? mesh->GetStaticMesh() : nullptr;
		if (!asset || !asset->GetName().Contains(TEXT("StationClamp"))) continue;
		// Rotate round the tube axis under the hatch, so that point (and the collar on it) stays on the tube.
		const FRotator rotation(pitchDeg, 0.f, 0.f);
		const FVector pivot = TubeAttachLocal();
		if (mesh->Mobility != EComponentMobility::Movable) mesh->SetMobility(EComponentMobility::Movable);
		mesh->SetRelativeLocationAndRotation(pivot - rotation.RotateVector(pivot), rotation);
	}
}

ACargoTubeStation::ACargoTubeStation()
{
	mHologramClass = ACargoTubeStationHologram::StaticClass();
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	// Every frame: the slow work (tube, pod, status) runs once a second inside Tick; the per-frame part is only
	// the fallback belt pull if factory ticks do not arrive.
	PrimaryActorTick.TickInterval = 0.f;
	// Conveyor input is collected in Factory_Tick, like vanilla storage.
	mFactoryTickFunction.bCanEverTick = true;
	mInventory = CreateDefaultSubobject<UFGInventoryComponent>(TEXT("StationInventory"));
	mIdleOutputInventory = CreateDefaultSubobject<UFGInventoryComponent>(TEXT("IdleOutputInventory"));

	// Power: one wire, on the outer face (+Y) centred above the conveyor port. Draw comes from the mod settings
	// (0 MW = no power needed, the default, so existing stations keep working unwired).
	mPowerConnection = CreateDefaultSubobject<UFGPowerConnectionComponent>(TEXT("PowerConnection"));
	mPowerConnection->SetupAttachment(RootComponent);
	mPowerConnection->SetRelativeLocation(FVector(0.f, Footprint().Y * 0.5f, 300.f));
	// Vanilla machines set mAllowDaisyChaining in their blueprints, so the C++ default is false and our stations
	// stayed at one wire after the daisy-chaining unlock. It is protected; set it through reflection (no access
	// transformer, so FactoryGame does not rebuild). Fluid stations inherit this.
	if (const FBoolProperty* daisy = FindFProperty<FBoolProperty>(UFGCircuitConnectionComponent::StaticClass(), TEXT("mAllowDaisyChaining")))
	{
		daisy->SetPropertyValue_InContainer(mPowerConnection, true);
	}
	mPowerInfo = CreateDefaultSubobject<UFGPowerInfoComponent>(TEXT("PowerInfo"));

	// Tube snap points: plain (snap-only) pipe connections like a support's, which UCargoTubeConnectionComponent
	// accepts as partners. Both sit on the tube's centre line at the station's ends and face along the tube into
	// the station, so a tube started at one runs through the station and a tube ended at one arrives through it.
	const FVector tubeCentre = TubeAttachLocal();
	const float halfLength = Footprint().X * 0.5f;
	mTubeSnapPoint0 = CreateDefaultSubobject<UFGPipeConnectionComponentBase>(TEXT("TubeSnapPoint0"));
	mTubeSnapPoint0->SetupAttachment(RootComponent);
	mTubeSnapPoint0->SetRelativeLocationAndRotation(tubeCentre - FVector(halfLength, 0.f, 0.f), FRotator::ZeroRotator);
	mTubeSnapPoint1 = CreateDefaultSubobject<UFGPipeConnectionComponentBase>(TEXT("TubeSnapPoint1"));
	mTubeSnapPoint1->SetupAttachment(RootComponent);
	mTubeSnapPoint1->SetRelativeLocationAndRotation(tubeCentre + FVector(halfLength, 0.f, 0.f), FRotator(0.f, 180.f, 0.f));

	// Press E opens the station window. AFGBuildable keeps both fields private, so set them through
	// reflection (its OnUse loads mInteractWidgetSoftClass and hands it to AFGHUD::OpenInteractUI).
	if (FSoftClassProperty* widgetProp = FindFProperty<FSoftClassProperty>(AFGBuildable::StaticClass(), TEXT("mInteractWidgetSoftClass")))
		widgetProp->SetPropertyValue_InContainer(this, FSoftObjectPtr(UCargoTubeStationWidget::StaticClass()));
	else if (HasAnyFlags(RF_ClassDefaultObject))
		UE_LOG(LogCargoTube, Error, TEXT("AFGBuildable::mInteractWidgetSoftClass not found; the station window cannot open"));
	if (FBoolProperty* useableProp = FindFProperty<FBoolProperty>(AFGBuildable::StaticClass(), TEXT("mIsUseable")))
		useableProp->SetPropertyValue_InContainer(this, true);
	else if (HasAnyFlags(RF_ClassDefaultObject))
		UE_LOG(LogCargoTube, Error, TEXT("AFGBuildable::mIsUseable not found"));
}

void ACargoTubeStation::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACargoTubeStation, mMode);
	DOREPLIFETIME(ACargoTubeStation, mFreeStanding);
	DOREPLIFETIME(ACargoTubeStation, mLegLengths);
	DOREPLIFETIME(ACargoTubeStation, mItem);
	DOREPLIFETIME(ACargoTubeStation, mTarget);
	DOREPLIFETIME(ACargoTubeStation, mReplicatedLinked);
	DOREPLIFETIME(ACargoTubeStation, mReplicatedPodState);
	DOREPLIFETIME(ACargoTubeStation, mReplicatedPodCargo);
	DOREPLIFETIME(ACargoTubeStation, mLastActiveMode);
	DOREPLIFETIME(ACargoTubeStation, mStationName);
	DOREPLIFETIME(ACargoTubeStation, mRepThroughput);
	DOREPLIFETIME(ACargoTubeStation, mRepThroughputMeasured);
	DOREPLIFETIME(ACargoTubeStation, mRepTripSeconds);
	DOREPLIFETIME(ACargoTubeStation, mRepPodOut);
	DOREPLIFETIME(ACargoTubeStation, mRepOneWaySeconds);
	DOREPLIFETIME(ACargoTubeStation, mRepRoundTripSeconds);
	DOREPLIFETIME(ACargoTubeStation, mReplicatedPortState);
	DOREPLIFETIME(ACargoTubeStation, mReplicatedPodSpeedKmh);
	DOREPLIFETIME(ACargoTubeStation, mLinkedSupplier);
	DOREPLIFETIME(ACargoTubeStation, mRepCurrentSupplier);
	DOREPLIFETIME(ACargoTubeStation, mRepPodCount);
	DOREPLIFETIME(ACargoTubeStation, mRepPodsOut);
	DOREPLIFETIME(ACargoTubeStation, mClampPitch);
}

void ACargoTubeStation::BeginPlay()
{
	Super::BeginPlay();
	// Free-standing legs. Clamped stations (and every station saved before 2026-11-28) have no lengths: no legs.
	if (mFreeStanding && mLegLengths.Num() == CargoTube::StationLegCount)
	{
		for (UStaticMeshComponent* leg : MakeLegs(this)) mLegMeshes.Add(leg);
		OnRep_LegLengths();
	}

	// Request: only the requested item may enter. One inventory-wide filter, not per-slot filters: the inventory
	// UI draws a per-slot filter as a ghost icon in every empty slot.
	if (IsValid(mInventory))
		mInventory->mItemFilter.BindWeakLambda(this, [this](TSubclassOf<UObject> item, int32)
		{
			// Only our kind (belt stations solids, fluid stations fluids), then only the requested item in Request.
			const TSubclassOf<UFGItemDescriptor> desc(item.Get());
			if (desc && !AcceptsItem(desc)) return false;
			return mMode != ECargoStationMode::Request || !mItem || item.Get() == mItem.Get();
		});

	mInputs.Reset();
	mOutputs.Reset();
	TArray<UFGFactoryConnectionComponent*> connections;
	GetComponents<UFGFactoryConnectionComponent>(connections);
	for (UFGFactoryConnectionComponent* connection : connections)
	{
		if (!IsValid(connection)) continue;
		// By name first (the direction is changed at runtime, see ApplyPortDirections), else by direction.
		const FString name = connection->GetName();
		if (name.StartsWith(TEXT("Input"))) mInputs.Add(connection);
		else if (name.StartsWith(TEXT("Output"))) mOutputs.Add(connection);
		else if (connection->GetDirection() == EFactoryConnectionDirection::FCD_INPUT) mInputs.Add(connection);
		else if (connection->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT) mOutputs.Add(connection);
		mPortHomeLocations.Add(connection, connection->GetRelativeLocation());
		// ApplyPortDirections moves an unused port; a Static component would refuse (and warn) at runtime.
		if (connection->Mobility != EComponentMobility::Movable) connection->SetMobility(EComponentMobility::Movable);
	}

	ApplyPortDirections();
	PoseClamp(this, mClampPitch);   // saved, or replicated before BeginPlay; the server refreshes it in ResolveTube

	// Display board: cosmetic, fed from replicated state, so every machine that draws builds its own.
	if (GetNetMode() != NM_DedicatedServer && RootComponent)
	{
		mDisplay = NewObject<UCargoTubeStationDisplayComponent>(this, TEXT("DisplayBoard"), RF_Transient);
		mDisplay->SetupAttachment(RootComponent);
		mDisplay->SetRelativeLocationAndRotation(UCargoTubeStationDisplayComponent::StationLocalLocation(),
			UCargoTubeStationDisplayComponent::StationLocalRotation());
		mDisplay->RegisterComponent();
	}
	if (IsValid(mPowerConnection) && IsValid(mPowerInfo)) mPowerConnection->SetPowerInfo(mPowerInfo);
	if (!HasAuthority()) return;
	if (mStationName.IsEmpty()) SetStationName(FString());
	// Clients need the contents for the window's grid and manual transfers. With no relevancy owner set, FG's
	// conditional inventory replication treats it as relevant to every connection (read from the 1.2 DLL).
	if (IsValid(mInventory)) mInventory->SetIsReplicated(true);
	ApplyInventorySize();
	UpdatePowerDraw();
	if (IsValid(mIdleOutputInventory) && mIdleOutputInventory->GetSizeLinear() != 1) mIdleOutputInventory->Resize(1);
	ResolveTube();
	ApplyMode();
	UE_LOG(LogCargoTube, Log, TEXT("%s ready: %d input(s), %d output(s), inventory %s, mode %d"), *GetName(), mInputs.Num(),
		mOutputs.Num(), IsValid(mInventory) ? TEXT("ok") : TEXT("MISSING"), static_cast<int32>(mMode));
}

void ACargoTubeStation::EndPlay(const EEndPlayReason::Type reason)
{
	for (ACargoPod* pod : mPods)
		if (IsValid(pod)) pod->Destroy();
	mPods.Reset();
	Super::EndPlay(reason);
}

void ACargoTubeStation::PreSaveGame_Implementation(int32 saveVersion, int32 gameVersion)
{
	Super::PreSaveGame_Implementation(saveVersion, gameVersion);
	mSavedPodCargo = mPendingPodCargo;
	for (const ACargoPod* pod : mPods)
		if (IsValid(pod) && pod->GetCargoItem() && pod->GetCargoCount() > 0)
			mSavedPodCargo.Emplace(pod->GetCargoCount(), pod->GetCargoItem());
}

void ACargoTubeStation::PostSaveGame_Implementation(int32 saveVersion, int32 gameVersion)
{
	Super::PostSaveGame_Implementation(saveVersion, gameVersion);
	mSavedPodCargo.Reset();
}

void ACargoTubeStation::PostLoadGame_Implementation(int32 saveVersion, int32 gameVersion)
{
	Super::PostLoadGame_Implementation(saveVersion, gameVersion);
	mPendingPodCargo.Append(mSavedPodCargo.FilterByPredicate([](const FInventoryStack& stack) { return stack.HasItems(); }));
	mSavedPodCargo.Reset();
	if (mPendingPodCargo.Num() > 0)
		UE_LOG(LogCargoTube, Log, TEXT("%s: %d pod cargo stack(s) from the save, delivered as pods respawn"), *GetName(), mPendingPodCargo.Num());
}

void ACargoTubeStation::Tick(float dt)
{
	Super::Tick(dt);
	const double now = FPlatformTime::Seconds();
	if (HasAuthority())
	{
		// Factory ticks are expected to pull from the belt; if none arrived for a second, pull here instead
		// (game thread, never concurrent with the factory tick).
		const int32 ticks = mFactoryTicks.load();
		if (ticks != mLastSeenFactoryTicks)
		{
			mLastSeenFactoryTicks = ticks;
			mLastFactoryTickSeenAt = now;
		}
		else if (now - mLastFactoryTickSeenAt > 1.0)
		{
			PullFromInputs(MaxGrabsPerTick);
		}
		if (now >= mNextDiagnosticsAt)
		{
			mNextDiagnosticsAt = now + 10.0;
			LogPortDiagnostics();
		}
	}
	if (now < mNextSlowTickAt) return;
	mNextSlowTickAt = now + 1.0;
	ApplyPortDirections();   // 1 Hz; catches belts built or removed since
	if (!HasAuthority()) return;
	if (mModulesDirty) RefreshModulePorts();
	ApplyInventorySize();    // 1 Hz; follows the mod setting
	UpdatePowerDraw();
	// A dismantled linked supplier leaves a dead reference: back to automatic.
	if (mLinkedSupplier && !IsValid(mLinkedSupplier))
	{
		UE_LOG(LogCargoTube, Log, TEXT("%s: linked supplier is gone, back to automatic"), *GetName());
		mLinkedSupplier = nullptr;
		FlushNetDormancy();
	}

	// The tube may be built after the station or rebuilt under it: keep looking until linked.
	if (!mTube.IsValid() && FPlatformTime::Seconds() >= mNextResolveTime)
	{
		ResolveTube();
		mNextResolveTime = FPlatformTime::Seconds() + 5.0;
	}

	SyncTubePower();
	UpdatePods();
	if (FPlatformTime::Seconds() >= mNextEstimateAt)
	{
		mNextEstimateAt = FPlatformTime::Seconds() + 5.0;
		UpdateTripEstimate();
	}
	UpdateReplicatedStatus();
}

void ACargoTubeStation::NotifyTripStarted(const ACargoPod* pod)
{
	mTripStarts.Add(pod, FPlatformTime::Seconds());
}

void ACargoTubeStation::NotifyTripCompleted(const ACargoPod* pod, int32 delivered)
{
	const double* started = mTripStarts.Find(pod);
	if (started && delivered > 0)
	{
		// Throughput with several pods: each trip counts its items over its own duration, so dividing the sum of items
		// by the sum of durations gives one pod's rate. Scale by the pods in use for the station's rate.
		mRecentTrips.Add(FVector2f(static_cast<float>(delivered), static_cast<float>(FPlatformTime::Seconds() - *started)));
		if (mRecentTrips.Num() > 5) mRecentTrips.RemoveAt(0);
	}
	mTripStarts.Remove(pod);
}

ACargoPod* ACargoTubeStation::GetPod() const
{
	ACargoPod* first = nullptr;
	for (ACargoPod* pod : mPods)
	{
		if (!IsValid(pod)) continue;
		if (!first) first = pod;
		if (!pod->IsIdleAtHome()) return pod;
	}
	return first;
}

void ACargoTubeStation::UpdatePods()
{
	// Pods need a tube to ride and the Blueprint's pod class. Without a tube, leave whatever pods exist alone.
	if (!mPodClass || (mMode == ECargoStationMode::Request && !mTube.IsValid())) return;
	const int32 wanted = GetWantedPodCount();
	mPods.RemoveAll([](const TObjectPtr<ACargoPod>& pod) { return !IsValid(pod); });
	// A module went away, or the station left Request mode: surplus pods go once they are back and idle, from the far
	// end of a side that has too many (the fewest pods have to move), else of either side.
	while (mPods.Num() > wanted)
	{
		const bool upperOver = CountBayColumn(true) > BayCapacity(true);
		const bool lowerOver = CountBayColumn(false) > BayCapacity(false);
		ACargoPod* victim = nullptr;
		int32 victimDistance = -1;
		for (ACargoPod* pod : mPods)
		{
			if (!pod->IsIdleAtHome() || pod->GetBay() == ACargoPod::NoBay) continue;
			const bool upper = pod->GetBay() >= 0;
			if ((upperOver || lowerOver) && !(upper ? upperOver : lowerOver)) continue;
			const int32 distance = upper ? pod->GetBay() : -pod->GetBay();
			if (distance > victimDistance) { victim = pod; victimDistance = distance; }
		}
		if (!victim)
			for (ACargoPod* pod : mPods)
				if (pod->IsIdleAtHome()) { victim = pod; break; }
		if (!victim) break;
		UE_LOG(LogCargoTube, Log, TEXT("%s removed pod %s (bay %d, station has %d now)"), *GetName(), *victim->GetName(), victim->GetBay(), wanted);
		LeaveBayColumn(victim);
		mPods.Remove(victim);
		victim->Destroy();
	}
	while (mPods.Num() < wanted)
	{
		FActorSpawnParameters params;
		params.Owner = this;
		params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACargoPod* pod = GetWorld()->SpawnActor<ACargoPod>(mPodClass, GetActorTransform(), params);
		if (!pod) break;
		// At the far end of a side with room (upper first): the column stays packed towards the dock and nobody moves.
		const bool upper = CountBayColumn(true) < BayCapacity(true) || CountBayColumn(false) >= BayCapacity(false);
		const int32 bay = upper ? CountBayColumn(true) : -1 - CountBayColumn(false);
		mPods.Add(pod);
		pod->InitHome(this, bay);
		if (mPendingPodCargo.Num() > 0) pod->RestoreCargo(mPendingPodCargo.Pop());
		UE_LOG(LogCargoTube, Log, TEXT("%s spawned pod %s (bay %d, %d pod(s))"), *GetName(), *pod->GetName(), bay, mPods.Num());
	}
	// Close any gap (a pod destroyed some other way): each side packed towards the dock, in its current order.
	for (const bool upper : {true, false})
	{
		TArray<ACargoPod*> side;
		for (ACargoPod* pod : mPods)
			if (pod->GetBay() != ACargoPod::NoBay && (pod->GetBay() >= 0) == upper) side.Add(pod);
		side.StableSort([](const ACargoPod& a, const ACargoPod& b) { return FMath::Abs(a.GetBay()) < FMath::Abs(b.GetBay()); });
		for (int32 i = 0; i < side.Num(); ++i) side[i]->SetBay(upper ? i : -1 - i);
	}
	for (auto it = mTripStarts.CreateIterator(); it; ++it)
		if (!it.Key().IsValid()) it.RemoveCurrent();
}

int32 ACargoTubeStation::GetWantedPodCount() const
{
	return mMode == ECargoStationMode::Request ? 1 + GetModuleCount() : 0;
}

bool ACargoTubeStation::HasSurplusPods() const
{
	int32 pods = 0;
	for (const ACargoPod* pod : mPods) pods += IsValid(pod) ? 1 : 0;
	return pods > GetWantedPodCount();
}

int32 ACargoTubeStation::BayCapacity(bool upper) const
{
	int32 below = 0;
	for (const ACargoTubeStationModule* module : GetModules()) below += module->HangsBelow() ? 1 : 0;
	return upper ? 1 + GetModuleCount() - below : below;
}

int32 ACargoTubeStation::CountBayColumn(bool upper) const
{
	int32 count = 0;
	for (const ACargoPod* pod : mPods)
		if (IsValid(pod) && pod->GetBay() != ACargoPod::NoBay && (pod->GetBay() >= 0) == upper) ++count;
	return count;
}

int32 ACargoTubeStation::EnterBayColumn(ACargoPod* pod)
{
	if (!pod) return 0;
	if (pod->GetBay() != ACargoPod::NoBay) LeaveBayColumn(pod);
	// The upper side while it has room, else the lower one (else upper anyway: a surplus pod, removed soon).
	const bool upper = CountBayColumn(true) < BayCapacity(true) || CountBayColumn(false) >= BayCapacity(false);
	// Push: everyone on that side moves one bay further from the dock, all at once, as the new pod takes the bay
	// next to it.
	for (ACargoPod* other : mPods)
		if (IsValid(other) && other != pod && other->GetBay() != ACargoPod::NoBay && (other->GetBay() >= 0) == upper)
			other->SetBay(other->GetBay() + (upper ? 1 : -1));
	const int32 bay = upper ? 0 : -1;
	pod->SetBay(bay);
	return bay;
}

void ACargoTubeStation::LeaveBayColumn(ACargoPod* pod)
{
	if (!pod) return;
	const int32 bay = pod->GetBay();
	if (bay == ACargoPod::NoBay) return;
	pod->SetBay(ACargoPod::NoBay);
	// The pods further out on its side move one bay closer to the dock behind it.
	for (ACargoPod* other : mPods)
	{
		if (!IsValid(other) || other == pod || other->GetBay() == ACargoPod::NoBay) continue;
		const int32 b = other->GetBay();
		if (bay >= 0 && b > bay) other->SetBay(b - 1);
		else if (bay < 0 && b < bay) other->SetBay(b + 1);
	}
}

bool ACargoTubeStation::IsBottomOfBayColumn(const ACargoPod* pod) const
{
	if (!pod || pod->GetBay() == ACargoPod::NoBay) return false;
	const int32 bay = pod->GetBay();
	for (const ACargoPod* other : mPods)
	{
		if (!IsValid(other) || other == pod || other->GetBay() == ACargoPod::NoBay) continue;
		const int32 b = other->GetBay();
		if (bay >= 0 ? (b >= 0 && b < bay) : (b < 0 && b > bay)) return false;
	}
	return true;
}

bool ACargoTubeStation::CanLeaveBayColumn(const ACargoPod* pod) const
{
	if (!pod || pod->GetBay() == ACargoPod::NoBay) return false;
	const int32 bay = pod->GetBay();
	for (const ACargoPod* other : mPods)
	{
		if (!IsValid(other) || other == pod || other->GetBay() == ACargoPod::NoBay) continue;
		const int32 b = other->GetBay();
		const bool between = bay >= 0 ? (b >= 0 && b < bay) : (b < 0 && b > bay);
		// A pod resting in place may be passed; one that is rested (it goes first) or still lifting may not.
		if (between && !(other->IsIdleAtHome() && other->IsCoolingDown())) return false;
	}
	return true;
}

int32 ACargoTubeStation::GetShortageFor(const ACargoPod* pod) const
{
	int32 inbound = 0;
	for (const ACargoPod* other : mPods)
		if (IsValid(other) && other != pod) inbound += other->GetCommittedLoad();
	return FMath::Max(0, GetShortage() - inbound);
}

void ACargoTubeStation::RegisterModule(ACargoTubeStationModule* module)
{
	if (!module) return;
	mModules.AddUnique(module);
	mModulesDirty = true;
	module->ApplyPortDirections(mMode);   // its one port follows our mode from the start
	FlushNetDormancy();
	UE_LOG(LogCargoTube, Log, TEXT("%s: module %s registered (%d module(s))"), *GetName(), *module->GetName(), GetModuleCount());
}

void ACargoTubeStation::UnregisterModule(ACargoTubeStationModule* module)
{
	if (mModules.Remove(module) == 0) return;
	mModulesDirty = true;
	UE_LOG(LogCargoTube, Log, TEXT("%s: module %s removed (%d module(s) left)"), *GetName(), *GetNameSafe(module), GetModuleCount());
}

TArray<ACargoTubeStationModule*> ACargoTubeStation::GetModules() const
{
	TArray<ACargoTubeStationModule*> out;
	for (const TWeakObjectPtr<ACargoTubeStationModule>& weak : mModules)
		if (ACargoTubeStationModule* module = weak.Get(); IsValid(module) && !module->IsActorBeingDestroyed()) out.Add(module);
	out.Sort([](const ACargoTubeStationModule& a, const ACargoTubeStationModule& b) { return a.GetStackIndex() < b.GetStackIndex(); });
	return out;
}

int32 ACargoTubeStation::GetModuleCount() const
{
	int32 count = 0;
	for (const TWeakObjectPtr<ACargoTubeStationModule>& weak : mModules)
		if (const ACargoTubeStationModule* module = weak.Get(); IsValid(module) && !module->IsActorBeingDestroyed()) ++count;
	return count;
}

void ACargoTubeStation::GetChildDismantleActors_Implementation(TArray<AActor*>& out_ChildDismantleActors) const
{
	Super::GetChildDismantleActors_Implementation(out_ChildDismantleActors);
	for (ACargoTubeStationModule* module : GetModules()) out_ChildDismantleActors.AddUnique(module);
}

FVector ACargoTubeStation::GetBayLocation(int32 bay) const
{
	if (BayHoldsDock(bay)) return GetDockLocation();
	const FVector dock = GetActorTransform().InverseTransformPosition(GetDockLocation());
	// Bay 0 high in the station; bay k > 0 mid-height in the k-th module on top; bay -k in the k-th module underneath.
	const float z = bay == 0 ? CargoTube::StationBaseBayZCm
		: bay > 0 ? CargoTube::StationHeightCm + (bay - 1) * CargoTube::StationModuleHeightCm + CargoTube::StationModuleHeightCm * 0.5f
		: bay * CargoTube::StationModuleHeightCm + CargoTube::StationModuleHeightCm * 0.5f;
	return GetActorTransform().TransformPosition(FVector(dock.X, dock.Y, z));
}

bool ACargoTubeStation::BayHoldsDock(int32 bay) const
{
	return bay == 0 && GetModuleCount() == 0;
}

void ACargoTubeStation::RefreshModulePorts()
{
	mModulesDirty = false;
	mModuleInputs.Reset();
	mModuleOutputs.Reset();
	for (ACargoTubeStationModule* module : GetModules())
	{
		if (UFGFactoryConnectionComponent* in = module->GetInput()) mModuleInputs.Add(in);
		if (UFGFactoryConnectionComponent* out = module->GetOutput()) mModuleOutputs.Add(out);
	}
	ApplyMode();   // hands the new outputs their inventory
	ApplyInventorySize();
}

void ACargoTubeStation::RecordSentToPod(int32 count)
{
	if (count > 0) mSentToPods.Emplace(FPlatformTime::Seconds(), count);
}

void ACargoTubeStation::UpdateTripEstimate()
{
	if (mMode != ECargoStationMode::Request || !mTube.IsValid())
	{
		mEstSupplier = nullptr;
		mEstRoundTripSeconds = -1.f;
		mEstOneWaySeconds = -1.f;
		return;
	}
	// Same choice as the pod (linked supplier, else the nearest Supply station holding the item); if none holds it,
	// the nearest Supply station at all, so the trip time is known before stock arrives.
	TArray<FCargoTubeLeg> bestLegs;
	float bestLength = -1.f;
	ACargoTubeStation* best = ChooseSupplier(/*mustHoldItem*/ false, &bestLegs, &bestLength);
	if (!best || bestLegs.IsEmpty())
	{
		mEstSupplier = nullptr;
		mEstRoundTripSeconds = -1.f;
		mEstOneWaySeconds = -1.f;
		return;
	}
	if (best == mEstSupplier.Get() && FMath::Abs(bestLength - mEstRouteLengthCm) < 100.f && mEstRoundTripSeconds > 0.f) return;   // cached
	TArray<FCargoTubeLeg> back;
	for (int32 i = bestLegs.Num() - 1; i >= 0; --i) back.Add(bestLegs[i].Reversed());
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	const float there = ACargoPod::EstimateTravelSeconds(this, bestLegs);
	const float travel = there + ACargoPod::EstimateTravelSeconds(this, back);
	mEstSupplier = best;
	mEstRouteLengthCm = bestLength;
	mEstRoundTripSeconds = travel + 4.f * settings.PodDockSeconds + 2.f * settings.PodTransferSeconds;   // instant transfers, a rest at each end
	mEstOneWaySeconds = there + 2.f * settings.PodDockSeconds;   // undock here, ride, dock at the supplier
	UE_LOG(LogCargoTube, Log, TEXT("%s: trip estimate to %s, %.0f m each way: %.0f s round trip (%.0f s riding)"), *GetName(),
		*best->GetName(), bestLength / 100.f, mEstRoundTripSeconds, travel);
}

void ACargoTubeStation::ApplyInventorySize()
{
	if (!IsValid(mInventory)) return;
	const int32 current = mInventory->GetSizeLinear();
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	const int32 setting = settings.StationInventorySlots + settings.StationModuleInventorySlots * GetModuleCount();
	int32 wanted = setting;
	// Never drop items: keep every slot up to the last one that holds something.
	for (int32 i = current - 1; i >= wanted; --i)
	{
		if (!mInventory->IsIndexEmpty(i))
		{
			wanted = i + 1;
			break;
		}
	}
	if (wanted == current) return;
	mInventory->Resize(wanted);
	ApplyMode();
	UE_LOG(LogCargoTube, Log, TEXT("%s: inventory %d -> %d slots (settings with %d module(s): %d)"), *GetName(), current, wanted,
		GetModuleCount(), setting);
}

int32 ACargoTubeStation::GetInventorySlots() const
{
	return IsValid(mInventory) ? mInventory->GetSizeLinear() : 0;
}

bool ACargoTubeStation::RequestTransferPower()
{
	const bool wasTransferring = FPlatformTime::Seconds() - mLastTransferRequestAt < 0.5;
	mLastTransferRequestAt = FPlatformTime::Seconds();
	if (!wasTransferring) UpdatePowerDraw();   // start drawing now, not at the next 1 Hz update
	return HasStationPower();
}

bool ACargoTubeStation::HasStationPower() const
{
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	if (settings.StationPowerMW <= 0.f && settings.StationModulePowerMW <= 0.f) return true;
	// Advanced Game Settings "No Power": the power circuit only honours it for buildings wired to a circuit, so an
	// unwired station would still read no power. Vanilla machines run unwired with it on; so do we.
	if (const AFGGameState* gameState = GetWorld() ? GetWorld()->GetGameState<AFGGameState>() : nullptr; gameState && gameState->GetCheatNoPower())
		return true;
	return IsValid(mPowerInfo) && mPowerInfo->HasPower();
}

bool ACargoTubeStation::HasGridPower() const
{
	if (HasStationPower()) return true;
	if (!IsValid(mPowerInfo) || !mPowerInfo->IsConnected() || mPowerInfo->IsFuseTriggered()) return false;
	// Clients may not have the circuit object; wired with no blown fuse is enough there.
	const UFGPowerCircuit* circuit = mPowerInfo->GetPowerCircuit();
	return !circuit || circuit->HasPower();
}

void ACargoTubeStation::SyncTubePower()
{
	if (!IsValid(mPowerConnection)) return;
	UFGPowerConnectionComponent* rail = mTube.IsValid() ? mTube->GetThirdRail() : nullptr;
	if (mPoweredRail.Get() != rail)
	{
		if (UFGPowerConnectionComponent* old = mPoweredRail.Get(); IsValid(old)) mPowerConnection->RemoveHiddenConnection(old);
		mPoweredRail = rail;
		UE_LOG(LogCargoTube, Log, TEXT("%s: power linked to %s's third rail"), *GetName(), rail ? *mTube->GetName() : TEXT("no tube"));
	}
	// Checked every second, not just on change: a hidden connection does not survive a save.
	if (IsValid(rail) && !mPowerConnection->HasHiddenConnection(rail)) mPowerConnection->AddHiddenConnection(rail);
}

float ACargoTubeStation::GetCurrentPowerDrawMW() const
{
	return IsValid(mPowerInfo) ? mPowerInfo->GetTargetConsumption() : 0.f;
}

void ACargoTubeStation::UpdatePowerDraw()
{
	if (!IsValid(mPowerInfo)) return;
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	// Active: a pod loading or unloading here, or one of our own pods out working. Each module adds one pod, so the
	// busy pods beyond the station's first are the active modules. Idle stations and idle modules draw nothing.
	const bool transferring = FPlatformTime::Seconds() - mLastTransferRequestAt < 0.5;
	int32 busyPods = 0;
	for (const ACargoPod* pod : mPods)
		if (IsValid(pod) && !pod->IsIdleAtHome()) ++busyPods;
	const int32 modules = GetModuleCount();
	const bool active = transferring || busyPods > 0;
	const int32 activeModules = FMath::Clamp(busyPods - 1, 0, modules);
	const float draw = active ? settings.StationPowerMW + settings.StationModulePowerMW * activeModules : 0.f;
	mPowerInfo->SetMaximumTargetConsumption(settings.StationPowerMW + settings.StationModulePowerMW * modules);
	if (FMath::IsNearlyEqual(mPowerInfo->GetTargetConsumption(), draw)) return;
	mPowerInfo->SetTargetConsumption(draw);
	UE_LOG(LogCargoTube, Log, TEXT("%s: power draw %.1f MW (%s, %d/%d module(s) active), has power %d"), *GetName(), draw,
		active ? (transferring ? TEXT("pod transferring") : TEXT("pods out")) : TEXT("idle"), active ? activeModules : 0, modules,
		HasStationPower() ? 1 : 0);
}

void ACargoTubeStation::UpdateReplicatedStatus()
{
	// The supplier in use: where the pod is heading or loading if it is out, else the estimate's choice.
	ACargoPod* mainPod = GetPod();
	int32 podCount = 0, podsOut = 0;
	for (const ACargoPod* pod : mPods)
		if (IsValid(pod))
		{
			++podCount;
			if (!pod->IsIdleAtHome()) ++podsOut;
		}
	ACargoTubeStation* current = nullptr;
	if (mMode == ECargoStationMode::Request)
	{
		current = IsValid(mainPod) ? mainPod->GetSupplier() : nullptr;
		if (!current) current = mEstSupplier.Get();
	}
	if (current != mRepCurrentSupplier)
	{
		mRepCurrentSupplier = current;
		FlushNetDormancy();
	}
	const bool linked = mTube.IsValid();
	const uint8 podState = IsValid(mainPod) ? static_cast<uint8>(mainPod->GetState()) + 1 : 0;
	const int32 podCargo = IsValid(mainPod) ? mainPod->GetCargoCount() : 0;
	const uint8 portState = static_cast<uint8>(GetPortState());
	const float speed = IsValid(mainPod) ? FMath::RoundToFloat(mainPod->GetSpeedCmPerSec() * 0.036f) : 0.f;   // cm/s -> km/h

	// Throughput and trip time.
	const double now = FPlatformTime::Seconds();
	float throughput = 0.f;
	bool measured = false;
	float tripSeconds = -1.f;
	float oneWaySeconds = -1.f;
	float roundTripSeconds = -1.f;
	bool podOut = false;
	if (mMode == ECargoStationMode::Request)
	{
		if (mRecentTrips.Num())
		{
			float items = 0.f, secs = 0.f;
			for (const FVector2f& t : mRecentTrips) { items += t.X; secs += t.Y; }
			// One pod's rate from its recent trips, times the pods running side by side.
			throughput = secs > 0.f ? items / secs * 60.f * FMath::Max(1, podCount) : 0.f;
			measured = true;
		}
		else if (mEstRoundTripSeconds > 0.f && mItem)
		{
			const float perTrip = static_cast<float>(UFGItemDescriptor::GetStackSize(mItem) * FCargoTubeSettings::Get(this).PodCapacityStacks);
			throughput = perTrip / mEstRoundTripSeconds * 60.f * FMath::Max(1, 1 + GetModuleCount());
		}
		// The trip shown is the pod due back first.
		double earliestStart = -1.0;
		for (const TPair<TWeakObjectPtr<const ACargoPod>, double>& trip : mTripStarts)
			if (trip.Key.IsValid() && !trip.Key->IsIdleAtHome() && (earliestStart < 0.0 || trip.Value < earliestStart)) earliestStart = trip.Value;
		podOut = earliestStart > 0.0;
		if (mEstRoundTripSeconds > 0.f)
			tripSeconds = podOut ? FMath::Max(0.f, static_cast<float>(earliestStart + mEstRoundTripSeconds - now)) : mEstRoundTripSeconds;
		if (mEstOneWaySeconds > 0.f) oneWaySeconds = FMath::RoundToFloat(mEstOneWaySeconds);
		if (mEstRoundTripSeconds > 0.f) roundTripSeconds = FMath::RoundToFloat(mEstRoundTripSeconds);
	}
	else if (mMode == ECargoStationMode::Supply)
	{
		constexpr double Window = 300.0;   // last five minutes
		mSentToPods.RemoveAll([now](const TPair<double, int32>& e) { return now - e.Key > Window; });
		int32 items = 0;
		for (const TPair<double, int32>& e : mSentToPods) items += e.Value;
		const double span = mSentToPods.Num() ? FMath::Max(60.0, now - mSentToPods[0].Key) : Window;
		throughput = static_cast<float>(items / span * 60.0);
		measured = true;
	}
	throughput = FMath::RoundToFloat(throughput * 10.f) / 10.f;
	tripSeconds = tripSeconds >= 0.f ? FMath::RoundToFloat(tripSeconds) : -1.f;
	if (throughput != mRepThroughput || measured != mRepThroughputMeasured || tripSeconds != mRepTripSeconds || podOut != mRepPodOut
		|| oneWaySeconds != mRepOneWaySeconds || roundTripSeconds != mRepRoundTripSeconds)
	{
		mRepRoundTripSeconds = roundTripSeconds;
		mRepThroughput = throughput;
		mRepThroughputMeasured = measured;
		mRepTripSeconds = tripSeconds;
		mRepPodOut = podOut;
		mRepOneWaySeconds = oneWaySeconds;
		FlushNetDormancy();
	}
	if (linked == mReplicatedLinked && podState == mReplicatedPodState && podCargo == mReplicatedPodCargo
		&& portState == mReplicatedPortState && speed == mReplicatedPodSpeedKmh && podCount == mRepPodCount && podsOut == mRepPodsOut) return;
	mRepPodCount = podCount;
	mRepPodsOut = podsOut;
	mReplicatedLinked = linked;
	mReplicatedPodState = podState;
	mReplicatedPodCargo = podCargo;
	mReplicatedPortState = portState;
	mReplicatedPodSpeedKmh = speed;
	FlushNetDormancy();   // buildables can be net dormant; wake it so clients see the change
}

bool ACargoTubeStation::GetPodStatus(ECargoPodState& outState, int32& outCargo) const
{
	if (HasAuthority())
	{
		const ACargoPod* pod = GetPod();
		if (!IsValid(pod)) return false;
		outState = pod->GetState();
		outCargo = pod->GetCargoCount();
		return true;
	}
	if (mReplicatedPodState == 0) return false;
	outState = static_cast<ECargoPodState>(mReplicatedPodState - 1);
	outCargo = mReplicatedPodCargo;
	return true;
}

void ACargoTubeStation::Factory_Tick(float dt)
{
	Super::Factory_Tick(dt);
	mFactoryTicks.fetch_add(1);
	// Factory tick runs on a worker thread, never alongside actor Tick (where pods move items),
	// so touching the inventory here is the same pattern vanilla storage uses.
	PullFromInputs(MaxGrabsPerTick);
}

void ACargoTubeStation::PullFromInputs(int32 maxGrabs)
{
	// Supply takes whatever arrives. Peek first so an item that no longer fits stays on the belt.
	// Server only: Factory_Tick also runs on clients, where the connected belt has no real item
	// state and Factory_PeekOutput dereferences null (crash 0x258 in multiplayer). The inventory
	// replicates from the server, so clients have nothing to pull.
	if (!HasAuthority()) return;
	if (mMode != ECargoStationMode::Supply || !IsValid(mInventory)) return;
	auto pull = [this, maxGrabs](const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak)
	{
		UFGFactoryConnectionComponent* input = weak.Get();
		// Never call GrabOutput on an FCD_ANY component: the game asserts on it.
		if (!input || !input->IsConnected() || input->GetDirection() != EFactoryConnectionDirection::FCD_INPUT) return;
		for (int32 n = 0; n < maxGrabs; ++n)
		{
			TArray<FInventoryItem> peeked;
			if (!input->Factory_PeekOutput(peeked) || peeked.IsEmpty() || !peeked[0].GetItemClass()) break;
			const TSubclassOf<UFGItemDescriptor> cls = peeked[0].GetItemClass();
			if (!mInventory->HasEnoughSpaceForStack(FInventoryStack(1, cls))) break;
			FInventoryItem item;
			float offset = 0.f;
			if (!input->Factory_GrabOutput(item, offset, cls)) break;
			mInventory->AddStack(FInventoryStack(1, item.GetItemClass()), false);
			mItemsPulled.fetch_add(1);
		}
	};
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak : mInputs) pull(weak);
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak : mModuleInputs) pull(weak);
}

bool ACargoTubeStation::Factory_PeekOutput_Implementation(const UFGFactoryConnectionComponent* connection, TArray<FInventoryItem>& out_items, TSubclassOf<UFGItemDescriptor> type) const
{
	return PeekOutputLocked(out_items, type);
}

bool ACargoTubeStation::Factory_GrabOutput_Implementation(UFGFactoryConnectionComponent* connection, FInventoryItem& out_item, float& out_OffsetBeyond, TSubclassOf<UFGItemDescriptor> type)
{
	out_OffsetBeyond = 0.f;
	return GrabOutputLocked(out_item, type);
}

bool ACargoTubeStation::PeekOutputLocked(TArray<FInventoryItem>& out_items, TSubclassOf<UFGItemDescriptor> type) const
{
	if (mMode != ECargoStationMode::Request || !IsValid(mInventory)) return false;
	FScopeLock lock(&mOutputLock);
	FInventoryStack stack;
	// Last slot first, like the game's own inventory grab.
	for (int32 i = mInventory->GetSizeLinear() - 1; i >= 0; --i)
	{
		if (!mInventory->GetStackFromIndex(i, stack) || stack.NumItems <= 0 || !stack.Item.GetItemClass()) continue;
		if (type && stack.Item.GetItemClass() != type) continue;
		out_items.Add(stack.Item);
		return true;
	}
	return false;
}

bool ACargoTubeStation::GrabOutputLocked(FInventoryItem& out_item, TSubclassOf<UFGItemDescriptor> type)
{
	if (mMode != ECargoStationMode::Request || !IsValid(mInventory)) return false;
	FScopeLock lock(&mOutputLock);
	FInventoryStack stack;
	for (int32 i = mInventory->GetSizeLinear() - 1; i >= 0; --i)
	{
		if (!mInventory->GetStackFromIndex(i, stack) || stack.NumItems <= 0 || !stack.Item.GetItemClass()) continue;
		if (type && stack.Item.GetItemClass() != type) continue;
		out_item = stack.Item;
		mInventory->RemoveFromIndex(i, 1);
		if (!mLoggedForwardedGrab.exchange(true))
			UE_LOG(LogCargoTube, Log, TEXT("%s: output grab forwarded to station (locked), took %s"), *GetName(), *GetNameSafe(out_item.GetItemClass()));
		return true;
	}
	return false;
}

void ACargoTubeStation::LogPortDiagnostics()
{
	auto describe = [](const TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>>& ports)
	{
		TArray<FString> parts;
		for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak : ports)
		{
			const UFGFactoryConnectionComponent* c = weak.Get();
			if (!c) continue;
			const UFGFactoryConnectionComponent* partner = c->GetConnection();
			const TCHAR* dir = c->GetDirection() == EFactoryConnectionDirection::FCD_INPUT ? TEXT("IN")
				: c->GetDirection() == EFactoryConnectionDirection::FCD_OUTPUT ? TEXT("OUT")
				: c->GetDirection() == EFactoryConnectionDirection::FCD_ANY ? TEXT("ANY(hidden)") : TEXT("?");
			parts.Add(FString::Printf(TEXT("%s=%s %s"), *c->GetName(), dir,
				partner ? *FString::Printf(TEXT("belt %s"), *GetNameSafe(partner->GetOwner())) : TEXT("no belt")));
		}
		return parts.IsEmpty() ? FString(TEXT("none found")) : FString::Join(parts, TEXT(", "));
	};
	const int32 ticks = mFactoryTicks.exchange(0);
	mLastSeenFactoryTicks = 0;
	const int32 pulled = mItemsPulled.exchange(0);
	const int32 stock = GetStock();
	const bool anyBelt = GetPortState() != ECargoPortState::NoBelt;
	// Quiet when nothing is going on; always say something when a belt is attached.
	if (!anyBelt && pulled == 0 && stock == mStockAtLastLog) return;
	UE_LOG(LogCargoTube, Log, TEXT("%s port: mode %d | in: %s | out: %s | factory ticks/10s %d | pulled %d | stock %d (was %d)%s"),
		*GetName(), static_cast<int32>(mMode), *(describe(mInputs) + (mModuleInputs.Num() ? TEXT(" + modules: ") + describe(mModuleInputs) : FString())),
		*(describe(mOutputs) + (mModuleOutputs.Num() ? TEXT(" + modules: ") + describe(mModuleOutputs) : FString())), ticks, pulled, stock, mStockAtLastLog,
		mOutputs.Num() && mOutputs[0].IsValid() ? *FString::Printf(TEXT(" | output serves %s"),
			mOutputs[0]->GetInventory() == mInventory ? TEXT("station inventory") : TEXT("empty inventory")) : TEXT(""));
	mStockAtLastLog = stock;
}

void ACargoTubeStation::GetDismantleInventoryReturns(TArray<FInventoryStack>& out_returns) const
{
	Super::GetDismantleInventoryReturns(out_returns);
	if (!IsValid(mInventory)) return;
	TArray<FInventoryStack> stacks;
	mInventory->GetInventoryStacks(stacks);
	out_returns.Append(stacks);
	out_returns.Append(mPendingPodCargo);   // loaded from a save, no pod has taken it yet
}

void ACargoTubeStation::ResolveTube()
{
	const FVector attach = GetActorTransform().TransformPosition(TubeAttachLocal());
	ACargoTubeBuildable* best = nullptr;
	float bestDistSq = FMath::Square(CargoTube::StationAttachToleranceCm);
	float bestAlong = 0.f;
	FVector bestDir = FVector::ZeroVector;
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
			bestDir = spline->GetDirectionAtSplineInputKey(key, ESplineCoordinateSpace::World);
		}
	}
	if (best != mTube.Get())
	{
		mTube = best;
		mTubeDistance = bestAlong;
		UE_LOG(LogCargoTube, Log, TEXT("%s linked to tube %s at %.0f cm (off by %.0f cm)"), *GetName(),
			best ? *best->GetName() : TEXT("none (no cargo tube beside it)"), bestAlong, best ? FMath::Sqrt(bestDistSq) : 0.f);
	}
	// Clamp arms follow the tube's slope. Also fixes stations built level on a sloped tube before the arms could
	// pitch. Capped like placement, so a station on a steeper tube (built before the cap) does not tear its arms off.
	const float pitch = best ? FMath::Clamp(TubePitchFor(bestDir, GetActorRotation()), -CargoTube::StationMaxSlopeDeg,
		CargoTube::StationMaxSlopeDeg) : mClampPitch;
	if (!FMath::IsNearlyEqual(pitch, mClampPitch, 0.01f))
	{
		mClampPitch = pitch;
		PoseClamp(this, mClampPitch);
		FlushNetDormancy();
		UE_LOG(LogCargoTube, Log, TEXT("%s: clamp arms pitched %.2f deg to the tube"), *GetName(), mClampPitch);
	}
}

void ACargoTubeStation::Configure(ECargoStationMode mode, TSubclassOf<UFGItemDescriptor> item, int32 target)
{
	if (!HasAuthority()) return;
	if (item && !AcceptsItem(item))
	{
		UE_LOG(LogCargoTube, Warning, TEXT("%s: %s refused, a %s station cannot hold it"), *GetName(), *item->GetName(),
			IsFluidStation() ? TEXT("fluid") : TEXT("belt"));
		item = mItem;
	}
	mMode = mode;
	mItem = item;
	mTarget = FMath::Max(0, target);
	if (mode != ECargoStationMode::Off) mLastActiveMode = mode;
	ApplyMode();
	FlushNetDormancy();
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
	// The item filter is mInventory->mItemFilter (bound in BeginPlay). Clear the per-slot filters older builds
	// set (saved with the inventory), which drew the requested item as a ghost icon in every empty slot.
	for (int32 i = 0; i < mInventory->GetSizeLinear(); ++i)
		mInventory->SetAllowedItemOnIndex(i, nullptr);

	ApplyPortDirections();

	// Every output of the stack (station and modules) serves the station's inventory in Request. The ports forward
	// peek/grab to their buildable (GrabOutputLocked) instead of reading the inventory themselves: several belts
	// draining one inventory in parallel raced in the game's unlocked grab. The inventory stays set as a fallback
	// for anything that reads it directly; empty while not requesting.
	for (const TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>>* list : {&mOutputs, &mModuleOutputs})
		for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak : *list)
			if (UFGFactoryConnectionComponent* output = weak.Get())
			{
				output->SetForwardPeekAndGrabToBuildable(true);
				output->SetInventoryAccessIndex(INDEX_NONE);
				output->SetInventory(mMode == ECargoStationMode::Request ? mInventory.Get() : mIdleOutputInventory.Get());
			}
	OnModeChanged();
}

void ACargoTubeStation::OnRep_Mode()
{
	ApplyPortDirections();
	OnModeChanged();
}

bool ACargoTubeStation::AcceptsItem(TSubclassOf<UFGItemDescriptor> item) const
{
	if (!item) return false;
	const bool fluid = UFGItemDescriptor::GetForm(item) == EResourceForm::RF_LIQUID || UFGItemDescriptor::GetForm(item) == EResourceForm::RF_GAS;
	return fluid == IsFluidStation();
}

void ACargoTubeStation::OnRep_ClampPitch()
{
	PoseClamp(this, mClampPitch);
}

bool ACargoTubeStation::HasLegs() const
{
	return mFreeStanding && mLegLengths.Num() == CargoTube::StationLegCount;
}

void ACargoTubeStation::OnRep_LegLengths()
{
	// Replicated before BeginPlay on a fresh client actor: BeginPlay makes and poses the legs then.
	if (!HasActorBegunPlay()) return;
	if (mLegMeshes.IsEmpty() && mFreeStanding && mLegLengths.Num() == CargoTube::StationLegCount)
		for (UStaticMeshComponent* leg : MakeLegs(this)) mLegMeshes.Add(leg);
	TArray<UStaticMeshComponent*> legs;
	for (UStaticMeshComponent* leg : mLegMeshes) legs.Add(leg);
	PoseLegs(legs, mLegLengths);
}

namespace
{
	const TCHAR* const LegMeshPath = TEXT("/Game/FactoryGame/Buildable/-Shared/SharedParts/Mesh/FactoryLeg.FactoryLeg");

	/** Leg tops, in the station's frame: footprint corners at its base, StationLegInsetCm in. */
	FVector LegTopLocal(int32 i)
	{
		const float hx = ACargoTubeStation::Footprint().X * 0.5f - CargoTube::StationLegInsetCm;
		const float hy = ACargoTubeStation::Footprint().Y * 0.5f - CargoTube::StationLegInsetCm;
		static const FVector2D signs[] = { { 1.f, 1.f }, { -1.f, 1.f }, { -1.f, -1.f }, { 1.f, -1.f } };
		return FVector(signs[i].X * hx, signs[i].Y * hy, 0.f);
	}
}

bool ACargoTubeStation::TraceLegs(const UWorld* world, const FTransform& stationTransform, const TArray<const AActor*>& ignore, TArray<float>& outLengths)
{
	outLengths.Reset();
	if (!world) return false;
	FCollisionQueryParams params(SCENE_QUERY_STAT(CargoTubeStationLegs), /*complex*/ false);
	for (const AActor* actor : ignore) if (actor) params.AddIgnoredActor(actor);
	bool all = true;
	for (int32 i = 0; i < CargoTube::StationLegCount; ++i)
	{
		const FVector top = stationTransform.TransformPosition(LegTopLocal(i));
		const FVector bottom = top - FVector(0.f, 0.f, CargoTube::StationLegMaxLengthCm);
		FHitResult hit;
		if (world->LineTraceSingleByChannel(hit, top, bottom, ECC_Visibility, params))
			outLengths.Add(FMath::Max(0.f, static_cast<float>(top.Z - hit.ImpactPoint.Z)));
		else
		{
			outLengths.Add(CargoTube::StationLegMaxLengthCm);
			all = false;
		}
	}
	return all;
}

TArray<UStaticMeshComponent*> ACargoTubeStation::MakeLegs(AActor* owner)
{
	TArray<UStaticMeshComponent*> legs;
	if (!owner || !owner->GetRootComponent()) return legs;
	UStaticMesh* mesh = LoadObject<UStaticMesh>(nullptr, LegMeshPath);
	if (!mesh) UE_LOG(LogCargoTube, Warning, TEXT("Leg mesh %s not found; free-standing stations show no legs"), LegMeshPath);
	for (int32 i = 0; i < CargoTube::StationLegCount; ++i)
	{
		UStaticMeshComponent* leg = NewObject<UStaticMeshComponent>(owner, NAME_None, RF_Transient);
		leg->SetMobility(EComponentMobility::Movable);
		leg->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		leg->SetStaticMesh(mesh);
		leg->SetupAttachment(owner->GetRootComponent());
		leg->SetVisibility(false);
		leg->RegisterComponent();
		legs.Add(leg);
	}
	return legs;
}

void ACargoTubeStation::PoseLegs(const TArray<UStaticMeshComponent*>& legs, const TArray<float>& lengths)
{
	const bool show = legs.Num() == CargoTube::StationLegCount && lengths.Num() == CargoTube::StationLegCount;
	for (int32 i = 0; i < legs.Num(); ++i)
	{
		UStaticMeshComponent* leg = legs[i];
		if (!IsValid(leg)) continue;
		const UStaticMesh* mesh = leg->GetStaticMesh();
		if (!show || !mesh || lengths[i] < 1.f)
		{
			leg->SetVisibility(false);
			continue;
		}
		// Scale from the mesh's own bounds, so any pivot and size works: the top of the mesh meets the station's base,
		// the bottom the ground.
		const FBox box = mesh->GetBoundingBox();
		const FVector size = box.GetSize();
		const double across = FMath::Max(1.0, FMath::Max(size.X, size.Y));
		const FVector scale(CargoTube::StationLegWidthCm / across, CargoTube::StationLegWidthCm / across, lengths[i] / FMath::Max(1.0, size.Z));
		const FVector centreXY(box.GetCenter().X * scale.X, box.GetCenter().Y * scale.Y, 0.0);
		leg->SetRelativeScale3D(scale);
		leg->SetRelativeLocationAndRotation(LegTopLocal(i) - centreXY - FVector(0.0, 0.0, box.Max.Z * scale.Z), FRotator::ZeroRotator);
		leg->SetVisibility(true);
	}
}

void ACargoTubeStation::ApplyPortDirections()
{
	// FCD_ANY alone does not stop snapping: in game the belt hologram still picked the hidden component at the
	// shared port spot ("Connecting a conveyor to a connection with direction 'ANY' is not supported") and the
	// belt was left unconnected. So an unused, unconnected component is also parked out of reach, under the
	// station, and comes back to its Blueprint spot when it goes live.
	auto apply = [this](const TArray<TWeakObjectPtr<UFGFactoryConnectionComponent>>& ports, bool live, EFactoryConnectionDirection real)
	{
		for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& weak : ports)
			if (UFGFactoryConnectionComponent* port = weak.Get())
			{
				ApplySharedPortDirection(port, live, real, mPortHomeLocations.Find(weak));
			}
	};
	apply(mInputs, mMode == ECargoStationMode::Supply, EFactoryConnectionDirection::FCD_INPUT);
	apply(mOutputs, mMode == ECargoStationMode::Request, EFactoryConnectionDirection::FCD_OUTPUT);
	// Modules have one shared port too, following the station's mode (registered on every machine).
	for (ACargoTubeStationModule* module : GetModules()) module->ApplyPortDirections(mMode);
}

void ACargoTubeStation::ApplySharedPortDirection(UFGFactoryConnectionComponent* port, bool live, EFactoryConnectionDirection real, const FVector* home)
{
	if (!port) return;
	static const FVector ParkOffset(0.f, 0.f, -5000.f);   // 50 m below: no belt end gets within snap range
	// A belt already on the unused port keeps its real direction (connections only pair INPUT with
	// OUTPUT); it just stops moving: Supply never grabs from the output, Request never from the input.
	const bool active = live || port->IsConnected();
	const EFactoryConnectionDirection wanted = active ? real : EFactoryConnectionDirection::FCD_ANY;
	if (port->GetDirection() != wanted) port->SetDirection(wanted);
	if (!home) return;   // spot unknown: direction only
	const FVector location = active ? *home : *home + ParkOffset;
	if (!port->GetRelativeLocation().Equals(location, 1.f)) port->SetRelativeLocation(location);
}

int32 ACargoTubeStation::GetStock() const
{
	if (!IsValid(mInventory)) return 0;
	if (mMode == ECargoStationMode::Request) return mItem ? mInventory->GetNumItems(mItem) : 0;
	TArray<FInventoryStack> stacks;
	mInventory->GetInventoryStacks(stacks);
	int32 total = 0;
	for (const FInventoryStack& stack : stacks) total += stack.NumItems;
	return total;
}

int32 ACargoTubeStation::GetStockOf(TSubclassOf<UFGItemDescriptor> item) const
{
	return IsValid(mInventory) && item ? mInventory->GetNumItems(item) : 0;
}

void ACargoTubeStation::GetHeldItems(TArray<FItemAmount>& out) const
{
	out.Reset();
	if (!IsValid(mInventory)) return;
	TArray<FInventoryStack> stacks;
	mInventory->GetInventoryStacks(stacks);
	for (const FInventoryStack& stack : stacks)
	{
		const TSubclassOf<UFGItemDescriptor> cls = stack.Item.GetItemClass();
		if (!cls || stack.NumItems <= 0) continue;
		if (FItemAmount* found = out.FindByPredicate([cls](const FItemAmount& a) { return a.ItemClass == cls; })) found->Amount += stack.NumItems;
		else out.Emplace(cls, stack.NumItems);
	}
	out.Sort([](const FItemAmount& a, const FItemAmount& b) { return a.Amount > b.Amount; });
}

int32 ACargoTubeStation::GetUsedSlots() const
{
	if (!IsValid(mInventory)) return 0;
	TArray<FInventoryStack> stacks;
	mInventory->GetInventoryStacks(stacks);
	return stacks.Num();
}

ECargoPortState ACargoTubeStation::GetPortState() const
{
	if (!HasAuthority()) return static_cast<ECargoPortState>(mReplicatedPortState);
	bool in = false, out = false;
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& c : mInputs) in |= c.IsValid() && c->IsConnected();
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& c : mOutputs) out |= c.IsValid() && c->IsConnected();
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& c : mModuleInputs) in |= c.IsValid() && c->IsConnected();
	for (const TWeakObjectPtr<UFGFactoryConnectionComponent>& c : mModuleOutputs) out |= c.IsValid() && c->IsConnected();
	return in && out ? ECargoPortState::Both : in ? ECargoPortState::BeltIn : out ? ECargoPortState::BeltOut : ECargoPortState::NoBelt;
}

void ACargoTubeStation::SetStationName(const FString& name)
{
	if (!HasAuthority()) return;
	FString clean = name.TrimStartAndEnd().Left(NameMaxLength).TrimEnd();
	if (clean.IsEmpty()) clean = FString::Printf(TEXT("%s Station %d"), IsFluidStation() ? TEXT("Fluid") : TEXT("Cargo"), FMath::RandRange(100, 999));
	if (clean == mStationName) return;
	mStationName = clean;
	FlushNetDormancy();
}

bool ACargoTubeStation::ClaimDock(ACargoPod* pod)
{
	if (mDockedPod.IsValid() && mDockedPod.Get() != pod) return false;
	mDockedPod = pod;
	return true;
}

void ACargoTubeStation::ReleaseDock(ACargoPod* pod)
{
	if (mDockedPod.Get() == pod) mDockedPod = nullptr;
}

FVector ACargoTubeStation::GetDockLocation() const
{
	// Station-local: centred along the tube, DockDepthCm in from the tube-side wall, at the tube centre's height
	// (pods ride on the tube axis height, and the docking hatch is centred on it).
	const FVector local(0.f, -Footprint().Y * 0.5f + CargoTube::DockDepthCm, CargoTube::OuterDiameterCm * 0.5f);
	return GetActorTransform().TransformPosition(local);
}

void ACargoTubeStation::SetLinkedSupplier(ACargoTubeStation* supplier)
{
	if (!HasAuthority()) return;
	if (supplier == this || !IsValid(supplier)) supplier = nullptr;
	// A fluid pod cannot load at a belt station, nor a cargo pod at a fluid station.
	if (supplier && supplier->IsFluidStation() != IsFluidStation())
	{
		UE_LOG(LogCargoTube, Warning, TEXT("%s: link to %s refused (%s station)"), *GetName(), *supplier->GetName(),
			supplier->IsFluidStation() ? TEXT("a fluid") : TEXT("a belt"));
		return;
	}
	if (supplier == mLinkedSupplier) return;
	mLinkedSupplier = supplier;
	mNextEstimateAt = 0.0;   // re-estimate the trip on the next slow tick
	FlushNetDormancy();
	UE_LOG(LogCargoTube, Log, TEXT("%s: supplier %s"), *GetName(),
		supplier ? *FString::Printf(TEXT("linked to %s (%s)"), *supplier->GetStationName(), *supplier->GetName()) : TEXT("automatic"));
}

void ACargoTubeStation::GetActiveSuppliers(TArray<ACargoTubeStation*>& out) const
{
	out.Reset();
	if (mMode != ECargoStationMode::Request) return;
	for (const ACargoPod* pod : mPods)
		if (IsValid(pod))
			if (ACargoTubeStation* supplier = pod->GetSupplier(); IsValid(supplier)) out.AddUnique(supplier);
	if (out.IsEmpty())
		if (ACargoTubeStation* current = GetCurrentSupplier()) out.Add(current);
}

namespace
{
	/** What one stop at a supplier costs besides the ride: docking in and out, and the rest there. */
	float SupplierStopSeconds(const FCargoTubeSettings& settings)
	{
		return settings.PodTransferSeconds + 2.f * CargoTube::DockMoveSeconds;
	}
}

int32 ACargoTubeStation::GetReservedStock(TSubclassOf<UFGItemDescriptor> item, const ACargoPod* except) const
{
	if (!item) return 0;
	int32 reserved = 0;
	for (TActorIterator<ACargoPod> it(GetWorld()); it; ++it)
		if (*it != except) reserved += it->GetPendingPickupAt(this, item);
	return reserved;
}

ACargoTubeStation* ACargoTubeStation::ChooseSupplier(bool mustHoldItem, TArray<FCargoTubeLeg>* outLegs, float* outLength,
	const ACargoPod* forPod) const
{
	if (!mTube.IsValid()) return nullptr;
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	const float speed = FMath::Max(1.f, settings.PodMaxSpeedCmPerSec);
	// A round trip: there and back at top speed, a stop at the supplier and one at home (same cost, the unload rest).
	const float fixedSeconds = 2.f * SupplierStopSeconds(settings);
	const int32 capacity = mItem ? FMath::Max(1, UFGItemDescriptor::GetStackSize(mItem) * settings.PodCapacityStacks) : 0;
	const int32 want = FMath::Clamp(forPod ? GetShortageFor(forPod) : GetShortage(), 1, FMath::Max(1, capacity));

	// Best by items per second of round trip, so a nearby station with a handful left loses to a full one a bit
	// further on, and pods spread over the suppliers instead of all chasing the nearest one's last items.
	ACargoTubeStation* best = nullptr;
	float bestRate = -1.f, bestLength = TNumericLimits<float>::Max();
	TArray<FCargoTubeLeg> bestLegs;
	// No station with stock to spare (estimates only): the nearest Supply station at all.
	ACargoTubeStation* nearest = nullptr;
	float nearestLength = TNumericLimits<float>::Max();
	TArray<FCargoTubeLeg> nearestLegs, legs;
	auto consider = [&](ACargoTubeStation* s)
	{
		if (!s || s == this || s->GetMode() != ECargoStationMode::Supply || !s->GetTube() || s->IsFluidStation() != IsFluidStation()) return;
		const int32 spare = mItem ? s->GetStockOf(mItem) - (forPod ? s->GetReservedStock(mItem, forPod) : 0) : 0;
		if (spare <= 0 && (mustHoldItem || best)) return;
		const float length = CargoTubeRouting::FindPath(mTube.Get(), mTubeDistance, s->GetTube(), s->GetTubeDistance(), &legs);
		if (length < 0.f || legs.IsEmpty()) return;
		if (spare <= 0)
		{
			if (length < nearestLength)
			{
				nearest = s;
				nearestLength = length;
				nearestLegs = legs;
			}
			return;
		}
		const float rate = FMath::Min(spare, want) / (2.f * length / speed + fixedSeconds);
		if (rate > bestRate || (FMath::IsNearlyEqual(rate, bestRate) && length < bestLength))
		{
			best = s;
			bestRate = rate;
			bestLength = length;
			bestLegs = legs;
		}
	};
	// Linked: that station or nothing (the pod waits rather than falling back to another supplier).
	if (ACargoTubeStation* linked = GetLinkedSupplier()) consider(linked);
	else for (TActorIterator<ACargoTubeStation> it(GetWorld()); it; ++it) consider(*it);
	if (!best && !mustHoldItem && nearest)
	{
		best = nearest;
		bestLength = nearestLength;
		bestLegs = MoveTemp(nearestLegs);
	}
	if (best)
	{
		if (outLegs) *outLegs = MoveTemp(bestLegs);
		if (outLength) *outLength = bestLength;
	}
	return best;
}

ACargoTubeStation* ACargoTubeStation::ChooseTopUpSupplier(const ACargoTubeBuildable* fromTube, float fromDistance, const ACargoTubeStation* current,
	int32 want, const ACargoPod* pod, TArray<FCargoTubeLeg>& outLegs) const
{
	if (!mTube.IsValid() || !fromTube || !mItem || want <= 0 || GetLinkedSupplier()) return nullptr;
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	const float speed = FMath::Max(1.f, settings.PodMaxSpeedCmPerSec);
	const float stopSeconds = SupplierStopSeconds(settings);
	const int32 capacity = FMath::Max(1, UFGItemDescriptor::GetStackSize(mItem) * settings.PodCapacityStacks);
	ACargoTubeBuildable* from = const_cast<ACargoTubeBuildable*>(fromTube);
	// Going home straight from here: the detour is measured against this.
	const float direct = CargoTubeRouting::FindPath(from, fromDistance, mTube.Get(), mTubeDistance, nullptr);

	ACargoTubeStation* best = nullptr;
	float bestRate = -1.f;
	TArray<FCargoTubeLeg> legs;
	for (TActorIterator<ACargoTubeStation> it(GetWorld()); it; ++it)
	{
		ACargoTubeStation* s = *it;
		if (!s || s == this || s == current || s->GetMode() != ECargoStationMode::Supply || !s->GetTube() || s->IsFluidStation() != IsFluidStation())
			continue;
		const int32 spare = s->GetStockOf(mItem) - s->GetReservedStock(mItem, pod);
		if (spare <= 0) continue;
		const float there = CargoTubeRouting::FindPath(from, fromDistance, s->GetTube(), s->GetTubeDistance(), &legs);
		if (there < 0.f || legs.IsEmpty()) continue;
		// From home to s; also stands in for s back home (lanes run both ways along the same tubes).
		const float fromHome = CargoTubeRouting::FindPath(mTube.Get(), mTubeDistance, s->GetTube(), s->GetTubeDistance(), nullptr);
		if (fromHome < 0.f) continue;
		const float detour = FMath::Max(0.f, there + fromHome - FMath::Max(0.f, direct));
		const float rate = FMath::Min(spare, want) / (detour / speed + stopSeconds);
		// Worth it only if it beats fetching from s on a trip of its own later, which brings a full load.
		const float freshRate = FMath::Min(spare, capacity) / (2.f * fromHome / speed + 2.f * stopSeconds);
		if (rate < freshRate || rate <= bestRate) continue;
		best = s;
		bestRate = rate;
		outLegs = legs;
	}
	return best;
}

int32 ACargoTubeStation::GetCapacityFor(TSubclassOf<UFGItemDescriptor> item) const
{
	return item ? GetInventorySlots() * FMath::Max(1, UFGItemDescriptor::GetStackSize(item)) : 0;
}

int32 ACargoTubeStation::GetTarget() const
{
	return IsTargetFull() ? GetCapacityFor(mItem) : mTarget;
}

int32 ACargoTubeStation::GetShortage() const
{
	return mMode == ECargoStationMode::Request && mItem ? FMath::Max(0, GetTarget() - GetStock()) : 0;
}
