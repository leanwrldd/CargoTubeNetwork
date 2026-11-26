#include "CargoTubeFluidStation.h"

#include "CargoTubeConstants.h"
#include "CargoTubeFluidStationModule.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeStationModule.h"
#include "FGInventoryComponent.h"
#include "FGPipeConnectionFactory.h"
#include "FGPipeSubsystem.h"
#include "Resources/FGItemDescriptor.h"

FVector ACargoTubeFluidStation::PipePortLocation()
{
	return FVector(0.f, CargoTube::StationDepthCm * 0.5f, CargoTube::FluidStationPipeZCm);
}

void ACargoTubeFluidStation::SetPortFluidBoxVolume(UFGPipeConnectionFactory* port, float m3)
{
	if (!port) return;
	if (FFloatProperty* prop = FindFProperty<FFloatProperty>(UFGPipeConnectionFactory::StaticClass(), TEXT("mFluidBoxVolume")))
		prop->SetPropertyValue_InContainer(port, m3);
	else if (port->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		UE_LOG(LogCargoTube, Error, TEXT("UFGPipeConnectionFactory::mFluidBoxVolume not found; the pipe port keeps its default volume"));
}

void ACargoTubeFluidStation::ApplyPipePortType(UFGPipeConnectionFactory* port, ECargoStationMode mode)
{
	if (!port) return;
	const EPipeConnectionType wanted = mode == ECargoStationMode::Supply ? EPipeConnectionType::PCT_CONSUMER
		: mode == ECargoStationMode::Request ? EPipeConnectionType::PCT_PRODUCER : EPipeConnectionType::PCT_ANY;
	if (port->GetPipeConnectionType() != wanted) port->SetPipeConnectionType(wanted);
}

ACargoTubeFluidStation::ACargoTubeFluidStation()
{
	// One two-way pipe port on the outer face (+Y), facing out, where the art has SOCKET_Pipe0. The Blueprint has
	// no belt port components (Input0 / Output0), so the base class finds none and its belt logic stays idle.
	mPipePort = CreateDefaultSubobject<UFGPipeConnectionFactory>(TEXT("Pipe0"));
	mPipePort->SetupAttachment(RootComponent);
	mPipePort->SetRelativeLocationAndRotation(PipePortLocation(), FRotator(0.f, 90.f, 0.f));
	mPipePort->SetPipeConnectionType(EPipeConnectionType::PCT_ANY);   // Off until BeginPlay applies the mode
	SetPortFluidBoxVolume(mPipePort, PortFluidBoxM3);
}

void ACargoTubeFluidStation::BeginPlay()
{
	Super::BeginPlay();   // applies the mode, which calls OnModeChanged
	RefreshPipePorts();
	OnModeChanged();
	if (HasAuthority())
		UE_LOG(LogCargoTube, Log, TEXT("%s (fluid) ready: pipe port %s, network %d"), *GetName(),
			IsValid(mPipePort) ? (mPipePort->IsConnected() ? TEXT("connected") : TEXT("free")) : TEXT("MISSING"),
			IsValid(mPipePort) ? mPipePort->GetPipeNetworkID() : -1);
}

void ACargoTubeFluidStation::OnModeChanged()
{
	ApplyPipePortType(mPipePort, GetMode());
	for (ACargoTubeStationModule* module : GetModules())
		if (const ACargoTubeFluidStationModule* fluid = Cast<ACargoTubeFluidStationModule>(module))
			ApplyPipePortType(fluid->GetPipePort(), GetMode());
}

void ACargoTubeFluidStation::RefreshPipePorts()
{
	mPipePorts.Reset();
	if (IsValid(mPipePort)) mPipePorts.Add(mPipePort);
	for (ACargoTubeStationModule* module : GetModules())
		if (const ACargoTubeFluidStationModule* fluid = Cast<ACargoTubeFluidStationModule>(module))
			if (UFGPipeConnectionFactory* port = fluid->GetPipePort()) mPipePorts.Add(port);
}

void ACargoTubeFluidStation::Tick(float dt)
{
	Super::Tick(dt);
	const double now = FPlatformTime::Seconds();
	if (now < mNextPipeRefreshAt) return;
	mNextPipeRefreshAt = now + 1.0;
	RefreshPipePorts();
	OnModeChanged();   // 1 Hz, all machines: modules stacked since get the right port type
	if (!HasAuthority()) return;

	// Request into an empty pipe network: the network has no fluid type yet, so nothing can be pushed. Give it ours
	// (game thread only: the pipe subsystem is not safe from Factory_Tick). Factory_Tick waits until the port reports it.
	const TSubclassOf<UFGItemDescriptor> item = GetItem();
	if (GetMode() == ECargoStationMode::Request && item && GetStockOf(item) > 0)
		if (AFGPipeSubsystem* pipes = AFGPipeSubsystem::Get(GetWorld()))
			for (const TWeakObjectPtr<UFGPipeConnectionFactory>& weak : mPipePorts)
				if (UFGPipeConnectionFactory* port = weak.Get(); port && port->IsConnected() && !port->GetFluidDescriptor()
					&& port->GetPipeNetworkID() != INDEX_NONE)
				{
					pipes->TrySetNetworkFluidDescriptor(port->GetPipeNetworkID(), item);
					UE_LOG(LogCargoTube, Log, TEXT("%s: gave untyped pipe network %d the fluid %s"), *GetName(), port->GetPipeNetworkID(), *item->GetName());
				}

	if (now >= mNextFluidLogAt)
	{
		mNextFluidLogAt = now + 10.0;
		const int32 pulled = mUnitsPulled.exchange(0);
		const int32 pushed = mUnitsPushed.exchange(0);
		TArray<FString> parts;
		for (const TWeakObjectPtr<UFGPipeConnectionFactory>& weak : mPipePorts)
			if (const UFGPipeConnectionFactory* port = weak.Get())
				parts.Add(FString::Printf(TEXT("%s=%s net %d %s"), *port->GetName(), port->IsConnected() ? TEXT("pipe") : TEXT("free"),
					port->GetPipeNetworkID(), *GetNameSafe(port->GetFluidDescriptor())));
		if (pulled || pushed || parts.ContainsByPredicate([](const FString& s) { return s.Contains(TEXT("=pipe")); }))
			UE_LOG(LogCargoTube, Log, TEXT("%s fluid: mode %d | %s | pulled %.1f m3, pushed %.1f m3 in 10 s | stock %.1f m3"), *GetName(),
				static_cast<int32>(GetMode()), *FString::Join(parts, TEXT(", ")), pulled / 1000.f, pushed / 1000.f, GetStock() / 1000.f);
	}
}

int32 ACargoTubeFluidStation::RoomFor(TSubclassOf<UFGItemDescriptor> fluid) const
{
	UFGInventoryComponent* inventory = GetStationInventory();
	if (!IsValid(inventory) || !fluid || !inventory->IsItemAllowed(fluid)) return 0;
	int64 room = 0;
	for (int32 i = 0; i < inventory->GetSizeLinear(); ++i)
	{
		const int32 size = inventory->GetSlotSize(i, fluid);
		FInventoryStack stack;
		if (!inventory->GetStackFromIndex(i, stack) || !stack.HasItems()) room += size;
		else if (stack.Item.GetItemClass() == fluid) room += FMath::Max(0, size - stack.NumItems);
	}
	return static_cast<int32>(FMath::Min<int64>(room, MAX_int32));
}

void ACargoTubeFluidStation::Factory_Tick(float dt)
{
	Super::Factory_Tick(dt);   // belt pull: no belt ports here, so nothing
	if (!HasAuthority()) return;
	UFGInventoryComponent* inventory = GetStationInventory();
	if (!IsValid(inventory)) return;
	const ECargoStationMode mode = GetMode();
	if (mode == ECargoStationMode::Off) return;

	for (const TWeakObjectPtr<UFGPipeConnectionFactory>& weak : mPipePorts)
	{
		UFGPipeConnectionFactory* port = weak.Get();
		if (!port || !port->IsConnected()) continue;
		const TSubclassOf<UFGItemDescriptor> network = port->GetFluidDescriptor();
		if (mode == ECargoStationMode::Supply)
		{
			// Take whatever the network carries, as long as it fits.
			if (!network || !AcceptsItem(network)) continue;
			const int32 room = RoomFor(network);
			if (room <= 0) continue;
			FInventoryStack pulled;
			if (!port->Factory_PullPipeInput(dt, pulled, network, room) || !pulled.HasItems()) continue;
			const int32 added = inventory->AddStack(pulled, /*allowPartialAdd*/ true);
			mUnitsPulled.fetch_add(added);
		}
		else   // Request: push the requested fluid, once the network carries it (see Tick)
		{
			const TSubclassOf<UFGItemDescriptor> item = GetItem();
			if (!item || network != item) continue;
			const int32 have = inventory->GetNumItems(item);
			if (have <= 0) break;
			const int32 pushed = port->Factory_PushPipeOutput(dt, FInventoryStack(have, item));
			if (pushed <= 0) continue;
			inventory->Remove(item, pushed);
			mUnitsPushed.fetch_add(pushed);
		}
	}
}
