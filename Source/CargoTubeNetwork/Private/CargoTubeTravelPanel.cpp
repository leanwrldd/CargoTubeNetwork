#include "CargoTubeTravelPanel.h"

#include "Blueprint/WidgetTree.h"
#include "CargoPod.h"
#include "CargoTubeBuildable.h"
#include "CargoTubeConstants.h"
#include "CargoTubeJunction.h"
#include "CargoTubeMapOverlay.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeRemoteCallObject.h"
#include "CargoTubeRouting.h"
#include "CargoTubeSettings.h"
#include "CargoTubeSound.h"
#include "CargoTubeStation.h"
#include "CargoTubeStationDirectory.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableText.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "FGMapFunctionLibrary.h"
#include "FGMinimapCaptureActor.h"
#include "Framework/Application/SlateApplication.h"
#include "Resources/FGItemDescriptor.h"
#include "UI/FGInteractWidget.h"

#define LOCTEXT_NAMESPACE "CargoTubeTravelPanel"

namespace CargoTravelUI
{
	// The game's own widgets and art, loaded by path (cooked into the base game). Widget_Map is the map the locomotive
	// menu embeds; its function and member names were read from the SML project (DESIGN.md "Pioneer transport").
	const TCHAR* Map = TEXT("/Game/FactoryGame/Interface/UI/Minimap/Widget_Map.Widget_Map_C");
	const TCHAR* InputBox = TEXT("/Game/FactoryGame/Interface/UI/Menu/Widget_InputBox.Widget_InputBox_C");
	const TCHAR* Scrollbox = TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/Widget_Scrollbox.Widget_Scrollbox_C");
	const TCHAR* ContentBackground = TEXT("/Game/FactoryGame/Interface/UI/InGame/Widget_Window_ContentBackground_DarkMode.Widget_Window_ContentBackground_DarkMode_C");
	const TCHAR* AltBackground = TEXT("/Game/FactoryGame/Interface/UI/InGame/Widget_Window_AlternateContentBackground_DarkMode.Widget_Window_AlternateContentBackground_DarkMode_C");
	const TCHAR* Font = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");
	const TCHAR* SlotFrame = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/WindowWidget/RectangleBackground_Rounded.RectangleBackground_Rounded");
	const TCHAR* StationIcon = TEXT("/CargoTubeNetwork/Icons/IC_CargoTubeStation_64.IC_CargoTubeStation_64");
}

namespace
{
	const FLinearColor White(1.f, 1.f, 1.f);
	const FLinearColor Orange(0.78f, 0.29f, 0.05f);
	const FLinearColor Bright(1.f, 0.62f, 0.15f);
	const FLinearColor Muted(0.5f, 0.5f, 0.5f);
	const FLinearColor ErrorRed(0.9f, 0.25f, 0.2f);
	const FLinearColor SupplierGreen(0.45f, 0.9f, 0.4f);   // as CargoMapStyle::Supplier

	// Canvas: the station window's body (BPW_Drone_Port's 999 x 661).
	constexpr float LeftWidth = 320.f;
	constexpr float MapLeft = 334.f, MapTop = 16.f, MapWidth = 649.f, MapHeight = 524.f;
	constexpr float EntriesSeconds = 3.f;
	constexpr float TubesSeconds = 5.f;
	constexpr float TubeSampleCm = 1500.f;
	constexpr float RouteSampleCm = 1000.f;
	constexpr float BoardingSeconds = 0.9f;   // ACargoPod passenger boarding, for the ride estimate
	constexpr float DefaultZoomShare = 0.35f;
	/** How long a rename is shown before the directory must confirm it (it refreshes every second, sent at 2 Hz). */
	constexpr double PendingNameSeconds = 8.0;

	UClass* LoadWidgetClass(const TCHAR* path)
	{
		UClass* cls = LoadClass<UUserWidget>(nullptr, path);
		if (!cls) UE_LOG(LogCargoTube, Warning, TEXT("Transport UI: vanilla widget %s did not load, using a plain fallback"), path);
		return cls;
	}

	/** Calls a Blueprint function; `fill` gets each input parameter (property, value address) to set. */
	bool CallBP(UObject* obj, FName name, TFunctionRef<void(FProperty*, void*)> fill)
	{
		UFunction* fn = obj ? obj->FindFunction(name) : nullptr;
		if (!fn)
		{
			UE_LOG(LogCargoTube, Warning, TEXT("Transport UI: %s has no function %s"), obj ? *obj->GetClass()->GetName() : TEXT("null"), *name.ToString());
			return false;
		}
		uint8* params = static_cast<uint8*>(FMemory_Alloca_Aligned(FMath::Max<int32>(fn->ParmsSize, 1), fn->GetMinAlignment()));
		FMemory::Memzero(params, fn->ParmsSize);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			it->InitializeValue_InContainer(params);
			if (!it->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm)) fill(*it, it->ContainerPtrToValuePtr<void>(params));
		}
		obj->ProcessEvent(fn, params);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it) it->DestroyValue_InContainer(params);
		return true;
	}

	bool CallWithVector(UObject* obj, FName name, const FVector& value)
	{
		return CallBP(obj, name, [&](FProperty* p, void* v)
		{
			if (const FStructProperty* s = CastField<FStructProperty>(p); s && s->Struct == TBaseStructure<FVector>::Get()) *static_cast<FVector*>(v) = value;
		});
	}

	bool CallWithDouble(UObject* obj, FName name, double value)
	{
		return CallBP(obj, name, [&](FProperty* p, void* v)
		{
			if (CastField<FDoubleProperty>(p)) *static_cast<double*>(v) = value;
			else if (CastField<FFloatProperty>(p)) *static_cast<float*>(v) = static_cast<float>(value);
		});
	}

	bool CallWithObject(UObject* obj, FName name, UObject* value)
	{
		return CallBP(obj, name, [&](FProperty* p, void* v)
		{
			if (const FObjectPropertyBase* o = CastField<FObjectPropertyBase>(p); o && value && value->IsA(o->PropertyClass)) o->SetObjectPropertyValue(v, value);
		});
	}

	bool CallWithText(UObject* obj, FName name, const FText& value)
	{
		return CallBP(obj, name, [&](FProperty* p, void* v) { if (CastField<FTextProperty>(p)) *static_cast<FText*>(v) = value; });
	}

	double ReadDouble(const UObject* obj, FName name, double fallback)
	{
		const FProperty* prop = obj ? obj->GetClass()->FindPropertyByName(name) : nullptr;
		if (const FDoubleProperty* d = CastField<FDoubleProperty>(prop)) return d->GetPropertyValue_InContainer(obj);
		if (const FFloatProperty* f = CastField<FFloatProperty>(prop)) return f->GetPropertyValue_InContainer(obj);
		return fallback;
	}

	UWidget* ReadWidget(const UObject* obj, FName name)
	{
		const FObjectPropertyBase* prop = obj ? CastField<FObjectPropertyBase>(obj->GetClass()->FindPropertyByName(name)) : nullptr;
		return prop ? Cast<UWidget>(prop->GetObjectPropertyValue_InContainer(obj)) : nullptr;
	}

	FString Clock(float seconds)
	{
		const int32 s = FMath::Max(0, FMath::RoundToInt(seconds));
		return FString::Printf(TEXT("%d:%02d"), s / 60, s % 60);
	}

	FString Distance(float cm)
	{
		return cm >= 100000.f ? FString::Printf(TEXT("%.1f km"), cm / 100000.f) : FString::Printf(TEXT("%.0f m"), cm / 100.f);
	}

	/** An amount held by `station`: a plain count for a belt station, "12.5 m³" for a fluid station (as the station tab). */
	FText Amount(const ACargoTubeStation* station, int32 units)
	{
		if (!station || !station->IsFluidStation()) return FText::AsNumber(units);
		FNumberFormattingOptions format;
		format.SetMaximumFractionalDigits(1);
		return FText::Format(NSLOCTEXT("CargoTubeStationWidget", "CubicMetres", "{0} m³"), FText::AsNumber(units / 1000.f, &format));
	}
}

void UCargoTubeTravelRowAction::Fire()
{
	UCargoTubeTravelPanel* owner = Owner.Get();
	if (!owner) return;
	if (Automatic) owner->SelectAutomatic();
	else owner->Select(Id, true);
}

// ------------------------------------------------------------------------------------------------ setup

void UCargoTubeTravelPanel::Setup(ACargoTubeStation* origin, UFGInteractWidget* window, TFunction<void()> onDeparted)
{
	mOrigin = origin;
	mWindow = window;
	mOnDeparted = MoveTemp(onDeparted);
}

void UCargoTubeTravelPanel::SetupLinking(TFunction<int32()> getLinkedId, TFunction<bool(int32)> link)
{
	mGetLinked = MoveTemp(getLinkedId);
	mLink = MoveTemp(link);
}

const FCargoStationDirEntry* UCargoTubeTravelPanel::OriginEntry() const
{
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(this);
	return directory ? directory->Find(mOrigin.Get()) : nullptr;
}

int32 UCargoTubeTravelPanel::OriginId() const
{
	const FCargoStationDirEntry* e = OriginEntry();
	return e ? e->Id : 0;
}

int32 UCargoTubeTravelPanel::LinkedSupplierId() const
{
	if (mGetLinked) return mGetLinked();
	const FCargoStationDirEntry* e = OriginEntry();
	return e ? e->LinkedSupplierId : 0;
}

int32 UCargoTubeTravelPanel::CurrentSupplierId() const
{
	const FCargoStationDirEntry* e = OriginEntry();
	return e ? e->CurrentSupplierId : 0;
}

bool UCargoTubeTravelPanel::LocationOf(int32 id, FVector& out) const
{
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(this);
	const FCargoStationDirEntry* e = directory ? directory->Find(id) : nullptr;
	if (e) out = e->Location;
	return e != nullptr;
}

bool UCargoTubeTravelPanel::CanSupply(const FEntry& e) const
{
	const ACargoTubeStation* origin = mOrigin.Get();
	return origin && e.Mode == ECargoStationMode::Supply && e.Fluid == origin->IsFluidStation();
}

bool UCargoTubeTravelPanel::IsActiveSupplier(int32 id) const
{
	const FCargoStationDirEntry* e = id != 0 ? OriginEntry() : nullptr;
	return e && e->ActiveSupplierIds.Contains(id);
}

FText UCargoTubeTravelPanel::OriginStatus() const
{
	const ACargoTubeStation* origin = mOrigin.Get();
	if (!origin) return FText::GetEmpty();
	if (!origin->IsLinkedToTube()) return LOCTEXT("OriginNoTube", "Not on a tube yet: link one to travel");
	if (!origin->HasGridPower()) return LOCTEXT("OriginNoPower", "No power: pods cannot leave");
	// By Id and name from the directory: on a client a supplier may be too far away to have an actor.
	const int32 linked = LinkedSupplierId();
	if (linked) return FText::Format(LOCTEXT("OriginLinked", "Linked to {0}"), FText::FromString(ACargoTubeStationDirectory::NameOf(this, linked)));
	if (origin->GetMode() != ECargoStationMode::Request) return LOCTEXT("OriginReady", "On the network, pods ready");
	const FCargoStationDirEntry* self = OriginEntry();
	const int32 fetching = self ? self->ActiveSupplierIds.Num() : 0;
	if (fetching > 1) return FText::Format(LOCTEXT("OriginAutoMany", "Automatic, fetching from {0} stations"), FText::AsNumber(fetching));
	const FString current = ACargoTubeStationDirectory::NameOf(this, fetching ? self->ActiveSupplierIds[0] : CurrentSupplierId());
	return !current.IsEmpty() ? FText::Format(LOCTEXT("OriginAutoNow", "Automatic, fetching from {0}"), FText::FromString(current))
		: LOCTEXT("OriginAutoNone", "Automatic, no supply station found yet");
}

FText UCargoTubeTravelPanel::StockFor(const FEntry& entry) const
{
	if (entry.Mode != ECargoStationMode::Supply) return LOCTEXT("NotSupplying", "not in Supply mode");
	// A client only has the stations near it; a far supplier's inventory is not on this machine.
	const ACargoTubeStation* supplier = entry.Station.Get();
	if (!supplier) return FText::GetEmpty();
	const ACargoTubeStation* origin = mOrigin.Get();
	const TSubclassOf<UFGItemDescriptor> item = origin ? origin->GetItem() : nullptr;
	if (item) return FText::Format(LOCTEXT("Holds", "holds {0} {1}"), Amount(supplier, supplier->GetStockOf(item)), UFGItemDescriptor::GetItemName(item));
	if (supplier->IsFluidStation()) return FText::Format(LOCTEXT("HoldsFluid", "holds {0}"), Amount(supplier, supplier->GetStock()));
	return FText::Format(LOCTEXT("HoldsAny", "holds {0} items"), FText::AsNumber(supplier->GetStock()));
}

TSharedRef<SWidget> UCargoTubeTravelPanel::RebuildWidget()
{
	if (WidgetTree && !mBuilt) BuildTree();
	return Super::RebuildWidget();
}

UTextBlock* UCargoTubeTravelPanel::MakeText(const FText& text, float size, const FLinearColor& color, FName face)
{
	UTextBlock* t = WidgetTree->ConstructWidget<UTextBlock>();
	FSlateFontInfo f = mFont;
	f.Size = size;
	if (f.FontObject) f.TypefaceFontName = face;
	t->SetFont(f);
	t->SetColorAndOpacity(FSlateColor(color));
	t->SetText(text);
	return t;
}

FSlateBrush UCargoTubeTravelPanel::SlotBrush(const FLinearColor& tint) const
{
	FSlateBrush b;
	if (UTexture2D* tex = LoadObject<UTexture2D>(nullptr, CargoTravelUI::SlotFrame))
	{
		b.SetResourceObject(tex);
		b.DrawAs = ESlateBrushDrawType::Box;
		b.Margin = FMargin(0.4f);
	}
	b.TintColor = FSlateColor(tint);
	return b;
}

void UCargoTubeTravelPanel::BuildTree()
{
	mBuilt = true;
	if (UObject* font = LoadObject<UObject>(nullptr, CargoTravelUI::Font)) mFont = FSlateFontInfo(font, 10.f, TEXT("Regular"));
	else mFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);

	mCanvas = WidgetTree->ConstructWidget<UCanvasPanel>();
	WidgetTree->RootWidget = mCanvas;
	auto place = [this](UWidget* w, float l, float t, float width, float height, int32 z = 0, bool autoSize = false)
	{
		UCanvasPanelSlot* s = mCanvas->AddChildToCanvas(w);
		s->SetOffsets(FMargin(l, t, width, height));
		s->SetAutoSize(autoSize);
		s->SetZOrder(z);
		return w;
	};
	auto image = [this](const FSlateBrush& brush)
	{
		UImage* i = WidgetTree->ConstructWidget<UImage>();
		i->SetBrush(brush);
		i->SetVisibility(ESlateVisibility::HitTestInvisible);
		return i;
	};

	// Backgrounds: the game's dark window body, the alternate shade for the list column (as the train menu).
	if (UClass* bg = LoadWidgetClass(CargoTravelUI::ContentBackground)) place(WidgetTree->ConstructWidget<UUserWidget>(bg), 0.f, 0.f, 999.f, 661.f);
	else place(image(SlotBrush(FLinearColor(0.03f, 0.03f, 0.03f, 1.f))), 0.f, 0.f, 999.f, 661.f);
	if (UClass* alt = LoadWidgetClass(CargoTravelUI::AltBackground)) place(WidgetTree->ConstructWidget<UUserWidget>(alt), 0.f, 0.f, LeftWidth, 661.f);

	// ---- left column: header, departing-from card, search, destinations
	place(MakeText(LOCTEXT("StationsHeader", "STATIONS"), 11.f, Orange, TEXT("SemiBold")), 16.f, 14.f, 0.f, 0.f, 1, true);
	place(MakeText(LOCTEXT("StationsSub", "Ride a pod, link a supplier, or click a name to rename."), 9.f, Muted), 16.f, 34.f, 0.f, 0.f, 1, true);

	place(image(SlotBrush(FLinearColor(0.015f, 0.015f, 0.015f, 0.9f))), 12.f, 58.f, 296.f, 60.f, 1);
	{
		UImage* icon = WidgetTree->ConstructWidget<UImage>();
		if (UTexture2D* tex = LoadObject<UTexture2D>(nullptr, CargoTravelUI::StationIcon)) icon->SetBrushFromTexture(tex, false);
		icon->SetDesiredSizeOverride(FVector2D(36.f, 36.f));
		place(icon, 22.f, 70.f, 36.f, 36.f, 2);
	}
	place(MakeText(LOCTEXT("ThisStation", "THIS STATION"), 8.f, Orange, TEXT("SemiBold")), 68.f, 64.f, 0.f, 0.f, 2, true);
	// The name is a field: click it to rename this station (as the Station Name field on the first tab).
	place(image(SlotBrush(FLinearColor(1.f, 1.f, 1.f, 0.05f))), 64.f, 76.f, 238.f, 20.f, 2);
	mOriginNameEdit = MakeNameEdit(12.f, LOCTEXT("RenameThisTip", "Click to rename this station"));
	mOriginNameEdit->OnTextCommitted.AddDynamic(this, &UCargoTubeTravelPanel::OnOriginNameCommitted);
	place(mOriginNameEdit, 68.f, 77.f, 230.f, 18.f, 3);
	mOriginDetail = MakeText(FText::GetEmpty(), 9.f, Muted);
	mOriginDetail->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	mOriginDetail->SetClipping(EWidgetClipping::ClipToBounds);
	place(mOriginDetail, 68.f, 96.f, 230.f, 16.f, 2);

	// Search (the game's boxed search field).
	UWidget* searchField = nullptr;
	if (UClass* inputClass = LoadWidgetClass(CargoTravelUI::InputBox))
	{
		UUserWidget* box = WidgetTree->ConstructWidget<UUserWidget>(inputClass);
		mSearch = Cast<UEditableText>(box->GetWidgetFromName(TEXT("mInputBox")));
		mSearchBox = box;
		searchField = box;
	}
	if (!mSearch)
	{
		mSearch = WidgetTree->ConstructWidget<UEditableText>();
		mSearch->SetFont(mFont);
		mSearch->SetHintText(LOCTEXT("SearchHint", "Search stations"));
		searchField = mSearch;
	}
	mSearch->OnTextChanged.AddDynamic(this, &UCargoTubeTravelPanel::OnSearchChanged);
	place(searchField, 12.f, 128.f, 296.f, 30.f, 2);

	mListHeader = MakeText(LOCTEXT("StationsList", "Stations"), 10.f, White);
	place(mListHeader, 16.f, 168.f, 0.f, 0.f, 2, true);
	// The scroll content: the "Automatic" supplier row (kept when the station rows are rebuilt), then the rows.
	UVerticalBox* listContent = WidgetTree->ConstructWidget<UVerticalBox>();
	{
		UTextBlock* name = nullptr;
		UTextBlock* detail = nullptr;
		UImage* rowIcon = nullptr;
		UImage* bg = nullptr;
		UButton* row = MakeRow(LoadObject<UTexture2D>(nullptr, CargoTravelUI::StationIcon), LOCTEXT("Automatic", "Automatic"), name, detail, rowIcon, bg);
		mAutoAction = NewObject<UCargoTubeTravelRowAction>(this);
		mAutoAction->Owner = this;
		mAutoAction->Automatic = true;
		row->OnClicked.AddDynamic(mAutoAction, &UCargoTubeTravelRowAction::Fire);
		listContent->AddChildToVerticalBox(row)->SetPadding(FMargin(0.f, 0.f, 0.f, 2.f));
		mAutoName = name;
		mAutoDetail = detail;
		mAutoBg = bg;
	}
	mList = WidgetTree->ConstructWidget<UVerticalBox>();
	listContent->AddChildToVerticalBox(mList);
	UWidget* scroll = nullptr;
	if (UClass* scrollClass = LoadWidgetClass(CargoTravelUI::Scrollbox))
	{
		UUserWidget* vanilla = WidgetTree->ConstructWidget<UUserWidget>(scrollClass);
		vanilla->SetContentForSlot(TEXT("mScrollableContent"), listContent);
		scroll = vanilla;
	}
	else
	{
		UScrollBox* plain = WidgetTree->ConstructWidget<UScrollBox>();
		plain->AddChild(listContent);
		scroll = plain;
	}
	place(scroll, 8.f, 190.f, 304.f, 460.f, 2);

	// ---- right: the map (built when the tab is first shown), the network overlay, zoom
	place(image(SlotBrush(FLinearColor(0.01f, 0.01f, 0.01f, 1.f))), MapLeft - 4.f, MapTop - 4.f, MapWidth + 8.f, MapHeight + 8.f, 1);
	mMapHost = WidgetTree->ConstructWidget<USizeBox>();
	mMapHost->SetClipping(EWidgetClipping::ClipToBounds);
	place(mMapHost, MapLeft, MapTop, MapWidth, MapHeight, 2);
	mOverlay = WidgetTree->ConstructWidget<UCargoTubeMapOverlay>();
	mOverlay->Font = mFont;
	TWeakObjectPtr<UCargoTubeTravelPanel> weakThis(this);
	mOverlay->Projection = [weakThis](const FVector2D& n, FVector2D& out)
	{
		const UCargoTubeTravelPanel* panel = weakThis.Get();
		return panel && panel->ProjectToScreen(n, out);
	};
	place(mOverlay, MapLeft, MapTop, MapWidth, MapHeight, 5);

	{
		UTextBlock* hint = MakeText(LOCTEXT("MapHint", "Scroll to zoom  -  drag to pan  -  click a station to pick it"), 9.f, FLinearColor(0.8f, 0.8f, 0.8f));
		UImage* plate = image(SlotBrush(FLinearColor(0.f, 0.f, 0.f, 0.6f)));
		place(plate, MapLeft + 8.f, MapTop + MapHeight - 34.f, 330.f, 26.f, 6);
		place(hint, MapLeft + 18.f, MapTop + MapHeight - 29.f, 0.f, 0.f, 7, true);
	}
	{
		// Zoom: "1.0x" and a slider, bottom right of the map like the train menu.
		place(image(SlotBrush(FLinearColor(0.f, 0.f, 0.f, 0.6f))), MapLeft + MapWidth - 196.f, MapTop + MapHeight - 34.f, 188.f, 26.f, 6);
		mZoomText = MakeText(FText::FromString(TEXT("1.0x")), 10.f, White);
		place(mZoomText, MapLeft + MapWidth - 186.f, MapTop + MapHeight - 30.f, 0.f, 0.f, 7, true);
		mZoomSlider = WidgetTree->ConstructWidget<USlider>();
		FSliderStyle style = mZoomSlider->GetWidgetStyle();
		FSlateBrush bar;
		bar.DrawAs = ESlateBrushDrawType::Image;
		bar.TintColor = FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.35f));
		bar.ImageSize = FVector2D(4.f, 2.f);
		style.SetNormalBarImage(bar);
		style.SetHoveredBarImage(bar);
		style.SetDisabledBarImage(bar);
		FSlateBrush thumb = SlotBrush(FLinearColor(0.92f, 0.92f, 0.92f, 1.f));
		thumb.ImageSize = FVector2D(12.f, 12.f);
		style.SetNormalThumbImage(thumb);
		FSlateBrush thumbHover = SlotBrush(Bright);
		thumbHover.ImageSize = FVector2D(12.f, 12.f);
		style.SetHoveredThumbImage(thumbHover);
		style.SetBarThickness(2.f);
		mZoomSlider->SetWidgetStyle(style);
		mZoomSlider->OnValueChanged.AddDynamic(this, &UCargoTubeTravelPanel::OnZoomSlider);
		place(mZoomSlider, MapLeft + MapWidth - 140.f, MapTop + MapHeight - 31.f, 122.f, 20.f, 7);
	}

	// ---- bottom bar: the picked station, Link and Depart
	place(image(SlotBrush(FLinearColor(0.015f, 0.015f, 0.015f, 0.92f))), 330.f, 556.f, 657.f, 94.f, 1);
	constexpr float TextWidth = 336.f;
	mDestLabel = MakeText(LOCTEXT("PickedLabel", "SELECTED"), 9.f, Orange, TEXT("SemiBold"));
	place(mDestLabel, 348.f, 566.f, 0.f, 0.f, 2, true);
	mDestName = MakeText(FText::GetEmpty(), 16.f, White);
	mDestName->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	mDestName->SetClipping(EWidgetClipping::ClipToBounds);
	place(mDestName, 348.f, 581.f, TextWidth, 26.f, 2);
	// A picked station's name is a field in mDestName's place: click it to rename that station, near or far.
	mDestNameField = image(SlotBrush(FLinearColor(1.f, 1.f, 1.f, 0.05f)));
	place(mDestNameField, 342.f, 580.f, TextWidth + 12.f, 28.f, 2);
	mDestNameEdit = MakeNameEdit(16.f, LOCTEXT("RenamePickedTip", "Click to rename this station"));
	mDestNameEdit->OnTextCommitted.AddDynamic(this, &UCargoTubeTravelPanel::OnDestNameCommitted);
	place(mDestNameEdit, 348.f, 582.f, TextWidth, 26.f, 3);
	mDestDetail = MakeText(FText::GetEmpty(), 10.f, FLinearColor(0.75f, 0.75f, 0.75f));
	mDestDetail->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	mDestDetail->SetClipping(EWidgetClipping::ClipToBounds);
	place(mDestDetail, 348.f, 609.f, TextWidth, 18.f, 2);
	mError = MakeText(FText::GetEmpty(), 9.f, ErrorRed);
	mError->SetClipping(EWidgetClipping::ClipToBounds);
	place(mError, 348.f, 628.f, TextWidth, 16.f, 2);

	// Link is the quieter button (grey until hovered), Depart the main one.
	auto makeButton = [this](const FText& label, const FLinearColor& normal, const FLinearColor& hovered, UTextBlock*& outText)
	{
		UButton* button = WidgetTree->ConstructWidget<UButton>();
		FButtonStyle style = button->GetStyle();
		style.SetNormal(SlotBrush(normal));
		style.SetHovered(SlotBrush(hovered));
		style.SetPressed(SlotBrush(FLinearColor(0.55f, 0.2f, 0.03f)));
		style.SetDisabled(SlotBrush(FLinearColor(0.12f, 0.12f, 0.12f)));
		style.SetNormalPadding(FMargin(8.f));
		style.SetPressedPadding(FMargin(8.f, 10.f, 8.f, 6.f));
		button->SetStyle(style);
		outText = MakeText(label, 15.f, White, TEXT("SemiBold"));
		outText->SetJustification(ETextJustify::Center);
		if (UButtonSlot* content = Cast<UButtonSlot>(button->SetContent(outText)))
		{
			content->SetHorizontalAlignment(HAlign_Center);
			content->SetVerticalAlignment(VAlign_Center);
		}
		return button;
	};
	UTextBlock* linkText = nullptr;
	UTextBlock* departText = nullptr;
	mLinkButton = makeButton(LOCTEXT("Link", "LINK"), FLinearColor(0.22f, 0.22f, 0.22f), Orange, linkText);
	mLinkText = linkText;
	mLinkButton->OnClicked.AddDynamic(this, &UCargoTubeTravelPanel::OnLinkClicked);
	place(mLinkButton, 694.f, 568.f, 136.f, 70.f, 2);
	mDepart = makeButton(LOCTEXT("Depart", "DEPART"), Orange, Bright, departText);
	mDepartText = departText;
	mDepart->OnClicked.AddDynamic(this, &UCargoTubeTravelPanel::OnDepartClicked);
	place(mDepart, 838.f, 568.f, 136.f, 70.f, 2);

	RefreshDestination();
}

// ------------------------------------------------------------------------------------------------ the map

void UCargoTubeTravelPanel::BuildMap()
{
	if (mMapBuilt) return;
	mMapBuilt = true;
	UClass* mapClass = LoadWidgetClass(CargoTravelUI::Map);
	if (!mapClass)
	{
		UE_LOG(LogCargoTube, Warning, TEXT("Transport UI: no game map, drawing the network on its own"));
		return;
	}
	mMap = WidgetTree->ConstructWidget<UUserWidget>(mapClass);
	mMapHost->SetContent(mMap);   // constructed now (the panel is live)
	mMapImage = ReadWidget(mMap, TEXT("mMap"));
	mMapZoomContainer = ReadWidget(mMap, TEXT("mMapZoomContainer"));
	mMapScrollContainer = ReadWidget(mMap, TEXT("mMapScrollContainer"));
	if (!mMapImage) mMapImage = mMap->GetWidgetFromName(TEXT("mMap"));
	if (!mMapZoomContainer) mMapZoomContainer = mMap->GetWidgetFromName(TEXT("mMapZoomContainer"));
	if (!mMapScrollContainer) mMapScrollContainer = mMap->GetWidgetFromName(TEXT("mMapScrollContainer"));
	const double minZoom = ReadDouble(mMap, TEXT("mMinZoom"), 1.0);
	const double maxZoom = ReadDouble(mMap, TEXT("mMaxZoom"), 8.0);
	UE_LOG(LogCargoTube, Log, TEXT("Transport UI: game map built (image %s, zoom %s, scroll %s, zoom range %.2f..%.2f)"),
		mMapImage ? TEXT("found") : TEXT("MISSING"), mMapZoomContainer ? TEXT("found") : TEXT("missing"),
		mMapScrollContainer ? TEXT("found") : TEXT("missing"), minZoom, maxZoom);
}

bool UCargoTubeTravelPanel::ProjectToScreen(const FVector2D& n, FVector2D& out) const
{
	if (!mMapImage) return false;
	const FGeometry& geo = mMapImage->GetCachedGeometry();
	const FVector2D size = geo.GetLocalSize();
	if (size.X < 1.0 || size.Y < 1.0) return false;
	out = geo.LocalToAbsolute(n * size);
	return true;
}

bool UCargoTubeTravelPanel::ToMap(const FVector& world, FVector2D& out) const
{
	UWorld* w = GetWorld();
	if (!w) return false;
	if (AFGMinimapCaptureActor* capture = UFGMapFunctionLibrary::GetMinimapCaptureActor(w))
	{
		out = UFGMapFunctionLibrary::GetNormalizedPosition(capture, world);
		return true;
	}
	FVector2D min, max;
	UFGMapFunctionLibrary::GetWorldBounds(w, min, max);
	if (max.X - min.X < 1.0 || max.Y - min.Y < 1.0) return false;
	out = FVector2D((world.X - min.X) / (max.X - min.X), (world.Y - min.Y) / (max.Y - min.Y));
	return true;
}

void UCargoTubeTravelPanel::CentreOn(const FVector& location)
{
	if (mMap) CallWithVector(mMap, TEXT("ScrollToWorldPosition"), location);
}

void UCargoTubeTravelPanel::OnZoomSlider(float value)
{
	if (!mMap) return;
	const double minZoom = ReadDouble(mMap, TEXT("mMinZoom"), 1.0);
	const double maxZoom = ReadDouble(mMap, TEXT("mMaxZoom"), 8.0);
	CallWithDouble(mMap, TEXT("ZoomMap"), FMath::Lerp(minZoom, maxZoom, static_cast<double>(value)));
}

// ------------------------------------------------------------------------------------------------ show / hide

void UCargoTubeTravelPanel::SetShown(bool shown)
{
	if (shown == mShown) return;
	mShown = shown;
	SetVisibility(shown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (shown)
	{
		// The search box sets its own preview text in Construct; ours goes in after that.
		if (UUserWidget* box = mSearchBox.Get())
			CallWithText(box, TEXT("SetPreviewText"), LOCTEXT("SearchHint", "Search stations"));
		// Open on the station's supplier choice: the linked one, Automatic for a request station, else nothing.
		const ACargoTubeStation* origin = mOrigin.Get();
		mSelectedId = LinkedSupplierId();
		mAutoSelected = mSelectedId == 0 && origin && origin->GetMode() == ECargoStationMode::Request;
		if (mError) mError->SetText(FText::GetEmpty());
		BuildMap();
		if (mMap && !mListening)
		{
			// The map pans through input actions it binds on its interact window (as in the locomotive menu).
			if (UFGInteractWidget* window = mWindow.Get()) mListening = CallWithObject(mMap, TEXT("ListenForInputActions"), window);
		}
		RebuildTubeLines();
		RebuildEntries();
		RefreshDestination();
		mCentreInFrames = 3;   // once the map has a size
		mDeparting = false;
	}
	else
	{
		if (mMap && mListening) CallBP(mMap, TEXT("StopListeningForInputActions"), [](FProperty*, void*) {});
		mListening = false;
		mPointerDown = false;
	}
}

void UCargoTubeTravelPanel::NativeDestruct()
{
	if (mMap && mListening) CallBP(mMap, TEXT("StopListeningForInputActions"), [](FProperty*, void*) {});
	mListening = false;
	Super::NativeDestruct();
}

// ------------------------------------------------------------------------------------------------ data

void UCargoTubeTravelPanel::RebuildTubeLines()
{
	mTubeLines.Reset();
	mJunctions.Reset();
	UWorld* world = GetWorld();
	if (!world) return;
	for (TActorIterator<ACargoTubeBuildable> it(world); it; ++it)
	{
		const float length = it->GetTubeLength();
		if (length <= 1.f) continue;
		const int32 steps = FMath::Clamp(FMath::CeilToInt(length / TubeSampleCm), 1, 400);
		TArray<FVector2D>& line = mTubeLines.AddDefaulted_GetRef();
		line.Reserve(steps + 1);
		for (int32 i = 0; i <= steps; ++i)
		{
			FVector location, direction;
			it->GetPointAtDistance(length * i / steps, location, direction);
			FVector2D n;
			if (ToMap(location, n)) line.Add(n);
		}
	}
	for (TActorIterator<ACargoTubeJunction> it(world); it; ++it)
	{
		FVector2D n;
		if (ToMap(it->GetActorLocation(), n)) mJunctions.Add(n);
	}
	if (mOverlay)
	{
		mOverlay->Scene.Tubes = mTubeLines;
		mOverlay->Scene.Junctions = mJunctions;
	}
}

void UCargoTubeTravelPanel::RebuildEntries()
{
	ACargoTubeStation* origin = mOrigin.Get();
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(this);
	if (!origin || !directory) return;
	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(origin);
	// Every other station. Ride times are for a passenger pod (Depart), boarding included.
	const int32 linked = LinkedSupplierId();
	const float speedScale = CargoTube::PassengerSpeedScale;
	const float boarding = BoardingSeconds;
	const FCargoStationDirEntry* self = OriginEntry();
	const TArray<int32> active = self ? self->ActiveSupplierIds : TArray<int32>();
	// From the directory, not TActorIterator: a client only has the stations near its player (47 in a save showed 15).
	const TArray<FCargoStationDirEntry> listed = directory->GetEntries();
	const int32 originId = OriginId();
	TArray<FEntry> fresh;
	for (const FCargoStationDirEntry& d : listed)
	{
		ACargoTubeStation* station = IsValid(d.Station) ? d.Station.Get() : nullptr;
		if ((originId != 0 && d.Id == originId) || (station && station == origin)) continue;
		FEntry& e = fresh.AddDefaulted_GetRef();
		e.Id = d.Id;
		e.Station = station;
		e.Name = ShownName(d.Id, d.Name);
		e.Location = d.Location;
		e.Mode = d.Mode;
		e.Fluid = d.Fluid;
		ToMap(e.Location, e.MapPos);
		e.StraightCm = FVector::Dist(origin->GetActorLocation(), e.Location);
		// Routes need the tube links, which only the server has (single player and the host see them).
		if (station && origin->GetTube() && station->GetTube())
		{
			TArray<FCargoTubeLeg> legs;
			e.RouteKnown = true;
			e.RouteCm = CargoTubeRouting::FindPath(origin->GetTube(), origin->GetTubeDistance(), station->GetTube(), station->GetTubeDistance(), &legs);
			if (e.RouteCm >= 0.f && legs.Num())
			{
				e.RideSeconds = ACargoPod::EstimateTravelSeconds(origin, legs, speedScale) + settings.PodDockSeconds * 2.f + boarding;
				for (const FCargoTubeLeg& leg : legs)
				{
					const int32 steps = FMath::Clamp(FMath::CeilToInt(leg.Length() / RouteSampleCm), 1, 300);
					for (int32 i = 0; i <= steps; ++i)
					{
						const float along = FMath::Lerp(leg.From, leg.To, static_cast<float>(i) / steps);
						FVector location, direction;
						if (leg.IsJunction())
						{
							const ACargoTubeJunction* junction = leg.Junction.Get();
							if (!junction) continue;
							junction->GetCrossingPoint(leg.InPort, leg.OutPort, along, location, direction);
						}
						else
						{
							const ACargoTubeBuildable* tube = leg.Tube.Get();
							if (!tube) continue;
							tube->GetPointAtDistance(along, location, direction);
						}
						FVector2D n;
						if (ToMap(location, n) && (e.RoutePoints.IsEmpty() || !e.RoutePoints.Last().Equals(n, 1e-7))) e.RoutePoints.Add(n);
					}
				}
				// Start at the origin's marker and end at the destination's, not on the tube beside them.
				FVector2D from;
				if (ToMap(origin->GetActorLocation(), from)) e.RoutePoints.Insert(from, 0);
				e.RoutePoints.Add(e.MapPos);
			}
		}
	}
	// The suppliers in use (linked, or Automatic's current picks) on top, so they are seen first. Then reachable by route
	// length, then not known (clients) by distance, unreachable last.
	fresh.Sort([&active, linked](const FEntry& a, const FEntry& b)
	{
		auto rank = [&](const FEntry& e) { return e.Id == linked || active.Contains(e.Id) ? 0 : !e.RouteKnown ? 2 : e.RouteCm >= 0.f ? 1 : 3; };
		if (rank(a) != rank(b)) return rank(a) < rank(b);
		const float da = a.RouteKnown && a.RouteCm >= 0.f ? a.RouteCm : a.StraightCm;
		const float db = b.RouteKnown && b.RouteCm >= 0.f ? b.RouteCm : b.StraightCm;
		return da < db;
	});

	// Rebuild the rows only when the set or order of stations changed; otherwise keep them and update their texts.
	bool same = fresh.Num() == mEntries.Num();
	for (int32 i = 0; same && i < fresh.Num(); ++i) same = fresh[i].Id == mEntries[i].Id && fresh[i].Name == mEntries[i].Name;
	if (same)
	{
		for (int32 i = 0; i < fresh.Num(); ++i)
		{
			fresh[i].Row = mEntries[i].Row;
			fresh[i].NameText = mEntries[i].NameText;
			fresh[i].DetailText = mEntries[i].DetailText;
			fresh[i].RowIcon = mEntries[i].RowIcon;
			fresh[i].RowBg = mEntries[i].RowBg;
		}
		mEntries = MoveTemp(fresh);
		RefreshRows();
	}
	else
	{
		mEntries = MoveTemp(fresh);
		RebuildList();
	}
	if (mSelectedId != 0 && !FindEntry(mSelectedId)) mSelectedId = 0;   // a selected station that went away
	RefreshDestination();
}

const UCargoTubeTravelPanel::FEntry* UCargoTubeTravelPanel::FindEntry(int32 id) const
{
	if (id == 0) return nullptr;
	for (const FEntry& e : mEntries)
		if (e.Id == id) return &e;
	return nullptr;
}

FText UCargoTubeTravelPanel::DetailFor(const FEntry& e) const
{
	if (e.RouteKnown && e.RouteCm < 0.f) return LOCTEXT("NoRoute", "No tube route from here");
	if (e.RouteKnown)
		return FText::FromString(e.RideSeconds >= 0.f ? FString::Printf(TEXT("%s by tube  -  about %s"), *Distance(e.RouteCm), *Clock(e.RideSeconds))
			: FString::Printf(TEXT("%s by tube"), *Distance(e.RouteCm)));
	return FText::FromString(FString::Printf(TEXT("%s away"), *Distance(e.StraightCm)));
}

FText UCargoTubeTravelPanel::RowDetail(const FEntry& e) const
{
	if (!CanSupply(e) && e.Id != LinkedSupplierId()) return DetailFor(e);
	// Suppliers: short distance (the stock needs the room), what they hold, and whether this station uses them.
	TArray<FString> parts;
	if (e.Id == LinkedSupplierId()) parts.Add(LOCTEXT("TagLinked", "Linked").ToString());
	else if (IsActiveSupplier(e.Id)) parts.Add(LOCTEXT("TagFetching", "Fetching from").ToString());
	parts.Add(e.RouteKnown && e.RouteCm < 0.f ? LOCTEXT("NoRouteShort", "No tube route").ToString()
		: e.RouteKnown ? Distance(e.RouteCm) : FString::Printf(TEXT("%s away"), *Distance(e.StraightCm)));
	const FText stock = StockFor(e);
	if (!stock.IsEmpty()) parts.Add(stock.ToString());
	return FText::FromString(FString::Join(parts, TEXT("  -  ")));
}

// ------------------------------------------------------------------------------------------------ list

void UCargoTubeTravelPanel::RebuildList()
{
	mList->ClearChildren();
	mRowActions.Reset();
	UTexture2D* icon = LoadObject<UTexture2D>(nullptr, CargoTravelUI::StationIcon);
	for (FEntry& e : mEntries)
	{
		UTextBlock* name = nullptr;
		UTextBlock* detail = nullptr;
		UImage* rowIcon = nullptr;
		UImage* bg = nullptr;
		UButton* button = MakeRow(icon, FText::FromString(e.Name), name, detail, rowIcon, bg);

		UCargoTubeTravelRowAction* action = NewObject<UCargoTubeTravelRowAction>(this);
		action->Owner = this;
		action->Id = e.Id;
		mRowActions.Add(action);
		button->OnClicked.AddDynamic(action, &UCargoTubeTravelRowAction::Fire);

		mList->AddChildToVerticalBox(button)->SetPadding(FMargin(0.f, 0.f, 0.f, 2.f));
		e.Row = button;
		e.NameText = name;
		e.DetailText = detail;
		e.RowIcon = rowIcon;
		e.RowBg = bg;
	}
	RefreshRows();
}

UButton* UCargoTubeTravelPanel::MakeRow(UTexture2D* icon, const FText& nameText, UTextBlock*& outName, UTextBlock*& outDetail, UImage*& outIcon, UImage*& outBg)
{
	UButton* button = WidgetTree->ConstructWidget<UButton>();
	FButtonStyle style = button->GetStyle();
	auto tint = [](float alpha)
	{
		FSlateBrush b;
		b.DrawAs = ESlateBrushDrawType::Image;
		b.TintColor = FSlateColor(FLinearColor(1.f, 1.f, 1.f, alpha));
		return b;
	};
	style.SetNormal(tint(0.f));
	style.SetHovered(tint(0.06f));
	style.SetPressed(tint(0.12f));
	style.SetNormalPadding(FMargin(0.f));
	style.SetPressedPadding(FMargin(0.f));
	button->SetStyle(style);

	UOverlay* overlay = WidgetTree->ConstructWidget<UOverlay>();
	UImage* bg = WidgetTree->ConstructWidget<UImage>();
	bg->SetBrush(SlotBrush(FLinearColor(Orange.R, Orange.G, Orange.B, 0.f)));
	bg->SetVisibility(ESlateVisibility::HitTestInvisible);
	UOverlaySlot* bgSlot = overlay->AddChildToOverlay(bg);
	bgSlot->SetHorizontalAlignment(HAlign_Fill);
	bgSlot->SetVerticalAlignment(VAlign_Fill);

	UHorizontalBox* box = WidgetTree->ConstructWidget<UHorizontalBox>();
	UImage* rowIcon = WidgetTree->ConstructWidget<UImage>();
	if (icon) rowIcon->SetBrushFromTexture(icon, false);
	rowIcon->SetDesiredSizeOverride(FVector2D(28.f, 28.f));
	UHorizontalBoxSlot* iconSlot = box->AddChildToHorizontalBox(rowIcon);
	iconSlot->SetVerticalAlignment(VAlign_Center);
	iconSlot->SetPadding(FMargin(6.f, 0.f, 10.f, 0.f));
	UVerticalBox* texts = WidgetTree->ConstructWidget<UVerticalBox>();
	UTextBlock* name = MakeText(nameText, 11.f, White);
	name->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	name->SetClipping(EWidgetClipping::ClipToBounds);
	texts->AddChildToVerticalBox(name);
	UTextBlock* detail = MakeText(FText::GetEmpty(), 9.f, Muted);
	detail->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	detail->SetClipping(EWidgetClipping::ClipToBounds);
	texts->AddChildToVerticalBox(detail);
	UHorizontalBoxSlot* textSlot = box->AddChildToHorizontalBox(texts);
	textSlot->SetVerticalAlignment(VAlign_Center);
	textSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UOverlaySlot* boxSlot = overlay->AddChildToOverlay(box);
	boxSlot->SetHorizontalAlignment(HAlign_Fill);
	boxSlot->SetPadding(FMargin(2.f, 6.f));
	if (UButtonSlot* content = Cast<UButtonSlot>(button->SetContent(overlay)))
	{
		content->SetHorizontalAlignment(HAlign_Fill);
		content->SetVerticalAlignment(VAlign_Fill);
	}
	outName = name;
	outDetail = detail;
	outIcon = rowIcon;
	outBg = bg;
	return button;
}

void UCargoTubeTravelPanel::RefreshRows()
{
	int32 shown = 0, reachable = 0;
	for (const FEntry& e : mEntries)
	{
		const bool match = mFilter.IsEmpty() || e.Name.Contains(mFilter, ESearchCase::IgnoreCase);
		if (UWidget* row = e.Row.Get()) row->SetVisibility(match ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		shown += match ? 1 : 0;
		const bool noRoute = e.RouteKnown && e.RouteCm < 0.f;
		reachable += noRoute ? 0 : 1;
		const bool selected = e.Id != 0 && e.Id == mSelectedId;
		const bool supplying = e.Id == LinkedSupplierId() || IsActiveSupplier(e.Id);
		if (UTextBlock* t = e.NameText.Get())
		{
			t->SetText(FText::FromString(e.Name));
			t->SetColorAndOpacity(FSlateColor(selected ? Bright : supplying ? SupplierGreen : noRoute ? Muted : White));
		}
		if (UTextBlock* t = e.DetailText.Get()) t->SetText(RowDetail(e));
		if (UImage* i = e.RowIcon.Get()) i->SetColorAndOpacity(noRoute ? FLinearColor(1.f, 1.f, 1.f, 0.35f) : FLinearColor::White);
		if (UImage* bg = e.RowBg.Get()) bg->SetColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, selected ? 0.22f : 0.f));
	}
	if (UTextBlock* t = mAutoName.Get())
	{
		t->SetText(LinkedSupplierId() == 0 ? LOCTEXT("AutomaticActive", "Automatic supplier  (active)") : LOCTEXT("AutomaticRow", "Automatic supplier"));
		t->SetColorAndOpacity(FSlateColor(mAutoSelected ? Bright : White));
	}
	if (UImage* bg = mAutoBg.Get()) bg->SetColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, mAutoSelected ? 0.22f : 0.f));
	if (UTextBlock* t = mAutoDetail.Get())
	{
		// While Automatic is in use: who it fetches from right now.
		TArray<FString> names;
		if (LinkedSupplierId() == 0)
			if (const FCargoStationDirEntry* self = OriginEntry())
				for (const int32 id : self->ActiveSupplierIds)
					if (FString name = ACargoTubeStationDirectory::NameOf(this, id); !name.IsEmpty()) names.Add(MoveTemp(name));
		t->SetText(!names.IsEmpty() ? FText::Format(LOCTEXT("AutoNow", "Fetching from {0}"), FText::FromString(FString::Join(names, TEXT(", "))))
			: LOCTEXT("AutoDetail", "Nearest supply station with the item"));
	}
	mListHeader->SetText(mEntries.IsEmpty() ? LOCTEXT("NoStations", "No other stations yet")
		: FText::Format(LOCTEXT("StationCount", "Stations ({0})"), FText::AsNumber(shown)));
}

void UCargoTubeTravelPanel::OnSearchChanged(const FText& text)
{
	mFilter = text.ToString().TrimStartAndEnd();
	RefreshRows();
}

// ------------------------------------------------------------------------------------------------ selection and depart

void UCargoTubeTravelPanel::Select(int32 id, bool centreMap)
{
	if (id != 0 && id == OriginId()) return;
	if (!FindEntry(id)) id = 0;   // a row whose station was dismantled since
	if (id != mSelectedId || mAutoSelected) CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
	mSelectedId = id;
	mAutoSelected = false;
	mError->SetText(FText::GetEmpty());
	RefreshRows();
	RefreshDestination();
	if (const FEntry* e = centreMap ? FindEntry(id) : nullptr) CentreOn(e->Location);
}

void UCargoTubeTravelPanel::SelectAutomatic()
{
	if (!mAutoSelected) CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
	mAutoSelected = true;
	mSelectedId = 0;
	mError->SetText(FText::GetEmpty());
	RefreshRows();
	RefreshDestination();
	// Show where Automatic fetches from right now, if anywhere.
	const FCargoStationDirEntry* self = OriginEntry();
	FVector at;
	if (LocationOf(self && self->ActiveSupplierIds.Num() ? self->ActiveSupplierIds[0] : CurrentSupplierId(), at)) CentreOn(at);
	else if (const ACargoTubeStation* origin = mOrigin.Get()) CentreOn(origin->GetActorLocation());
}

void UCargoTubeTravelPanel::RefreshDestination()
{
	if (!mDestName) return;
	const ACargoTubeStation* origin = mOrigin.Get();
	if (origin)
	{
		// Not while it is being typed in.
		if (!mOriginNameEdit->HasKeyboardFocus()) mOriginNameEdit->SetText(FText::FromString(ShownName(OriginId(), origin->GetStationName())));
		mOriginDetail->SetText(OriginStatus());
	}
	const FEntry* e = FindEntry(mSelectedId);
	bool canGo = false;
	// A picked station's name is the rename field; the Automatic row and "Pick a station" stay plain text.
	const bool renamable = e && !mAutoSelected;
	mDestName->SetVisibility(renamable ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	mDestNameEdit->SetVisibility(renamable ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	mDestNameField->SetVisibility(renamable ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (renamable && !mDestNameEdit->HasKeyboardFocus())
	{
		mDestNameEdit->SetText(FText::FromString(e->Name));
		mDestNameId = e->Id;   // kept while typing, so a commit renames the station that was being edited
	}
	if (mAutoSelected)
	{
		mDestName->SetText(LOCTEXT("AutomaticRow", "Automatic supplier"));
		mDestName->SetColorAndOpacity(FSlateColor(White));
		mDestDetail->SetText(origin && origin->GetMode() != ECargoStationMode::Request
			? LOCTEXT("AutoNotRequest", "Not in Request mode: applies once it is.")
			: LOCTEXT("AutoPickDetail", "Each pod takes the nearest supply station holding the item."));
	}
	else if (!e)
	{
		mDestName->SetText(LOCTEXT("PickOne", "Pick a station"));
		mDestName->SetColorAndOpacity(FSlateColor(Muted));
		mDestDetail->SetText(LOCTEXT("PickHint", "Choose one in the list or click one on the map."));
	}
	else
	{
		mDestName->SetText(FText::FromString(e->Name));
		mDestName->SetColorAndOpacity(FSlateColor(White));
		const FText detail = DetailFor(*e);
		const FText stock = CanSupply(*e) ? StockFor(*e) : FText::GetEmpty();
		const float topKmh = FCargoTubeSettings::Get(this).PodMaxSpeedCmPerSec * CargoTube::PassengerSpeedScale * 0.036f;
		mDestDetail->SetText(!stock.IsEmpty() ? FText::Format(LOCTEXT("SupplierDetail", "{0}  -  {1}"), detail, stock)
			: e->RouteKnown && e->RouteCm >= 0.f ? FText::Format(LOCTEXT("DetailTop", "{0}  -  top speed {1} km/h"), detail, FText::AsNumber(FMath::RoundToInt(topKmh)))
			: detail);
		canGo = !(e->RouteKnown && e->RouteCm < 0.f) && origin && origin->IsLinkedToTube() && !mDeparting;
	}
	mDepart->SetIsEnabled(canGo);
	mDepartText->SetColorAndOpacity(FSlateColor(canGo ? White : Muted));
	RefreshLinkButton(e);
}

void UCargoTubeTravelPanel::RefreshLinkButton(const FEntry* e)
{
	const int32 linked = LinkedSupplierId();
	bool canLink = false;
	FText label = LOCTEXT("Link", "LINK");
	if (mAutoSelected)
	{
		canLink = linked != 0;
		label = linked ? LOCTEXT("Unlink", "UNLINK") : LOCTEXT("AutoActive", "AUTOMATIC");
	}
	else if (e && e->Id == linked)
	{
		// Picking the linked station again offers the way back to Automatic.
		canLink = true;
		label = LOCTEXT("Unlink", "UNLINK");
	}
	else if (e)
	{
		canLink = CanSupply(*e) && !(e->RouteKnown && e->RouteCm < 0.f);
	}
	canLink = canLink && mOrigin.IsValid() && mLink;
	mLinkText->SetText(label);
	mLinkButton->SetIsEnabled(canLink);
	mLinkText->SetColorAndOpacity(FSlateColor(canLink ? White : Muted));
	mLinkButton->SetToolTipText(e && !CanSupply(*e) && e->Id != linked ? LOCTEXT("LinkNeedsSupply", "Only a supply station of the same kind can be linked.")
		: FText::GetEmpty());
}

void UCargoTubeTravelPanel::SetError(const FText& text)
{
	mError->SetText(text);
	mErrorUntil = FPlatformTime::Seconds() + 5.0;
}

// ------------------------------------------------------------------------------------------------ renaming

UEditableText* UCargoTubeTravelPanel::MakeNameEdit(float size, const FText& tooltip)
{
	UEditableText* edit = WidgetTree->ConstructWidget<UEditableText>();
	FSlateFontInfo f = mFont;
	f.Size = size;
	edit->SetFont(f);
	FEditableTextStyle style = edit->WidgetStyle;
	style.SetColorAndOpacity(FSlateColor(White));
	edit->SetWidgetStyle(style);
	edit->SetJustification(ETextJustify::Left);
	edit->SetClearKeyboardFocusOnCommit(true);
	edit->SetSelectAllTextWhenFocused(true);
	edit->SetRevertTextOnEscape(true);
	edit->SetClipping(EWidgetClipping::ClipToBounds);
	edit->SetToolTipText(tooltip);
	return edit;
}

FString UCargoTubeTravelPanel::ShownName(int32 id, const FString& actual) const
{
	const FPendingName* pending = id != 0 ? mPendingNames.Find(id) : nullptr;
	return pending ? pending->Name : actual;
}

bool UCargoTubeTravelPanel::RenameStation(int32 id, bool isOrigin, const FString& typed)
{
	ACargoTubeStation* origin = mOrigin.Get();
	if (!origin || (!isOrigin && id == 0)) return false;
	// Cleaned as ACargoTubeStation::SetStationName does, so the name shown now is the one the server will keep. Empty
	// keeps the old name here (the server would make up a random one, which nobody clearing a field here means).
	const FString clean = typed.TrimStartAndEnd().Left(ACargoTubeStation::NameMaxLength).TrimEnd();
	if (clean.IsEmpty()) return false;
	const FEntry* entry = isOrigin ? nullptr : FindEntry(id);
	const FString current = isOrigin ? ShownName(id, origin->GetStationName()) : entry ? entry->Name : FString();
	if (clean == current) return true;

	const bool sent = isOrigin ? UCargoTubeRemoteCallObject::RequestSetName(GetOwningPlayer(), origin, clean)
		: UCargoTubeRemoteCallObject::RequestRenameStation(GetOwningPlayer(), origin, id, clean);
	if (!sent)
	{
		SetError(LOCTEXT("RenameFailed", "Could not send the name to the server."));
		return false;
	}
	CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
	UE_LOG(LogCargoTube, Log, TEXT("Stations UI: renaming %s -> %s"), *current, *clean);
	// Optimistic: show it everywhere in the tab now; ExpirePendingNames rolls it back if the server never takes it.
	if (id != 0)
	{
		mPendingNames.Add(id, FPendingName{ clean, FPlatformTime::Seconds() + PendingNameSeconds });
		for (FEntry& e : mEntries)
			if (e.Id == id) e.Name = clean;
	}
	RefreshRows();
	RefreshDestination();
	return true;
}

void UCargoTubeTravelPanel::ExpirePendingNames()
{
	if (mPendingNames.IsEmpty()) return;
	ACargoTubeStationDirectory* directory = ACargoTubeStationDirectory::Get(this);
	const double now = FPlatformTime::Seconds();
	bool rolledBack = false;
	for (auto it = mPendingNames.CreateIterator(); it; ++it)
	{
		const FCargoStationDirEntry* d = directory ? directory->Find(it.Key()) : nullptr;
		if (!d || d->Name == it.Value().Name)
		{
			it.RemoveCurrent();   // arrived, or the station is gone
			continue;
		}
		if (now > it.Value().Until)
		{
			// Never arrived: the server refused it (out of reach, station dismantled) or it was lost.
			it.RemoveCurrent();
			rolledBack = true;
		}
	}
	if (!rolledBack) return;
	SetError(LOCTEXT("RenameLost", "The server did not take the new name."));
	RebuildEntries();   // back to the directory's names
}

void UCargoTubeTravelPanel::OnDestNameCommitted(const FText& text, ETextCommit::Type commitMethod)
{
	// Esc reverts in the field itself; anything not sent shows the name it had.
	if (commitMethod == ETextCommit::OnCleared || !RenameStation(mDestNameId, false, text.ToString()))
	{
		const FEntry* e = FindEntry(mDestNameId);
		mDestNameEdit->SetText(e ? FText::FromString(e->Name) : FText::GetEmpty());
	}
	RefreshDestination();
}

void UCargoTubeTravelPanel::OnOriginNameCommitted(const FText& text, ETextCommit::Type commitMethod)
{
	const ACargoTubeStation* origin = mOrigin.Get();
	if ((commitMethod == ETextCommit::OnCleared || !RenameStation(OriginId(), true, text.ToString())) && origin)
		mOriginNameEdit->SetText(FText::FromString(ShownName(OriginId(), origin->GetStationName())));
}

void UCargoTubeTravelPanel::OnDepartClicked()
{
	ACargoTubeStation* origin = mOrigin.Get();
	const FEntry* destination = mAutoSelected ? nullptr : FindEntry(mSelectedId);
	if (!origin || !destination || mDeparting) return;
	FString error;
	// By Id: on a client a far destination has no actor to send.
	if (!UCargoTubeRemoteCallObject::RequestPassengerTrip(GetOwningPlayer(), origin, destination->Id, error))
	{
		SetError(FText::FromString(error));
		return;
	}
	mDeparting = true;
	CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
	UE_LOG(LogCargoTube, Log, TEXT("Transport UI: departing %s -> %s"), *origin->GetStationName(), *destination->Name);
	if (mOnDeparted) mOnDeparted();
}

void UCargoTubeTravelPanel::OnLinkClicked()
{
	// Link the picked supplier, or back to Automatic (the Automatic row, or the linked station picked again). The
	// station window shows it at once and rolls back if it cannot be sent.
	ACargoTubeStation* origin = mOrigin.Get();
	const FEntry* picked = mAutoSelected ? nullptr : FindEntry(mSelectedId);
	if (!origin || !mLink || (!picked && !mAutoSelected)) return;
	const int32 linked = LinkedSupplierId();
	const int32 supplier = mAutoSelected || picked->Id == linked ? 0 : picked->Id;
	if (supplier && !CanSupply(*picked)) return;
	if (!mLink(supplier))
	{
		SetError(LOCTEXT("LinkFailed", "Could not send the change to the server."));
		return;
	}
	CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
	UE_LOG(LogCargoTube, Log, TEXT("Stations UI: %s supplier -> %s"), *origin->GetStationName(), supplier ? *picked->Name : TEXT("automatic"));
	RefreshRows();
	RefreshDestination();
}

// ------------------------------------------------------------------------------------------------ pointer (from the window's input preprocessor)

void UCargoTubeTravelPanel::OnPointerDown(const FVector2D& screen)
{
	if (!mShown || !mMapHost || !mMapHost->GetCachedGeometry().IsUnderLocation(screen)) return;
	mPointerDown = true;
	mDragging = false;
	mDownAt = mLastAt = screen;
	mDragTravel = 0.f;
	mMapAtDown = mMapImage ? mMapImage->GetCachedGeometry().LocalToAbsolute(FVector2D::ZeroVector) : FVector2D::ZeroVector;
}

void UCargoTubeTravelPanel::OnPointerMove(const FVector2D& screen, bool leftDown)
{
	if (!mPointerDown) return;
	if (!leftDown)
	{
		mPointerDown = false;
		return;
	}
	const FVector2D delta = screen - mLastAt;
	mDragTravel += delta.Size();
	if (mDragTravel > 6.f) mDragging = true;
	// The game's map pans itself through its input actions. If, well into a drag, its picture has not moved at all,
	// those actions are not reaching it here: pan it ourselves (the scroll container's translation, in the zoomed space).
	if (!mManualPan && mMapImage && mDragTravel > 30.f)
	{
		const FVector2D moved = mMapImage->GetCachedGeometry().LocalToAbsolute(FVector2D::ZeroVector) - mMapAtDown;
		if (moved.Size() < 2.0)
		{
			mManualPan = true;
			UE_LOG(LogCargoTube, Log, TEXT("Transport UI: the map did not pan under a drag, panning it ourselves"));
		}
		else
		{
			mMapAtDown = FVector2D(TNumericLimits<double>::Max(), 0.0);   // it pans: stop checking during this drag
		}
	}
	if (mManualPan && mMapScrollContainer && mMapZoomContainer)
	{
		const FGeometry& zoomGeo = mMapZoomContainer->GetCachedGeometry();
		const FVector2D local = zoomGeo.AbsoluteToLocal(screen) - zoomGeo.AbsoluteToLocal(mLastAt);
		FWidgetTransform t = mMapScrollContainer->GetRenderTransform();
		t.Translation += local;
		mMapScrollContainer->SetRenderTransform(t);
	}
	mLastAt = screen;
}

void UCargoTubeTravelPanel::OnPointerUp(const FVector2D& screen)
{
	if (!mPointerDown) return;
	mPointerDown = false;
	if (mDragging || FVector2D::Distance(screen, mDownAt) > 6.0) return;
	if (const int32 id = mOverlay ? mOverlay->FindStationAt(screen, 16.f) : 0) Select(id, false);
}

// ------------------------------------------------------------------------------------------------ tick

void UCargoTubeTravelPanel::RefreshScene()
{
	FCargoMapScene& scene = mOverlay->Scene;
	scene.Stations.Reset();
	scene.Route.Reset();
	ACargoTubeStation* origin = mOrigin.Get();
	// Automatic picked: route to where it fetches from right now. Every supplier in use is drawn green.
	const FCargoStationDirEntry* self = OriginEntry();
	const int32 linked = LinkedSupplierId();
	const int32 highlight = mAutoSelected ? (self && self->ActiveSupplierIds.Num() ? self->ActiveSupplierIds[0] : CurrentSupplierId()) : mSelectedId;
	if (origin)
	{
		FCargoMapScene::FStation& s = scene.Stations.AddDefaulted_GetRef();
		s.Id = OriginId();
		s.Name = ShownName(s.Id, origin->GetStationName());
		s.Current = true;
		ToMap(origin->GetActorLocation(), s.Pos);
	}
	for (const FEntry& e : mEntries)
	{
		FCargoMapScene::FStation& s = scene.Stations.AddDefaulted_GetRef();
		s.Id = e.Id;
		s.Name = e.Name;
		s.Pos = e.MapPos;
		s.Selected = highlight != 0 && e.Id == highlight;
		s.Reachable = !(e.RouteKnown && e.RouteCm < 0.f);
		s.Supplier = e.Id == linked || (self && self->ActiveSupplierIds.Contains(e.Id));
		if (mAutoSelected && s.Selected)
		{
			s.Selected = false;   // drawn as a supplier: Automatic is the pick, not this station
			s.Supplier = true;
		}
		if (e.Id == highlight) scene.Route = e.RoutePoints;
	}
	scene.Pods.Reset();
	if (UWorld* world = GetWorld())
		for (TActorIterator<ACargoPod> it(world); it; ++it)
		{
			// Only pods out on the tubes: docked and parked ones sit inside their station's marker anyway.
			const ECargoPodState state = it->GetState();
			if (state != ECargoPodState::ToSupplier && state != ECargoPodState::ToHome && state != ECargoPodState::PassengerRide
				&& state != ECargoPodState::WaitingForDock) continue;
			FCargoMapScene::FPod& pod = scene.Pods.AddDefaulted_GetRef();
			pod.Passenger = it->IsPassengerPod();
			ToMap(it->GetActorLocation(), pod.Pos);
		}
	const double zoom = mMap ? ReadDouble(mMap, TEXT("mCurrentZoom"), 1.0) : 1.0;
	const double maxZoom = mMap ? ReadDouble(mMap, TEXT("mMaxZoom"), 8.0) : 8.0;
	scene.AllLabels = scene.Stations.Num() <= 8 || zoom >= maxZoom * 0.4;
	// Hover: the marker under the cursor.
	scene.Hovered = 0;
	if (FSlateApplication::IsInitialized() && mMapHost && mMapHost->GetCachedGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos()))
		scene.Hovered = mOverlay->FindStationAt(FSlateApplication::Get().GetCursorPos(), 16.f);
}

void UCargoTubeTravelPanel::NativeTick(const FGeometry& geometry, float dt)
{
	Super::NativeTick(geometry, dt);
	if (!mShown) return;
	if (!mOrigin.IsValid()) return;

	ExpirePendingNames();
	if ((mEntriesTimer -= dt) <= 0.f)
	{
		mEntriesTimer = EntriesSeconds;
		RebuildEntries();
	}
	if ((mTubesTimer -= dt) <= 0.f)
	{
		mTubesTimer = TubesSeconds;
		RebuildTubeLines();
	}
	RefreshScene();

	if (mCentreInFrames >= 0 && --mCentreInFrames < 0 && mMap)
	{
		const double minZoom = ReadDouble(mMap, TEXT("mMinZoom"), 1.0);
		const double maxZoom = ReadDouble(mMap, TEXT("mMaxZoom"), 8.0);
		CallWithDouble(mMap, TEXT("ZoomMap"), FMath::Lerp(minZoom, maxZoom, DefaultZoomShare));
		const FEntry* selected = FindEntry(mSelectedId);
		CentreOn(selected ? selected->Location : mOrigin->GetActorLocation());
	}
	if (mMap)
	{
		const double zoom = ReadDouble(mMap, TEXT("mCurrentZoom"), 1.0);
		const double minZoom = ReadDouble(mMap, TEXT("mMinZoom"), 1.0);
		const double maxZoom = ReadDouble(mMap, TEXT("mMaxZoom"), 8.0);
		mZoomText->SetText(FText::FromString(FString::Printf(TEXT("%.1fx"), zoom)));
		if (!mZoomSlider->HasMouseCapture() && maxZoom > minZoom)
		{
			const float v = static_cast<float>((zoom - minZoom) / (maxZoom - minZoom));
			if (FMath::Abs(v - mZoomSlider->GetValue()) > 0.005f) mZoomSlider->SetValue(FMath::Clamp(v, 0.f, 1.f));
		}
	}
	if (mErrorUntil > 0.0 && FPlatformTime::Seconds() > mErrorUntil)
	{
		mErrorUntil = 0.0;
		mError->SetText(FText::GetEmpty());
	}
}

#undef LOCTEXT_NAMESPACE
