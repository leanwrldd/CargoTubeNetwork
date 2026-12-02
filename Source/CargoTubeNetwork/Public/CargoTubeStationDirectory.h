#pragma once

#include "CoreMinimal.h"
#include "CargoTubeStation.h"
#include "Subsystem/ModSubsystem.h"
#include "CargoTubeStationDirectory.generated.h"

/** One station as every player sees it, near or far. */
USTRUCT()
struct CARGOTUBENETWORK_API FCargoStationDirEntry
{
	GENERATED_BODY()

	/** Server-assigned for this session, never saved. What clients send back to name a station they may not have. */
	UPROPERTY() int32 Id = 0;
	/** Null on a client while the station is out of its replication range. */
	UPROPERTY() TObjectPtr<ACargoTubeStation> Station = nullptr;
	UPROPERTY() FString Name;
	UPROPERTY() FVector_NetQuantize Location = FVector::ZeroVector;
	UPROPERTY() bool Fluid = false;
	UPROPERTY() ECargoStationMode Mode = ECargoStationMode::Off;
	/** Request stations: the supplier it is linked to, and the one it fetches from right now (0 = none). */
	UPROPERTY() int32 LinkedSupplierId = 0;
	UPROPERTY() int32 CurrentSupplierId = 0;
	/** Request stations: every supplier its pods fetch from right now (ACargoTubeStation::GetActiveSuppliers). */
	UPROPERTY() TArray<int32> ActiveSupplierIds;

	bool SameAs(const FCargoStationDirEntry& o) const
	{
		return Id == o.Id && Station == o.Station && Name == o.Name && Fluid == o.Fluid && Mode == o.Mode
			&& LinkedSupplierId == o.LinkedSupplierId && CurrentSupplierId == o.CurrentSupplierId
			&& ActiveSupplierIds == o.ActiveSupplierIds
			&& FVector(Location).Equals(o.Location, 1.f);
	}
};

/**
 * Every station in the world, replicated to every client.
 *
 * Why: Satisfactory only replicates buildings near a player, so on a client TActorIterator<ACargoTubeStation> finds the
 * stations around them and nothing else (47 in the save, 15 in a friend's pioneer transport list). The server walks
 * its stations on a short timer and replicates this small list instead; clients read it to list and map stations, and
 * name a far station by Id when they ask the server for something (UCargoTubeRemoteCallObject).
 */
UCLASS()
class CARGOTUBENETWORK_API ACargoTubeStationDirectory : public AModSubsystem
{
	GENERATED_BODY()

public:
	ACargoTubeStationDirectory();

	static ACargoTubeStationDirectory* Get(const UObject* worldContext);

	/** The list. On the server it is refreshed first if it is older than a frame, so the host never sees a stale one. */
	const TArray<FCargoStationDirEntry>& GetEntries();
	/** The entry for a station or Id, or null. */
	const FCargoStationDirEntry* Find(int32 id);
	const FCargoStationDirEntry* Find(const ACargoTubeStation* station);
	/** Server: the station an Id names, or null if it is gone. */
	ACargoTubeStation* Resolve(int32 id);
	/** A station's Id, 0 if it is not listed (yet). */
	static int32 IdOf(const ACargoTubeStation* station);
	/** A listed station's name, empty if the Id is unknown. */
	static FString NameOf(const UObject* worldContext, int32 id);

	virtual void Tick(float dt) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& out) const override;

private:
	void Refresh();

	UPROPERTY(Replicated)
	TArray<FCargoStationDirEntry> mEntries;

	/** Server: Ids handed out so far. */
	TMap<TWeakObjectPtr<ACargoTubeStation>, int32> mIds;
	int32 mNextId = 1;
	uint64 mRefreshedFrame = MAX_uint64;
	float mTimer = 0.f;
};
