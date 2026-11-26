#pragma once

#include "CoreMinimal.h"
#include "CargoTubeStation.h"
#include "CargoTubeFluidStation.generated.h"

class UFGPipeConnectionFactory;

/**
 * Fluid Tube Station (user request 2026-11-25): the Cargo Tube Station for liquids and gases. Same footprint, tube
 * link, modes, pods, bays, power and window; the belt port is replaced by one two-way pipe port on the outer face
 * (the art's SOCKET_Pipe0), and the inventory only holds fluids (in inventory units, 1 m3 = 1000).
 *
 * Supply: the port is a consumer and pulls whatever fluid its pipe network carries into the station. Request: the port
 * is a producer and pushes the requested fluid out; an empty, untyped network is given that fluid first. Fluid modules
 * (ACargoTubeFluidStationModule) add a pipe port each, all working on the station's inventory, like belt modules do.
 *
 * The port is a vanilla UFGPipeConnectionFactory, the component machines use: it owns its own fluid box and is the
 * fluid integrant itself, so the station is not one and never registers with the pipe subsystem. The network finds the
 * port through the pipe connected to it (AFGPipeSubsystem::RegisterFluidIntegrant walks the pipe's connections).
 *
 * Pods and suppliers pair only with other fluid stations (ACargoTubeStation::IsFluidStation). The pod class is set on
 * the Blueprint (BP_CargoFluidPod: the same ACargoPod with the fluid pod mesh).
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeFluidStation : public ACargoTubeStation
{
	GENERATED_BODY()

public:
	ACargoTubeFluidStation();

	virtual void BeginPlay() override;
	virtual void Tick(float dt) override;
	virtual void Factory_Tick(float dt) override;
	virtual bool IsFluidStation() const override { return true; }

	UFGPipeConnectionFactory* GetPipePort() const { return mPipePort; }
	/** Where the station's pipe port sits, station-local (SOCKET_Pipe0). */
	static FVector PipePortLocation();

	/**
	 * Makes a station or module pipe port a consumer (Supply), a producer (Request) or neither (Off). All machines. Used by
	 * the station for its own port and its modules' ports.
	 */
	static void ApplyPipePortType(UFGPipeConnectionFactory* port, ECargoStationMode mode);

	/** Volume of a port's own fluid box, m3. Big enough that a Mk.2 pipe (600 m3/min) is never starved by it. */
	static constexpr float PortFluidBoxM3 = 10.f;

	/** Sets a pipe port's fluid box volume (a protected EditDefaultsOnly property on the component). */
	static void SetPortFluidBoxVolume(UFGPipeConnectionFactory* port, float m3);

protected:
	virtual void OnModeChanged() override;

private:
	/** Game thread: the station's port plus every fluid module's port, for Factory_Tick. */
	void RefreshPipePorts();
	/** Free room for `fluid` in the station inventory, in inventory units. */
	int32 RoomFor(TSubclassOf<UFGItemDescriptor> fluid) const;

	UPROPERTY(VisibleAnywhere, Category = "CargoTube")
	TObjectPtr<UFGPipeConnectionFactory> mPipePort;

	/**
	 * Written on the game thread (Tick), read in Factory_Tick. Factory ticks never run alongside actor ticks (see
	 * ACargoTubeStation::Factory_Tick), so a plain array is safe here.
	 */
	TArray<TWeakObjectPtr<UFGPipeConnectionFactory>> mPipePorts;
	double mNextPipeRefreshAt = 0.0;

	// Diagnostics (Factory_Tick may run on a worker thread).
	std::atomic<int32> mUnitsPulled{0};
	std::atomic<int32> mUnitsPushed{0};
	double mNextFluidLogAt = 0.0;
};
