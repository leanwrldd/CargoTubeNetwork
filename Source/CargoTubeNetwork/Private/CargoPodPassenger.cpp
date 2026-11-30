// Pioneer transport: a pod of its own carries one pioneer from the station they stand at to any station on the network.
// DESIGN.md "Pioneer transport". Motion, lanes, junction booking, docking moves, sounds and client smoothing are the
// cargo pod's own (CargoPod.cpp); this file adds the passenger trip, seating the pioneer, and the rider's chase camera.

#include "CargoPod.h"

#include "Camera/CameraComponent.h"
#include "CargoPassengerHud.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeRouting.h"
#include "CargoTubeSettings.h"
#include "CargoTubeStation.h"
#include "CargoTubeStationModule.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGCharacterMovementComponent.h"
#include "FGCharacterPlayer.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"

namespace
{
	/** The pioneer must stand this close to the origin station to depart (same reach as configuring it). */
	constexpr float BoardReachCm = 5000.f;
	/** Camera blend from the pioneer's eyes out to the chase view, before the hatch opens. */
	constexpr float BoardingSeconds = 0.9f;
	/** The pod stays this long after the pioneer stepped out, so the clear replicates before it goes. */
	constexpr float ArrivedLingerSeconds = 2.f;
	/** View blends (seconds). */
	constexpr float BlendOutSeconds = 0.8f;
	constexpr float BlendBackSeconds = 0.6f;
	// Chase camera: behind and above the pod, inside the tube (single-sided tube walls are see-through from inside).
	constexpr float ChaseArmCm = CargoTube::PodLengthCm * 1.9f;
	constexpr float ChaseLiftCm = CargoTube::PodDiameterCm * 0.55f;
	constexpr float ChasePitchDeg = -10.f;
	constexpr float BaseFov = 88.f;
	constexpr float SpeedFovKick = 18.f;
	/** After stepping out: for this long, a pioneer moving faster than this is stopped (a launch, never a jump). */
	constexpr float StepOutGuardSeconds = 1.f;
	constexpr float StepOutMaxSpeedCm = 3000.f;

	/**
	 * Every velocity the pioneer's movement keeps, to zero. Satisfactory's movement keeps its own copy beside the
	 * engine's (mBaseVelocity, "without external influence like conveyor belts"), which StopMovementImmediately leaves
	 * alone. It is protected; reach it through reflection, as with mAllowDaisyChaining.
	 */
	void StopPioneer(UCharacterMovementComponent* movement)
	{
		if (!movement) return;
		movement->StopMovementImmediately();
		movement->ClearAccumulatedForces();
		static const FStructProperty* baseVelocity = [] {
			const FStructProperty* p = FindFProperty<FStructProperty>(UFGCharacterMovementComponent::StaticClass(), TEXT("mBaseVelocity"));
			return p && p->Struct == TBaseStructure<FVector>::Get() ? p : nullptr;
		}();
		if (baseVelocity && movement->IsA<UFGCharacterMovementComponent>())
			*baseVelocity->ContainerPtrToValuePtr<FVector>(movement) = FVector::ZeroVector;
	}

	/** Same as CargoPod.cpp: square to the station, facing whichever way of its X is closest to `forward`. */
	FQuat FacingIn(const AActor* station, const FVector& forward)
	{
		const FVector x = station->GetActorForwardVector();
		return FRotationMatrix::MakeFromXZ(FVector::DotProduct(forward, x) >= 0.f ? x : -x, station->GetActorUpVector()).ToQuat();
	}

	/**
	 * Seconds to ride `distance` from `speed`, accelerating to max and braking to stop at the end (no junction waits).
	 * Closed form of the pod's own speed profile, cheap enough for every tick.
	 */
	float RideSeconds(float distance, float speed, float maxSpeed, float accel, float decel)
	{
		if (distance <= 0.f) return 0.f;
		accel = FMath::Max(accel, 1.f);
		decel = FMath::Max(decel, 1.f);
		speed = FMath::Clamp(speed, 0.f, maxSpeed);
		const float accelDist = (FMath::Square(maxSpeed) - FMath::Square(speed)) / (2.f * accel);
		const float brakeDist = FMath::Square(maxSpeed) / (2.f * decel);
		if (accelDist + brakeDist <= distance)
			return (maxSpeed - speed) / accel + (distance - accelDist - brakeDist) / maxSpeed + maxSpeed / decel;
		// Never reaches max: peak where the accelerating and braking curves meet.
		const float peak = FMath::Sqrt(FMath::Max(0.f, (2.f * distance + FMath::Square(speed) / accel) / (1.f / accel + 1.f / decel)));
		return FMath::Max(0.f, (peak - speed) / accel) + peak / decel;
	}
}

// ------------------------------------------------------------------------------------------------ server: start

FString ACargoPod::StartPassengerTrip(APlayerController* pc, ACargoTubeStation* origin, ACargoTubeStation* destination)
{
	ACharacter* character = pc ? pc->GetCharacter() : nullptr;
	if (!IsValid(origin) || !IsValid(destination)) return TEXT("That station is gone.");
	if (origin == destination) return TEXT("You are already at this station.");
	if (!character) return TEXT("No pioneer to send.");
	if (const AFGCharacterBase* fg = Cast<AFGCharacterBase>(character); fg && !fg->IsAliveAndWell()) return TEXT("Pioneers need a pulse to ride.");
	if (const AFGCharacterPlayer* player = Cast<AFGCharacterPlayer>(character); player && player->IsDrivingVehicle()) return TEXT("Leave the vehicle first.");
	if (FindRideOf(character) || character->GetAttachParentActor()) return TEXT("You are already riding.");
	if (FVector::Dist(character->GetActorLocation(), origin->GetActorLocation()) > BoardReachCm) return TEXT("Stand next to the station to depart.");
	if (!origin->GetTube()) return TEXT("This station is not on a tube.");
	if (!destination->GetTube()) return TEXT("The destination is not on a tube.");
	if (!origin->HasGridPower()) return TEXT("This station has no power.");

	TArray<FCargoTubeLeg> legs;
	const float length = CargoTubeRouting::FindPath(origin->GetTube(), origin->GetTubeDistance(), destination->GetTube(), destination->GetTubeDistance(), &legs);
	if (length < 0.f || legs.IsEmpty()) return TEXT("No tube route to that station.");

	UWorld* world = origin->GetWorld();
	TSubclassOf<ACargoPod> podClass = origin->GetPodClass();
	if (!podClass) podClass = destination->GetPodClass();
	if (!podClass) podClass = ACargoPod::StaticClass();
	FActorSpawnParameters params;
	params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// Square in the origin's dock, nose along the first leg (undocking then turns it onto the tube, as cargo pods do).
	FVector firstPoint, firstDir;
	if (!LegPoint(legs[0], legs[0].From, firstPoint, firstDir)) firstDir = origin->GetActorForwardVector();
	const FTransform spawnAt(FacingIn(origin, firstDir), origin->GetDockLocation());
	ACargoPod* pod = world ? world->SpawnActor<ACargoPod>(podClass, spawnAt, params) : nullptr;
	if (!pod) return TEXT("The pod could not be made.");

	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(origin);
	pod->mPassengerTrip = true;
	pod->mHome = origin;   // only for facing in bays and the map label; a passenger pod never takes cargo duties
	pod->mPassengerOrigin = origin;
	pod->mPassengerDestination = destination;
	pod->mLegs = MoveTemp(legs);
	pod->mLegIndex = 0;
	pod->mLegDistance = pod->mLegs[0].From;
	pod->mPassengerRouteLength = FMath::Max(length, 1.f);
	const float ride = RideSeconds(length, 0.f, settings.PodMaxSpeedCmPerSec, settings.PodAccelCmPerSec2, settings.PodDecelCmPerSec2);
	// Generous: junction waits and slow pods ahead can stretch a ride, but never forever.
	pod->mPassengerTimeout = 120.f + ride * 4.f + settings.PodDockSeconds * 4.f;
	pod->BoardPassenger(character);
	pod->SetState(ECargoPodState::PassengerBoarding);
	pod->UpdatePassengerEta();
	pod->UpdateNetMotion();
	UE_LOG(LogCargoTube, Log, TEXT("%s: pioneer %s from %s to %s (%.0f m, %d legs, ~%.0f s)"), *pod->GetName(), *character->GetName(),
		*origin->GetStationName(), *destination->GetStationName(), length / 100.f, pod->mLegs.Num(), ride);
	UE_LOG(LogCargoTube, Log, TEXT("%s route: %s"), *pod->GetName(), *CargoTubeRouting::DescribeLegs(pod->mLegs));
	return FString();
}

ACargoPod* ACargoPod::FindRideOf(const ACharacter* character)
{
	if (!character || !character->GetWorld()) return nullptr;
	for (TActorIterator<ACargoPod> it(character->GetWorld()); it; ++it)
		if (it->mPassengerTrip && it->mPassenger == character) return *it;
	return nullptr;
}

// ------------------------------------------------------------------------------------------------ server: ride

void ACargoPod::TickPassenger(float dt)
{
	mPassengerClock += dt;
	ACargoTubeStation* destination = mPassengerDestination;

	// The pioneer left the game (or the pawn went away) before arriving: nothing to carry any more.
	if (!mPassenger && mState != ECargoPodState::PassengerArrived)
	{
		UE_LOG(LogCargoTube, Log, TEXT("%s: passenger gone, pod removed"), *GetName());
		Destroy();
		return;
	}
	if (mState != ECargoPodState::PassengerArrived && mPassengerTimeout > 0.f && mPassengerClock > mPassengerTimeout)
	{
		EjectPassenger(TEXT("ride took far longer than expected"));
		return;
	}

	switch (mState)
	{
	case ECargoPodState::PassengerBoarding:
		mTimer += dt;
		if (mTimer >= BoardingSeconds) BeginUndock(ECargoPodState::PassengerRide);
		break;

	case ECargoPodState::Undocking:
		if (TickDockMove(dt))
		{
			mLegIndex = 0;
			mLegDistance = mLegs.Num() ? mLegs[0].From : 0.f;
			mSpeed = 0.f;
			SetState(ECargoPodState::PassengerRide);
		}
		break;

	case ECargoPodState::PassengerRide:
		if (TickTravel(dt))
		{
			if (!destination)
			{
				EjectPassenger(TEXT("destination dismantled"));
				return;
			}
			// Passenger pods never claim a dock: a cargo pod parked in it must not keep a pioneer waiting in the tube.
			BeginDock(destination, ECargoPodState::PassengerArrived);
			mDockStation = nullptr;
		}
		else if (mPassengerTrip && mState == ECargoPodState::PassengerRide)
		{
			UpdatePassengerEta();
		}
		break;

	case ECargoPodState::Docking:
		if (TickDockMove(dt))
		{
			SetState(ECargoPodState::PassengerArrived);
			mPassengerEta = 0.f;
			mPassengerProgress = 1.f;
			if (destination) UnboardPassenger(PassengerExitFor(destination, mPassenger));
			else EjectPassenger(TEXT("destination dismantled"));
		}
		break;

	case ECargoPodState::PassengerArrived:
		mTimer += dt;
		if (mTimer >= ArrivedLingerSeconds) Destroy();
		break;

	default:
		break;
	}
}

void ACargoPod::UpdatePassengerEta()
{
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	const float remaining = RemainingRouteDistance();
	mPassengerProgress = FMath::Clamp(1.f - remaining / FMath::Max(mPassengerRouteLength, 1.f), 0.f, 1.f);
	float eta = RideSeconds(remaining, mSpeed, settings.PodMaxSpeedCmPerSec, settings.PodAccelCmPerSec2, settings.PodDecelCmPerSec2);
	if (mState != ECargoPodState::PassengerRide) eta += settings.PodDockSeconds;   // still to undock
	eta += settings.PodDockSeconds;   // docking at the destination
	// Round to whole seconds before replicating, so it only sends when the shown value changes.
	mPassengerEta = FMath::RoundToFloat(eta);
	mPassengerProgress = FMath::RoundToFloat(mPassengerProgress * 200.f) / 200.f;
}

void ACargoPod::EjectPassenger(const TCHAR* why)
{
	if (!HasAuthority()) return;
	ACargoTubeStation* destination = mPassengerDestination;
	ACargoTubeStation* origin = mPassengerOrigin.Get();
	const ACargoTubeStation* at = destination ? destination : origin;
	UE_LOG(LogCargoTube, Warning, TEXT("%s: passenger ride ended early (%s), stepping out at %s"), *GetName(), why,
		at ? *at->GetStationName() : TEXT("the pod"));
	ReleaseJunction();
	mSpeed = 0.f;
	if (mPassenger)
		UnboardPassenger(at ? PassengerExitFor(at, mPassenger) : FTransform(FRotator(0.f, GetActorRotation().Yaw, 0.f), GetActorLocation()));
	mLegs.Reset();
	SetState(ECargoPodState::PassengerArrived);
}

// ------------------------------------------------------------------------------------------------ server: seat

void ACargoPod::BoardPassenger(ACharacter* character)
{
	mPassenger = character;
	if (mSteppedOut == character) mSteppedOut.Reset();
	if (UCharacterMovementComponent* movement = character->GetCharacterMovement())
	{
		StopPioneer(movement);
		movement->DisableMovement();
		// The client's pawn rides its own (smoothed) copy of the pod; never pull it back to the server's copy.
		movement->bIgnoreClientMovementErrorChecksAndCorrection = true;
	}
	character->SetActorEnableCollision(false);
	character->SetActorHiddenInGame(true);
	// Equipment and other things attached to the pioneer: hide them too, and remember which, to show them again.
	mHiddenAttached.Reset();
	TArray<AActor*> attached;
	character->GetAttachedActors(attached, true, true);
	for (AActor* a : attached)
	{
		if (!a || a->IsHidden()) continue;
		a->SetActorHiddenInGame(true);
		mHiddenAttached.Add(a);
	}
	character->AttachToActor(this, FAttachmentTransformRules(EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, false));
	FlushNetDormancy();
	UpdateLocalRider();   // host / single player: the rider is local
}

void ACargoPod::UnboardPassenger(const FTransform& exit)
{
	ACharacter* character = mPassenger;
	mPassenger = nullptr;
	if (!character) return;
	mPassengerExit = exit.GetLocation();
	mPassengerExitYaw = exit.Rotator().Yaw;
	character->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	character->SetActorEnableCollision(true);
	character->SetActorHiddenInGame(false);
	for (const TWeakObjectPtr<AActor>& a : mHiddenAttached)
		if (AActor* actor = a.Get()) actor->SetActorHiddenInGame(false);
	mHiddenAttached.Reset();
	character->TeleportTo(exit.GetLocation(), FRotator(0.f, mPassengerExitYaw, 0.f), false, true);
	if (UCharacterMovementComponent* movement = character->GetCharacterMovement())
	{
		movement->bIgnoreClientMovementErrorChecksAndCorrection = false;
		StopPioneer(movement);
	}
	BeginStepOut(character);   // movement stays off until next frame (mSteppedOut)
	UE_LOG(LogCargoTube, Log, TEXT("%s: pioneer %s stepped out at %s"), *GetName(), *character->GetName(), *exit.GetLocation().ToString());
	FlushNetDormancy();
	UpdateLocalRider();   // host / single player: end the local view (also turns the pioneer to face away from the station)
}

FTransform ACargoPod::PassengerExitFor(const ACargoTubeStation* station, const AActor* ignore)
{
	// In front of the outer face (station +Y, away from the tube), a capsule's half height above the ground if the
	// ground is near the station's foot. A station hung high on a tube has no ground near: then the roof of its stack.
	const FVector outward = station->GetActorRightVector();
	const FVector up = FVector::UpVector;
	const float yaw = outward.Rotation().Yaw;
	const FVector front = station->GetActorLocation() + outward * (ACargoTubeStation::Footprint().Y * 0.5f + 250.f);
	UWorld* world = station->GetWorld();
	FCollisionQueryParams query(SCENE_QUERY_STAT(CargoPassengerExit), false);
	query.AddIgnoredActor(station);
	if (ignore) query.AddIgnoredActor(ignore);
	FHitResult hit;
	const FVector from = front + up * 400.f;
	const FVector to = front - up * 600.f;   // the station's origin is its floor; legs lift it up to 20 m, so look a little below
	if (world && world->LineTraceSingleByChannel(hit, from, to, ECC_Visibility, query))
		return FTransform(FRotator(0.f, yaw, 0.f), hit.ImpactPoint + up * 100.f);

	// Roof: the highest point of the station and the modules stacked on it.
	float top = station->GetActorLocation().Z + ACargoTubeStation::Footprint().Z;
	FVector origin, extent;
	for (const ACargoTubeStationModule* module : station->GetModules())
	{
		if (!module) continue;
		module->GetActorBounds(true, origin, extent);
		top = FMath::Max(top, origin.Z + extent.Z);
	}
	FVector roof = station->GetActorLocation();
	roof.Z = top + 100.f;
	return FTransform(FRotator(0.f, yaw, 0.f), roof);
}

// ------------------------------------------------------------------------------------------------ rider's machine

void ACargoPod::OnRep_Passenger()
{
	UpdateLocalRider();
}

void ACargoPod::UpdateLocalRider()
{
	if (IsNetMode(NM_DedicatedServer)) return;
	ACharacter* want = mPassenger && mPassenger->IsLocallyControlled() ? mPassenger.Get() : nullptr;
	ACharacter* have = mLocalRider.Get();
	if (want == have && (want || !mRideArm)) return;
	if (have || mRideArm) EndLocalRide(have);
	if (want) BeginLocalRide(want);
}

void ACargoPod::BeginLocalRide(ACharacter* character)
{
	mLocalRider = character;
	if (!HasAuthority())
	{
		// The server seated the pawn; do the same here so the predicting client never fights it.
		if (UCharacterMovementComponent* movement = character->GetCharacterMovement())
		{
			movement->StopMovementImmediately();
			movement->DisableMovement();
		}
		character->SetActorEnableCollision(false);
		if (character->GetAttachParentActor() != this)
			character->AttachToActor(this, FAttachmentTransformRules(EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, false));
	}

	// Chase camera, made here only (cargo pods carry none).
	mRideArm = NewObject<USpringArmComponent>(this, TEXT("RideArm"));
	mRideArm->SetupAttachment(RootComponent);
	mRideArm->TargetArmLength = ChaseArmCm;
	mRideArm->SocketOffset = FVector(0.f, 0.f, ChaseLiftCm);
	mRideArm->SetRelativeRotation(FRotator(ChasePitchDeg, 0.f, 0.f));
	mRideArm->bDoCollisionTest = false;   // inside a tube; the walls would pull it onto the pod
	mRideArm->bEnableCameraLag = true;
	mRideArm->CameraLagSpeed = 9.f;
	mRideArm->bEnableCameraRotationLag = true;
	mRideArm->CameraRotationLagSpeed = 6.f;
	mRideArm->bInheritRoll = false;       // the pod rolls with its lane on vertical runs; the view stays level
	mRideArm->RegisterComponent();
	mRideCamera = NewObject<UCameraComponent>(this, TEXT("RideCamera"));
	mRideCamera->SetupAttachment(mRideArm, USpringArmComponent::SocketName);
	mRideCamera->SetFieldOfView(BaseFov);
	mRideCamera->RegisterComponent();

	if (APlayerController* pc = Cast<APlayerController>(character->GetController()))
	{
		mRideLookBase = pc->GetControlRotation();
		pc->SetViewTargetWithBlend(this, BlendOutSeconds, VTBlend_EaseInOut, 2.f);
		if (UCargoPassengerHud* hud = CreateWidget<UCargoPassengerHud>(pc, UCargoPassengerHud::StaticClass()))
		{
			hud->SetPod(this);
			hud->AddToViewport(5);
			mRideHud = hud;
		}
	}
	UE_LOG(LogCargoTube, Log, TEXT("%s: local ride view on (%s)"), *GetName(), *character->GetName());
}

void ACargoPod::EndLocalRide(ACharacter* character)
{
	mLocalRider = nullptr;
	if (mRideHud)
	{
		mRideHud->RemoveFromParent();
		mRideHud = nullptr;
	}
	if (character)
	{
		const bool stepped = !mPassengerExit.IsZero();
		if (!HasAuthority())
		{
			character->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			character->SetActorEnableCollision(true);
			if (stepped) character->SetActorLocation(mPassengerExit, false, nullptr, ETeleportType::TeleportPhysics);
			StopPioneer(character->GetCharacterMovement());
			BeginStepOut(character);   // as on the server: movement back on next frame
		}
		if (APlayerController* pc = Cast<APlayerController>(character->GetController()))
		{
			// Face away from the station: the control rotation is the owning client's.
			if (stepped) pc->SetControlRotation(FRotator(0.f, mPassengerExitYaw, 0.f));
			pc->SetViewTargetWithBlend(character, BlendBackSeconds, VTBlend_EaseInOut, 2.f);
		}
	}
	if (mRideCamera) mRideCamera->DestroyComponent();
	if (mRideArm) mRideArm->DestroyComponent();
	mRideCamera = nullptr;
	mRideArm = nullptr;
	UE_LOG(LogCargoTube, Log, TEXT("%s: local ride view off"), *GetName());
}

void ACargoPod::BeginStepOut(ACharacter* character)
{
	mSteppedOut = character;
	mSteppedOutFrame = GFrameCounter;
	mSteppedOutClock = 0.f;
	mSteppedOutMoving = false;
}

void ACargoPod::FinishStepOut()
{
	ACharacter* character = mSteppedOut.Get();
	if (!character || mSteppedOutMoving) return;
	mSteppedOutMoving = true;
	mSteppedOutClock = 0.f;
	if (character->GetAttachParentActor()) return;   // aboard again (another pod): not ours to wake
	UCharacterMovementComponent* movement = character->GetCharacterMovement();
	if (!movement) return;
	if (movement->MovementMode == MOVE_None) movement->SetMovementMode(MOVE_Falling);   // lands on its own; walking from here
	StopPioneer(movement);
}

void ACargoPod::TickStepOut(float dt)
{
	ACharacter* character = mSteppedOut.Get();
	if (!character) return;
	if (!mSteppedOutMoving)
	{
		if (GFrameCounter != mSteppedOutFrame) FinishStepOut();
		return;
	}
	mSteppedOutClock += dt;
	UCharacterMovementComponent* movement = character->GetCharacterMovement();
	if (movement && movement->MovementMode != MOVE_None && movement->Velocity.SizeSquared() > FMath::Square(StepOutMaxSpeedCm))
	{
		UE_LOG(LogCargoTube, Warning, TEXT("%s: pioneer %s left the pod at %.0f m/s, stopped"), *GetName(), *character->GetName(),
			movement->Velocity.Size() / 100.f);
		StopPioneer(movement);
	}
	if (mSteppedOutClock >= StepOutGuardSeconds) mSteppedOut.Reset();
}

void ACargoPod::TickRideCamera(float dt)
{
	ACharacter* rider = mLocalRider.Get();
	if (!rider || !mRideArm || !mRideCamera) return;
	// Free look: mouse moves the pioneer's control rotation as usual; the arm turns by how far it moved since boarding.
	if (const APlayerController* pc = Cast<APlayerController>(rider->GetController()))
	{
		const FRotator control = pc->GetControlRotation();
		const float yaw = FRotator::NormalizeAxis(control.Yaw - mRideLookBase.Yaw);
		const float pitch = FMath::Clamp(FRotator::NormalizeAxis(control.Pitch - mRideLookBase.Pitch), -55.f, 45.f);
		mRideArm->SetRelativeRotation(FRotator(ChasePitchDeg + pitch, yaw, 0.f));
	}
	// Speed kick: the view widens towards top speed.
	const float maxSpeed = FMath::Max(FCargoTubeSettings::Get(this).PodMaxSpeedCmPerSec, 1.f);
	const float wanted = BaseFov + SpeedFovKick * FMath::Clamp(GetSpeedCmPerSec() / maxSpeed, 0.f, 1.f);
	mRideCamera->SetFieldOfView(FMath::FInterpTo(mRideCamera->FieldOfView, wanted, dt, 2.5f));
}
