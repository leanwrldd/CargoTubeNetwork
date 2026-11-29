#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/SceneComponent.h"
#include "UObject/ObjectKey.h"
#include "CargoPod.h"
#include "CargoTubeStationDisplay.generated.h"

class ACargoTubeStation;
class UStaticMeshComponent;
class UTexture2D;
class UWidgetComponent;
struct FSlateBrush;

/**
 * Station display board (user ask 2026-11-30: "a display screen that looks cute and nice, like the screens in an airport").
 *
 * An airport-style departures / arrivals board on the station's outer wall: split-flap letter tiles that flip when
 * their text changes, one row per flight (pod), colour-coded statuses, an in-game clock, a stock bar, a scrolling
 * ticker and a small pod mascot. Request stations show ARRIVALS (their own pods), Supply stations DEPARTURES (the
 * pods of the stations they serve).
 *
 * Purely cosmetic and client side: built on every machine but dedicated servers, from replicated station and pod
 * state only, so it works on multiplayer clients too. No assets: the frame is engine cube meshes in the mod's
 * materials, the screen a world-space UWidgetComponent drawing one native widget (no widget tree; NativePaint).
 */

/** One flight row, as shown. */
struct FCargoBoardRow
{
	FString Code;      // flight number, e.g. "IH101"
	FString Place;     // FROM (arrivals) / TO (departures) station
	UTexture2D* Icon = nullptr;
	FString Cargo;     // item name
	int32 Count = 0;   // items aboard; 0 = none
	FString Status;
	FLinearColor StatusColor = FLinearColor::White;
	bool bPulse = false;   // status LED pulses (something is happening right now)
	bool bPassenger = false;   // a pioneer rides: a little person instead of an item icon
	FString Eta;
	int32 SortKey = 0;
	float SortEta = 0.f;
};

/** Everything the board shows, rebuilt a few times a second by UCargoTubeStationDisplayComponent. */
struct FCargoBoardData
{
	enum class EKind : uint8 { Arrivals, Departures, Closed, NotConnected };
	EKind Kind = EKind::Closed;
	FString Title;
	FString Subtitle;
	FString StationName;
	TArray<FCargoBoardRow> Rows;
	FString Notice;        // big text when there are no rows
	FString NoticeDetail;
	FString StockLabel;
	FString StockText;
	float StockFill = -1.f;   // 0..1, < 0 = no bar
	FLinearColor StockColor = FLinearColor::White;
	TArray<FString> Ticker;
	int32 Hours = -1;
	int32 Minutes = 0;
	bool bPodsMoving = false;   // the mascot gets speed lines
};

UCLASS(NotBlueprintable)
class CARGOTUBENETWORK_API UCargoTubeStationDisplayWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Canvas the board is drawn on (the widget component's draw size). */
	static constexpr float CanvasWidth = 1600.f;
	static constexpr float CanvasHeight = 480.f;
	static constexpr int32 RowsPerPage = 4;

	/** Game thread. Takes new content; `now` is world time. Starts flap animations for every field that changed. */
	void SetData(FCargoBoardData&& data, double now);

	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	/** A run of split-flap tiles. */
	struct FFlap
	{
		FString Target;
		FString Previous;
		double ChangedAt = -100.0;
	};

	void SetFlap(FName key, const FString& text, double now);
	/** The rows on the page showing at `now` (pages flip every few seconds when there are more rows than fit). */
	void UpdatePage(double now);
	void EnsureFonts();

	// Drawing helpers, canvas units.
	struct FPainter;
	void PaintMascot(FPainter& p, float x, float y, double t) const;
	void PaintFlaps(FPainter& p, FName key, float x, float y, int32 cells, float cellW, float cellH, float gap,
		const FSlateFontInfo& font, const FLinearColor& color, bool alignRight) const;
	void PaintHeart(FPainter& p, float x, float y, float pixel, const FLinearColor& color) const;
	const FSlateBrush* RoundBrush(float radius) const;
	const FSlateBrush* IconBrush(UTexture2D* icon) const;
	float TextWidth(const FString& text, const FSlateFontInfo& font) const;
	FString Fit(const FString& text, const FSlateFontInfo& font, float maxWidth) const;

	FCargoBoardData mData;
	TMap<FName, FFlap> mFlaps;
	int32 mPage = 0;
	int32 mPageCount = 1;
	double mPageSince = 0.0;

	bool mFontsReady = false;
	FSlateFontInfo mDetailFont;
	FSlateFontInfo mStockFont;
	FSlateFontInfo mMono;
	FSlateFontInfo mMonoBig;
	FSlateFontInfo mClockFont;
	FSlateFontInfo mTitleFont;
	FSlateFontInfo mNameFont;
	FSlateFontInfo mSmallFont;
	FSlateFontInfo mLabelFont;
	FSlateFontInfo mTickerFont;
	FSlateFontInfo mBadgeFont;
	FSlateFontInfo mZzzFont;

	mutable TMap<int32, TUniquePtr<FSlateBrush>> mRoundBrushes;
	mutable TMap<TObjectKey<UTexture2D>, TUniquePtr<FSlateBrush>> mIconBrushes;
	TUniquePtr<FSlateBrush> mSolidBrush;

	/** Item icons shown right now, kept alive while the board draws them. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> mHeldIcons;
};

/**
 * Builds the board's frame and screen on its station and feeds the screen. Attached to the station root by
 * ACargoTubeStation::BeginPlay (not on dedicated servers). Local frame: origin at the screen centre on the wall
 * side, +X out of the screen, Z up.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeStationDisplayComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UCargoTubeStationDisplayComponent();

	virtual void BeginPlay() override;
	virtual void TickComponent(float dt, ELevelTick tickType, FActorComponentTickFunction* thisTickFunction) override;

	/** Where the board sits on a station (station-local): centred on the outer wall, under the hall windows. */
	static FVector StationLocalLocation();
	static FRotator StationLocalRotation() { return FRotator(0.f, 90.f, 0.f); }

private:
	void Build();
	UStaticMeshComponent* AddBox(UStaticMesh* mesh, UMaterialInterface* material, const FVector& centre, const FVector& size);
	/** Shows, hides and throttles the screen by distance and facing; returns true when it is worth refreshing. */
	bool UpdateVisibility();
	FCargoBoardData Gather(double now);
	void GatherArrivals(ACargoTubeStation* station, FCargoBoardData& data, double now);
	void GatherDepartures(ACargoTubeStation* station, FCargoBoardData& data, double now);
	/** Passenger pods heading here (arrivals) or boarding here (departures). */
	void AddPassengers(ACargoTubeStation* station, FCargoBoardData& data);
	/** Remembers when each listed pod changed state and left home, for per-pod ETAs. */
	void WatchPod(const ACargoPod* pod, double now);

	struct FPodWatch
	{
		ECargoPodState State = ECargoPodState::IdleAtHome;
		double Since = -1.0;       // when it entered State (-1 = before we first saw it)
		double TripStart = -1.0;   // when it left home on this trip (-1 = unknown)
		bool bSeen = false;
	};
	TMap<TWeakObjectPtr<const ACargoPod>, FPodWatch> mPodWatch;

	UPROPERTY(Transient)
	TObjectPtr<UWidgetComponent> mScreen;

	UPROPERTY(Transient)
	TObjectPtr<UCargoTubeStationDisplayWidget> mWidget;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> mFrame;

	bool mScreenShown = false;
};
