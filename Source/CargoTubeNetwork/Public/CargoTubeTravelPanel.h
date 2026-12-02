#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Fonts/SlateFontInfo.h"
#include "CargoTubeStation.h"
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
	/** ACargoTubeStationDirectory Id of the row's station. */
	int32 Id = 0;
	/** The "Automatic" supplier row (Id unset). */
	bool Automatic = false;

	UFUNCTION()
	void Fire();
};

/**
 * The station window's second tab ("Stations"), laid out like the game's train menu: a searchable list of stations on
 * the left, the game's own map (Widget_Map, as the locomotive menu embeds it) with the tube network drawn over it on
 * the right, and the picked station with two buttons underneath. Native, no widget asset; see DESIGN.md
 * "Pioneer transport".
 *
 * - Depart: ride a passenger pod there (UCargoTubeRemoteCallObject::RequestPassengerTrip), which closes the window.
 * - Link: fetch from that supply station only. Stations take the nearest supply station holding the item
 *   automatically; the list's top row ("Automatic") goes back to that. The suppliers the pods are fetching from right
 *   now are tagged in the list and drawn green on the map, so Automatic's choices are visible.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeTravelPanel : public UUserWidget
{
	GENERATED_BODY()

public:
	/** The station the window is open on, the window itself (the map listens for input through it) and a close callback. */
	void Setup(ACargoTubeStation* origin, UFGInteractWidget* window, TFunction<void()> onDeparted);
	/**
	 * The shown supplier link (pending change included, 0 = automatic) and a call that sends a new
	 * one (0 = automatic; false = it could not be sent). The station window owns the optimistic state. Suppliers go by
	 * ACargoTubeStationDirectory Id: on a client a far supplier has no actor.
	 */
	void SetupLinking(TFunction<int32()> getLinkedId, TFunction<bool(int32)> link);
	/** The tab became visible (builds the map the first time) or hidden. */
	void SetShown(bool shown);
	bool IsShown() const { return mShown; }

	/** A station by directory Id. */
	void Select(int32 id, bool centreMap);
	/** The "Automatic" supplier row. */
	void SelectAutomatic();

	/** From the station window's input preprocessor (sees every event first, never swallows): map clicks and drags. */
	void OnPointerDown(const FVector2D& screen);
	void OnPointerMove(const FVector2D& screen, bool leftDown);
	void OnPointerUp(const FVector2D& screen);

	UFUNCTION()
	void OnDepartClicked();

	UFUNCTION()
	void OnLinkClicked();

	UFUNCTION()
	void OnSearchChanged(const FText& text);

	UFUNCTION()
	void OnZoomSlider(float value);

	/** The picked station's name field (bottom bar): renames it, wherever it is. */
	UFUNCTION()
	void OnDestNameCommitted(const FText& text, ETextCommit::Type commitMethod);

	/** The "This station" card's name field. */
	UFUNCTION()
	void OnOriginNameCommitted(const FText& text, ETextCommit::Type commitMethod);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeTick(const FGeometry& geometry, float dt) override;
	virtual void NativeDestruct() override;

private:
	/**
	 * One listed station, from ACargoTubeStationDirectory: every station on the server, also those a client has no actor
	 * for (Satisfactory only replicates buildings near the player). Station is null for those.
	 */
	struct FEntry
	{
		int32 Id = 0;
		TWeakObjectPtr<ACargoTubeStation> Station;
		FString Name;
		FVector Location = FVector::ZeroVector;
		ECargoStationMode Mode = ECargoStationMode::Off;
		bool Fluid = false;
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
	/** RefreshDestination's half for the Link button: (un)link to the picked row. */
	void RefreshLinkButton(const FEntry* picked);
	void RefreshScene();
	void RebuildTubeLines();
	/** World -> normalized map position (the game's minimap capture actor). */
	bool ToMap(const FVector& world, FVector2D& out) const;
	bool ProjectToScreen(const FVector2D& normalized, FVector2D& outAbsolute) const;
	void CentreOn(const FVector& location);
	const FEntry* FindEntry(int32 id) const;
	FText DetailFor(const FEntry& e) const;
	/** A station this one could fetch from: Supply mode, same kind (a fluid pod cannot load at a belt station). */
	bool CanSupply(const FEntry& e) const;
	/** One of the suppliers this station's pods fetch from right now (directory ActiveSupplierIds). */
	bool IsActiveSupplier(int32 id) const;
	/** Origin card's second line: tube and power problems first, then the supplier link. */
	FText OriginStatus() const;
	/** The window's station in the directory, and its Id (0 until it is listed). */
	const struct FCargoStationDirEntry* OriginEntry() const;
	int32 OriginId() const;
	/** The shown link (0 = automatic), and where Automatic fetches from now (0 = nowhere). */
	int32 LinkedSupplierId() const;
	int32 CurrentSupplierId() const;
	/** A directory station's position, false if it is not listed. */
	bool LocationOf(int32 id, FVector& out) const;
	/** What a supplier holds of the item this station requests (empty when this machine cannot see it). */
	FText StockFor(const FEntry& supplier) const;
	/** The list text under a station's name: tags (fetching now, linked), DetailFor, what a supplier holds. */
	FText RowDetail(const FEntry& e) const;
	/** One list row: icon, name over a muted detail line, a highlight behind them. Fire is bound by the caller. */
	class UButton* MakeRow(class UTexture2D* icon, const FText& name, UTextBlock*& outName, UTextBlock*& outDetail, UImage*& outIcon, UImage*& outBg);
	UTextBlock* MakeText(const FText& text, float size, const FLinearColor& color, FName face = TEXT("Regular"));
	FSlateBrush SlotBrush(const FLinearColor& tint) const;
	void SetError(const FText& text);
	/** A name field drawn like a label (the game's font, no box) that renames on Enter or click-away. */
	UEditableText* MakeNameEdit(float size, const FText& tooltip);
	/** Sends a rename and shows it at once; false (with the error shown) when it could not be sent. */
	bool RenameStation(int32 id, bool origin, const FString& typed);
	/** `actual` (the directory's name for station `id`), or the rename sent for it that has not come back yet. */
	FString ShownName(int32 id, const FString& actual) const;
	/** Drops renames the directory now shows; rolls back, with an error, the ones that never arrived. */
	void ExpirePendingNames();

	/** A rename sent but not yet in the directory (optimistic: shown at once, rolled back on timeout). */
	struct FPendingName
	{
		FString Name;
		double Until = 0.0;
	};
	TMap<int32, FPendingName> mPendingNames;
	/** The station the bottom bar's name field shows (and renames on commit), 0 = none. */
	int32 mDestNameId = 0;

	TWeakObjectPtr<ACargoTubeStation> mOrigin;
	TWeakObjectPtr<UFGInteractWidget> mWindow;
	TFunction<void()> mOnDeparted;
	/** Directory Id of the picked station, 0 = none. */
	int32 mSelectedId = 0;
	TFunction<int32()> mGetLinked;
	TFunction<bool(int32)> mLink;
	/** The Automatic row is the selection (mSelectedId is then 0). */
	bool mAutoSelected = false;
	TWeakObjectPtr<UTextBlock> mAutoName;
	TWeakObjectPtr<UTextBlock> mAutoDetail;
	TWeakObjectPtr<UImage> mAutoBg;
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
	UPROPERTY(Transient) TObjectPtr<UCargoTubeTravelRowAction> mAutoAction;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mOriginDetail;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDestName;
	/** In mDestName's place while a station is picked. */
	UPROPERTY(Transient) TObjectPtr<UEditableText> mDestNameEdit;
	UPROPERTY(Transient) TObjectPtr<UImage> mDestNameField;
	UPROPERTY(Transient) TObjectPtr<UEditableText> mOriginNameEdit;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDestDetail;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDestLabel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mError;
	UPROPERTY(Transient) TObjectPtr<UButton> mDepart;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDepartText;
	UPROPERTY(Transient) TObjectPtr<UButton> mLinkButton;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mLinkText;
	UPROPERTY(Transient) TObjectPtr<USlider> mZoomSlider;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mZoomText;
	UPROPERTY(Transient) TArray<TObjectPtr<UCargoTubeTravelRowAction>> mRowActions;
};
