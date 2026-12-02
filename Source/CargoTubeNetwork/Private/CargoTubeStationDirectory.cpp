#include "CargoTubeStationDirectory.h"

#include "EngineUtils.h"
#include "Net/UnrealNetwork.h"
#include "Subsystem/SubsystemActorManager.h"

namespace
{
	/** How often the server re-reads its stations. Names, modes and new stations show up within this. */
	constexpr float RefreshSeconds = 1.f;
}

ACargoTubeStationDirectory::ACargoTubeStationDirectory()
{
	ReplicationPolicy = ESubsystemReplicationPolicy::SpawnOnServer_Replicate;
	bAlwaysRelevant = true;   // the whole point: every client gets it, however far from any station
	SetNetUpdateFrequency(2.f);
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
}

ACargoTubeStationDirectory* ACargoTubeStationDirectory::Get(const UObject* worldContext)
{
	UWorld* world = worldContext ? worldContext->GetWorld() : nullptr;
	USubsystemActorManager* manager = world ? world->GetSubsystem<USubsystemActorManager>() : nullptr;
	return manager ? manager->GetSubsystemActor<ACargoTubeStationDirectory>() : nullptr;
}

void ACargoTubeStationDirectory::Tick(float dt)
{
	Super::Tick(dt);
	if (!HasAuthority()) return;
	mTimer -= dt;
	if (mTimer > 0.f) return;
	mTimer = RefreshSeconds;
	Refresh();
}

const TArray<FCargoStationDirEntry>& ACargoTubeStationDirectory::GetEntries()
{
	if (HasAuthority() && mRefreshedFrame != GFrameCounter) Refresh();
	return mEntries;
}

const FCargoStationDirEntry* ACargoTubeStationDirectory::Find(int32 id)
{
	if (id <= 0) return nullptr;
	for (const FCargoStationDirEntry& e : GetEntries())
		if (e.Id == id) return &e;
	return nullptr;
}

const FCargoStationDirEntry* ACargoTubeStationDirectory::Find(const ACargoTubeStation* station)
{
	if (!station) return nullptr;
	for (const FCargoStationDirEntry& e : GetEntries())
		if (e.Station == station) return &e;
	return nullptr;
}

ACargoTubeStation* ACargoTubeStationDirectory::Resolve(int32 id)
{
	if (!HasAuthority()) return nullptr;
	const FCargoStationDirEntry* e = Find(id);
	ACargoTubeStation* station = e ? e->Station.Get() : nullptr;
	return IsValid(station) ? station : nullptr;
}

int32 ACargoTubeStationDirectory::IdOf(const ACargoTubeStation* station)
{
	ACargoTubeStationDirectory* directory = station ? Get(station) : nullptr;
	const FCargoStationDirEntry* e = directory ? directory->Find(station) : nullptr;
	return e ? e->Id : 0;
}

FString ACargoTubeStationDirectory::NameOf(const UObject* worldContext, int32 id)
{
	ACargoTubeStationDirectory* directory = Get(worldContext);
	const FCargoStationDirEntry* e = directory ? directory->Find(id) : nullptr;
	return e ? e->Name : FString();
}

void ACargoTubeStationDirectory::Refresh()
{
	mRefreshedFrame = GFrameCounter;
	UWorld* world = GetWorld();
	if (!world) return;

	TArray<FCargoStationDirEntry> fresh;
	fresh.Reserve(mEntries.Num() + 4);
	for (TActorIterator<ACargoTubeStation> it(world); it; ++it)
	{
		ACargoTubeStation* station = *it;
		if (!IsValid(station) || station->IsActorBeingDestroyed()) continue;
		int32& id = mIds.FindOrAdd(station);
		if (id == 0) id = mNextId++;
		FCargoStationDirEntry& e = fresh.AddDefaulted_GetRef();
		e.Id = id;
		e.Station = station;
		e.Name = station->GetStationName();
		e.Location = station->GetActorLocation();
		e.Fluid = station->IsFluidStation();
		e.Mode = station->GetMode();
	}
	// Links by Id, once every station has one.
	auto idOf = [this](const ACargoTubeStation* s) { const int32* id = s ? mIds.Find(s) : nullptr; return id ? *id : 0; };
	TArray<ACargoTubeStation*> active;
	for (FCargoStationDirEntry& e : fresh)
	{
		e.LinkedSupplierId = idOf(e.Station->GetLinkedSupplier());
		e.CurrentSupplierId = idOf(e.Station->GetCurrentSupplier());
		e.Station->GetActiveSuppliers(active);
		for (const ACargoTubeStation* s : active)
			if (const int32 id = idOf(s)) e.ActiveSupplierIds.AddUnique(id);
		e.ActiveSupplierIds.Sort();   // a stable order, so SameAs does not see a change where there is none
	}
	// Ids of dismantled stations are never reused, so a client holding an old Id cannot hit a different station.
	for (auto it = mIds.CreateIterator(); it; ++it)
		if (!it.Key().IsValid()) it.RemoveCurrent();
	fresh.Sort([](const FCargoStationDirEntry& a, const FCargoStationDirEntry& b) { return a.Id < b.Id; });

	bool same = fresh.Num() == mEntries.Num();
	for (int32 i = 0; same && i < fresh.Num(); ++i) same = fresh[i].SameAs(mEntries[i]);
	if (same) return;
	mEntries = MoveTemp(fresh);
	ForceNetUpdate();
}

void ACargoTubeStationDirectory::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	// DOREPLIFETIME expands to OutLifetimeProps by name: the parameter must be called that.
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACargoTubeStationDirectory, mEntries);
}
