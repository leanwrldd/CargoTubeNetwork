#pragma once

#include "CoreMinimal.h"
#include "FGRemoteCallObject.h"
#include "CargoTubeStation.h"
#include "CargoTubeRemoteCallObject.generated.h"

class APlayerController;
class UFGItemDescriptor;

/**
 * Client -> server path for the station UI. Registered for every player by UCargoTubeGameInstanceModule
 * (SML's RemoteCallObjects list), so each player controller owns one and can call Server functions on it.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeRemoteCallObject : public UFGRemoteCallObject
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(Server, Reliable)
	void Server_ConfigureStation(ACargoTubeStation* station, ECargoStationMode mode, TSubclassOf<UFGItemDescriptor> item, int32 target);

	UFUNCTION(Server, Reliable)
	void Server_SetStationName(ACargoTubeStation* station, const FString& name);

	/**
	 * Renames any station on the network from the Stations tab of `origin`'s window. The player must be in reach of
	 * `origin`; the renamed station goes by directory Id (see Server_LinkSupplier) and can be anywhere.
	 */
	UFUNCTION(Server, Reliable)
	void Server_RenameStation(ACargoTubeStation* origin, int32 stationId, const FString& name);

	/** Same routing as RequestConfigure. False if it could not be sent (or, with authority, no such station). */
	static bool RequestRenameStation(APlayerController* pc, ACargoTubeStation* origin, int32 stationId, const FString& name);

	/**
	 * Links a request station to one supply station (0 = automatic). The supplier goes by its ACargoTubeStationDirectory
	 * Id: it can be anywhere on the map, and a client only has the stations near it, so a pointer to it could not be sent.
	 */
	UFUNCTION(Server, Reliable)
	void Server_LinkSupplier(ACargoTubeStation* station, int32 supplierId);

	/** Same routing as RequestConfigure. supplierId 0 = automatic. */
	static bool RequestLinkSupplier(APlayerController* pc, ACargoTubeStation* station, int32 supplierId);
	/** Pointer form (null = automatic), for a supplier this machine has; looked up in the directory. */
	static bool RequestLinkSupplier(APlayerController* pc, ACargoTubeStation* station, ACargoTubeStation* supplier);

	/** Moves as much as fits of one stack between a station and the player's own inventory (either way). */
	UFUNCTION(Server, Reliable)
	void Server_MoveStack(ACargoTubeStation* station, UFGInventoryComponent* from, int32 fromIndex, UFGInventoryComponent* to);

	/** Moves every stack of `item` between the station and the player's inventory (vanilla double-click). */
	UFUNCTION(Server, Reliable)
	void Server_MoveAllOfType(ACargoTubeStation* station, UFGInventoryComponent* from, UFGInventoryComponent* to, TSubclassOf<UFGItemDescriptor> item);

	static bool RequestMoveAllOfType(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from, UFGInventoryComponent* to,
		TSubclassOf<UFGItemDescriptor> item);
	static bool MoveAllOfType(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from, UFGInventoryComponent* to,
		TSubclassOf<UFGItemDescriptor> item);

	/** Same routing as RequestConfigure: direct with authority, else through the player's RCO. */
	static bool RequestSetName(APlayerController* pc, ACargoTubeStation* station, const FString& name);
	static bool RequestMoveStack(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from, int32 fromIndex, UFGInventoryComponent* to);

	/** Server side of a move: checks it is station <-> this player's inventory, then moves what the target accepts. */
	static bool MoveStack(APlayerController* pc, ACargoTubeStation* station, UFGInventoryComponent* from, int32 fromIndex, UFGInventoryComponent* to);

	/**
	 * Configures a station from any machine: directly when this machine has authority (single player, host),
	 * through the player's RCO otherwise. Returns false if the request could not be sent.
	 */
	static bool RequestConfigure(APlayerController* pc, ACargoTubeStation* station, ECargoStationMode mode,
		TSubclassOf<UFGItemDescriptor> item, int32 target);

	/**
	 * Pioneer transport: ride a pod from `origin` (the player stands at it, so the client has it) to the station with
	 * directory Id `destinationId` (usually far away, so the client may not have it; see Server_LinkSupplier).
	 */
	UFUNCTION(Server, Reliable)
	void Server_RequestPassengerTrip(ACargoTubeStation* origin, int32 destinationId);

	/** The server refused a ride; shown to the player in chat. */
	UFUNCTION(Client, Reliable)
	void Client_PassengerTripRefused(const FString& reason);

	/**
	 * Same routing as RequestConfigure. With authority the answer is known at once: false and outError set when refused.
	 * On a client it is sent (true) and a refusal comes back in chat.
	 */
	static bool RequestPassengerTrip(APlayerController* pc, ACargoTubeStation* origin, int32 destinationId, FString& outError);
	/** Pointer form, for a destination this machine has; looked up in the directory. */
	static bool RequestPassengerTrip(APlayerController* pc, ACargoTubeStation* origin, ACargoTubeStation* destination, FString& outError);

	/** A system line in the local player's chat. */
	static void ShowLocalMessage(const UObject* worldContext, const FString& text);

private:
	/** An RCO needs at least one replicated property, or it never replicates to its owning client. */
	UPROPERTY(Replicated)
	bool mForceNetField_UCargoTubeRemoteCallObject = false;
};
