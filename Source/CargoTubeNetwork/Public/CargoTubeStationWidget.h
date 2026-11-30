#pragma once

#include "CoreMinimal.h"
#include "UI/FGInteractWidget.h"
#include "CargoTubeStation.h"
#include "Fonts/SlateFontInfo.h"
#include "CargoTubeStationWidget.generated.h"

class UCanvasPanel;
class UEditableText;
class UFGItemDescriptor;
class UImage;
class UPanelWidget;
class UTextBlock;
class UVerticalBox;
class UWidget;

UENUM()
enum class ECargoUIAction : uint8
{
	Mode,
	Item,
	TargetDelta,
	Standby,
	Sort,
	Close,
	/** Tray "Supplier" button: shows or hides the supplier list in the right panel. */
	SupplierPicker,
	/** A row of the supplier list: link to Station (none = automatic). */
	Supplier,
	/** Tray "Full" button beside the request target: toggles keeping the station full. */
	TargetFull,
	/** Fallback window only (no vanilla tab header): switches to tab Value. */
	Tab,
	/** A header tab button: Value is the tab to show (never toggles). */
	HeaderTab,
};

/** Click target for one button: vanilla buttons fire parameterless events, so each button gets its own proxy. */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeUIAction : public UObject
{
	GENERATED_BODY()

public:
	TWeakObjectPtr<class UCargoTubeStationWidget> Owner;
	ECargoUIAction Action = ECargoUIAction::Mode;
	int32 Value = 0;

	UPROPERTY()
	TSubclassOf<UFGItemDescriptor> Item;

	/** ECargoUIAction::Supplier: the station to link to; unset = automatic. */
	TWeakObjectPtr<ACargoTubeStation> Station;

	UFUNCTION()
	void Fire();
};

/**
 * The Cargo Tube Station window (press E on a station). Native, no widget asset: the tree is built in code
 * on the Drone Port window's layout. Its background material, fonts, colours, icons and positions come from
 * the game's BPW_Drone_Port, and its pieces are the game's own widget Blueprints, loaded by path at runtime
 * (window frame, scroll boxes, inventory grid, buttons, standby switch, labels, inventory slot).
 * Every vanilla piece has a plain fallback if its class fails to load. See DESIGN.md "Station UI".
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoTubeStationWidget : public UFGInteractWidget
{
	GENERATED_BODY()

public:
	UCargoTubeStationWidget(const FObjectInitializer& ObjectInitializer);
	friend class FCargoTubeStationInput;

	virtual void Init_Implementation() override;

	void HandleAction(const UCargoTubeUIAction& action);

	UFUNCTION()
	void CloseWindow();

	/** Request target field: digits only while typing, committed on Enter or focus loss. */
	UFUNCTION()
	void OnTargetTextChanged(const FText& text);

	UFUNCTION()
	void OnTargetTextCommitted(const FText& text, ETextCommit::Type commitMethod);

	UFUNCTION()
	void OnNameCommitted(const FText& text, ETextCommit::Type commitMethod);

	/** Widget_Inventory.OnSlotMoved(Widget_InventorySlot_C* SourceInventorySlot): a slot asked to move its stack to "the other" inventory. */
	UFUNCTION()
	void OnStationSlotMoved(UUserWidget* SourceInventorySlot);

	UFUNCTION()
	void OnPlayerSlotMoved(UUserWidget* SourceInventorySlot);

	/** Widget_Window_DarkMode.OnTabButtonClicked(int32 ButtonIndex): 0 = Cargo Tube Station, 1 = Pioneer Transport. */
	UFUNCTION()
	void OnWindowTabClicked(int32 ButtonIndex);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;
	virtual void NativeTick(const FGeometry& geometry, float dt) override;
	virtual FReply NativeOnKeyDown(const FGeometry& geometry, const FKeyEvent& keyEvent) override;

private:
	struct FCard
	{
		UTextBlock* Title = nullptr;
		UTextBlock* Value = nullptr;
		UWidget* Icon = nullptr;
		UWidget* Box = nullptr;
	};

	void BuildTree();
	void BuildLeftColumn();
	void BuildRightArea();
	void BuildTray();
	/** Station-dependent parts, built once mInteractObject is known: inventory grid and item list. */
	void BindStation();
	void BuildItemList();
	/** Fluid stations: tank rows (fluid, fill bar, m3) in place of the vanilla item slot grid. */
	void BuildFluidView();
	void RefreshFluidView();
	void FitFluidOrb(const FVector2D& panelSize);
	/** Finds and binds the player inventory panel's grid(s) once the window has created them. */
	void BindPlayerInventory();
	/** Our own input preprocessor reports these (they reach us even when a vanilla slot consumes the event). */
	void OnGlobalDoubleClick(const FVector2D& screenPosition);
	void OnGlobalDragRelease(const FVector2D& screenPosition, TSharedPtr<class FDragDropOperation> content);
	/** The vanilla slot widget under a screen position in the station grid or the player grid(s). */
	UUserWidget* FindSlotUnder(const FVector2D& screenPosition, bool& outFromStation) const;
	void MoveAllFromSlot(UUserWidget* slot, bool fromStation);
	/** Pointer events for the transport tab's map (clicks on stations, drag fallback). */
	void OnGlobalPointerDown(const FVector2D& screenPosition);
	void OnGlobalPointerMove(const FVector2D& screenPosition, bool leftDown);
	void OnGlobalPointerUp(const FVector2D& screenPosition);
	/** Shows tab 0 (station) or 1 (pioneer transport). */
	void SetActiveTab(int32 tab);
	int32 mActiveTab = 0;
	/** Last value read from the window's GetActiveTabIndex (polled as a second route; only changes are acted on). */
	int32 mPolledTab = 0;
	/**
	 * Our own header tab buttons (vanilla Widget_SlidingTabs_Button), placed in the window's tab bar. The window only lays
	 * out several tabs when its body is a Widget_SlidingTabs page set; without one it always makes a single full-width
	 * title button (seen in game), so BuildHeaderTabs hides that button and adds these.
	 */
	void BuildHeaderTabs();
	void RefreshHeaderTabs();
	UPROPERTY(Transient) TArray<TObjectPtr<UUserWidget>> mHeaderTabs;
	UPROPERTY(Transient) TObjectPtr<class UCargoTubeTravelPanel> mTravel;
	TSharedPtr<class IInputProcessor> mInputProcessor;
	TArray<TWeakObjectPtr<UUserWidget>> mPlayerGrids;
	double mNextPlayerSearchAt = 0.0;
	int32 mPlayerSearches = 0;
	double mLastNativeMoveAt = 0.0;
	/** Moves the stack shown by a vanilla inventory slot to the other inventory, through the RCO. */
	void MoveFromSlot(UUserWidget* slot, bool fromStation);
	class UFGInventoryComponent* PlayerInventory() const;
	void Refresh();
	void ApplyFilter();

	/** Optimistic: shows the change at once, rolls back if the request cannot be sent. */
	void SendConfigure(ECargoStationMode mode, TSubclassOf<UFGItemDescriptor> item, int32 target);
	ECargoStationMode ShownMode() const;
	TSubclassOf<UFGItemDescriptor> ShownItem() const;
	/** The target as set (ACargoTubeStation::FullTarget while Full), pending change included. */
	int32 ShownTarget() const;
	bool ShownFull() const;
	/** The target as an amount: the station's capacity for the shown item while Full. */
	int32 ShownTargetAmount() const;
	int32 TargetCapacity(TSubclassOf<UFGItemDescriptor> item) const;

	/** Supplier link (Request): optimistic like SendConfigure. Null = automatic. */
	void SendLinkSupplier(ACargoTubeStation* supplier);
	ACargoTubeStation* ShownSupplier() const;
	/** Rebuilds the supplier list from the stations this machine knows (all stations replicate). */
	void BuildSupplierList();
	/** Picker open or closed: swaps the right panel between the item list and the supplier list. */
	void SetPickingSupplier(bool picking);
	/** Image of one of the mod's UI art pieces; margin > 0 = 9-sliced box, 0 = stretched image. */
	UImage* MakeArtPiece(const TCHAR* texturePath, float margin);
	/** Positions the inventory and list panels and their contents: tall (Supply, one card row) or normal. */
	void ApplyPanelLayout(bool tall);
	/** Text of a vanilla standard button (or the fallback UButton's text block). */
	void SetButtonText(UWidget* button, const FText& text);

	// Builders.
	UWidget* Place(UWidget* widget, float left, float top, float width, float height, FVector2D anchor = FVector2D::ZeroVector,
		FVector2D alignment = FVector2D::ZeroVector, bool autoSize = false, int32 z = 0);
	UTextBlock* MakeText(const FText& text, float size, const FLinearColor& color, FName typeface = TEXT("Regular"));
	UImage* MakeIcon(const TCHAR* texturePath, float size = 0.f);
	UImage* MakeDivider();
	/** BPW_Drone_Port's icon + orange value pair, centred on (left, top). wrapAt 0 = no wrapping. */
	UTextBlock* AddIconValue(const TCHAR* texturePath, float left, float top, float iconSize, float wrapAt = 0.f, UImage** outIcon = nullptr);
	FCard AddCard(const TCHAR* texturePath, float iconLeft, float iconTop, float textLeft, float textTop, float textWidth, const FText& title);
	UWidget* MakeLabel(const FText& text, UUserWidget** outVanilla = nullptr);
	UUserWidget* MakeScrollbox(UWidget* content);
	UWidget* MakeAltBackground();
	UCargoTubeUIAction* MakeAction(ECargoUIAction action, int32 value, TSubclassOf<UFGItemDescriptor> item = nullptr);
	UWidget* MakeModeButton(const FText& text, ECargoStationMode mode);
	UWidget* MakeStandardButton(const FText& text, UCargoTubeUIAction* action, const TCHAR* iconPath = nullptr);
	UWidget* MakeItemRow(TSubclassOf<UFGItemDescriptor> item, UTextBlock*& outName);
	/** Supplier list row: name over a muted detail line. Null station = the "Automatic" row. */
	UWidget* MakeSupplierRow(ACargoTubeStation* supplier, UTextBlock*& outName, UTextBlock*& outDetail);
	/** Two-line row (name, muted detail) without a click: the served-stations list. */
	UWidget* MakeInfoRow(UTextBlock*& outName, UTextBlock*& outDetail);
	/** Supply: rebuilds the served-stations list when the set of request stations served here changes. */
	void UpdateServedList();
	void SetSelected(UWidget* button, bool selected);
	/** Runs after this widget's children are constructed (vanilla widgets reset some state in Construct). */
	void AfterConstruct(TFunction<void()> fn);

	TWeakObjectPtr<ACargoTubeStation> mStation;
	bool mBuilt = false;
	bool mBound = false;
	bool mConstructed = false;
	double mOpenedAt = 0.0;
	float mRefreshTimer = 0.f;
	FSlateFontInfo mFont;
	TArray<TFunction<void()>> mAfterConstruct;
	TArray<FKey> mCloseKeys;

	// Pending (optimistic) configuration, shown until replication catches up.
	bool mHasPending = false;
	double mPendingUntil = 0.0;
	ECargoStationMode mPendingMode = ECargoStationMode::Off;
	UPROPERTY(Transient)
	TSubclassOf<UFGItemDescriptor> mPendingItem;
	int32 mPendingTarget = 0;
	bool mHasPendingSupplier = false;
	double mPendingSupplierUntil = 0.0;
	TWeakObjectPtr<ACargoTubeStation> mPendingSupplier;
	double mErrorUntil = 0.0;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UCargoTubeUIAction>> mActions;

	UPROPERTY(Transient)
	TObjectPtr<UUserWidget> mWindow;

	UPROPERTY(Transient)
	TObjectPtr<UCanvasPanel> mCanvas;

	// Left column.
	UPROPERTY(Transient) TObjectPtr<UImage> mStatusIcon;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mStatusText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mTubeText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mPodText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mOneWayText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mStockText;
	UPROPERTY(Transient) TObjectPtr<UImage> mStockIcon;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mTargetInfoText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mCargoText;
	UPROPERTY(Transient) TObjectPtr<UImage> mItemIcon;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mItemText;
	/** Requested item over an empty slot frame (our own images: the vanilla slot widget needs an inventory). */
	UPROPERTY(Transient) TObjectPtr<UImage> mSlotIcon;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> mSlotLabel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mErrorText;

	// Right area.
	UPROPERTY(Transient) TObjectPtr<UEditableText> mNameEdit;
	/** Item search above the picker (inner EditableText of a Widget_InputBox, or a plain one). */
	UPROPERTY(Transient) TObjectPtr<UEditableText> mSearch;
	UPROPERTY(Transient) TObjectPtr<UWidget> mSearchField;
	UPROPERTY(Transient) TObjectPtr<UWidget> mItemScroll;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> mItemList;
	/** Shares the right panel's scroll box with mItemList; one of the two is visible. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> mSupplierList;
	bool mPickingSupplier = false;
	/** Supply: the request stations this station serves (linked here, or currently choosing it automatically). */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> mServedList;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mServedLabel;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mServedEmpty;
	// Background pieces (the mod's own UI art, Content/UI/T_CTS_*), placed and stretched in code so each mode can
	// have its own layout. The backdrop itself has no cards or panels painted in.
	UPROPERTY(Transient) TObjectPtr<UWidget> mPortCardBg;
	UPROPERTY(Transient) TObjectPtr<UWidget> mPodCardBg;
	UPROPERTY(Transient) TObjectPtr<UWidget> mInventoryPanelBg;
	UPROPERTY(Transient) TObjectPtr<UWidget> mListPanelBg;
	UPROPERTY(Transient) TObjectPtr<UWidget> mPanelDivider;
	UPROPERTY(Transient) TObjectPtr<UWidget> mInventoryLabel;
	/** The station grid's scroll box (or the fallback host). */
	UPROPERTY(Transient) TObjectPtr<UWidget> mInventoryPanel;
	/** Supply: the panels move up into the second card row's space. */
	bool mPanelsTall = false;
	bool mPanelLayoutApplied = false;
	/** The requested-item slot (frame + icon) in the left column; Request only. */
	UPROPERTY(Transient) TObjectPtr<UWidget> mSlotOverlay;
	UPROPERTY(Transient) TObjectPtr<UWidget> mSlotRecess;
	FText mItemSearchHint;
	FText mSupplierSearchHint;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> mPlayerAddon;
	bool mPlayerBound = false;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> mInventoryScroll;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> mInventoryWidget;
	UPROPERTY(Transient) TObjectPtr<UPanelWidget> mInventoryFallbackHost;
	/** Fluid stations: the tank view shown in the inventory panel (summary line, then one row per held fluid). */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> mFluidList;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mFluidSummary;
	/** Fluid stations: the game's fluid orb (BPW_FluidTank), centred in the inventory panel. Null if it failed to
	 *  load; mFluidList (plain gauges) is shown then. */
	UPROPERTY(Transient) TObjectPtr<UUserWidget> mFluidModule;
	UPROPERTY(Transient) TObjectPtr<UWidget> mFluidModulePanel;
	/** Captions under the orb: the fluid's name and "amount / capacity". */
	UPROPERTY(Transient) TObjectPtr<class USizeBox> mFluidOrbBox;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mFluidModuleName;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mFluidModuleAmountText;
	UPROPERTY(Transient) TSubclassOf<UFGItemDescriptor> mFluidModuleShown;
	bool mFluidModuleTyped = false;
	float mFluidModuleAmount = -1.f;
	float mFluidModuleMax = -1.f;
	struct FFluidRow
	{
		TSubclassOf<UFGItemDescriptor> Fluid;   // null = the "empty tank" row
		TWeakObjectPtr<UWidget> Widget;
		TWeakObjectPtr<UTextBlock> Amount;
		TWeakObjectPtr<class UHorizontalBoxSlot> FillSlot;
		TWeakObjectPtr<class UHorizontalBoxSlot> EmptySlot;
	};
	TArray<FFluidRow> mFluidRows;
	FCard mModeCard;
	FCard mPortCard;
	FCard mPodCard;

	// Tray.
	/** Index = ECargoStationMode (Off unused: the standby switch is Off). */
	UPROPERTY(Transient) TArray<TObjectPtr<UWidget>> mModeButtons;
	UPROPERTY(Transient) TObjectPtr<UWidget> mTargetRow;
	/** "Full" toggle beside the target field, and its label (orange while on). */
	UPROPERTY(Transient) TObjectPtr<class UButton> mFullButton;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mFullLabel;
	/** The editable text inside the vanilla Widget_InputBox (or the fallback UEditableText). */
	UPROPERTY(Transient) TObjectPtr<UEditableText> mTargetEdit;
	/** "Supplier" label + button showing the linked supplier ("Automatic" when none); Request only. */
	UPROPERTY(Transient) TObjectPtr<UWidget> mSupplierRow;
	UPROPERTY(Transient) TObjectPtr<UWidget> mSupplierButton;
	FText mShownSupplierButtonText;
	UPROPERTY(Transient) TObjectPtr<UUserWidget> mStandby;
	bool mStandbyShownPaused = false;
	bool mStandbyInitialised = false;

	struct FItemRow
	{
		TSubclassOf<UFGItemDescriptor> Item;
		FString SearchKey;
		TWeakObjectPtr<UWidget> Widget;
		TWeakObjectPtr<UTextBlock> Name;
	};
	TArray<FItemRow> mRows;

	struct FSupplierRow
	{
		TWeakObjectPtr<ACargoTubeStation> Station;   // unset = automatic
		bool Automatic = false;
		TWeakObjectPtr<UWidget> Widget;
		TWeakObjectPtr<UTextBlock> Name;
		TWeakObjectPtr<UTextBlock> Detail;
	};
	TArray<FSupplierRow> mSupplierRows;
	TArray<FSupplierRow> mServedRows;
	FString mLastFilter;
	TSubclassOf<UFGItemDescriptor> mLastShownItem;
	ECargoStationMode mLastShownMode = static_cast<ECargoStationMode>(255);
};
