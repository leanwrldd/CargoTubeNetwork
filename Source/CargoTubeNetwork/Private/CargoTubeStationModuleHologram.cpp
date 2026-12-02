#include "CargoTubeStationModuleHologram.h"

#include "CargoTubeConstants.h"
#include "CargoTubeStation.h"
#include "CargoTubeStationModule.h"
#include "FGConstructDisqualifier.h"

#define LOCTEXT_NAMESPACE "CargoTubeNetwork"

UCargoTubeCDNoHangOnLegs::UCargoTubeCDNoHangOnLegs()
{
	mDisqfualifyingText = LOCTEXT("NoHangOnLegs", "Cannot hang modules under a station on legs!");
}

#undef LOCTEXT_NAMESPACE

bool ACargoTubeStationModuleHologram::IsValidHitResult(const FHitResult& hitResult) const
{
	const AActor* hit = hitResult.GetActor();
	return Cast<ACargoTubeStation>(hit) || Cast<ACargoTubeStationModule>(hit) || Super::IsValidHitResult(hitResult);
}

bool ACargoTubeStationModuleHologram::TrySnapToActor(const FHitResult& hitResult)
{
	AActor* hit = hitResult.GetActor();
	// Fluid modules stack only on fluid stations, belt modules only on belt stations: anything else reads as no snap.
	const ACargoTubeStationModule* building = mBuildClass ? Cast<ACargoTubeStationModule>(mBuildClass->GetDefaultObject()) : nullptr;
	if ((Cast<ACargoTubeStation>(hit) || Cast<ACargoTubeStationModule>(hit)) && building
		&& ACargoTubeStationModule::IsFluidPart(hit) != building->IsFluidModule())
	{
		mSnappedBelow = nullptr;
		mSnappedHanging = false;
		return Super::TrySnapToActor(hitResult);
	}
	// Which end of the stack: a module picks its own side; on the station, the half of it being aimed at.
	bool hanging = false;
	if (const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(hit)) hanging = module->HangsBelow();
	else if (const ACargoTubeStation* station = Cast<ACargoTubeStation>(hit))
		hanging = station->GetActorTransform().InverseTransformPosition(hitResult.ImpactPoint).Z < CargoTube::StationHeightCm * 0.5f;
	// Aiming anywhere on a stack builds on that end of it, never in the middle.
	AFGBuildable* end = hanging ? ACargoTubeStationModule::FindBottomOfStack(hit) : ACargoTubeStationModule::FindTopOfStack(hit);
	if (!end)
	{
		mSnappedBelow = nullptr;
		mSnappedHanging = false;
		return Super::TrySnapToActor(hitResult);
	}
	// Module origin is its floor: on top it stands on the end's roof; underneath its roof meets the end's floor.
	const FVector location = hanging
		? end->GetActorLocation() - end->GetActorUpVector() * CargoTube::StationModuleHeightCm
		: end->GetActorLocation() + end->GetActorUpVector() * ACargoTubeStationModule::StackHeightOf(end);
	SetActorLocationAndRotation(location, end->GetActorRotation());
	mSnappedBelow = end;
	mSnappedHanging = hanging;
	return true;
}

void ACargoTubeStationModuleHologram::CheckValidPlacement()
{
	Super::CheckValidPlacement();
	AFGBuildable* below = mSnappedBelow.Get();
	if (!below)
	{
		AddConstructDisqualifier(UFGCDMustSnap::StaticClass());
		return;
	}
	if (!mSnappedHanging) return;   // stacking on top is fine on any station
	const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(below);
	const ACargoTubeStation* station = module ? module->GetStation() : Cast<ACargoTubeStation>(below);
	// Only real legs block it: a free-standing station built on the ground has none (clearance still catches the floor).
	if (station && station->HasLegs()) AddConstructDisqualifier(UCargoTubeCDNoHangOnLegs::StaticClass());
}

void ACargoTubeStationModuleHologram::CheckValidFloor()
{
	// Modules stand on (or hang under) the station, not on the ground.
	if (!mSnappedBelow.IsValid()) Super::CheckValidFloor();
}

void ACargoTubeStationModuleHologram::GetIgnoredClearanceActors(TSet<AActor*>& ignoredActors) const
{
	Super::GetIgnoredClearanceActors(ignoredActors);
	AFGBuildable* below = mSnappedBelow.Get();
	if (!below) return;
	ignoredActors.Add(below);
	ACargoTubeStation* station = Cast<ACargoTubeStation>(below);
	if (!station)
		if (const ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(below)) station = module->GetStation();
	if (!station) return;
	ignoredActors.Add(station);
	for (ACargoTubeStationModule* module : station->GetModules()) ignoredActors.Add(module);
}

void ACargoTubeStationModuleHologram::ConfigureActor(AFGBuildable* inBuildable) const
{
	Super::ConfigureActor(inBuildable);
	// Runs before the module's BeginPlay, which registers it with the station. If the snap is not known here (the
	// server's copy of the hologram), the module finds what it stands on by position instead.
	if (ACargoTubeStationModule* module = Cast<ACargoTubeStationModule>(inBuildable))
	{
		module->SetBelow(mSnappedBelow.Get(), mSnappedHanging);
		// After Super, which gave it the player's current swatch: the station's colour wins.
		module->InheritStationColour();
	}
}
