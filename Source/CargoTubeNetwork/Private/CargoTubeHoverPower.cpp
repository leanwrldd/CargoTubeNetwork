#include "CargoTubeHoverPower.h"

#include "CargoTubeBuildable.h"
#include "CargoTubeNetwork.h"
#include "Components/SplineComponent.h"
#include "Equipment/FGHoverPack.h"
#include "EngineUtils.h"
#include "FGPowerConnectionComponent.h"
#include "Patching/NativeHookManager.h"

namespace
{
	/** The tube whose third rail `connection` is, or null. */
	const ACargoTubeBuildable* TubeOfRail(const UFGPowerConnectionComponent* connection)
	{
		const ACargoTubeBuildable* tube = connection ? Cast<ACargoTubeBuildable>(connection->GetOwner()) : nullptr;
		return tube && tube->GetThirdRail() == connection ? tube : nullptr;
	}

	/** Where vanilla measures from: the player using the hoverpack (equipment sits on the character). */
	FVector HoverUserLocation(const AActor* hoverPack)
	{
		const AActor* user = hoverPack->GetInstigator();
		return user ? user->GetActorLocation() : hoverPack->GetActorLocation();
	}

	/** Closest point on the tube's centre line to `location`, like vanilla's track spline lookup. */
	FVector ClosestOnTube(const ACargoTubeBuildable* tube, const FVector& location)
	{
		const USplineComponent* spline = tube->GetSplineComponent();
		return IsValid(spline) ? spline->FindLocationClosestToWorldLocation(location, ESplineCoordinateSpace::World)
			: tube->GetActorLocation();
	}

	/** Vanilla's range test: horizontal distance and height difference each within the radius. */
	bool InHoverRange(const FVector& user, const FVector& point, float radius)
	{
		return FVector::DistSquared2D(user, point) <= FMath::Square(radius) && FMath::Abs(user.Z - point.Z) <= radius;
	}
}

void FCargoTubeHoverPower::RegisterHooks()
{
#if !WITH_EDITOR
	// Range: vanilla measured to the rail component (at the tube's start); measure to the nearest point on the tube.
	// Only the in-range / out-of-range answer changes. Not connected and no power stay as vanilla decided.
	SUBSCRIBE_METHOD(AFGHoverPack::GetPowerConnectionStatus,
		[](auto& scope, const AFGHoverPack* self, const UFGPowerConnectionComponent* connection, const AFGBuildableRailroadTrack* track)
	{
		const auto result = scope(self, connection, track);
		if (track || (result != AFGHoverPack::EHoverConnectionStatus::HCS_OK && result != AFGHoverPack::EHoverConnectionStatus::HCS_OUT_OF_RANGE)) return;
		const ACargoTubeBuildable* tube = TubeOfRail(connection);
		if (!tube) return;
		const FVector user = HoverUserLocation(self);
		scope.Override(InHoverRange(user, ClosestOnTube(tube, user), self->mPowerConnectionSearchRadius)
			? AFGHoverPack::EHoverConnectionStatus::HCS_OK : AFGHoverPack::EHoverConnectionStatus::HCS_OUT_OF_RANGE);
	});

	// Cable end: vanilla puts it on the rail component; slide it along the tube like it does along a track.
	// Runs on clients too (both fields it reads replicate), so everyone sees the same cable.
	SUBSCRIBE_METHOD_AFTER(AFGHoverPack::UpdateCurrentConnectionLocation, [](AFGHoverPack* self)
	{
		if (self->mCurrentRailroadTrack) return;
		if (const ACargoTubeBuildable* tube = TubeOfRail(self->mCurrentPowerConnection))
		{
			self->mCurrentConnectionLocation = ClosestOnTube(tube, HoverUserLocation(self));
		}
	});

	// Finding a tube: vanilla's search is a box query of buildables near the player, and long tubes may sit outside it
	// (and it orders candidates by component location). When it connected to nothing, try the tubes ourselves.
	SUBSCRIBE_METHOD_AFTER(AFGHoverPack::ConnectToNearestPowerConnection, [](AFGHoverPack* self)
	{
		if (!self->HasAuthority() || self->mCurrentPowerConnection) return;
		UWorld* world = self->GetWorld();
		if (!world) return;
		const FVector user = HoverUserLocation(self);
		const float radius = self->mPowerConnectionSearchRadius;
		ACargoTubeBuildable* best = nullptr;
		double bestDistSq = TNumericLimits<double>::Max();
		for (TActorIterator<ACargoTubeBuildable> it(world); it; ++it)
		{
			ACargoTubeBuildable* tube = *it;
			const USplineComponent* spline = tube->GetSplineComponent();
			UFGPowerConnectionComponent* rail = tube->GetThirdRail();
			if (!IsValid(spline) || !IsValid(rail) || !rail->HasPower()) continue;
			if (!spline->Bounds.GetBox().ExpandBy(radius).IsInside(user)) continue;
			const FVector point = ClosestOnTube(tube, user);
			const double distSq = FVector::DistSquared(user, point);
			if (distSq >= bestDistSq || !InHoverRange(user, point, radius)) continue;
			// The full vanilla check too (the hooked one, so range follows the spline), in case of a state we miss.
			if (self->GetPowerConnectionStatus(rail, nullptr) != AFGHoverPack::EHoverConnectionStatus::HCS_OK) continue;
			best = tube;
			bestDistSq = distSq;
		}
		if (best)
		{
			UE_LOG(LogCargoTube, Log, TEXT("Hoverpack %s: drawing power from %s's third rail (%.0f m away)"), *self->GetName(),
				*best->GetName(), FMath::Sqrt(bestDistSq) / 100.0);
			self->ConnectToPowerConnection(best->GetThirdRail(), nullptr);
		}
	});

	UE_LOG(LogCargoTube, Log, TEXT("CargoTubeNetwork: hoverpack tube-power hooks installed"));
#endif
}
