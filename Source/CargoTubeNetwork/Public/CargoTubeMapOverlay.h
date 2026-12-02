#pragma once

#include "CoreMinimal.h"
#include "Components/Widget.h"
#include "Fonts/SlateFontInfo.h"
#include "CargoTubeMapOverlay.generated.h"

class ACargoTubeStation;
class UTexture2D;

/** What the transport tab's map draws, in normalized map coordinates (0..1 across the game's map square). */
struct FCargoMapScene
{
	struct FStation
	{
		/** ACargoTubeStationDirectory Id (the station itself may not exist on a client). */
		int32 Id = 0;
		FVector2D Pos = FVector2D::ZeroVector;
		FString Name;
		bool Current = false;
		bool Selected = false;
		bool Reachable = true;
		/** A supplier the window's station fetches from right now: green marker, always labelled. */
		bool Supplier = false;
	};
	struct FPod
	{
		FVector2D Pos = FVector2D::ZeroVector;
		bool Passenger = false;
	};

	TArray<TArray<FVector2D>> Tubes;
	TArray<FVector2D> Junctions;
	TArray<FStation> Stations;
	/** The selected destination's route, origin first. Empty when none or not known on this machine. */
	TArray<FVector2D> Route;
	TArray<FPod> Pods;
	/** Draw every station's name (zoomed in, or few stations), not only the current, selected and hovered ones. */
	bool AllLabels = false;
	/** Id of the station under the cursor, 0 = none. */
	int32 Hovered = 0;
};

/**
 * Pioneer transport: the tube network drawn over the game's own map (Widget_Map) in the station window's transport tab.
 * It is not part of the map's zoomed and panned tree; each frame it projects normalized map positions through the map
 * image's current geometry (`SetProjection`), so lines stay thin, icons stay one size and text stays sharp at any zoom.
 * Without a map image it draws its own dark backdrop and fits the network into its box. Hit-test invisible: the map
 * underneath keeps its panning and zooming; clicks on stations are found by FindStationAt.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeMapOverlay : public UWidget
{
	GENERATED_BODY()

public:
	UCargoTubeMapOverlay(const FObjectInitializer& ObjectInitializer);

	/** normalized -> absolute (desktop) position; returning false = no map image this frame (use the fitted fallback). */
	TFunction<bool(const FVector2D&, FVector2D&)> Projection;

	FCargoMapScene Scene;
	FSlateFontInfo Font;

	/** Id of the station whose marker is under `absolute` (within `radius` px), from the last paint; 0 = none. */
	int32 FindStationAt(const FVector2D& absolute, float radius = 16.f) const;

	virtual void ReleaseSlateResources(bool releaseChildren) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend class SCargoTubeMapOverlay;
	TSharedPtr<class SCargoTubeMapOverlay> mSlate;

	UPROPERTY(Transient) TObjectPtr<UTexture2D> mMarkerBg;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> mMarkerBorder;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> mRing;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> mStationIcon;
	FSlateBrush mMarkerBgBrush;
	FSlateBrush mMarkerBorderBrush;
	FSlateBrush mRingBrush;
	FSlateBrush mIconBrush;
	FSlateBrush mWhiteBrush;

	/** Absolute marker centres from the last paint, for FindStationAt. */
	mutable TArray<TPair<int32, FVector2D>> mPainted;
};
