#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Fonts/SlateFontInfo.h"
#include "CargoTubeTravelPanel.generated.h"

class ACargoTubeStation;
class UButton;
class UCanvasPanel;
class UCargoTubeMapOverlay;
class UEditableText;
class UFGInteractWidget;
class UImage;
class USizeBox;
class USlider;
class UTextBlock;
class UVerticalBox;

/** Click target for one destination row (vanilla buttons fire parameterless events). */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeTravelRowAction : public UObject
{
	GENERATED_BODY()

public:
	TWeakObjectPtr<class UCargoTubeTravelPanel> Owner;
	TWeakObjectPtr<ACargoTubeStation> Station;

	UFUNCTION()
	void Fire();
};

/**
 * Pioneer transport: the station window's second tab ("Pioneer Transport"), laid out like the game's train menu: a
 * searchable list of stations on the left, the game's own map (Widget_Map, as the locomotive menu embeds it) with the
 * tube network drawn over it on the right, and the chosen destination with a Depart button underneath. Departing asks
 * the server for a passenger pod (UCargoTubeRemoteCallObject::RequestPassengerTrip) and closes the window.
 * Native, no widget asset; see DESIGN.md "Pioneer transport".
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeTravelPanel : public UUserWidget
{
	GENERATED_BODY()

public:
	/** The station the window is open on, the window itself (the map listens for input through it) and a close callback. */
	void Setup(ACargoTubeStation* origin, UFGInteractWidget* window, TFunction<void()> onDeparted);
	/** The tab became visible (builds the map the first time) or hidden. */
	void SetShown(bool shown);
	bool IsShown() const { return mShown; }

	void Select(ACargoTubeStation* station, bool centreMap);

	/** From the station window's input preprocessor (sees every event first, never swallows): map clicks and drags. */
	void OnPointerDown(const FVector2D& screen);
	void OnPointerMove(const FVector2D& screen, bool leftDown);
	void OnPointerUp(const FVector2D& screen);

	UFUNCTION()
	void OnDepartClicked();

	UFUNCTION()
	void OnSearchChanged(const FText& text);

	UFUNCTION()
	void OnZoomSlider(float value);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeTick(const FGeometry& geometry, float dt) override;
	virtual void NativeDestruct() override;

private:
	struct FEntry
	{
		TWeakObjectPtr<ACargoTubeStation> Station;
		FString Name;
		FVector2D MapPos = FVector2D::ZeroVector;
		float StraightCm = 0.f;
		/** Tube route length, < 0 = no route, unknown when !RouteKnown (routing needs the tube links, server side). */
		float RouteCm = -1.f;
		bool RouteKnown = false;
		float RideSeconds = -1.f;
		TArray<FVector2D> RoutePoints;
		TWeakObjectPtr<class UWidget> Row;
		TWeakObjectPtr<UTextBlock> NameText;
		TWeakObjectPtr<UTextBlock> DetailText;
		TWeakObjectPtr<UImage> RowIcon;
		TWeakObjectPtr<UImage> RowBg;
	};

	void BuildTree();
	void BuildMap();
	void RebuildEntries();
	void RebuildList();
	void RefreshRows();
	void RefreshDestination();
	void RefreshScene();
	void RebuildTubeLines();
	/** World -> normalized map position (the game's minimap capture actor). */
	bool ToMap(const FVector& world, FVector2D& out) const;
	bool ProjectToScreen(const FVector2D& normalized, FVector2D& outAbsolute) const;
	void CentreOn(const ACargoTubeStation* station);
	const FEntry* FindEntry(const ACargoTubeStation* station) const;
	FText DetailFor(const FEntry& e) const;
	UTextBlock* MakeText(const FText& text, float size, const FLinearColor& color, FName face = TEXT("Regular"));
	FSlateBrush SlotBrush(const FLinearColor& tint) const;
	void SetError(const FText& text);

	TWeakObjectPtr<ACargoTubeStation> mOrigin;
	TWeakObjectPtr<UFGInteractWidget> mWindow;
	TFunction<void()> mOnDeparted;
	TWeakObjectPtr<ACargoTubeStation> mSelected;
	TArray<FEntry> mEntries;
	FString mFilter;
	FSlateFontInfo mFont;
	bool mBuilt = false;
	bool mShown = false;
	bool mMapBuilt = false;
	bool mListening = false;
	int32 mCentreInFrames = -1;
	float mEntriesTimer = 0.f;
	float mSceneTimer = 0.f;
	float mTubesTimer = 0.f;
	double mErrorUntil = 0.0;
	bool mDeparting = false;

	// Map pan fallback (only if the game's map does not pan itself under our drag).
	bool mPointerDown = false;
	bool mDragging = false;
	FVector2D mDownAt = FVector2D::ZeroVector;
	FVector2D mLastAt = FVector2D::ZeroVector;
	FVector2D mMapAtDown = FVector2D::ZeroVector;
	float mDragTravel = 0.f;
	bool mManualPan = false;

	TArray<TArray<FVector2D>> mTubeLines;
	TArray<FVector2D> mJunctions;

	UPROPERTY(Transient) TObjectPtr<UCanvasPanel> mCanvas;
	UPROPERTY(Transient) TObjectPtr<USizeBox> mMapHost;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> mMap;
	/** Widget_Map's mMap image: where the map picture is drawn right now (pan and zoom included). */
	UPROPERTY(Transient) TObjectPtr<UWidget> mMapImage;
	UPROPERTY(Transient) TObjectPtr<UWidget> mMapZoomContainer;
	UPROPERTY(Transient) TObjectPtr<UWidget> mMapScrollContainer;
	UPROPERTY(Transient) TObjectPtr<UCargoTubeMapOverlay> mOverlay;
	UPROPERTY(Transient) TObjectPtr<UEditableText> mSearch;
	TWeakObjectPtr<UUserWidget> mSearchBox;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> mList;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mListHeader;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mOriginName;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mOriginDetail;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDestName;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDestDetail;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDestLabel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mError;
	UPROPERTY(Transient) TObjectPtr<UButton> mDepart;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDepartText;
	UPROPERTY(Transient) TObjectPtr<USlider> mZoomSlider;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mZoomText;
	UPROPERTY(Transient) TArray<TObjectPtr<UCargoTubeTravelRowAction>> mRowActions;
};
