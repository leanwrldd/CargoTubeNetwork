#pragma once

#include "CoreMinimal.h"

class AActor;
class APlayerController;
class UObject;

/**
 * Base-game Wwise events (cooked into the game, referenced by path). The CSS engine has no PostEvent; these use
 * UAkGameplayStatics::PostAkEvent / PostAkEventAtLocation. Nothing plays on a dedicated server.
 */
namespace CargoTubeSound
{
	// Window (2D, on the local player).
	extern const TCHAR* WindowOpen;
	extern const TCHAR* WindowClose;
	extern const TCHAR* Click;
	extern const TCHAR* StandbyOn;
	extern const TCHAR* StandbyOff;
	extern const TCHAR* MassTransfer;
	// Pods (3D, at the pod).
	extern const TCHAR* HatchOpen;
	extern const TCHAR* HatchClose;
	extern const TCHAR* Docking;
	extern const TCHAR* Depart;
	extern const TCHAR* Load;
	extern const TCHAR* Unload;
	extern const TCHAR* TravelLoop;
	extern const TCHAR* TravelLoopStop;

	/** One-shot that follows `actor` (its root). */
	void PlayOn(AActor* actor, const TCHAR* eventPath);
	/** One-shot for the local player's UI (follows their pawn). */
	void PlayUI(const APlayerController* pc, const TCHAR* eventPath);
}
