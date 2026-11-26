#include "CargoTubeSound.h"

#include "AkAudioEvent.h"
#include "AkGameplayStatics.h"
#include "CargoTubeNetwork.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

// Paths from `UnrealPak FactoryGame-Windows.utoc -List` (game 1.2). Scripts/check_station_ui.py checks they load.
namespace CargoTubeSound
{
	const TCHAR* WindowOpen = TEXT("/Game/WwiseAudio/Events/Interface/Factory_Interact/Play_UI_FactoryInteract_Open.Play_UI_FactoryInteract_Open");
	const TCHAR* WindowClose = TEXT("/Game/WwiseAudio/Events/Interface/Factory_Interact/Play_UI_FactoryInteract_Close.Play_UI_FactoryInteract_Close");
	const TCHAR* Click = TEXT("/Game/WwiseAudio/Events/Interface/MainMenu/Play_UI_MainMenu_Click.Play_UI_MainMenu_Click");
	const TCHAR* StandbyOn = TEXT("/Game/WwiseAudio/Events/Interface/StandbyButton/Play_UI_StandBy_Ticked.Play_UI_StandBy_Ticked");
	const TCHAR* StandbyOff = TEXT("/Game/WwiseAudio/Events/Interface/StandbyButton/Play_UI_StandBy_UnTicked.Play_UI_StandBy_UnTicked");
	const TCHAR* MassTransfer = TEXT("/Game/WwiseAudio/Events/Interface/ItemTransfer/Play_UI_GrabAllDumpAll.Play_UI_GrabAllDumpAll");
	const TCHAR* HatchOpen = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/Doors/Play_B_Doors_Opening.Play_B_Doors_Opening");
	const TCHAR* HatchClose = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/Doors/Play_B_Doors_Closing.Play_B_Doors_Closing");
	const TCHAR* Docking = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/Drone/Station/Play_Drone_Station_Docking.Play_Drone_Station_Docking");
	const TCHAR* Depart = TEXT("/Game/WwiseAudio/Events/Buildable/Buildable_Factory/Factory/Hypertube/SFX/Sfx_HyperTube_Junction_Whoosh.Sfx_HyperTube_Junction_Whoosh");
	const TCHAR* Load = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/LoadStation/LoadingStation_Truck/Play_F_LoadingStation_Truck_Arm_Pickup_Box.Play_F_LoadingStation_Truck_Arm_Pickup_Box");
	const TCHAR* Unload = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/LoadStation/LoadingStation_Truck/Play_F_LoadingStation_Truck_Arm_Unload_Box.Play_F_LoadingStation_Truck_Arm_Unload_Box");

	// A drone's flight loop (3D, with the drone's attenuation and Wwise voice limits, so many pods do not stack up).
	const TCHAR* TravelLoop = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/Drone/Transport/Play_Drone_Transport_BlastOff.Play_Drone_Transport_BlastOff");
	const TCHAR* TravelLoopStop = TEXT("/Game/WwiseAudio/Events/Buildable/Factory/Drone/Transport/Stop_Drone_Transport_BlastOff.Stop_Drone_Transport_BlastOff");

	namespace
	{
		UAkAudioEvent* Load_(const TCHAR* path)
		{
			UAkAudioEvent* event = LoadObject<UAkAudioEvent>(nullptr, path);
			if (!event) UE_LOG(LogCargoTube, Warning, TEXT("Sound event %s did not load"), path);
			return event;
		}

		// Not every borrowed event is 3D: Depart (the hypertube whoosh) is a 2D sound the game plays on the riding
		// player, so posted on a pod it was heard at full volume anywhere on the map. Pod one-shots are skipped
		// beyond this distance from the local camera. The 3D ones are inaudible well before it anyway.
		constexpr double MaxOneShotDistance = 5000.0;   // 50 m

		bool IsNearLocalView(const UWorld* world, const AActor* actor)
		{
			for (FConstPlayerControllerIterator it = world->GetPlayerControllerIterator(); it; ++it)
			{
				const APlayerController* pc = it->Get();
				if (!pc || !pc->IsLocalController()) continue;
				if (pc->GetPawn() == actor) return true;
				FVector viewLocation;
				FRotator viewRotation;
				pc->GetPlayerViewPoint(viewLocation, viewRotation);
				if (FVector::DistSquared(viewLocation, actor->GetActorLocation()) <= FMath::Square(MaxOneShotDistance)) return true;
			}
			return false;
		}
	}

	void PlayOn(AActor* actor, const TCHAR* eventPath)
	{
		UWorld* world = actor ? actor->GetWorld() : nullptr;
		if (!world || world->GetNetMode() == NM_DedicatedServer) return;
		// The travel loop and its stop always post: a skipped start would leave a pod silent when it flies past, a
		// skipped stop would leave the loop running.
		const bool loop = eventPath == TravelLoop || eventPath == TravelLoopStop;
		if (!loop && !IsNearLocalView(world, actor)) return;
		if (UAkAudioEvent* event = Load_(eventPath))
		{
			int32 playingId = 0;
			UAkGameplayStatics::PostAkEvent(event, actor, 0, FOnAkPostEventCallback(), TArray<FAkExternalSourceInfo>(), playingId, true);
		}
	}

	void PlayUI(const APlayerController* pc, const TCHAR* eventPath)
	{
		if (pc && pc->IsLocalController()) PlayOn(pc->GetPawn(), eventPath);
	}
}
