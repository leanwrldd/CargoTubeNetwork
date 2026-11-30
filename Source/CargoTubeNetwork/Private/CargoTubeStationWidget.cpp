#include "CargoTubeStationWidget.h"

#include "Blueprint/WidgetTree.h"
#include "CargoPod.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeRemoteCallObject.h"
#include "CargoTubeSound.h"
#include "CargoTubeTravelPanel.h"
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
#include "Components/ScaleBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "FGBlueprintFunctionLibrary.h"
#include "FGInventoryComponent.h"
#include "FGPlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "InputAction.h"
#include "ItemAmount.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Resources/FGItemDescriptor.h"
#include "Blueprint/DragDropOperation.h"
#include "Framework/Application/IInputProcessor.h"
#include "Slate/UMGDragDropOp.h"
#include "FGCharacterPlayer.h"
#include "UI/FGGameUI.h"
#include "EngineUtils.h"

#define LOCTEXT_NAMESPACE "CargoTubeStationWidget"

// The game's own widget Blueprints and UI assets. They are cooked into the base game, not into this mod:
// a mod references them by path and gets the shipped versions (with their full graphs) at runtime.
// Layout, fonts and colours copy BPW_Drone_Port (Buildable/Factory/DroneStation/UI), whose background
// material this window reuses. Scripts/check_station_ui.py checks every path and member name used here.
namespace CargoTubeVanillaUI
{
	// Widget Blueprints.
	const TCHAR* Window = TEXT("/Game/FactoryGame/Interface/UI/Widget_Window_DarkMode.Widget_Window_DarkMode_C");
	const TCHAR* ContentBackground = TEXT("/Game/FactoryGame/Interface/UI/InGame/Widget_Window_ContentBackground_DarkMode.Widget_Window_ContentBackground_DarkMode_C");
	const TCHAR* AltBackground = TEXT("/Game/FactoryGame/Interface/UI/InGame/Widget_Window_AlternateContentBackground_DarkMode.Widget_Window_AlternateContentBackground_DarkMode_C");
	const TCHAR* Label = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/Widget_Label.Widget_Label_C");
	const TCHAR* DarkButton = TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/BPW_DarkButton.BPW_DarkButton_C");
	const TCHAR* StandardButton = TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/Widget_StandardButton.Widget_StandardButton_C");
	const TCHAR* Scrollbox = TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/Widget_Scrollbox.Widget_Scrollbox_C");
	const TCHAR* InputBox = TEXT("/Game/FactoryGame/Interface/UI/Menu/Widget_InputBox.Widget_InputBox_C");
	const TCHAR* Inventory = TEXT("/Game/FactoryGame/Interface/UI/InGame/Widget_Inventory.Widget_Inventory_C");
	/** The fluid orb alone (fill level in the fluid's colour), as used inside the game's fluid storage displays. */
	const TCHAR* FluidTank = TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/BPW_FluidTank.BPW_FluidTank_C");
	const TCHAR* InventorySlot = TEXT("/Game/FactoryGame/Interface/UI/InGame/InventorySlots/Widget_InventorySlot.Widget_InventorySlot_C");
	const TCHAR* StandbyButton = TEXT("/Game/FactoryGame/Buildable/-Shared/Widgets/Widget_StandbyButton.Widget_StandbyButton_C");
	// Assets.
	// The mod's own UI art (Art/UI/build_ui_art.py, imported to Content/UI). Not vanilla: the window used to sit on
	// the Drone Port's background material, which bakes its card boxes and panels into one image.
	const TCHAR* Backdrop = TEXT("/CargoTubeNetwork/UI/T_CTS_Backdrop.T_CTS_Backdrop");
	const TCHAR* CardPiece = TEXT("/CargoTubeNetwork/UI/T_CTS_Card.T_CTS_Card");
	const TCHAR* PanelPiece = TEXT("/CargoTubeNetwork/UI/T_CTS_Panel.T_CTS_Panel");
	const TCHAR* SlotRecessPiece = TEXT("/CargoTubeNetwork/UI/T_CTS_SlotRecess.T_CTS_SlotRecess");
	const TCHAR* DividerPiece = TEXT("/CargoTubeNetwork/UI/T_CTS_Divider.T_CTS_Divider");
	const TCHAR* Font = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");
	const TCHAR* IconEnroute = TEXT("/Game/FactoryGame/Buildable/Factory/DroneStation/UI/TXUI_Drone_Enroute_Icon.TXUI_Drone_Enroute_Icon");
	const TCHAR* IconMax = TEXT("/Game/FactoryGame/Buildable/Factory/DroneStation/UI/TXUI_DroneMaxThroughput.TXUI_DroneMaxThroughput");
	const TCHAR* IconOut = TEXT("/Game/FactoryGame/Buildable/Factory/DroneStation/UI/TXUI_Drone_Output.TXUI_Drone_Output");
	const TCHAR* IconIn = TEXT("/Game/FactoryGame/Buildable/Factory/DroneStation/UI/TXUI_Drone_Input.TXUI_Drone_Input");
	const TCHAR* IconRoundtrip = TEXT("/Game/FactoryGame/Buildable/Factory/DroneStation/UI/TXUI_Drone_Roundtrip_Icon.TXUI_Drone_Roundtrip_Icon");
	const TCHAR* IconStorage = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/TXUI_Storage.TXUI_Storage");
	// Request mode's stock / target: an inbox (items asked for and coming in), not the requested item's icon.
	const TCHAR* IconDemand = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/Inbox_Icon.Inbox_Icon");
	// The mod's own build-menu icons, for the pod count (Request) and the module count (Supply).
	const TCHAR* IconPod = TEXT("/CargoTubeNetwork/Icons/IC_CargoPod_256.IC_CargoPod_256");
	const TCHAR* IconModule = TEXT("/CargoTubeNetwork/Icons/IC_CargoTubeStationModule_256.IC_CargoTubeStationModule_256");
	const TCHAR* IconFluidModule = TEXT("/CargoTubeNetwork/Icons/IC_CargoTubeFluidStationModule_256.IC_CargoTubeFluidStationModule_256");
	const TCHAR* IconPower = TEXT("/Game/FactoryGame/Interface/UI/Assets/BuildMenu/ResIcon_Power.ResIcon_Power");
	const TCHAR* IconSort = TEXT("/Game/FactoryGame/Interface/UI/Assets/Inventory/Icon_Sort.Icon_Sort");
	const TCHAR* StandbyPressed = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/StandbyButtonPressed.StandbyButtonPressed");
	const TCHAR* StandbyUnpressed = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/StandbyButtonUnpressed.StandbyButtonUnpressed");
	const TCHAR* SlotFrame = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/WindowWidget/RectangleBackground_Rounded.RectangleBackground_Rounded");
	const TCHAR* TabIcon = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/default_tab_icon.default_tab_icon");
	const TCHAR* TabButton = TEXT("/Game/FactoryGame/Interface/UI/InGame/-Shared/Widget_SlidingTabs_Button.Widget_SlidingTabs_Button_C");
	const TCHAR* TransportTabIcon = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/Map_Icon.Map_Icon");
	const TCHAR* UseAction = TEXT("/Game/FactoryGame/Inputs/Player/Actions/IA_Use.IA_Use");
}

namespace
{
	/** Inventory units per shown unit: fluid stations count in inventory units (1000 per m3) but show and edit m3. */
	int32 UnitScale(const ACargoTubeStation* station) { return station && station->IsFluidStation() ? 1000 : 1; }

	/** An amount held by `station`: a plain count for a belt station, "12.5 m³" for a fluid station. */
	FText AmountText(const ACargoTubeStation* station, int32 units)
	{
		if (UnitScale(station) == 1) return FText::AsNumber(units);
		FNumberFormattingOptions format;
		format.SetMaximumFractionalDigits(1);
		return FText::Format(NSLOCTEXT("CargoTubeStationWidget", "CubicMetres", "{0} m³"), FText::AsNumber(units / 1000.f, &format));
	}

	constexpr float RefreshSeconds = 0.25f;
	constexpr double PendingSeconds = 3.0;
	constexpr double CloseKeyGraceSeconds = 0.25;
	// BPW_Drone_Port's canvas and its background material.
	constexpr float BodyWidth = 999.f;
	constexpr float BodyHeight = 661.f;

	// Colours read from BPW_Drone_Port (linear): white labels, orange values, dark dividers.
	const FLinearColor White(1.f, 1.f, 1.f);
	const FLinearColor Orange(0.78f, 0.29f, 0.05f);
	const FLinearColor Divider(0.09f, 0.09f, 0.09f);
	const FLinearColor Muted(0.45f, 0.45f, 0.45f);

	UClass* LoadVanilla(const TCHAR* path)
	{
		UClass* cls = LoadClass<UUserWidget>(nullptr, path);
		if (!cls) UE_LOG(LogCargoTube, Warning, TEXT("Station UI: vanilla widget %s did not load, using a plain fallback"), path);
		return cls;
	}

	template <typename T>
	T* LoadAsset(const TCHAR* path)
	{
		T* asset = LoadObject<T>(nullptr, path);
		if (!asset) UE_LOG(LogCargoTube, Warning, TEXT("Station UI: vanilla asset %s did not load"), path);
		return asset;
	}

	void Missing(const UObject* obj, const TCHAR* what, FName name)
	{
		UE_LOG(LogCargoTube, Warning, TEXT("Station UI: %s has no %s '%s'"), obj ? *obj->GetClass()->GetName() : TEXT("null"), what, *name.ToString());
	}

	template <typename TProp>
	TProp* FindProp(UObject* obj, FName name)
	{
		TProp* prop = obj ? FindFProperty<TProp>(obj->GetClass(), name) : nullptr;
		if (!prop) Missing(obj, TEXT("property"), name);
		return prop;
	}

	bool SetText(UObject* obj, FName name, const FText& value)
	{
		FTextProperty* prop = FindProp<FTextProperty>(obj, name);
		if (prop) prop->SetPropertyValue_InContainer(obj, value);
		return prop != nullptr;
	}

	bool SetBool(UObject* obj, FName name, bool value)
	{
		FBoolProperty* prop = FindProp<FBoolProperty>(obj, name);
		if (prop) prop->SetPropertyValue_InContainer(obj, value);
		return prop != nullptr;
	}

	bool SetObject(UObject* obj, FName name, UObject* value)
	{
		FObjectPropertyBase* prop = FindProp<FObjectPropertyBase>(obj, name);
		if (prop) prop->SetObjectPropertyValue_InContainer(obj, value);
		return prop != nullptr;
	}

	void SetInt(UObject* obj, FName name, int32 value)
	{
		if (FIntProperty* prop = FindProp<FIntProperty>(obj, name)) prop->SetPropertyValue_InContainer(obj, value);
	}

	/** A named widget inside a vanilla widget's tree (exists once it is initialized, variable or not). */
	UWidget* Inner(const UUserWidget* widget, FName name)
	{
		UWidget* found = widget ? widget->GetWidgetFromName(name) : nullptr;
		if (!found) Missing(widget, TEXT("inner widget"), name);
		return found;
	}

	/** Calls obj.name(...) whose first input parameter of type TProp gets value. Other parameters stay default. */
	template <typename TProp, typename TValue>
	bool CallWith(UObject* obj, FName name, const TValue& value)
	{
		UFunction* fn = obj ? obj->FindFunction(name) : nullptr;
		if (!fn)
		{
			Missing(obj, TEXT("function"), name);
			return false;
		}
		uint8* params = static_cast<uint8*>(FMemory_Alloca_Aligned(FMath::Max<int32>(fn->ParmsSize, 1), fn->GetMinAlignment()));
		FMemory::Memzero(params, fn->ParmsSize);
		TProp* first = nullptr;
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			it->InitializeValue_InContainer(params);
			if (!first && !it->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm)) first = CastField<TProp>(*it);
		}
		if (first) first->SetPropertyValue_InContainer(params, value);
		else UE_LOG(LogCargoTube, Warning, TEXT("Station UI: %s.%s has an unexpected signature"), *obj->GetClass()->GetName(), *name.ToString());
		if (first) obj->ProcessEvent(fn, params);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
			it->DestroyValue_InContainer(params);
		return first != nullptr;
	}

	/** Calls obj.name() or obj.name(objectArg) (the first object parameter gets objectArg). */
	/** Calls a Blueprint function whose parameters are numbers, matched by name (float or double; unknown = the
	 *  NAME_None entry if given, else 0). */
	bool CallWithNumbers(UObject* obj, FName name, const TMap<FName, double>& args)
	{
		UFunction* fn = obj ? obj->FindFunction(name) : nullptr;
		if (!fn)
		{
			Missing(obj, TEXT("function"), name);
			return false;
		}
		uint8* params = static_cast<uint8*>(FMemory_Alloca_Aligned(FMath::Max<int32>(fn->ParmsSize, 1), fn->GetMinAlignment()));
		FMemory::Memzero(params, fn->ParmsSize);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			it->InitializeValue_InContainer(params);
			const double* value = args.Find(it->GetFName());
			if (!value) value = args.Find(NAME_None);   // NAME_None: any number parameter not named
			if (!value || it->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm)) continue;
			if (FDoubleProperty* d = CastField<FDoubleProperty>(*it)) d->SetPropertyValue_InContainer(params, *value);
			else if (FFloatProperty* f = CastField<FFloatProperty>(*it)) f->SetPropertyValue_InContainer(params, static_cast<float>(*value));
			else if (FIntProperty* i = CastField<FIntProperty>(*it)) i->SetPropertyValue_InContainer(params, FMath::RoundToInt(*value));
		}
		obj->ProcessEvent(fn, params);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
			it->DestroyValue_InContainer(params);
		return true;
	}

	/** "Name(Type A, Type B)" of a function, for the log. */
	FString Signature(UObject* obj, FName name)
	{
		UFunction* fn = obj ? obj->FindFunction(name) : nullptr;
		if (!fn) return FString::Printf(TEXT("%s: missing"), *name.ToString());
		TArray<FString> parts;
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
			parts.Add(FString::Printf(TEXT("%s %s"), *it->GetCPPType(), *it->GetName()));
		return FString::Printf(TEXT("%s(%s)"), *name.ToString(), *FString::Join(parts, TEXT(", ")));
	}

	bool CallWithObject(UObject* obj, FName name, UObject* objectArg)
	{
		UFunction* fn = obj ? obj->FindFunction(name) : nullptr;
		if (!fn)
		{
			Missing(obj, TEXT("function"), name);
			return false;
		}
		uint8* params = static_cast<uint8*>(FMemory_Alloca_Aligned(FMath::Max<int32>(fn->ParmsSize, 1), fn->GetMinAlignment()));
		FMemory::Memzero(params, fn->ParmsSize);
		bool set = false;
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			it->InitializeValue_InContainer(params);
			FObjectPropertyBase* o = CastField<FObjectPropertyBase>(*it);
			if (!set && o && !it->HasAnyPropertyFlags(CPF_ReturnParm | CPF_OutParm) && objectArg && objectArg->IsA(o->PropertyClass))
			{
				o->SetObjectPropertyValue_InContainer(params, objectArg);
				set = true;
			}
		}
		obj->ProcessEvent(fn, params);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
			it->DestroyValue_InContainer(params);
		return true;
	}

	/** Calls a Blueprint function and returns its first bool output parameter (false if missing). */
	bool CallReadOutBool(UObject* obj, FName name)
	{
		UFunction* fn = obj ? obj->FindFunction(name) : nullptr;
		if (!fn) return false;
		uint8* params = static_cast<uint8*>(FMemory_Alloca_Aligned(FMath::Max<int32>(fn->ParmsSize, 1), fn->GetMinAlignment()));
		FMemory::Memzero(params, fn->ParmsSize);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it) it->InitializeValue_InContainer(params);
		obj->ProcessEvent(fn, params);
		bool result = false;
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			if (const FBoolProperty* b = CastField<FBoolProperty>(*it); b && it->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm))
			{
				result = b->GetPropertyValue_InContainer(params);
				break;
			}
		}
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it) it->DestroyValue_InContainer(params);
		return result;
	}

	/** Adds a listener to a Blueprint event dispatcher (multicast delegate property) on obj. */
	bool BindDispatcher(UObject* obj, FName dispatcher, UObject* listener, FName function)
	{
		FMulticastDelegateProperty* prop = FindProp<FMulticastDelegateProperty>(obj, dispatcher);
		if (!prop) return false;
		// Our listeners take no parameters; that is safe for any dispatcher signature (extra values are dropped).
		FScriptDelegate delegate;
		delegate.BindUFunction(listener, function);
		prop->AddDelegate(MoveTemp(delegate), obj);
		return true;
	}

	/**
	 * Wires a vanilla button widget to an action through its inner UMG button (native OnClicked, fires
	 * regardless of the Blueprint graph), else through its OnClicked dispatcher.
	 */
	void BindClick(UUserWidget* widget, FName innerButton, UCargoTubeUIAction* action)
	{
		if (UButton* inner = Cast<UButton>(Inner(widget, innerButton)))
		{
			inner->OnClicked.AddDynamic(action, &UCargoTubeUIAction::Fire);
			return;
		}
		BindDispatcher(widget, TEXT("OnClicked"), action, GET_FUNCTION_NAME_CHECKED(UCargoTubeUIAction, Fire));
	}

	/**
	 * Sets Widget_Window_DarkMode's header tabs (mTabs is an array of the Blueprint struct ImageAndText: a Text and a
	 * Texture), so the header draws as the game's tab bar, like the train menu's "Train Station | Timetable". Clicks come
	 * back through its OnTabButtonClicked(int32 ButtonIndex).
	 */
	void SetWindowTabs(UUserWidget* window, const TArray<TPair<FText, UTexture2D*>>& entries)
	{
		FArrayProperty* tabs = FindProp<FArrayProperty>(window, TEXT("mTabs"));
		FStructProperty* inner = tabs ? CastField<FStructProperty>(tabs->Inner) : nullptr;
		if (!inner) return;
		FScriptArrayHelper helper(tabs, tabs->ContainerPtrToValuePtr<void>(window));
		helper.EmptyValues();
		for (const TPair<FText, UTexture2D*>& entry : entries)
		{
			uint8* element = helper.GetRawPtr(helper.AddValue());
			for (TFieldIterator<FProperty> it(inner->Struct); it; ++it)
			{
				if (FTextProperty* t = CastField<FTextProperty>(*it)) t->SetPropertyValue_InContainer(element, entry.Key);
				else if (FObjectPropertyBase* o = CastField<FObjectPropertyBase>(*it); o && entry.Value && entry.Value->IsA(o->PropertyClass))
					o->SetObjectPropertyValue_InContainer(element, entry.Value);
			}
		}
	}

	/** True when `dispatcher` on `obj` broadcasts exactly one int32 (safe to bind a UFUNCTION(int32) to it). */
	bool DispatcherTakesOneInt(UObject* obj, FName dispatcher)
	{
		FMulticastDelegateProperty* prop = FindProp<FMulticastDelegateProperty>(obj, dispatcher);
		const UFunction* sig = prop ? prop->SignatureFunction.Get() : nullptr;
		if (!sig) return false;
		int32 count = 0;
		bool ints = true;
		for (TFieldIterator<FProperty> it(sig); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			++count;
			ints &= CastField<FIntProperty>(*it) != nullptr;
		}
		return count == 1 && ints;
	}

	/** Calls a Blueprint function and returns its first int output parameter (`fallback` if missing). */
	int32 CallReadOutInt(UObject* obj, FName name, int32 fallback)
	{
		UFunction* fn = obj ? obj->FindFunction(name) : nullptr;
		if (!fn) return fallback;
		uint8* params = static_cast<uint8*>(FMemory_Alloca_Aligned(FMath::Max<int32>(fn->ParmsSize, 1), fn->GetMinAlignment()));
		FMemory::Memzero(params, fn->ParmsSize);
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it) it->InitializeValue_InContainer(params);
		obj->ProcessEvent(fn, params);
		int32 result = fallback;
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
		{
			if (const FIntProperty* i = CastField<FIntProperty>(*it); i && it->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm))
			{
				result = i->GetPropertyValue_InContainer(params);
				break;
			}
		}
		for (TFieldIterator<FProperty> it(fn); it && it->HasAnyPropertyFlags(CPF_Parm); ++it) it->DestroyValue_InContainer(params);
		return result;
	}

	FText PodStateText(ECargoPodState state, int32 cargo, TSubclassOf<UFGItemDescriptor> item, float speedKmh)
	{
		const FText itemName = item ? UFGItemDescriptor::GetItemName(item) : LOCTEXT("Items", "items");
		const FText speed = FText::Format(LOCTEXT("Kmh", "{0} km/h"), FText::AsNumber(FMath::RoundToInt(speedKmh)));
		switch (state)
		{
		case ECargoPodState::IdleAtHome: return LOCTEXT("PodIdle", "Docked here, idle");
		case ECargoPodState::ToSupplier: return FText::Format(LOCTEXT("PodToSupplier", "To a supply station, {0}"), speed);
		case ECargoPodState::Loading: return LOCTEXT("PodLoading", "At a supply station: loading (waits for its power), then resting in the dock");
		case ECargoPodState::ToHome: return FText::Format(LOCTEXT("PodToHome", "Returning, {2}: {0} {1}"), cargo, itemName, speed);
		case ECargoPodState::Unloading: return LOCTEXT("PodUnloading", "Docked here, waiting for power to unload");
		case ECargoPodState::Docking: return LOCTEXT("PodDocking", "Docking");
		case ECargoPodState::Undocking: return LOCTEXT("PodUndocking", "Undocking");
		case ECargoPodState::WaitingForDock: return LOCTEXT("PodWaiting", "Waiting for a free dock");
		case ECargoPodState::Parking: return LOCTEXT("PodParking", "Lifting up to its bay");
		case ECargoPodState::Unparking: return LOCTEXT("PodUnparking", "Lifting down to the hatch");
		}
		return FText::GetEmpty();
	}

	FText PortText(ECargoPortState port, ECargoStationMode mode)
	{
		switch (port)
		{
		case ECargoPortState::BeltIn:
			return mode == ECargoStationMode::Supply ? LOCTEXT("PortInOk", "Belt flows into the station")
				: LOCTEXT("PortInIdle", "Belt flows in: used only in Supply mode");
		case ECargoPortState::BeltOut:
			return mode == ECargoStationMode::Request ? LOCTEXT("PortOutOk", "Belt flows out of the station")
				: LOCTEXT("PortOutIdle", "Belt flows out: used only in Request mode");
		case ECargoPortState::Both: return LOCTEXT("PortBoth", "Belts in and out: the mode picks which one runs");
		default: return LOCTEXT("PortNone", "No belt on the port");
		}
	}
}

/**
 * Sees every double click and every mouse release during a drag before any widget does. Vanilla inventory slots
 * consume those events and pass them to Widget_UseableBase's graph, which this native window does not have, so
 * the window handles them here: double click = move all of that item, drag released over the other grid = move.
 */
class FCargoTubeStationInput : public IInputProcessor
{
public:
	explicit FCargoTubeStationInput(UCargoTubeStationWidget* owner) : Owner(owner) {}
	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& app, const FPointerEvent& e) override
	{
		if (UCargoTubeStationWidget* w = Owner.Get(); w && e.GetEffectingButton() == EKeys::LeftMouseButton) w->OnGlobalDoubleClick(e.GetScreenSpacePosition());
		return false;   // never swallow: vanilla still gets the click
	}
	virtual bool HandleMouseButtonUpEvent(FSlateApplication& app, const FPointerEvent& e) override
	{
		if (UCargoTubeStationWidget* w = Owner.Get())
		{
			if (app.IsDragDropping()) w->OnGlobalDragRelease(e.GetScreenSpacePosition(), app.GetDragDroppingContent());
			if (e.GetEffectingButton() == EKeys::LeftMouseButton) w->OnGlobalPointerUp(e.GetScreenSpacePosition());
		}
		return false;
	}
	virtual bool HandleMouseButtonDownEvent(FSlateApplication& app, const FPointerEvent& e) override
	{
		if (UCargoTubeStationWidget* w = Owner.Get(); w && e.GetEffectingButton() == EKeys::LeftMouseButton) w->OnGlobalPointerDown(e.GetScreenSpacePosition());
		return false;
	}
	virtual bool HandleMouseMoveEvent(FSlateApplication& app, const FPointerEvent& e) override
	{
		if (UCargoTubeStationWidget* w = Owner.Get()) w->OnGlobalPointerMove(e.GetScreenSpacePosition(), e.IsMouseButtonDown(EKeys::LeftMouseButton));
		return false;
	}
	virtual const TCHAR* GetDebugName() const override { return TEXT("CargoTubeStationInput"); }
	TWeakObjectPtr<UCargoTubeStationWidget> Owner;
};

void UCargoTubeUIAction::Fire()
{
	if (UCargoTubeStationWidget* owner = Owner.Get()) owner->HandleAction(*this);
}

UCargoTubeStationWidget::UCargoTubeStationWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Same input settings as the game's storage container window (Widget_Storage's defaults).
	mUseKeyboard = true;
	mUseMouse = true;
	mMouseLockMode = EMouseLockMode::DoNotLock;
	mHideCursorDuringCapture = false;
	mUseGamepadCursor = false;
	mRestoreFocusWhenLost = true;
	mDisablePlayerActions = true;
	mDisableBuildGunActions = true;
	mFlushMouseKeysOnOpen = false;
	mSupportsStacking = false;
	mDesiredHorizontalAlignment = HAlign_Center;
	mDesiredVerticalAlignment = VAlign_Center;
	SetIsFocusable(true);
}

TSharedRef<SWidget> UCargoTubeStationWidget::RebuildWidget()
{
	if (WidgetTree && !mBuilt) BuildTree();
	return Super::RebuildWidget();
}

void UCargoTubeStationWidget::AfterConstruct(TFunction<void()> fn)
{
	if (mConstructed) fn();
	else mAfterConstruct.Add(MoveTemp(fn));
}

// ------------------------------------------------------------------------------------------------ builders

UWidget* UCargoTubeStationWidget::Place(UWidget* widget, float left, float top, float width, float height, FVector2D anchor,
	FVector2D alignment, bool autoSize, int32 z)
{
	UCanvasPanelSlot* s = mCanvas->AddChildToCanvas(widget);
	s->SetAnchors(FAnchors(anchor.X, anchor.Y));
	s->SetAlignment(alignment);
	s->SetOffsets(FMargin(left, top, width, height));
	s->SetAutoSize(autoSize);
	s->SetZOrder(z);
	return widget;
}

UTextBlock* UCargoTubeStationWidget::MakeText(const FText& text, float size, const FLinearColor& color, FName typeface)
{
	UTextBlock* t = WidgetTree->ConstructWidget<UTextBlock>();
	FSlateFontInfo font = mFont;
	font.Size = size;
	if (font.FontObject) font.TypefaceFontName = typeface;
	t->SetFont(font);
	t->SetColorAndOpacity(FSlateColor(color));
	t->SetText(text);
	return t;
}

UImage* UCargoTubeStationWidget::MakeIcon(const TCHAR* texturePath, float size)
{
	UImage* image = WidgetTree->ConstructWidget<UImage>();
	// Never at the texture's own size (the drone port icons are 64-128 px textures drawn at 30-80 px).
	if (UTexture2D* texture = texturePath ? LoadAsset<UTexture2D>(texturePath) : nullptr) image->SetBrushFromTexture(texture, false);
	if (size <= 0.f) size = 32.f;
	image->SetDesiredSizeOverride(FVector2D(size, size));
	return image;
}

UImage* UCargoTubeStationWidget::MakeDivider()
{
	UImage* image = WidgetTree->ConstructWidget<UImage>();
	FSlateBrush brush;
	brush.TintColor = FSlateColor(Divider);
	image->SetBrush(brush);
	return image;
}

UTextBlock* UCargoTubeStationWidget::AddIconValue(const TCHAR* texturePath, float left, float top, float iconSize, float wrapAt, UImage** outIcon)
{
	// BPW_Drone_Port's icon + orange value pairs: a vertical box centred on (left, top), auto size,
	// icon sizes and text wrapping as in its LastFuelBox / FuelPerTripVBox / RoundtripVbox.
	UVerticalBox* box = WidgetTree->ConstructWidget<UVerticalBox>();
	UImage* icon = MakeIcon(texturePath, iconSize);
	box->AddChildToVerticalBox(icon)->SetHorizontalAlignment(HAlign_Center);
	if (outIcon) *outIcon = icon;
	UTextBlock* value = MakeText(FText::GetEmpty(), 10.f, Orange);
	value->SetJustification(ETextJustify::Center);
	UWidget* valueWidget = value;
	if (wrapAt > 0.f)
	{
		// Wraps, but at most two lines: the next row of values sits at a fixed offset below, so a third line
		// ("Alclad / Aluminum / Sheet") ran into it. MultilineEllipsis drops a partly clipped line and puts the
		// ellipsis on the line above (full text in the tooltip).
		value->SetWrapTextAt(wrapAt);
		value->SetTextOverflowPolicy(ETextOverflowPolicy::MultilineEllipsis);
		USizeBox* bounds = WidgetTree->ConstructWidget<USizeBox>();
		bounds->SetMaxDesiredWidth(wrapAt);
		bounds->SetMaxDesiredHeight(32.f);   // two lines of 10 pt
		bounds->SetContent(value);
		bounds->SetClipping(EWidgetClipping::ClipToBounds);
		valueWidget = bounds;
	}
	else
	{
		// One line, cut with an ellipsis inside the column's width (full text in the tooltip, see SetValue).
		value->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		USizeBox* width = WidgetTree->ConstructWidget<USizeBox>();
		width->SetWidthOverride(124.f);
		width->SetContent(value);
		width->SetClipping(EWidgetClipping::ClipToBounds);
		valueWidget = width;
	}
	UVerticalBoxSlot* valueSlot = box->AddChildToVerticalBox(valueWidget);
	valueSlot->SetPadding(FMargin(0.f, 2.f, 0.f, 0.f));
	valueSlot->SetHorizontalAlignment(HAlign_Center);
	Place(box, left, top, 100.f, 30.f, FVector2D::ZeroVector, FVector2D(0.5f, 0.f), true);
	return value;
}

UCargoTubeStationWidget::FCard UCargoTubeStationWidget::AddCard(const TCHAR* texturePath, float iconLeft, float iconTop, float textLeft,
	float textTop, float textWidth, const FText& title)
{
	// The info cards are drawn by the background material; we add the icon and a white title over an orange value.
	// MaxTransferIcon / DroneInputIcon: a 30 x 30 slot at the card's left; the text starts at textLeft, clear of it.
	FCard card;
	card.Icon = MakeIcon(texturePath, 30.f);
	Place(card.Icon, iconLeft, iconTop, 30.f, 30.f);
	UVerticalBox* box = WidgetTree->ConstructWidget<UVerticalBox>();
	card.Box = box;
	card.Title = MakeText(title, 10.f, White);
	card.Value = MakeText(FText::GetEmpty(), 10.f, Orange);
	// One line, cut with an ellipsis (the full text is the tooltip): long item names must not run into the
	// field below the cards.
	card.Value->SetAutoWrapText(false);
	card.Value->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	card.Title->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	box->AddChildToVerticalBox(card.Title);
	box->AddChildToVerticalBox(card.Value);
	box->SetClipping(EWidgetClipping::ClipToBounds);
	Place(box, textLeft, textTop, textWidth, 36.f);
	return card;
}

UWidget* UCargoTubeStationWidget::MakeLabel(const FText& text, UUserWidget** outVanilla)
{
	if (UClass* cls = LoadVanilla(CargoTubeVanillaUI::Label))
	{
		UUserWidget* label = WidgetTree->ConstructWidget<UUserWidget>(cls);
		SetText(label, TEXT("mLabelText"), text);
		AfterConstruct([label, text] { CallWith<FTextProperty>(label, TEXT("SetLabelText"), text); });
		if (outVanilla) *outVanilla = label;
		return label;
	}
	return MakeText(text, 9.f, White, TEXT("SemiBold"));
}

UUserWidget* UCargoTubeStationWidget::MakeScrollbox(UWidget* content)
{
	if (UClass* cls = LoadVanilla(CargoTubeVanillaUI::Scrollbox))
	{
		UUserWidget* scroll = WidgetTree->ConstructWidget<UUserWidget>(cls);
		scroll->SetContentForSlot(TEXT("mScrollableContent"), content);
		return scroll;
	}
	return nullptr;
}

UWidget* UCargoTubeStationWidget::MakeAltBackground()
{
	if (UClass* cls = LoadVanilla(CargoTubeVanillaUI::AltBackground)) return WidgetTree->ConstructWidget<UUserWidget>(cls);
	return MakeDivider();
}

UCargoTubeUIAction* UCargoTubeStationWidget::MakeAction(ECargoUIAction action, int32 value, TSubclassOf<UFGItemDescriptor> item)
{
	UCargoTubeUIAction* a = NewObject<UCargoTubeUIAction>(this);
	a->Owner = this;
	a->Action = action;
	a->Value = value;
	a->Item = item;
	mActions.Add(a);
	return a;
}

UWidget* UCargoTubeStationWidget::MakeModeButton(const FText& text, ECargoStationMode mode)
{
	UCargoTubeUIAction* action = MakeAction(ECargoUIAction::Mode, static_cast<int32>(mode));
	if (UClass* cls = LoadVanilla(CargoTubeVanillaUI::DarkButton))
	{
		UUserWidget* button = WidgetTree->ConstructWidget<UUserWidget>(cls);
		SetText(button, TEXT("mText"), text);
		AfterConstruct([button, text] { CallWith<FTextProperty>(button, TEXT("SetText"), text); });
		BindClick(button, TEXT("mButton"), action);
		return button;
	}
	return MakeStandardButton(text, action);
}

UWidget* UCargoTubeStationWidget::MakeStandardButton(const FText& text, UCargoTubeUIAction* action, const TCHAR* iconPath)
{
	if (UClass* cls = LoadVanilla(CargoTubeVanillaUI::StandardButton))
	{
		UUserWidget* button = WidgetTree->ConstructWidget<UUserWidget>(cls);
		SetText(button, TEXT("mText"), text);
		if (iconPath)
		{
			// Same icon brush the vanilla Sort buttons carry (mIconBrush), else no icon.
			if (FStructProperty* brushProp = FindProp<FStructProperty>(button, TEXT("mIconBrush")); brushProp && brushProp->Struct == FSlateBrush::StaticStruct())
				brushProp->ContainerPtrToValuePtr<FSlateBrush>(button)->SetResourceObject(LoadAsset<UTexture2D>(iconPath));
		}
		else
		{
			SetBool(button, TEXT("mHideIcon"), true);
		}
		AfterConstruct([button, text] { CallWith<FTextProperty>(button, TEXT("SetText"), text); });
		BindClick(button, TEXT("mButton"), action);
		return button;
	}
	UButton* button = WidgetTree->ConstructWidget<UButton>();
	button->SetContent(MakeText(text, 10.f, FLinearColor::Black));
	button->OnClicked.AddDynamic(action, &UCargoTubeUIAction::Fire);
	return button;
}

UWidget* UCargoTubeStationWidget::MakeItemRow(TSubclassOf<UFGItemDescriptor> item, UTextBlock*& outName)
{
	// A compact list row in the window's own style: transparent button, 32 px icon, white 10 pt name
	// (orange when selected), faint highlight on hover.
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
	style.SetNormalPadding(FMargin(4.f, 2.f));
	style.SetPressedPadding(FMargin(4.f, 2.f));
	button->SetStyle(style);
	UHorizontalBox* box = WidgetTree->ConstructWidget<UHorizontalBox>();
	box->AddChildToHorizontalBox(MakeIcon(nullptr, 32.f))->SetPadding(FMargin(0.f, 0.f, 8.f, 0.f));
	if (UImage* icon = Cast<UImage>(box->GetChildAt(0))) icon->SetBrushFromTexture(UFGItemDescriptor::GetSmallIcon(item), false);
	outName = MakeText(UFGItemDescriptor::GetItemName(item), 10.f, White);
	box->AddChildToHorizontalBox(outName)->SetVerticalAlignment(VAlign_Center);
	// UButton centres its content by default, which shifted each row by its name length.
	if (UButtonSlot* content = Cast<UButtonSlot>(button->SetContent(box))) content->SetHorizontalAlignment(HAlign_Left);
	button->OnClicked.AddDynamic(MakeAction(ECargoUIAction::Item, 0, item), &UCargoTubeUIAction::Fire);
	return button;
}

void UCargoTubeStationWidget::SetSelected(UWidget* button, bool selected)
{
	if (!button) return;
	if (UButton* plain = Cast<UButton>(button))
	{
		plain->SetBackgroundColor(selected ? Orange : FLinearColor::White);
		return;
	}
	if (button->FindFunction(TEXT("SetIsSelected"))) CallWith<FBoolProperty>(button, TEXT("SetIsSelected"), selected);   // BPW_DarkButton LED
}

UWidget* UCargoTubeStationWidget::MakeSupplierRow(ACargoTubeStation* supplier, UTextBlock*& outName, UTextBlock*& outDetail)
{
	// Same row style as MakeItemRow; two lines instead of an icon (stations have no item icon).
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
	style.SetNormalPadding(FMargin(6.f, 4.f));
	style.SetPressedPadding(FMargin(6.f, 4.f));
	button->SetStyle(style);
	UVerticalBox* box = WidgetTree->ConstructWidget<UVerticalBox>();
	outName = MakeText(supplier ? FText::FromString(supplier->GetStationName()) : LOCTEXT("SupplierAuto", "Automatic"), 10.f, White);
	outName->SetClipping(EWidgetClipping::ClipToBounds);
	box->AddChildToVerticalBox(outName);
	outDetail = MakeText(supplier ? FText::GetEmpty() : LOCTEXT("SupplierAutoDetail", "Nearest supply station holding the item"), 9.f, Muted);
	outDetail->SetClipping(EWidgetClipping::ClipToBounds);
	box->AddChildToVerticalBox(outDetail);
	if (UButtonSlot* content = Cast<UButtonSlot>(button->SetContent(box))) content->SetHorizontalAlignment(HAlign_Left);
	UCargoTubeUIAction* action = MakeAction(ECargoUIAction::Supplier, 0);
	action->Station = supplier;
	button->OnClicked.AddDynamic(action, &UCargoTubeUIAction::Fire);
	return button;
}

UImage* UCargoTubeStationWidget::MakeArtPiece(const TCHAR* texturePath, float margin)
{
	UImage* image = WidgetTree->ConstructWidget<UImage>();
	image->SetVisibility(ESlateVisibility::HitTestInvisible);
	UTexture2D* texture = LoadAsset<UTexture2D>(texturePath);
	if (!texture)
	{
		image->SetColorAndOpacity(FLinearColor(0.f, 0.f, 0.f, 0.25f));   // plain dark box if the art is missing
		return image;
	}
	FSlateBrush brush;
	brush.SetResourceObject(texture);
	brush.ImageSize = FVector2D(texture->GetSizeX(), texture->GetSizeY());
	brush.DrawAs = margin > 0.f ? ESlateBrushDrawType::Box : ESlateBrushDrawType::Image;
	brush.Margin = FMargin(margin);
	image->SetBrush(brush);
	return image;
}

void UCargoTubeStationWidget::ApplyPanelLayout(bool tall)
{
	if (mPanelLayoutApplied && tall == mPanelsTall) return;
	mPanelLayoutApplied = true;
	mPanelsTall = tall;
	// Panels run from `top` to y = 480. Normal: below two card rows (Request, Off). Tall: below one (Supply).
	const float top = tall ? 178.f : 232.f;
	const float bottom = 480.f;
	const float h = bottom - top;
	auto move = [](UWidget* w, float left, float y, float width = -1.f, float height = -1.f)
	{
		UCanvasPanelSlot* slot = w ? Cast<UCanvasPanelSlot>(w->Slot) : nullptr;
		if (!slot) return;
		slot->SetPosition(FVector2D(left, y));
		if (width > 0.f) slot->SetSize(FVector2D(width, height));
	};
	move(mInventoryPanelBg, 324.f, top, 312.f, h);
	move(mListPanelBg, 652.f, top, 320.f, h);
	move(mPanelDivider, 642.f, top + 2.f, 4.f, h - 4.f);
	move(mInventoryLabel, 338.f, top + 8.f);
	move(mInventoryPanel, 336.f, top + 30.f, 292.f, h - 40.f);
	move(mFluidModulePanel, 336.f, top + 30.f, 292.f, h - 40.f);
	FitFluidOrb(FVector2D(292.f, h - 40.f));
	move(mSearchField, 656.f, top + 4.f, 312.f, 26.f);   // the list panel's width less a 4 px inset each side
	move(mServedLabel, 666.f, top + 8.f);
	move(mItemScroll, 664.f, top + 34.f, 296.f, h - 44.f);
}

UWidget* UCargoTubeStationWidget::MakeInfoRow(UTextBlock*& outName, UTextBlock*& outDetail)
{
	UVerticalBox* box = WidgetTree->ConstructWidget<UVerticalBox>();
	outName = MakeText(FText::GetEmpty(), 10.f, White);
	outName->SetClipping(EWidgetClipping::ClipToBounds);
	box->AddChildToVerticalBox(outName)->SetPadding(FMargin(6.f, 4.f, 6.f, 0.f));
	outDetail = MakeText(FText::GetEmpty(), 9.f, Muted);
	outDetail->SetClipping(EWidgetClipping::ClipToBounds);
	box->AddChildToVerticalBox(outDetail)->SetPadding(FMargin(6.f, 0.f, 6.f, 4.f));
	return box;
}

// Only when the text changed: UWidget::SetToolTipText rebuilds the Slate tooltip, so calling it on every
// Refresh made an open tooltip flash each tick.
static void SetTip(UWidget* widget, const FText& text)
{
	if (widget && !widget->GetToolTipText().EqualTo(text)) widget->SetToolTipText(text);
}

void UCargoTubeStationWidget::SetButtonText(UWidget* button, const FText& text)
{
	if (!button) return;
	if (UButton* plain = Cast<UButton>(button))
	{
		if (UTextBlock* t = Cast<UTextBlock>(plain->GetContent())) t->SetText(text);
	}
	else
	{
		CallWith<FTextProperty>(button, TEXT("SetText"), text);
	}
	SetTip(button, text);
}

// ------------------------------------------------------------------------------------------------ layout

void UCargoTubeStationWidget::BuildTree()
{
	mBuilt = true;
	if (UObject* font = LoadAsset<UObject>(CargoTubeVanillaUI::Font)) mFont = FSlateFontInfo(font, 10.f, TEXT("Regular"));
	else mFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);

	// Body: BPW_Drone_Port's canvas size, on the mod's own backdrop (status column, brushed main area, tray).
	// Cards, panels and the slot recess are separate pieces placed by the Build* functions.
	USizeBox* size = WidgetTree->ConstructWidget<USizeBox>();
	size->SetWidthOverride(BodyWidth);
	size->SetHeightOverride(BodyHeight);
	mCanvas = WidgetTree->ConstructWidget<UCanvasPanel>();
	// Two tabs share the body: the station (mCanvas) and pioneer transport (mTravel), one of them visible.
	UOverlay* body = WidgetTree->ConstructWidget<UOverlay>();
	size->SetContent(body);
	mTravel = WidgetTree->ConstructWidget<UCargoTubeTravelPanel>();
	for (UWidget* page : {static_cast<UWidget*>(mCanvas.Get()), static_cast<UWidget*>(mTravel.Get())})
	{
		UOverlaySlot* pageSlot = body->AddChildToOverlay(page);
		pageSlot->SetHorizontalAlignment(HAlign_Fill);
		pageSlot->SetVerticalAlignment(VAlign_Fill);
	}
	mTravel->SetVisibility(ESlateVisibility::Collapsed);
	if (UTexture2D* bg = LoadAsset<UTexture2D>(CargoTubeVanillaUI::Backdrop))
	{
		UImage* image = WidgetTree->ConstructWidget<UImage>();
		image->SetBrushFromTexture(bg, false);
		Place(image, 0.f, 0.f, BodyWidth, BodyHeight);
	}
	else if (UClass* bgClass = LoadVanilla(CargoTubeVanillaUI::ContentBackground))
	{
		Place(WidgetTree->ConstructWidget<UUserWidget>(bgClass), 0.f, 0.f, BodyWidth, BodyHeight);
	}

	BuildLeftColumn();
	BuildRightArea();
	BuildTray();

	// Window frame: tab header with the building name, close button.
	const FText title = LOCTEXT("Title", "Cargo Tube Station");
	if (UClass* windowClass = LoadVanilla(CargoTubeVanillaUI::Window))
	{
		mWindow = WidgetTree->ConstructWidget<UUserWidget>(windowClass);
		// The player inventory panel beside the window, like a storage container (Widget_Storage's instance
		// settings). Moves between the two grids go through our RCO (see BindPlayerInventory).
		SetBool(mWindow, TEXT("mCanShowInventory"), true);
		SetBool(mWindow, TEXT("mCreateInventoryAddonOnConstruction"), true);
		SetWindowTabs(mWindow, {
			{title, LoadAsset<UTexture2D>(CargoTubeVanillaUI::TabIcon)},
			{LOCTEXT("TransportTab", "Pioneer Transport"), LoadAsset<UTexture2D>(CargoTubeVanillaUI::TransportTabIcon)},
		});
		BindDispatcher(mWindow, TEXT("OnClose"), this, GET_FUNCTION_NAME_CHECKED(UCargoTubeStationWidget, CloseWindow));
		if (DispatcherTakesOneInt(mWindow, TEXT("OnTabButtonClicked")))
			BindDispatcher(mWindow, TEXT("OnTabButtonClicked"), this, GET_FUNCTION_NAME_CHECKED(UCargoTubeStationWidget, OnWindowTabClicked));
		else
			UE_LOG(LogCargoTube, Warning, TEXT("Station UI: OnTabButtonClicked is not (int32), tabs follow GetActiveTabIndex only"));
		// After the window is initialized (ConstructWidget did that), so its named slot exists.
		mWindow->SetContentForSlot(TEXT("WindowBody"), size);
		AfterConstruct([this, title]
		{
			if (!mWindow) return;
			// The title is already tab 0's text (mTabs), so no SetTitle.
			BuildHeaderTabs();
			CallWith<FBoolProperty>(mWindow, TEXT("SetInventoryVisibility"), true);
		});
		WidgetTree->RootWidget = mWindow;
	}
	else
	{
		Place(MakeStandardButton(LOCTEXT("Close", "Close"), MakeAction(ECargoUIAction::Close, 0)), -10.f, 10.f, 100.f, 40.f,
			FVector2D(1.f, 0.f), FVector2D(1.f, 0.f), true, 10);
		// No tab header without the vanilla window: a button opens the transport tab instead.
		Place(MakeStandardButton(LOCTEXT("TransportButton", "Pioneer Transport"), MakeAction(ECargoUIAction::Tab, 1)), -120.f, 10.f, 160.f, 40.f,
			FVector2D(1.f, 0.f), FVector2D(1.f, 0.f), true, 10);
		WidgetTree->RootWidget = size;
	}
}

void UCargoTubeStationWidget::BuildLeftColumn()
{
	// Positions are BPW_Drone_Port's (DroneVBoxStatus, DroneVBox_TargetStation, dividers, icon grid, fuel slot).
	UVerticalBox* status = WidgetTree->ConstructWidget<UVerticalBox>();
	UTextBlock* statusHeader = MakeText(LOCTEXT("StatusHeader", "STATION STATUS:"), 10.f, White);
	status->AddChildToVerticalBox(statusHeader)->SetHorizontalAlignment(HAlign_Center);
	mStatusIcon = MakeIcon(CargoTubeVanillaUI::IconEnroute, 40.f);   // mDroneStatusIcon is 40 x 40
	UVerticalBoxSlot* iconSlot = status->AddChildToVerticalBox(mStatusIcon);
	iconSlot->SetHorizontalAlignment(HAlign_Center);
	iconSlot->SetPadding(FMargin(0.f, 6.f));
	mStatusText = MakeText(FText::GetEmpty(), 10.f, Orange);
	mStatusText->SetJustification(ETextJustify::Center);
	status->AddChildToVerticalBox(mStatusText)->SetHorizontalAlignment(HAlign_Center);
	Place(status, 15.f, 24.f, 275.f, 92.f);

	Place(MakeDivider(), 152.f, 120.f, 200.f, 1.f, FVector2D::ZeroVector, FVector2D(0.5f, 0.f));
	UVerticalBox* tube = WidgetTree->ConstructWidget<UVerticalBox>();
	tube->AddChildToVerticalBox(MakeText(LOCTEXT("TubeHeader", "TUBE:"), 10.f, White))->SetHorizontalAlignment(HAlign_Center);
	mTubeText = MakeText(FText::GetEmpty(), 10.f, Orange);
	mTubeText->SetJustification(ETextJustify::Center);
	UVerticalBoxSlot* tubeSlot = tube->AddChildToVerticalBox(mTubeText);
	tubeSlot->SetHorizontalAlignment(HAlign_Center);
	tubeSlot->SetPadding(FMargin(15.f, 6.f));
	Place(tube, 152.f, 128.f, 275.f, 71.f, FVector2D::ZeroVector, FVector2D(0.5f, 0.f));
	Place(MakeDivider(), 152.f, 188.f, 200.f, 1.f, FVector2D::ZeroVector, FVector2D(0.5f, 0.f));

	// LastFuelBox: an 80 px item icon over its name (wraps at 100), here the requested / most held item.
	UImage* bigIcon = nullptr;
	mItemText = AddIconValue(CargoTubeVanillaUI::IconStorage, 72.f, 212.f, 80.f, 100.f, &bigIcon);
	mItemIcon = bigIcon;
	UImage* stockIcon = nullptr;
	mStockText = AddIconValue(CargoTubeVanillaUI::IconStorage, 206.f, 212.f, 32.f, 0.f, &stockIcon);     // FuelPerTripVBox: stock (/ target)
	mStockIcon = stockIcon;
	mOneWayText = AddIconValue(CargoTubeVanillaUI::IconOut, 72.f, 278.f, 32.f);        // one way to the supplier
	mTargetInfoText = AddIconValue(CargoTubeVanillaUI::IconRoundtrip, 206.f, 278.f, 32.f); // BatteriesPerMinVBox: round trip, load + unload included
	Place(MakeDivider(), 152.f, 340.f, 200.f, 1.f, FVector2D::ZeroVector, FVector2D(0.5f, 0.f));
	mPodText = AddIconValue(CargoTubeVanillaUI::IconEnroute, 72.f, 356.f, 32.f);     // RoundtripVbox: first pod back in
	mCargoText = AddIconValue(CargoTubeVanillaUI::IconMax, 206.f, 356.f, 32.f);      // PowerConsVbox: throughput

	mErrorText = MakeText(FText::GetEmpty(), 10.f, Orange);
	mErrorText->SetAutoWrapText(true);
	mErrorText->SetJustification(ETextJustify::Center);
	mErrorText->SetVisibility(ESlateVisibility::Collapsed);
	// Between the name field and the cards (the status column's screen ends at y = 412).
	mErrorText->SetJustification(ETextJustify::Left);
	Place(mErrorText, 330.f, 86.f, 640.f, 28.f);

	// The fuel slot spot (FuelSlotOverlay + BatteryLabel): the requested item, in a vanilla inventory slot frame.
	// An empty vanilla-looking slot (the slot material's own rounded background texture, 9-sliced, in the
	// empty-slot grey) with the item icon on top. Widget_InventorySlot itself showed a placeholder icon and
	// "215" without an inventory behind it, and its material kept a magenta default texture in game.
	// The recess in the lower plate (the mod's art piece), flush with the column's right edge at x = 290.
	UWidget* recess = Place(MakeArtPiece(CargoTubeVanillaUI::SlotRecessPiece, 0.125f), 180.f, 462.f, 108.f, 108.f);
	UOverlay* slotOverlay = WidgetTree->ConstructWidget<UOverlay>();
	USizeBox* slotSize = WidgetTree->ConstructWidget<USizeBox>();
	slotSize->SetWidthOverride(64.f);
	slotSize->SetHeightOverride(64.f);
	UImage* frame = WidgetTree->ConstructWidget<UImage>();
	FSlateBrush frameBrush;
	frameBrush.SetResourceObject(LoadAsset<UTexture2D>(CargoTubeVanillaUI::SlotFrame));
	frameBrush.DrawAs = ESlateBrushDrawType::Box;
	frameBrush.Margin = FMargin(0.4f);
	frameBrush.TintColor = FSlateColor(FLinearColor(0.1f, 0.1f, 0.1f, 1.f));
	frame->SetBrush(frameBrush);
	slotSize->SetContent(frame);
	slotOverlay->AddChildToOverlay(slotSize);
	// A fixed box for the icon: the image's own desired size drew it far smaller than the frame.
	mSlotIcon = MakeIcon(nullptr, 56.f);
	mSlotIcon->SetVisibility(ESlateVisibility::Hidden);
	USizeBox* iconSize = WidgetTree->ConstructWidget<USizeBox>();
	iconSize->SetWidthOverride(56.f);
	iconSize->SetHeightOverride(56.f);
	iconSize->SetContent(mSlotIcon);
	UOverlaySlot* iconOver = slotOverlay->AddChildToOverlay(iconSize);
	iconOver->SetHorizontalAlignment(HAlign_Center);
	iconOver->SetVerticalAlignment(VAlign_Center);
	Place(slotOverlay, 202.f, 484.f, 64.f, 64.f);   // centred in the recess
	mSlotOverlay = slotOverlay;
	mSlotRecess = recess;
	UUserWidget* label = nullptr;
	Place(MakeLabel(LOCTEXT("SlotLabel", "Request"), &label), 234.f, 576.f, 100.f, 30.f, FVector2D::ZeroVector, FVector2D(0.5f, 0.f), true);
	mSlotLabel = label;
}

void UCargoTubeStationWidget::BuildRightArea()
{
	// Top field (StationNameText + mStationNameTextObject): the station's name, edited in place like the Drone
	// Port's port name (orange 14 pt over the field drawn by the background material).
	Place(MakeText(LOCTEXT("NameLabel", "Station Name"), 10.f, White), 326.f, 22.f, 100.f, 30.f, FVector2D::ZeroVector, FVector2D::ZeroVector, true);
	mNameEdit = WidgetTree->ConstructWidget<UEditableText>();
	FSlateFontInfo nameFont = mFont;
	nameFont.Size = 14.f;
	mNameEdit->SetFont(nameFont);
	FEditableTextStyle nameStyle = mNameEdit->WidgetStyle;
	nameStyle.SetColorAndOpacity(FSlateColor(Orange));
	mNameEdit->SetWidgetStyle(nameStyle);
	mNameEdit->SetClearKeyboardFocusOnCommit(true);
	mNameEdit->OnTextCommitted.AddDynamic(this, &UCargoTubeStationWidget::OnNameCommitted);
	mNameEdit->SetJustification(ETextJustify::Left);
	// Fill the field strip in the backdrop (Art/UI/build_ui_art.py NAME = 316, 44, 660 x 34) and centre the
	// text vertically in it; UEditableText has no vertical alignment of its own, so an overlay slot does it.
	UOverlay* nameHost = WidgetTree->ConstructWidget<UOverlay>();
	if (UOverlaySlot* nameSlot = nameHost->AddChildToOverlay(mNameEdit))
	{
		nameSlot->SetHorizontalAlignment(HAlign_Fill);
		nameSlot->SetVerticalAlignment(VAlign_Center);
		nameSlot->SetPadding(FMargin(12.f, 0.f, 12.f, 0.f));
	}
	Place(nameHost, 316.f, 44.f, 660.f, 34.f);

	// Info cards (MaxTransferIcon + mMaximumTransferText, DroneInputIcon + transfer texts).
	// Card boxes first (drawn under their text): one full-width row, then Port and Pod side by side.
	Place(MakeArtPiece(CargoTubeVanillaUI::CardPiece, 0.1875f), 330.f, 118.f, 640.f, 46.f);
	mPortCardBg = Place(MakeArtPiece(CargoTubeVanillaUI::CardPiece, 0.1875f), 330.f, 172.f, 312.f, 46.f);
	mPodCardBg = Place(MakeArtPiece(CargoTubeVanillaUI::CardPiece, 0.1875f), 650.f, 172.f, 320.f, 46.f);
	mModeCard = AddCard(CargoTubeVanillaUI::IconMax, 340.f, 126.f, 380.f, 123.f, 580.f, LOCTEXT("ModeCard", "Mode:"));
	mPortCard = AddCard(CargoTubeVanillaUI::IconOut, 340.f, 180.f, 380.f, 177.f, 250.f, LOCTEXT("PortCard", "Conveyor Port:"));
	mPodCard = AddCard(CargoTubeVanillaUI::IconIn, 660.f, 180.f, 700.f, 177.f, 260.f, LOCTEXT("PodCard", "Pod:"));

	// The two panels: the station's inventory (left) and the item picker / supplier list / served stations (right).
	// Positions here are placeholders; ApplyPanelLayout sets them per mode.
	mInventoryPanelBg = Place(MakeArtPiece(CargoTubeVanillaUI::PanelPiece, 0.1875f), 324.f, 232.f, 312.f, 248.f);
	mListPanelBg = Place(MakeArtPiece(CargoTubeVanillaUI::PanelPiece, 0.1875f), 652.f, 232.f, 320.f, 248.f);
	mPanelDivider = Place(MakeArtPiece(CargoTubeVanillaUI::DividerPiece, 0.f), 642.f, 234.f, 4.f, 244.f);

	mInventoryLabel = Place(MakeText(LOCTEXT("InventoryLabel", "Station Inventory:"), 10.f, White), 338.f, 240.f, 100.f, 30.f,
		FVector2D::ZeroVector, FVector2D::ZeroVector, true);
	USizeBox* invHost = WidgetTree->ConstructWidget<USizeBox>();
	mInventoryFallbackHost = invHost;
	UWidget* invPanel = invHost;
	if (UUserWidget* scroll = MakeScrollbox(invHost))
	{
		mInventoryScroll = scroll;
		invPanel = scroll;
	}
	mInventoryPanel = Place(invPanel, 336.f, 262.f, 292.f, 208.f, FVector2D::ZeroVector, FVector2D::ZeroVector, false, 2);

	// Item search: the game's boxed search field (Widget_InputBox) in the right panel's label row. It searches the
	// supplier list instead while that is shown.
	mItemSearchHint = LOCTEXT("SearchHint", "Search items");
	mSupplierSearchHint = LOCTEXT("SearchStationsHint", "Search supply stations");
	if (UClass* inputClass = LoadVanilla(CargoTubeVanillaUI::InputBox))
	{
		UUserWidget* box = WidgetTree->ConstructWidget<UUserWidget>(inputClass);
		mSearch = Cast<UEditableText>(Inner(box, TEXT("mInputBox")));
		const FText hint = mItemSearchHint;
		AfterConstruct([box, hint] { CallWith<FTextProperty>(box, TEXT("SetPreviewText"), hint); });
		mSearchField = box;
	}
	if (!mSearch)
	{
		mSearch = WidgetTree->ConstructWidget<UEditableText>();
		mSearch->SetFont(mFont);
		mSearch->SetHintText(mItemSearchHint);
		mSearchField = mSearch;
	}
	Place(mSearchField, 656.f, 236.f, 312.f, 26.f);   // ApplyPanelLayout sets the real position

	UVerticalBox* lists = WidgetTree->ConstructWidget<UVerticalBox>();
	mItemList = WidgetTree->ConstructWidget<UVerticalBox>();
	lists->AddChildToVerticalBox(mItemList);
	mSupplierList = WidgetTree->ConstructWidget<UVerticalBox>();
	mSupplierList->SetVisibility(ESlateVisibility::Collapsed);
	lists->AddChildToVerticalBox(mSupplierList);
	mServedList = WidgetTree->ConstructWidget<UVerticalBox>();
	mServedList->SetVisibility(ESlateVisibility::Collapsed);
	lists->AddChildToVerticalBox(mServedList);
	mServedEmpty = MakeText(LOCTEXT("ServedNone", "No request station takes from this one yet."), 10.f, Muted);
	mServedEmpty->SetAutoWrapText(true);
	mServedEmpty->SetVisibility(ESlateVisibility::Collapsed);
	lists->AddChildToVerticalBox(mServedEmpty)->SetPadding(FMargin(6.f, 4.f));
	// Supply: the label row of the right panel (where Request has its search field).
	mServedLabel = MakeText(LOCTEXT("ServedLabel", "Supplies Stations:"), 10.f, White);
	mServedLabel->SetVisibility(ESlateVisibility::Collapsed);
	Place(mServedLabel, 660.f, 240.f, 100.f, 30.f, FVector2D::ZeroVector, FVector2D::ZeroVector, true);
	if (UUserWidget* scroll = MakeScrollbox(lists))
	{
		mItemScroll = scroll;
	}
	else
	{
		UScrollBox* plain = WidgetTree->ConstructWidget<UScrollBox>();
		plain->AddChild(lists);
		mItemScroll = plain;
	}
	Place(mItemScroll, 664.f, 266.f, 296.f, 204.f, FVector2D::ZeroVector, FVector2D::ZeroVector, false, 2);
	ApplyPanelLayout(false);
}

void UCargoTubeStationWidget::BuildTray()
{
	// The bottom tray: mode switches and the request target on the left, the standby switch on the right
	// (Widget_StandbyButton at BPW_Drone_Port's spot). Standby = Off.
	UHorizontalBox* modes = WidgetTree->ConstructWidget<UHorizontalBox>();
	mModeButtons.SetNum(3);
	mModeButtons[static_cast<int32>(ECargoStationMode::Supply)] = MakeModeButton(LOCTEXT("ModeSupply", "Supply"), ECargoStationMode::Supply);
	mModeButtons[static_cast<int32>(ECargoStationMode::Request)] = MakeModeButton(LOCTEXT("ModeRequest", "Request"), ECargoStationMode::Request);
	for (int32 m : {static_cast<int32>(ECargoStationMode::Supply), static_cast<int32>(ECargoStationMode::Request)})
	{
		USizeBox* box = WidgetTree->ConstructWidget<USizeBox>();
		box->SetWidthOverride(150.f);
		box->SetHeightOverride(36.f);
		box->SetContent(mModeButtons[m]);
		modes->AddChildToHorizontalBox(box)->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
	}
	Place(modes, 350.f, 540.f, 100.f, 36.f, FVector2D::ZeroVector, FVector2D::ZeroVector, true);

	// Request target: one number field (no label) styled like the Station Name field
	// (DescriptionText 14, orange, centred) in a dark recessed box (the slot's rounded texture, 9-sliced) so it
	// reads as a field on the tray. No search-box chrome.
	UHorizontalBox* target = WidgetTree->ConstructWidget<UHorizontalBox>();
	USizeBox* field = WidgetTree->ConstructWidget<USizeBox>();
	field->SetWidthOverride(120.f);
	field->SetHeightOverride(34.f);
	UOverlay* fieldOverlay = WidgetTree->ConstructWidget<UOverlay>();
	UImage* fieldBg = WidgetTree->ConstructWidget<UImage>();
	FSlateBrush fieldBrush;
	fieldBrush.SetResourceObject(LoadAsset<UTexture2D>(CargoTubeVanillaUI::SlotFrame));
	fieldBrush.DrawAs = ESlateBrushDrawType::Box;
	fieldBrush.Margin = FMargin(0.4f);
	fieldBrush.TintColor = FSlateColor(FLinearColor(0.02f, 0.02f, 0.02f, 0.9f));
	fieldBg->SetBrush(fieldBrush);
	UOverlaySlot* bgSlot = fieldOverlay->AddChildToOverlay(fieldBg);
	bgSlot->SetHorizontalAlignment(HAlign_Fill);
	bgSlot->SetVerticalAlignment(VAlign_Fill);
	mTargetEdit = WidgetTree->ConstructWidget<UEditableText>();
	FSlateFontInfo targetFont = mFont;
	targetFont.Size = 14.f;
	mTargetEdit->SetFont(targetFont);
	FEditableTextStyle targetStyle = mTargetEdit->WidgetStyle;
	targetStyle.SetColorAndOpacity(FSlateColor(Orange));
	mTargetEdit->SetWidgetStyle(targetStyle);
	mTargetEdit->SetJustification(ETextJustify::Center);
	mTargetEdit->SetClearKeyboardFocusOnCommit(true);
	mTargetEdit->SetSelectAllTextWhenFocused(true);
	mTargetEdit->SetKeyboardType(EVirtualKeyboardType::Number);
	mTargetEdit->OnTextChanged.AddDynamic(this, &UCargoTubeStationWidget::OnTargetTextChanged);
	mTargetEdit->OnTextCommitted.AddDynamic(this, &UCargoTubeStationWidget::OnTargetTextCommitted);
	UOverlaySlot* editSlot = fieldOverlay->AddChildToOverlay(mTargetEdit);
	editSlot->SetHorizontalAlignment(HAlign_Fill);
	editSlot->SetVerticalAlignment(VAlign_Center);
	editSlot->SetPadding(FMargin(8.f, 0.f));
	field->SetContent(fieldOverlay);
	UHorizontalBoxSlot* fieldSlot = target->AddChildToHorizontalBox(field);
	fieldSlot->SetVerticalAlignment(VAlign_Center);
	// "Full": keep the station topped up to whatever it can hold (follows modules added later). Same recessed slot
	// box as the field; the label turns orange while it is on.
	{
		UButton* button = WidgetTree->ConstructWidget<UButton>();
		auto slotBrush = [this](float shade)
		{
			FSlateBrush b;
			b.SetResourceObject(LoadAsset<UTexture2D>(CargoTubeVanillaUI::SlotFrame));
			b.DrawAs = ESlateBrushDrawType::Box;
			b.Margin = FMargin(0.4f);
			b.TintColor = FSlateColor(FLinearColor(shade, shade, shade, 0.9f));
			return b;
		};
		FButtonStyle style = button->GetStyle();
		style.SetNormal(slotBrush(0.02f));
		style.SetHovered(slotBrush(0.08f));
		style.SetPressed(slotBrush(0.01f));
		style.SetNormalPadding(FMargin(6.f, 0.f));
		style.SetPressedPadding(FMargin(6.f, 0.f));
		button->SetStyle(style);
		mFullLabel = MakeText(LOCTEXT("TargetFull", "Full"), 12.f, Muted);
		mFullLabel->SetJustification(ETextJustify::Center);
		if (UButtonSlot* content = Cast<UButtonSlot>(button->SetContent(mFullLabel)))
		{
			content->SetHorizontalAlignment(HAlign_Fill);
			content->SetVerticalAlignment(VAlign_Center);
		}
		button->OnClicked.AddDynamic(MakeAction(ECargoUIAction::TargetFull, 0), &UCargoTubeUIAction::Fire);
		SetTip(button, LOCTEXT("TargetFullTip", "Keep this station full: request as much as it can hold"));
		mFullButton = button;
		USizeBox* fullBox = WidgetTree->ConstructWidget<USizeBox>();
		fullBox->SetWidthOverride(64.f);
		fullBox->SetHeightOverride(34.f);
		fullBox->SetContent(button);
		UHorizontalBoxSlot* fullSlot = target->AddChildToHorizontalBox(fullBox);
		fullSlot->SetVerticalAlignment(VAlign_Center);
		fullSlot->SetPadding(FMargin(8.f, 0.f, 0.f, 0.f));
	}
	mTargetRow = target;
	Place(target, 350.f, 592.f, 100.f, 40.f, FVector2D::ZeroVector, FVector2D::ZeroVector, true);

	// Supplier link (Request): like a drone port's destination, but optional. The button shows the linked station
	// ("Automatic" = nearest holding the item) and opens the supplier list in the right panel.
	UHorizontalBox* supplierRow = WidgetTree->ConstructWidget<UHorizontalBox>();
	mShownSupplierButtonText = LOCTEXT("SupplierAuto", "Automatic");
	// Drawn like the target field beside it (dark recessed slot box, orange centred text) instead of the vanilla
	// standard button, whose grey plate looked out of place and whose hidden icon slot pushed the text off-centre
	// and clipped long station names. Names that still do not fit end in an ellipsis.
	{
		UButton* button = WidgetTree->ConstructWidget<UButton>();
		auto slotBrush = [this](float shade)
		{
			FSlateBrush b;
			b.SetResourceObject(LoadAsset<UTexture2D>(CargoTubeVanillaUI::SlotFrame));
			b.DrawAs = ESlateBrushDrawType::Box;
			b.Margin = FMargin(0.4f);
			b.TintColor = FSlateColor(FLinearColor(shade, shade, shade, 0.9f));
			return b;
		};
		FButtonStyle style = button->GetStyle();
		style.SetNormal(slotBrush(0.02f));
		style.SetHovered(slotBrush(0.08f));
		style.SetPressed(slotBrush(0.01f));
		style.SetNormalPadding(FMargin(10.f, 0.f));
		style.SetPressedPadding(FMargin(10.f, 0.f));
		button->SetStyle(style);
		UTextBlock* label = MakeText(mShownSupplierButtonText, 12.f, Orange);
		label->SetJustification(ETextJustify::Center);
		label->SetAutoWrapText(false);
		label->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		label->SetClipping(EWidgetClipping::ClipToBounds);
		if (UButtonSlot* content = Cast<UButtonSlot>(button->SetContent(label)))
		{
			content->SetHorizontalAlignment(HAlign_Fill);
			content->SetVerticalAlignment(VAlign_Center);
		}
		button->OnClicked.AddDynamic(MakeAction(ECargoUIAction::SupplierPicker, 0), &UCargoTubeUIAction::Fire);
		mSupplierButton = button;
	}
	USizeBox* supplierBox = WidgetTree->ConstructWidget<USizeBox>();
	supplierBox->SetWidthOverride(170.f);
	supplierBox->SetHeightOverride(34.f);
	supplierBox->SetContent(mSupplierButton);
	UHorizontalBoxSlot* supplierSlot = supplierRow->AddChildToHorizontalBox(supplierBox);
	supplierSlot->SetVerticalAlignment(VAlign_Center);
	mSupplierRow = supplierRow;
	Place(supplierRow, 590.f, 592.f, 100.f, 40.f, FVector2D::ZeroVector, FVector2D::ZeroVector, true);

	if (UClass* cls = LoadVanilla(CargoTubeVanillaUI::StandbyButton))
	{
		mStandby = WidgetTree->ConstructWidget<UUserWidget>(cls);
		// Its own graph pauses an AFGBuildableFactory; we are not one, so we drive the switch ourselves.
		BindClick(mStandby, TEXT("mStandbyButton"), MakeAction(ECargoUIAction::Standby, 0));
		Place(mStandby, -20.f, -22.f, 100.f, 30.f, FVector2D(1.f, 1.f), FVector2D(1.f, 1.f), true);
	}
	else
	{
		Place(MakeStandardButton(LOCTEXT("Standby", "Standby"), MakeAction(ECargoUIAction::Standby, 0)), -20.f, -22.f, 100.f, 30.f,
			FVector2D(1.f, 1.f), FVector2D(1.f, 1.f), true);
	}
}

// ------------------------------------------------------------------------------------------------ lifecycle

void UCargoTubeStationWidget::NativeConstruct()
{
	Super::NativeConstruct();   // UFGInteractWidget: input mode, then Init() once mInteractObject is set
	mConstructed = true;
	mOpenedAt = FPlatformTime::Seconds();
	for (TFunction<void()>& fn : mAfterConstruct) fn();
	mAfterConstruct.Reset();

	// Close on the interact key, like the game's building windows.
	mCloseKeys.Reset();
	if (const ULocalPlayer* lp = GetOwningLocalPlayer())
		if (const UEnhancedInputLocalPlayerSubsystem* input = lp->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
			if (const UInputAction* use = LoadObject<UInputAction>(nullptr, CargoTubeVanillaUI::UseAction))
				mCloseKeys = input->QueryKeysMappedToAction(use);
	if (mCloseKeys.IsEmpty()) mCloseKeys.Add(EKeys::E);

	if (!HasUserFocus(GetOwningPlayer())) SetFocus();
	CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::WindowOpen);
	if (!mInputProcessor && FSlateApplication::IsInitialized())
	{
		mInputProcessor = MakeShared<FCargoTubeStationInput>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(mInputProcessor);
	}
	BindStation();
}

void UCargoTubeStationWidget::NativeDestruct()
{
	if (mInputProcessor && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(mInputProcessor);
	mInputProcessor.Reset();
	CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::WindowClose);
	Super::NativeDestruct();
}

void UCargoTubeStationWidget::Init_Implementation()
{
	Super::Init_Implementation();
	BindStation();
}

void UCargoTubeStationWidget::BindStation()
{
	if (mBound || !mConstructed) return;
	ACargoTubeStation* station = Cast<ACargoTubeStation>(mInteractObject);
	if (!station) return;
	mBound = true;
	mStation = station;
	if (mTravel)
	{
		TWeakObjectPtr<UCargoTubeStationWidget> weakThis(this);
		mTravel->Setup(station, this, [weakThis] { if (UCargoTubeStationWidget* w = weakThis.Get()) w->CloseWindow(); });
	}

	if (station->IsFluidStation())
	{
		BuildFluidView();
	}
	else if (UClass* invClass = LoadVanilla(CargoTubeVanillaUI::Inventory); invClass && station->GetStationInventory())
	{
		mInventoryWidget = WidgetTree->ConstructWidget<UUserWidget>(invClass);
		// Set before it is added (added = constructed): the grid builds its slots from it in Construct.
		// Same settings as the Drone Port's grids: big slots, four columns fit the panel.
		SetObject(mInventoryWidget, TEXT("mInventoryComponent"), station->GetStationInventory());
		SetInt(mInventoryWidget, TEXT("mMaxInventoryColumns"), 4);
		SetBool(mInventoryWidget, TEXT("mUseSmallSlots"), false);
		mInventoryFallbackHost->AddChild(mInventoryWidget);
		const UPanelWidget* slots = Cast<UPanelWidget>(mInventoryWidget->GetWidgetFromName(TEXT("mSlots")));
		const int32 before = slots ? slots->GetChildrenCount() : -1;
		if (before == 0) CallWithObject(mInventoryWidget, TEXT("Init"), station->GetStationInventory());
		UE_LOG(LogCargoTube, Log, TEXT("Station UI: inventory grid has %d slot widget(s) after construct%s, %d now"), before,
			before == 0 ? TEXT(", called Init") : TEXT(""), slots ? slots->GetChildrenCount() : -1);
		const bool bound = BindDispatcher(mInventoryWidget, TEXT("OnSlotMoved"), this, GET_FUNCTION_NAME_CHECKED(UCargoTubeStationWidget, OnStationSlotMoved));
		UE_LOG(LogCargoTube, Log, TEXT("Station UI: station grid OnSlotMoved %s"), bound ? TEXT("bound") : TEXT("NOT bound"));
	}
	BuildItemList();
	Refresh();
	UE_LOG(LogCargoTube, Log, TEXT("Station UI opened on %s (window %s, inventory %s, %d items)"), *station->GetName(),
		mWindow ? TEXT("vanilla") : TEXT("fallback"), mFluidList ? TEXT("fluid tanks") : mInventoryWidget ? TEXT("vanilla") : TEXT("none"), mRows.Num());
}

void UCargoTubeStationWidget::BuildFluidView()
{
	// The vanilla slot grid shows fluids as item stacks (and offers them for dragging into the player's inventory);
	// a fluid station shows tank gauges instead, like the game's fluid buffers: one row per fluid held, a fill bar in
	// the fluid's colour and the amount in m3 out of the station's capacity.
	if (UTextBlock* label = Cast<UTextBlock>(mInventoryLabel.Get())) label->SetText(LOCTEXT("TankLabel", "Station Tank:"));

	// Preferred: the game's fluid orb on its own, centred in the panel at a size that fits, without the storage
	// module's plate, labels and consumption box around it.
	if (UClass* tankClass = LoadVanilla(CargoTubeVanillaUI::FluidTank))
	{
		mFluidModule = WidgetTree->ConstructWidget<UUserWidget>(tankClass);
		const FVector2D at = mInventoryPanel ? Cast<UCanvasPanelSlot>(mInventoryPanel->Slot)->GetPosition() : FVector2D(336.f, 262.f);
		const FVector2D size = mInventoryPanel ? Cast<UCanvasPanelSlot>(mInventoryPanel->Slot)->GetSize() : FVector2D(292.f, 208.f);
		// Sized directly: the orb's root is a canvas whose parts are anchored to fill it, so it has no desired size of
		// its own and a scale box would shrink it to nothing. FitFluidOrb sizes it to the panel.
		USizeBox* orb = WidgetTree->ConstructWidget<USizeBox>();
		mFluidOrbBox = orb;
		orb->AddChild(mFluidModule);
		FitFluidOrb(size);

		mFluidModuleName = MakeText(FText::GetEmpty(), 12.f, White, TEXT("SemiBold"));
		mFluidModuleName->SetJustification(ETextJustify::Center);
		mFluidModuleAmountText = MakeText(FText::GetEmpty(), 11.f, Orange);
		mFluidModuleAmountText->SetJustification(ETextJustify::Center);

		UVerticalBox* column = WidgetTree->ConstructWidget<UVerticalBox>();
		if (UVerticalBoxSlot* s = column->AddChildToVerticalBox(orb)) s->SetHorizontalAlignment(HAlign_Center);
		if (UVerticalBoxSlot* s = column->AddChildToVerticalBox(mFluidModuleName))
		{
			s->SetHorizontalAlignment(HAlign_Center);
			s->SetPadding(FMargin(0.f, 6.f, 0.f, 0.f));
		}
		if (UVerticalBoxSlot* s = column->AddChildToVerticalBox(mFluidModuleAmountText)) s->SetHorizontalAlignment(HAlign_Center);

		UOverlay* host = WidgetTree->ConstructWidget<UOverlay>();
		if (UOverlaySlot* s = host->AddChildToOverlay(column))
		{
			s->SetHorizontalAlignment(HAlign_Center);
			s->SetVerticalAlignment(VAlign_Center);
		}
		mFluidModulePanel = Place(host, at.X, at.Y, size.X, size.Y, FVector2D::ZeroVector, FVector2D::ZeroVector, false, 2);
		if (mInventoryPanel) mInventoryPanel->SetVisibility(ESlateVisibility::Collapsed);
		UE_LOG(LogCargoTube, Log, TEXT("Station UI: fluid orb %s, %s"), *Signature(mFluidModule, TEXT("SetItemDescriptor")), *Signature(mFluidModule, TEXT("UpdateTankValue")));
		RefreshFluidView();
		return;
	}

	mFluidList = WidgetTree->ConstructWidget<UVerticalBox>();
	mFluidSummary = MakeText(FText::GetEmpty(), 10.f, Muted);
	mFluidList->AddChildToVerticalBox(mFluidSummary)->SetPadding(FMargin(4.f, 2.f, 4.f, 8.f));
	mInventoryFallbackHost->AddChild(mFluidList);
	mFluidRows.Reset();
	RefreshFluidView();
}

void UCargoTubeStationWidget::FitFluidOrb(const FVector2D& panelSize)
{
	// As big as the panel allows, leaving room for the two caption lines (name, amount) under the orb.
	if (!mFluidOrbBox) return;
	const float orbSize = FMath::Max(120.f, FMath::Min(panelSize.X - 20.f, panelSize.Y - 52.f));
	mFluidOrbBox->SetWidthOverride(orbSize);
	mFluidOrbBox->SetHeightOverride(orbSize);
}

void UCargoTubeStationWidget::RefreshFluidView()
{
	ACargoTubeStation* station = mStation.Get();
	UFGInventoryComponent* inventory = station ? station->GetStationInventory() : nullptr;
	if ((!mFluidList && !mFluidModule) || !IsValid(inventory)) return;

	// Amount per fluid, in the order the fluids first appear in the inventory.
	TArray<TSubclassOf<UFGItemDescriptor>> fluids;
	TMap<TSubclassOf<UFGItemDescriptor>, int32> amounts;
	TArray<FInventoryStack> stacks;
	inventory->GetInventoryStacks(stacks);
	for (const FInventoryStack& stack : stacks)
	{
		const TSubclassOf<UFGItemDescriptor> fluid = stack.Item.GetItemClass();
		if (!fluid || stack.NumItems <= 0) continue;
		if (!amounts.Contains(fluid)) fluids.Add(fluid);
		amounts.FindOrAdd(fluid) += stack.NumItems;
	}
	// A request station's tank is for its fluid: show that one even while it is empty.
	const TSubclassOf<UFGItemDescriptor> wanted = ShownMode() == ECargoStationMode::Request ? ShownItem() : nullptr;
	if (wanted && !amounts.Contains(wanted)) fluids.Insert(wanted, 0);
	if (fluids.IsEmpty()) fluids.Add(nullptr);   // one empty gauge

	if (mFluidModule)
	{
		// One fluid in the orb: the requested one, else the one the station holds most of. Fill = fraction of capacity.
		TSubclassOf<UFGItemDescriptor> shown = fluids[0];
		if (!wanted)
			for (const TSubclassOf<UFGItemDescriptor>& fluid : fluids)
				if (fluid && amounts.FindRef(fluid) > amounts.FindRef(shown)) shown = fluid;
		const int32 slotCount = station->GetInventorySlots();
		const float maxM3 = slotCount * FMath::Max(1, shown ? UFGItemDescriptor::GetStackSize(shown) : 50000) / 1000.f;
		const float amountM3 = (shown ? amounts.FindRef(shown) : 0) / 1000.f;
		if (!mFluidModuleTyped || shown != mFluidModuleShown)
		{
			mFluidModuleTyped = true;
			mFluidModuleShown = shown;
			CallWithObject(mFluidModule, TEXT("SetItemDescriptor"), shown.Get());
			mFluidModuleAmount = -1.f;
		}
		if (!FMath::IsNearlyEqual(amountM3, mFluidModuleAmount, 0.01f) || !FMath::IsNearlyEqual(maxM3, mFluidModuleMax, 0.01f))
		{
			mFluidModuleAmount = amountM3;
			mFluidModuleMax = maxM3;
			CallWithNumbers(mFluidModule, TEXT("UpdateTankValue"), {{NAME_None, maxM3 > 0.f ? FMath::Clamp(amountM3 / maxM3, 0.f, 1.f) : 0.f}});
		}
		if (mFluidModuleName)
			mFluidModuleName->SetText(shown ? UFGItemDescriptor::GetItemName(shown) : LOCTEXT("TankEmpty", "Empty"));
		if (mFluidModuleAmountText)
		{
			const int32 held = shown ? amounts.FindRef(shown) : 0;
			const int32 capacity = slotCount * FMath::Max(1, shown ? UFGItemDescriptor::GetStackSize(shown) : 50000);
			mFluidModuleAmountText->SetText(FText::Format(LOCTEXT("TankAmount", "{0} / {1}"), AmountText(station, held), AmountText(station, capacity)));
		}
		return;
	}

	// Capacity: every slot holds one stack of a fluid (50 m3 for the vanilla fluids).
	const int32 slots = station->GetInventorySlots();
	auto capacityOf = [slots](TSubclassOf<UFGItemDescriptor> fluid)
	{
		return slots * FMath::Max(1, fluid ? UFGItemDescriptor::GetStackSize(fluid) : 50000);
	};
	int32 total = 0;
	for (const auto& pair : amounts) total += pair.Value;
	mFluidSummary->SetText(FText::Format(LOCTEXT("TankSummary", "Holds {0} of {1} ({2} tank slots)"),
		AmountText(station, total), AmountText(station, capacityOf(fluids[0])), FText::AsNumber(slots)));

	// Rebuild the rows when the set of fluids changes; otherwise only update their values.
	bool same = mFluidRows.Num() == fluids.Num();
	for (int32 i = 0; same && i < fluids.Num(); ++i) same = mFluidRows[i].Fluid == fluids[i] && mFluidRows[i].Widget.IsValid();
	if (!same)
	{
		for (const FFluidRow& row : mFluidRows)
			if (UWidget* w = row.Widget.Get()) w->RemoveFromParent();
		mFluidRows.Reset();
		for (const TSubclassOf<UFGItemDescriptor>& fluid : fluids)
		{
			FFluidRow row;
			row.Fluid = fluid;
			UHorizontalBox* line = WidgetTree->ConstructWidget<UHorizontalBox>();
			UImage* icon = WidgetTree->ConstructWidget<UImage>();
			if (fluid) icon->SetBrushFromTexture(UFGItemDescriptor::GetSmallIcon(fluid), false);
			else icon->SetColorAndOpacity(FLinearColor(0.f, 0.f, 0.f, 0.f));
			icon->SetDesiredSizeOverride(FVector2D(36.f, 36.f));
			if (UHorizontalBoxSlot* s = line->AddChildToHorizontalBox(icon))
			{
				s->SetVerticalAlignment(VAlign_Center);
				s->SetPadding(FMargin(0.f, 0.f, 8.f, 0.f));
			}
			// Name and amount over the gauge.
			UVerticalBox* right = WidgetTree->ConstructWidget<UVerticalBox>();
			UHorizontalBox* texts = WidgetTree->ConstructWidget<UHorizontalBox>();
			UTextBlock* name = MakeText(fluid ? UFGItemDescriptor::GetItemName(fluid) : LOCTEXT("TankEmpty", "Empty"), 11.f, fluid ? White : Muted);
			name->SetClipping(EWidgetClipping::ClipToBounds);
			if (UHorizontalBoxSlot* s = texts->AddChildToHorizontalBox(name)) s->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			UTextBlock* amount = MakeText(FText::GetEmpty(), 11.f, Orange);
			texts->AddChildToHorizontalBox(amount)->SetHorizontalAlignment(HAlign_Right);
			right->AddChildToVerticalBox(texts);
			// Gauge: a fill in the fluid's colour beside an empty remainder; their fill weights are the ratio.
			USizeBox* gaugeBox = WidgetTree->ConstructWidget<USizeBox>();
			gaugeBox->SetHeightOverride(12.f);
			UOverlay* gauge = WidgetTree->ConstructWidget<UOverlay>();
			UImage* back = WidgetTree->ConstructWidget<UImage>();
			back->SetColorAndOpacity(FLinearColor(0.02f, 0.02f, 0.02f, 0.9f));
			if (UOverlaySlot* s = gauge->AddChildToOverlay(back))
			{
				s->SetHorizontalAlignment(HAlign_Fill);
				s->SetVerticalAlignment(VAlign_Fill);
			}
			UHorizontalBox* bar = WidgetTree->ConstructWidget<UHorizontalBox>();
			UImage* fill = WidgetTree->ConstructWidget<UImage>();
			FLinearColor colour = fluid ? FLinearColor(UFGItemDescriptor::GetFluidColor(fluid)) : Orange;
			colour.A = 1.f;
			fill->SetColorAndOpacity(colour);
			UHorizontalBoxSlot* fillSlot = bar->AddChildToHorizontalBox(fill);
			fillSlot->SetVerticalAlignment(VAlign_Fill);
			row.FillSlot = fillSlot;
			row.EmptySlot = bar->AddChildToHorizontalBox(WidgetTree->ConstructWidget<USpacer>());
			if (UOverlaySlot* s = gauge->AddChildToOverlay(bar))
			{
				s->SetHorizontalAlignment(HAlign_Fill);
				s->SetVerticalAlignment(VAlign_Fill);
				s->SetPadding(FMargin(1.f));
			}
			gaugeBox->AddChild(gauge);
			right->AddChildToVerticalBox(gaugeBox)->SetPadding(FMargin(0.f, 4.f, 0.f, 0.f));
			if (UHorizontalBoxSlot* s = line->AddChildToHorizontalBox(right))
			{
				s->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
				s->SetVerticalAlignment(VAlign_Center);
			}
			mFluidList->AddChildToVerticalBox(line)->SetPadding(FMargin(4.f, 0.f, 4.f, 10.f));
			row.Widget = line;
			row.Amount = amount;
			mFluidRows.Add(row);
		}
	}

	for (const FFluidRow& row : mFluidRows)
	{
		const int32 held = row.Fluid ? amounts.FindRef(row.Fluid) : 0;
		const int32 capacity = capacityOf(row.Fluid);
		const float fraction = capacity > 0 ? FMath::Clamp(static_cast<float>(held) / capacity, 0.f, 1.f) : 0.f;
		if (UTextBlock* amount = row.Amount.Get())
			amount->SetText(FText::Format(LOCTEXT("TankAmount", "{0} / {1}"), AmountText(station, held), AmountText(station, capacity)));
		FSlateChildSize fillSize(ESlateSizeRule::Fill);
		fillSize.Value = fraction;
		FSlateChildSize restSize(ESlateSizeRule::Fill);
		restSize.Value = 1.f - fraction;
		if (UHorizontalBoxSlot* s = row.FillSlot.Get()) s->SetSize(fillSize);
		if (UHorizontalBoxSlot* s = row.EmptySlot.Get()) s->SetSize(restSize);
	}
}

void UCargoTubeStationWidget::BuildItemList()
{
	TArray<TSubclassOf<UFGItemDescriptor>> items;
	const bool fluid = mStation.IsValid() && mStation->IsFluidStation();
	UFGBlueprintFunctionLibrary::GetAllDescriptorsSorted(this, items, /*includeFluids*/ fluid, /*includeBuildings*/ false, /*onlyUnlocked*/ true);
	// A station configured with /ct may want an item the list does not offer; keep it visible.
	if (ACargoTubeStation* station = mStation.Get(); station && station->GetItem() && !items.Contains(station->GetItem()))
		items.Insert(station->GetItem(), 0);

	mRows.Reset();
	for (const TSubclassOf<UFGItemDescriptor>& item : items)
	{
		// Solids for a belt station, liquids and gases for a fluid station.
		if (!item || (mStation.IsValid() ? !mStation->AcceptsItem(item) : UFGItemDescriptor::GetForm(item) != EResourceForm::RF_SOLID)) continue;
		UTextBlock* name = nullptr;
		UWidget* row = MakeItemRow(item, name);
		mItemList->AddChildToVerticalBox(row);
		mRows.Add({item, UFGItemDescriptor::GetItemName(item).ToString().ToLower(), row, name});
	}
	mLastShownItem = nullptr;
}

void UCargoTubeStationWidget::ApplyFilter()
{
	const FString filter = mSearch ? mSearch->GetText().ToString().TrimStartAndEnd().ToLower() : FString();
	if (filter == mLastFilter) return;
	mLastFilter = filter;
	for (const FItemRow& row : mRows)
		if (UWidget* w = row.Widget.Get())
			w->SetVisibility(filter.IsEmpty() || row.SearchKey.Contains(filter) ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	for (const FSupplierRow& row : mSupplierRows)
	{
		UWidget* w = row.Widget.Get();
		const UTextBlock* name = row.Name.Get();
		if (!w || !name) continue;
		const bool match = row.Automatic || filter.IsEmpty() || name->GetText().ToString().ToLower().Contains(filter);
		w->SetVisibility(match ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
}

void UCargoTubeStationWidget::BuildSupplierList()
{
	mSupplierList->ClearChildren();
	mSupplierRows.Reset();
	ACargoTubeStation* station = mStation.Get();
	if (!station) return;
	// Supply stations by straight-line distance (route lengths are server only), plus the linked one whatever
	// its mode, so the current choice is always listed.
	ACargoTubeStation* linked = ShownSupplier();
	TArray<ACargoTubeStation*> candidates;
	for (TActorIterator<ACargoTubeStation> it(GetWorld()); it; ++it)
		if (*it != station && IsValid(*it) && it->IsFluidStation() == station->IsFluidStation()
			&& (it->GetMode() == ECargoStationMode::Supply || *it == linked)) candidates.Add(*it);
	const FVector here = station->GetActorLocation();
	candidates.Sort([&here](const ACargoTubeStation& a, const ACargoTubeStation& b)
	{
		return FVector::DistSquared(a.GetActorLocation(), here) < FVector::DistSquared(b.GetActorLocation(), here);
	});
	auto add = [this](ACargoTubeStation* s)
	{
		UTextBlock* name = nullptr;
		UTextBlock* detail = nullptr;
		UWidget* row = MakeSupplierRow(s, name, detail);
		mSupplierList->AddChildToVerticalBox(row);
		mSupplierRows.Add({s, s == nullptr, row, name, detail});
	};
	add(nullptr);
	for (ACargoTubeStation* s : candidates) add(s);
	mLastFilter = TEXT("\x01");   // force ApplyFilter to run on the new rows
}

void UCargoTubeStationWidget::UpdateServedList()
{
	ACargoTubeStation* station = mStation.Get();
	if (!station) return;
	// Request stations linked here, or whose current (automatic) choice is this station. All stations replicate,
	// and so do the link and the current supplier, so this works on clients too.
	TArray<ACargoTubeStation*> served;
	for (TActorIterator<ACargoTubeStation> it(GetWorld()); it; ++it)
		if (*it != station && IsValid(*it) && it->GetMode() == ECargoStationMode::Request
			&& (it->GetLinkedSupplier() == station || it->GetCurrentSupplier() == station))
			served.Add(*it);
	const FVector here = station->GetActorLocation();
	served.Sort([&here](const ACargoTubeStation& a, const ACargoTubeStation& b)
	{
		return FVector::DistSquared(a.GetActorLocation(), here) < FVector::DistSquared(b.GetActorLocation(), here);
	});

	bool same = served.Num() == mServedRows.Num();
	for (int32 i = 0; same && i < served.Num(); ++i) same = mServedRows[i].Station.Get() == served[i];
	if (!same)
	{
		mServedList->ClearChildren();
		mServedRows.Reset();
		for (ACargoTubeStation* s : served)
		{
			UTextBlock* name = nullptr;
			UTextBlock* detail = nullptr;
			UWidget* row = MakeInfoRow(name, detail);
			mServedList->AddChildToVerticalBox(row);
			mServedRows.Add({s, false, row, name, detail});
		}
	}
	mServedEmpty->SetVisibility(served.IsEmpty() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);

	FNumberFormattingOptions kmFormat;
	kmFormat.SetMaximumFractionalDigits(1);
	for (const FSupplierRow& row : mServedRows)
	{
		ACargoTubeStation* s = row.Station.Get();
		UTextBlock* name = row.Name.Get();
		UTextBlock* detail = row.Detail.Get();
		if (!s || !name || !detail) continue;
		const bool linkedHere = s->GetLinkedSupplier() == station;
		name->SetText(FText::FromString(s->GetStationName()));
		name->SetColorAndOpacity(FSlateColor(linkedHere ? Orange : White));
		const float m = FVector::Dist(s->GetActorLocation(), here) / 100.f;
		const FText distance = m < 1000.f ? FText::Format(LOCTEXT("DistM", "{0} m"), FMath::RoundToInt(m))
			: FText::Format(LOCTEXT("DistKm", "{0} km"), FText::AsNumber(m / 1000.f, &kmFormat));
		const TSubclassOf<UFGItemDescriptor> wants = s->GetItem();
		const FText what = wants ? FText::Format(LOCTEXT("ServedWants", "{0} {1} / {2}"), UFGItemDescriptor::GetItemName(wants),
				AmountText(s, s->GetStock()), AmountText(s, s->GetTarget()))
			: LOCTEXT("ServedNoItem", "no item picked");
		detail->SetText(FText::Format(LOCTEXT("ServedDetail", "{0}, {1}, {2} away"),
			linkedHere ? LOCTEXT("ServedLinked", "Linked") : LOCTEXT("ServedAuto", "Automatic"), what, distance));
		SetTip(detail, detail->GetText());
	}
}

void UCargoTubeStationWidget::SetPickingSupplier(bool picking)
{
	if (picking == mPickingSupplier) return;
	mPickingSupplier = picking;
	if (picking) BuildSupplierList();
	const FText& hint = picking ? mSupplierSearchHint : mItemSearchHint;
	if (UUserWidget* box = Cast<UUserWidget>(mSearchField.Get())) CallWith<FTextProperty>(box, TEXT("SetPreviewText"), hint);
	else if (mSearch) mSearch->SetHintText(hint);
	if (mSearch) mSearch->SetText(FText::GetEmpty());
	mLastFilter = TEXT("\x01");
}

// ------------------------------------------------------------------------------------------------ state

ECargoStationMode UCargoTubeStationWidget::ShownMode() const
{
	return mHasPending ? mPendingMode : mStation.IsValid() ? mStation->GetMode() : ECargoStationMode::Off;
}

TSubclassOf<UFGItemDescriptor> UCargoTubeStationWidget::ShownItem() const
{
	return mHasPending ? mPendingItem : mStation.IsValid() ? mStation->GetItem() : nullptr;
}

int32 UCargoTubeStationWidget::ShownTarget() const
{
	return mHasPending ? mPendingTarget : mStation.IsValid() ? mStation->GetTargetSetting() : 0;
}

bool UCargoTubeStationWidget::ShownFull() const
{
	return ShownTarget() == ACargoTubeStation::FullTarget;
}

int32 UCargoTubeStationWidget::ShownTargetAmount() const
{
	return ShownFull() ? TargetCapacity(ShownItem()) : ShownTarget();
}

int32 UCargoTubeStationWidget::TargetCapacity(TSubclassOf<UFGItemDescriptor> item) const
{
	const int32 slots = mStation.IsValid() ? mStation->GetInventorySlots() : 0;
	return item ? slots * FMath::Max(1, UFGItemDescriptor::GetStackSize(item)) : 0;
}

void UCargoTubeStationWidget::SendConfigure(ECargoStationMode mode, TSubclassOf<UFGItemDescriptor> item, int32 target)
{
	ACargoTubeStation* station = mStation.Get();
	if (!station) return;
	// Show it now; the station's replicated values take over once they match (or after PendingSeconds).
	mHasPending = true;
	mPendingMode = mode;
	mPendingItem = item;
	mPendingTarget = target;
	mPendingUntil = FPlatformTime::Seconds() + PendingSeconds;
	if (!UCargoTubeRemoteCallObject::RequestConfigure(GetOwningPlayer(), station, mode, item, target))
	{
		mHasPending = false;   // roll back
		mErrorText->SetText(LOCTEXT("SendFailed", "Could not send the change to the server."));
		mErrorUntil = FPlatformTime::Seconds() + 4.0;
	}
	Refresh();
}

ACargoTubeStation* UCargoTubeStationWidget::ShownSupplier() const
{
	if (mHasPendingSupplier) return mPendingSupplier.Get();
	return mStation.IsValid() ? mStation->GetLinkedSupplier() : nullptr;
}

void UCargoTubeStationWidget::SendLinkSupplier(ACargoTubeStation* supplier)
{
	ACargoTubeStation* station = mStation.Get();
	if (!station) return;
	// Optimistic, like SendConfigure: shown now, the replicated link takes over once it matches.
	mHasPendingSupplier = true;
	mPendingSupplier = supplier;
	mPendingSupplierUntil = FPlatformTime::Seconds() + PendingSeconds;
	if (!UCargoTubeRemoteCallObject::RequestLinkSupplier(GetOwningPlayer(), station, supplier))
	{
		mHasPendingSupplier = false;   // roll back
		mErrorText->SetText(LOCTEXT("SendFailed", "Could not send the change to the server."));
		mErrorUntil = FPlatformTime::Seconds() + 4.0;
	}
	Refresh();
}

void UCargoTubeStationWidget::HandleAction(const UCargoTubeUIAction& action)
{
	ACargoTubeStation* station = mStation.Get();
	switch (action.Action)
	{
	case ECargoUIAction::Close:
		CloseWindow();
		return;
	case ECargoUIAction::Tab:
		SetActiveTab(mActiveTab == action.Value ? 0 : action.Value);   // the fallback button toggles
		return;
	case ECargoUIAction::HeaderTab:
		SetActiveTab(action.Value);
		return;
	case ECargoUIAction::Mode:
		CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
		SendConfigure(static_cast<ECargoStationMode>(action.Value), ShownItem(), ShownTarget());
		return;
	case ECargoUIAction::Standby:
		CargoTubeSound::PlayUI(GetOwningPlayer(), ShownMode() == ECargoStationMode::Off ? CargoTubeSound::StandbyOff : CargoTubeSound::StandbyOn);
		// On = Off mode; off = back to the last active mode.
		SendConfigure(ShownMode() == ECargoStationMode::Off ? (station ? station->GetLastActiveMode() : ECargoStationMode::Supply)
			: ECargoStationMode::Off, ShownItem(), ShownTarget());
		return;
	case ECargoUIAction::Sort:
		return;
	case ECargoUIAction::SupplierPicker:
		CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
		SetPickingSupplier(!mPickingSupplier);
		return;
	case ECargoUIAction::Supplier:
		CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
		SendLinkSupplier(action.Station.Get());   // a station dismantled since the list was built = automatic
		SetPickingSupplier(false);
		return;
	case ECargoUIAction::Item:
	{
		const TSubclassOf<UFGItemDescriptor> item = action.Item;
		// A new item keeps the target within what the station can hold of it (Full stays Full).
		SendConfigure(ShownMode(), item, ShownFull() ? ACargoTubeStation::FullTarget : FMath::Min(ShownTarget(), TargetCapacity(item)));
		return;
	}
	case ECargoUIAction::TargetDelta:
	{
		const TSubclassOf<UFGItemDescriptor> item = ShownItem();
		const int32 cap = item ? TargetCapacity(item) : TNumericLimits<int32>::Max();
		// Fluid stations step in m3 (the station counts inventory units, 1000 per m3).
		const int64 stepped = static_cast<int64>(ShownTargetAmount()) + static_cast<int64>(action.Value) * UnitScale(mStation.Get());
		SendConfigure(ShownMode(), item, static_cast<int32>(FMath::Clamp<int64>(stepped, 0, cap)));
		return;
	}
	case ECargoUIAction::TargetFull:
		CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
		// Off again: the field keeps the amount it showed (the capacity), now as a plain number.
		SendConfigure(ShownMode(), ShownItem(), ShownFull() ? TargetCapacity(ShownItem()) : ACargoTubeStation::FullTarget);
		return;
	}
}

void UCargoTubeStationWidget::Refresh()
{
	ACargoTubeStation* station = mStation.Get();
	if (!station) return;

	const double now = FPlatformTime::Seconds();
	if (mHasPending && (now > mPendingUntil || (station->GetMode() == mPendingMode && station->GetItem() == mPendingItem
		&& station->GetTargetSetting() == mPendingTarget)))
		mHasPending = false;
	if (mHasPendingSupplier && (now > mPendingSupplierUntil || station->GetLinkedSupplier() == mPendingSupplier.Get()))
		mHasPendingSupplier = false;

	const ECargoStationMode mode = ShownMode();
	const TSubclassOf<UFGItemDescriptor> item = ShownItem();
	const int32 target = ShownTargetAmount();
	const bool request = mode == ECargoStationMode::Request;
	if (mFullLabel) mFullLabel->SetColorAndOpacity(FSlateColor(ShownFull() ? Orange : Muted));
	const bool supply = mode == ECargoStationMode::Supply;

	// Tray.
	for (int32 i = 0; i < mModeButtons.Num(); ++i) SetSelected(mModeButtons[i], i == static_cast<int32>(mode));
	mTargetRow->SetVisibility(request ? ESlateVisibility::Visible : ESlateVisibility::Hidden);
	mSupplierRow->SetVisibility(request ? ESlateVisibility::Visible : ESlateVisibility::Hidden);
	ACargoTubeStation* linkedSupplier = ShownSupplier();
	const FText supplierButtonText = linkedSupplier ? FText::FromString(linkedSupplier->GetStationName()) : LOCTEXT("SupplierAuto", "Automatic");
	if (!supplierButtonText.EqualTo(mShownSupplierButtonText))
	{
		mShownSupplierButtonText = supplierButtonText;
		SetButtonText(mSupplierButton, supplierButtonText);
		SetTip(mSupplierButton, supplierButtonText);   // the full name when it ends in an ellipsis
	}
	if (!request) SetPickingSupplier(false);
	mItemList->SetVisibility(request && !mPickingSupplier ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	mSupplierList->SetVisibility(request && mPickingSupplier ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (supply) UpdateServedList();
	// Show the current value unless the player is typing in the field.
	if (mTargetEdit && !mTargetEdit->HasKeyboardFocus())
		mTargetEdit->SetText(FText::AsNumber(target / UnitScale(station), &FNumberFormattingOptions::DefaultNoGrouping()));
	// Standby switch: its own SetStandbyButtonBrush(productionIsPaused) draws the state (and keeps the rocker's
	// size; setting the texture by hand resized the image off-centre). Standby = Off mode.
	if (mStandby)
	{
		const bool paused = mode == ECargoStationMode::Off;
		if (paused != mStandbyShownPaused || !mStandbyInitialised)
		{
			mStandbyShownPaused = paused;
			mStandbyInitialised = true;
			if (!CallWith<FBoolProperty>(mStandby, TEXT("SetStandbyButtonBrush"), paused))
				if (UImage* image = Cast<UImage>(mStandby->GetWidgetFromName(TEXT("mButtonImage"))))
					if (UTexture2D* texture = LoadObject<UTexture2D>(nullptr, paused ? CargoTubeVanillaUI::StandbyPressed : CargoTubeVanillaUI::StandbyUnpressed))
						image->SetBrushFromTexture(texture, false);
		}
	}

	// Layout per mode: Request picks one item and a target; Supply shows what it holds instead.
	if (mode != mLastShownMode)
	{
		mLastShownMode = mode;
		const ESlateVisibility requestOnly = request ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
		const ESlateVisibility supplyOnly = supply ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
		mSearchField->SetVisibility(requestOnly);
		// The right panel: the item picker (or supplier list) in Request, the served stations in Supply.
		mItemScroll->SetVisibility(request || supply ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		mServedList->SetVisibility(supplyOnly);
		mServedLabel->SetVisibility(supplyOnly);
		if (!supply) mServedEmpty->SetVisibility(ESlateVisibility::Collapsed);
		// Supply: one card row (no Port / Pod cards), so the panels take the second row's space.
		if (mPortCardBg) mPortCardBg->SetVisibility(supply || request ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		if (mPodCardBg) mPodCardBg->SetVisibility(supply ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		// Request has no Port card: the Pod card takes the whole row. Standby keeps them side by side.
		auto moveTo = [](UWidget* w, float left, float width)
		{
			if (UCanvasPanelSlot* slot = w ? Cast<UCanvasPanelSlot>(w->Slot) : nullptr)
			{
				slot->SetPosition(FVector2D(left, slot->GetPosition().Y));
				if (width > 0.f) slot->SetSize(FVector2D(width, slot->GetSize().Y));
			}
		};
		moveTo(mPodCardBg, request ? 330.f : 650.f, request ? 640.f : 320.f);
		moveTo(mPodCard.Icon, request ? 340.f : 660.f, -1.f);
		moveTo(mPodCard.Box, request ? 380.f : 700.f, request ? 580.f : 260.f);
		ApplyPanelLayout(supply);
		// The requested-item slot has nothing to show for a supply station.
		mSlotOverlay->SetVisibility(supply ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		if (mSlotRecess) mSlotRecess->SetVisibility(supply ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		if (mSlotLabel) mSlotLabel->SetVisibility(supply ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		if (mSlotLabel) CallWith<FTextProperty>(mSlotLabel, TEXT("SetLabelText"), request ? LOCTEXT("SlotRequest", "Request") : LOCTEXT("SlotAny", "Any Item"));
		mLastShownItem = nullptr;   // re-apply the slot icon
	}
	if (mNameEdit && !mNameEdit->HasKeyboardFocus()) mNameEdit->SetText(FText::FromString(station->GetStationName()));

	// The slot: the requested item's icon over the empty frame (Request), the empty frame otherwise.
	const bool showSlotIcon = request && item;
	if (showSlotIcon) mSlotIcon->SetBrushFromTexture(UFGItemDescriptor::GetSmallIcon(item), false);
	mSlotIcon->SetVisibility(showSlotIcon ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
	if (item != mLastShownItem)
	{
		mLastShownItem = item;
		for (const FItemRow& row : mRows)
			if (UTextBlock* name = row.Name.Get()) name->SetColorAndOpacity(FSlateColor(row.Item == item ? Orange : White));
	}

	// Supplier list: the selection and each station's live state.
	if (mPickingSupplier)
	{
		const FVector here = station->GetActorLocation();
		FNumberFormattingOptions kmFormat;
		kmFormat.SetMaximumFractionalDigits(1);
		for (const FSupplierRow& row : mSupplierRows)
		{
			UTextBlock* name = row.Name.Get();
			UTextBlock* detail = row.Detail.Get();
			if (!name || !detail) continue;
			ACargoTubeStation* s = row.Station.Get();
			const bool selected = row.Automatic ? !linkedSupplier : (s && s == linkedSupplier);
			name->SetColorAndOpacity(FSlateColor(selected ? Orange : White));
			if (row.Automatic) continue;
			if (!s)
			{
				detail->SetText(LOCTEXT("SupplierGone", "Dismantled"));
				continue;
			}
			name->SetText(FText::FromString(s->GetStationName()));
			const float m = FVector::Dist(s->GetActorLocation(), here) / 100.f;
			const FText distance = m < 1000.f ? FText::Format(LOCTEXT("DistM", "{0} m"), FMath::RoundToInt(m))
				: FText::Format(LOCTEXT("DistKm", "{0} km"), FText::AsNumber(m / 1000.f, &kmFormat));
			const FText stock = s->GetMode() != ECargoStationMode::Supply ? LOCTEXT("SupplierNotSupplying", "not in Supply mode")
				: item ? FText::Format(LOCTEXT("SupplierHolds", "holds {0} {1}"), AmountText(s, s->GetStockOf(item)), UFGItemDescriptor::GetItemName(item))
				: s->IsFluidStation() ? FText::Format(LOCTEXT("SupplierHoldsFluid", "holds {0}"), AmountText(s, s->GetStock()))
				: FText::Format(LOCTEXT("SupplierHoldsAny", "holds {0} items"), s->GetStock());
			detail->SetText(FText::Format(LOCTEXT("SupplierDetail", "{0} away, {1}"), distance, stock));
			SetTip(detail, detail->GetText());
		}
	}

	// Big value: pods out of the station's pods with the pod icon (Request; the slot below already shows the
	// requested item), the station's modules with the module icon (Supply), or the most held item with its icon (Off).
	TSubclassOf<UFGItemDescriptor> bigItem = nullptr;
	UTexture2D* big = nullptr;
	if (request) big = LoadObject<UTexture2D>(nullptr, CargoTubeVanillaUI::IconPod);
	else if (supply) big = LoadObject<UTexture2D>(nullptr, station->IsFluidStation() ? CargoTubeVanillaUI::IconFluidModule : CargoTubeVanillaUI::IconModule);
	else
	{
		TArray<FItemAmount> held;
		station->GetHeldItems(held);
		if (held.Num()) bigItem = held[0].ItemClass;
		big = bigItem ? UFGItemDescriptor::GetBigIcon(bigItem) : nullptr;
	}
	// No icon = hidden (the placeholder drew as an empty grey box). Hidden, not collapsed, so the text stays put.
	if (big) mItemIcon->SetBrushFromTexture(big, false);
	mItemIcon->SetVisibility(big ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
	mItemText->SetText(request ? FText::Format(LOCTEXT("PodsOut", "Pods: {0}/{1}"),
			station->GetPodsOut(), station->GetWantedPodCount())
		: supply ? FText::Format(LOCTEXT("ModuleCount", "Modules: {0}"), station->GetModuleCount())
		: bigItem ? UFGItemDescriptor::GetItemName(bigItem) : LOCTEXT("Empty", "Empty"));
	// Stock: the demand icon while requesting (stock / target), the storage icon otherwise.
	if (UTexture2D* stockTex = LoadObject<UTexture2D>(nullptr, request ? CargoTubeVanillaUI::IconDemand : CargoTubeVanillaUI::IconStorage))
		mStockIcon->SetBrushFromTexture(stockTex, false);
	SetTip(mItemText, mItemText->GetText());   // the name may be cut to two lines, see AddIconValue

	// Left column.
	const bool linked = station->IsLinkedToTube();
	ECargoPodState podState = ECargoPodState::IdleAtHome;
	int32 podCargo = 0;
	const bool hasPod = station->GetPodStatus(podState, podCargo);
	mStatusText->SetText(supply ? LOCTEXT("Supplying", "Supplying") : request ? LOCTEXT("Requesting", "Requesting") : LOCTEXT("StandbyStatus", "Standby"));
	if (UTexture2D* icon = LoadObject<UTexture2D>(nullptr, supply ? CargoTubeVanillaUI::IconOut : request ? CargoTubeVanillaUI::IconIn : CargoTubeVanillaUI::IconEnroute))
		mStatusIcon->SetBrushFromTexture(icon, false);
	mStatusIcon->SetColorAndOpacity(mode == ECargoStationMode::Off ? Muted : FLinearColor::White);
	mTubeText->SetText(linked ? LOCTEXT("Linked", "Linked") : LOCTEXT("NotLinked", "Not linked: build it beside a cargo tube"));

	const FText na = LOCTEXT("NA", "N/A");
	FText podShort = na;
	if (hasPod)
	{
		switch (podState)
		{
		case ECargoPodState::IdleAtHome: podShort = LOCTEXT("PodShortIdle", "Docked"); break;
		case ECargoPodState::ToSupplier: podShort = LOCTEXT("PodShortOut", "En route"); break;
		case ECargoPodState::Loading: podShort = LOCTEXT("PodShortLoading", "At supplier"); break;
		case ECargoPodState::ToHome: podShort = FText::Format(LOCTEXT("PodShortHome", "Returning, {0}"), podCargo); break;
		case ECargoPodState::Unloading: podShort = LOCTEXT("PodShortUnloading", "Unloading"); break;
		case ECargoPodState::Docking: podShort = LOCTEXT("PodShortDocking", "Docking"); break;
		case ECargoPodState::Undocking: podShort = LOCTEXT("PodShortUndocking", "Undocking"); break;
		case ECargoPodState::WaitingForDock: podShort = LOCTEXT("PodShortWaiting", "Waiting"); break;
		case ECargoPodState::Parking: podShort = LOCTEXT("PodShortParking", "To its bay"); break;
		case ECargoPodState::Unparking: podShort = LOCTEXT("PodShortUnparking", "To the hatch"); break;
		}
	}
	else if (request) podShort = linked ? LOCTEXT("PodLaunching", "Launching") : LOCTEXT("PodNeedsTube", "Needs a tube");
	auto setValue = [](UTextBlock* t, const FText& v) { t->SetText(v); SetTip(t, v); };
	auto clock = [](float seconds)
	{
		const int32 s = FMath::Max(0, FMath::RoundToInt(seconds));
		return FText::FromString(FString::Printf(TEXT("%d:%02d"), s / 60, s % 60));
	};
	// Stock (and target), the pod with its speed, trip time, throughput.
	setValue(mStockText, request ? FText::Format(LOCTEXT("StockOfTarget", "{0} / {1}"), AmountText(station, station->GetStock()), AmountText(station, target))
		: station->IsFluidStation() ? AmountText(station, station->GetStock())
		: FText::Format(LOCTEXT("StockValue", "{0} items"), station->GetStock()));
	const FText noSupplier = !linkedSupplier ? LOCTEXT("TripUnknown", "No supplier")
		: linkedSupplier->GetMode() != ECargoStationMode::Supply ? LOCTEXT("TripLinkedOff", "Supplier not supplying")
		: LOCTEXT("TripLinkedNoRoute", "No route to supplier");
	// Full cycle: undock, ride there, dock, load, undock, ride back, dock, unload.
	const float roundTrip = station->GetRoundTripSeconds();
	setValue(mTargetInfoText, !request ? na : roundTrip < 0.f ? noSupplier
		: FText::Format(LOCTEXT("RoundTripTime", "Round trip {0}"), clock(roundTrip)));
	// The pod due back first, or the pod's state while none is out on a trip.
	const float trip = station->GetTripSeconds();
	setValue(mPodText, !request ? na : station->IsPodOut() && trip >= 0.f
		? (trip <= 0.f ? LOCTEXT("BackSoon", "Back soon") : FText::Format(LOCTEXT("BackIn", "Back in {0}"), clock(trip)))
		: podShort);
	const float oneWay = station->GetOneWaySeconds();
	setValue(mOneWayText, !request ? na : oneWay < 0.f ? noSupplier
		: FText::Format(LOCTEXT("OneWayTime", "One way {0}"), clock(oneWay)));
	// One way, round trip and the pod are a requester's own trips: hide the whole cell (icon + value) otherwise.
	// Hidden, not collapsed: each cell is placed on its own, so nothing would move into the gap anyway.
	for (UTextBlock* tripValue : { mOneWayText.Get(), mTargetInfoText.Get(), mPodText.Get() })
	{
		// AddIconValue: value -> size box -> the cell's vertical box.
		UWidget* cell = tripValue->GetParent() ? tripValue->GetParent()->GetParent() : nullptr;
		if (cell) cell->SetVisibility(request ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Hidden);
	}
	FNumberFormattingOptions oneDecimal;
	oneDecimal.SetMaximumFractionalDigits(1);
	// Fluid: units/min shown as m3/min.
	const FText rate = station->IsFluidStation()
		? FText::Format(LOCTEXT("RateFluid", "{0} m³"), FText::AsNumber(station->GetThroughputPerMin() / 1000.f, &oneDecimal))
		: FText::AsNumber(station->GetThroughputPerMin(), &oneDecimal);
	setValue(mCargoText, request ? (station->GetThroughputPerMin() <= 0.f ? na : station->IsThroughputMeasured()
			? FText::Format(LOCTEXT("RateMeasured", "{0}/min"), rate) : FText::Format(LOCTEXT("RateEstimated", "~{0}/min est."), rate))
		: supply ? FText::Format(LOCTEXT("RateSent", "{0}/min out"), rate) : na);
	mErrorText->SetVisibility(now < mErrorUntil ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);

	// Cards.
	const bool fluidStation = station->IsFluidStation();
	mModeCard.Value->SetText(supply ? (fluidStation ? LOCTEXT("ModeSupplyFluidText", "Supply: takes in whatever fluid its pipe carries; pods take what they need")
			: LOCTEXT("ModeSupplyText", "Supply: takes anything its input belt brings; pods take what they need"))
		: request ? FText::Format(fluidStation ? LOCTEXT("ModeRequestFluidText", "Request: {0} up to {1}, fetched by its pod from {2}; it pumps out through its pipe")
				: LOCTEXT("ModeRequestText", "Request: {0} up to {1}, fetched by its pod from {2}; the output belt drains it"),
			item ? UFGItemDescriptor::GetItemName(item) : (fluidStation ? LOCTEXT("NoFluidPicked", "(pick a fluid)") : LOCTEXT("NoItemPicked", "(pick an item)")),
			AmountText(station, target),
			linkedSupplier ? FText::FromString(linkedSupplier->GetStationName()) : LOCTEXT("ModeNearestSupplier", "the nearest supplier"))
		: LOCTEXT("ModeOffText", "Standby: nothing comes in or goes out"));
	mPortCard.Value->SetText(fluidStation
		? (mode == ECargoStationMode::Supply ? LOCTEXT("PortFluidIn", "Pipe port: pulls fluid in (Supply)")
			: mode == ECargoStationMode::Request ? LOCTEXT("PortFluidOut", "Pipe port: pumps fluid out (Request)")
			: LOCTEXT("PortFluidOff", "Pipe port: idle in Standby"))
		: PortText(station->GetPortState(), mode));
	for (FCard* card : {&mModeCard, &mPortCard})
		SetTip(card->Value, card->Value->GetText());
	const FText podLine = hasPod ? PodStateText(podState, podCargo, item, station->GetPodSpeedKmh())
		: request ? (linked ? LOCTEXT("PodCardLaunching", "Launching from this station") : LOCTEXT("PodCardNeedsTube", "Needs a linked tube"))
		: LOCTEXT("PodCardNone", "None: only request stations own a pod");
	// With modules there are several pods: the line describes the busiest one, prefixed with how many are out.
	mPodCard.Value->SetText(station->GetPodCount() > 1
		? FText::Format(LOCTEXT("PodCardMany", "{0} of {1} out. {2}"), station->GetPodsOut(), station->GetPodCount(), podLine)
		: podLine);
	SetTip(mPodCard.Value, mPodCard.Value->GetText());
	// A supply station has no use for the port and pod cards, a request station none for the port card: hide them.
	for (FCard* card : {&mPortCard, &mPodCard})
	{
		const bool hide = supply || (request && card == &mPortCard);
		const ESlateVisibility vis = hide ? ESlateVisibility::Collapsed : ESlateVisibility::Visible;
		card->Icon->SetVisibility(vis);
		card->Box->SetVisibility(vis);
	}
	RefreshFluidView();
}

void UCargoTubeStationWidget::NativeTick(const FGeometry& geometry, float dt)
{
	Super::NativeTick(geometry, dt);
	if (!mBound)
	{
		BindStation();
		return;
	}
	if (!mStation.IsValid())
	{
		CloseWindow();   // dismantled while open
		return;
	}
	if (mWindow)
	{
		// Second route for tab clicks: act only when the window's own index changes (it may never change if the window
		// leaves switching to its owner, and then must not undo a click that came through OnTabButtonClicked).
		const int32 polled = CallReadOutInt(mWindow, TEXT("GetActiveTabIndex"), mPolledTab);
		if (polled != mPolledTab)
		{
			mPolledTab = polled;
			SetActiveTab(polled);
		}
	}
	ApplyFilter();
	BindPlayerInventory();
	mRefreshTimer -= dt;
	if (mRefreshTimer <= 0.f)
	{
		mRefreshTimer = RefreshSeconds;
		Refresh();
	}
}

FReply UCargoTubeStationWidget::NativeOnKeyDown(const FGeometry& geometry, const FKeyEvent& keyEvent)
{
	const FKey key = keyEvent.GetKey();
	if (!keyEvent.IsRepeat() && FPlatformTime::Seconds() - mOpenedAt > CloseKeyGraceSeconds)
	{
		// Typing in a text field (search, target) must not close the window: not "e" in "steel", and not Esc,
		// which the field itself uses to cancel the edit.
		const TSharedPtr<SWidget> focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		const bool typing = focused.IsValid() && (focused->GetType() == TEXT("SEditableText") || focused->GetType() == TEXT("SMultiLineEditableText"));
		if (!typing && key == EKeys::Escape)
		{
			CloseWindow();
			return FReply::Handled();
		}
		if (!typing && mCloseKeys.Contains(key))
		{
			CloseWindow();
			return FReply::Handled();
		}
	}
	return Super::NativeOnKeyDown(geometry, keyEvent);
}

void UCargoTubeStationWidget::OnTargetTextChanged(const FText& text)
{
	FString digits;
	for (const TCHAR c : text.ToString())
		if (FChar::IsDigit(c)) digits.AppendChar(c);
	digits = digits.Left(7);
	if (digits != text.ToString()) mTargetEdit->SetText(FText::FromString(digits));   // re-enters with digits only, a no-op
}

void UCargoTubeStationWidget::OnTargetTextCommitted(const FText& text, ETextCommit::Type commitMethod)
{
	// Enter or focus loss commits; Esc (OnCleared) cancels and the next refresh shows the current value again.
	if (commitMethod == ETextCommit::OnCleared || !mStation.IsValid()) return;
	const TSubclassOf<UFGItemDescriptor> item = ShownItem();
	int64 typed = 0;
	LexFromString(typed, *text.ToString());
	// Fluid stations take m3 in the field; the station counts inventory units (1000 per m3).
	const int32 scale = UnitScale(mStation.Get());
	const int32 value = static_cast<int32>(FMath::Clamp<int64>(typed * scale, 0, item ? TargetCapacity(item) : TNumericLimits<int32>::Max()));
	mTargetEdit->SetText(FText::AsNumber(value / scale, &FNumberFormattingOptions::DefaultNoGrouping()));
	// Typing a number turns Full off, but only a changed one: clicking in and out of the field while Full (it shows
	// the capacity) must not.
	if (value != ShownTargetAmount()) SendConfigure(ShownMode(), item, value);
}

void UCargoTubeStationWidget::OnNameCommitted(const FText& text, ETextCommit::Type commitMethod)
{
	if (commitMethod == ETextCommit::OnCleared || !mStation.IsValid()) return;   // Esc: the next refresh shows the name again
	if (!UCargoTubeRemoteCallObject::RequestSetName(GetOwningPlayer(), mStation.Get(), text.ToString()))
	{
		mErrorText->SetText(LOCTEXT("NameFailed", "Could not send the name to the server."));
		mErrorUntil = FPlatformTime::Seconds() + 4.0;
	}
}

UFGInventoryComponent* UCargoTubeStationWidget::PlayerInventory() const
{
	const APlayerController* pc = GetOwningPlayer();
	const AFGCharacterPlayer* character = pc ? Cast<AFGCharacterPlayer>(pc->GetPawn()) : nullptr;
	return character ? character->GetInventory() : nullptr;
}

namespace
{
	/** Every widget under `root`, descending into child user widgets' own trees and named slots. */
	void CollectWidgets(UUserWidget* root, TArray<UWidget*>& out, int32 depth = 0)
	{
		if (!root || !root->WidgetTree || depth > 12) return;
		root->WidgetTree->ForEachWidget([&](UWidget* w)
		{
			if (!w) return;
			out.Add(w);
			if (UUserWidget* child = Cast<UUserWidget>(w)) CollectWidgets(child, out, depth + 1);
		});
	}
}

void UCargoTubeStationWidget::BindPlayerInventory()
{
	// Vanilla: Widget_Window_DarkMode creates Widget_PlayerInventoryAddon; its Widget_Inventory grid shows the
	// player's inventory. Find every Widget_Inventory bound to the player's inventory component anywhere in the
	// window and bind its OnSlotMoved. Retried twice a second until found (the window creates it on its own time).
	const double now = FPlatformTime::Seconds();
	if (mPlayerBound || !mWindow || now < mNextPlayerSearchAt) return;
	mNextPlayerSearchAt = now + 0.5;
	++mPlayerSearches;
	UFGInventoryComponent* player = PlayerInventory();
	UClass* inventoryClass = LoadClass<UUserWidget>(nullptr, CargoTubeVanillaUI::Inventory);
	if (!player || !inventoryClass) return;
	TArray<UWidget*> all;
	CollectWidgets(mWindow, all);
	for (UWidget* w : all)
	{
		if (!w->IsA(inventoryClass) || w == mInventoryWidget) continue;
		FObjectPropertyBase* prop = FindFProperty<FObjectPropertyBase>(w->GetClass(), TEXT("mInventoryComponent"));
		if (!prop || prop->GetObjectPropertyValue_InContainer(w) != player) continue;
		const bool bound = BindDispatcher(w, TEXT("OnSlotMoved"), this, GET_FUNCTION_NAME_CHECKED(UCargoTubeStationWidget, OnPlayerSlotMoved));
		mPlayerGrids.Add(Cast<UUserWidget>(w));
		UE_LOG(LogCargoTube, Log, TEXT("Station UI: player grid %s found (outer %s), OnSlotMoved %s"), *w->GetName(),
			*GetNameSafe(w->GetTypedOuter<UUserWidget>()), bound ? TEXT("bound") : TEXT("NOT bound"));
	}
	if (mPlayerGrids.Num())
	{
		mPlayerBound = true;
		return;
	}
	if (mPlayerSearches % 10 == 1)
		UE_LOG(LogCargoTube, Log, TEXT("Station UI: player inventory grid not found yet (search %d, %d widgets scanned)"), mPlayerSearches, all.Num());
}

UUserWidget* UCargoTubeStationWidget::FindSlotUnder(const FVector2D& at, bool& outFromStation) const
{
	auto search = [&at](const UUserWidget* grid) -> UUserWidget*
	{
		const UPanelWidget* slots = grid ? Cast<UPanelWidget>(grid->GetWidgetFromName(TEXT("mSlots"))) : nullptr;
		if (!slots) return nullptr;
		for (int32 i = 0; i < slots->GetChildrenCount(); ++i)
			if (UUserWidget* slot = Cast<UUserWidget>(slots->GetChildAt(i)); slot && slot->IsVisible() && slot->GetCachedGeometry().IsUnderLocation(at))
				return slot;
		return nullptr;
	};
	outFromStation = true;
	if (UUserWidget* slot = search(mInventoryWidget)) return slot;
	outFromStation = false;
	for (const TWeakObjectPtr<UUserWidget>& grid : mPlayerGrids)
		if (UUserWidget* slot = search(grid.Get())) return slot;
	return nullptr;
}

void UCargoTubeStationWidget::OnGlobalDoubleClick(const FVector2D& at)
{
	bool fromStation = false;
	UUserWidget* slot = FindSlotUnder(at, fromStation);
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: double click %s"), slot ? (fromStation ? TEXT("on a station slot") : TEXT("on a player slot")) : TEXT("not on a slot"));
	if (!slot) return;
	mLastNativeMoveAt = FPlatformTime::Seconds();
	MoveAllFromSlot(slot, fromStation);
}

void UCargoTubeStationWidget::OnGlobalDragRelease(const FVector2D& at, TSharedPtr<FDragDropOperation> content)
{
	if (!content.IsValid() || !content->IsOfType<FUMGDragDropOp>() || !mStation.IsValid()) return;
	const UDragDropOperation* op = StaticCastSharedPtr<FUMGDragDropOp>(content)->GetOperation();
	UUserWidget* source = op ? Cast<UUserWidget>(op->Payload) : nullptr;
	UClass* slotClass = LoadClass<UUserWidget>(nullptr, CargoTubeVanillaUI::InventorySlot);
	if (!source || !slotClass || !source->IsA(slotClass))
	{
		UE_LOG(LogCargoTube, Log, TEXT("Station UI: drag released, payload %s is not an inventory slot"), op ? *GetNameSafe(op->Payload) : TEXT("none"));
		return;
	}
	FObjectPropertyBase* invProp = FindFProperty<FObjectPropertyBase>(source->GetClass(), TEXT("mCachedInventoryComponent"));
	const UObject* sourceInventory = invProp ? invProp->GetObjectPropertyValue_InContainer(source) : nullptr;
	const bool fromStation = sourceInventory == mStation->GetStationInventory();
	const bool fromPlayer = sourceInventory && sourceInventory == PlayerInventory();
	auto over = [&at](const UWidget* w) { return w && w->IsVisible() && w->GetCachedGeometry().IsUnderLocation(at); };
	bool overPlayer = over(mPlayerAddon);
	for (const TWeakObjectPtr<UUserWidget>& grid : mPlayerGrids) overPlayer |= over(grid.Get());
	const bool overStation = over(mInventoryScroll ? mInventoryScroll.Get() : mInventoryWidget.Get());
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: drag released from %s over %s"), fromStation ? TEXT("station") : fromPlayer ? TEXT("player") : TEXT("elsewhere"),
		overStation ? TEXT("station grid") : overPlayer ? TEXT("player grid") : TEXT("neither grid"));
	if ((fromStation && overPlayer) || (fromPlayer && overStation))
	{
		mLastNativeMoveAt = FPlatformTime::Seconds();
		MoveFromSlot(source, fromStation);
	}
}

void UCargoTubeStationWidget::MoveAllFromSlot(UUserWidget* slot, bool fromStation)
{
	ACargoTubeStation* station = mStation.Get();
	UFGInventoryComponent* player = PlayerInventory();
	FIntProperty* idxProp = slot ? FindFProperty<FIntProperty>(slot->GetClass(), TEXT("mSlotIdx")) : nullptr;
	if (!station || !player || !idxProp) return;
	UFGInventoryComponent* from = fromStation ? station->GetStationInventory() : player;
	UFGInventoryComponent* to = fromStation ? player : station->GetStationInventory();
	FInventoryStack stack;
	if (!from->GetStackFromIndex(idxProp->GetPropertyValue_InContainer(slot), stack) || !stack.HasItems()) return;
	const bool sent = UCargoTubeRemoteCallObject::RequestMoveAllOfType(GetOwningPlayer(), station, from, to, stack.Item.GetItemClass());
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: move all %s %s: %s"), *GetNameSafe(stack.Item.GetItemClass()),
		fromStation ? TEXT("to the player") : TEXT("into the station"), sent ? TEXT("sent") : TEXT("refused"));
	if (sent) CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::MassTransfer);
	else
	{
		mErrorText->SetText(fromStation ? LOCTEXT("TakeAllFailed", "Nothing moved: no room in your inventory.")
			: LOCTEXT("PutAllFailed", "Nothing moved: this station does not take that item here."));
		mErrorUntil = FPlatformTime::Seconds() + 3.0;
	}
}

void UCargoTubeStationWidget::OnStationSlotMoved(UUserWidget* SourceInventorySlot)
{
	const bool duplicate = FPlatformTime::Seconds() - mLastNativeMoveAt < 0.5;
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: OnSlotMoved from the station grid%s"), duplicate ? TEXT(" (already handled)") : TEXT(""));
	if (!duplicate) MoveFromSlot(SourceInventorySlot, true);
}

void UCargoTubeStationWidget::OnPlayerSlotMoved(UUserWidget* SourceInventorySlot)
{
	const bool duplicate = FPlatformTime::Seconds() - mLastNativeMoveAt < 0.5;
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: OnSlotMoved from the player grid%s"), duplicate ? TEXT(" (already handled)") : TEXT(""));
	if (!duplicate) MoveFromSlot(SourceInventorySlot, false);
}

void UCargoTubeStationWidget::MoveFromSlot(UUserWidget* slot, bool fromStation)
{
	ACargoTubeStation* station = mStation.Get();
	UFGInventoryComponent* player = PlayerInventory();
	if (!station || !player || !slot) return;
	FIntProperty* idxProp = FindFProperty<FIntProperty>(slot->GetClass(), TEXT("mSlotIdx"));
	if (!idxProp) return;
	const int32 index = idxProp->GetPropertyValue_InContainer(slot);
	UFGInventoryComponent* from = fromStation ? station->GetStationInventory() : player;
	UFGInventoryComponent* to = fromStation ? player : station->GetStationInventory();
	// Vanilla double-click: the slot's ShouldGrabllAllOfType says "all of this item" (Widget_UseableBase then calls
	// Server_GrabAllItemsFromInventory with the item). Same here, through our RCO, both directions.
	FInventoryStack stack;
	if (CallReadOutBool(slot, TEXT("ShouldGrabllAllOfType")) && from->GetStackFromIndex(index, stack) && stack.HasItems())
	{
		if (UCargoTubeRemoteCallObject::RequestMoveAllOfType(GetOwningPlayer(), station, from, to, stack.Item.GetItemClass()))
			CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::MassTransfer);
		return;
	}
	const bool sent = UCargoTubeRemoteCallObject::RequestMoveStack(GetOwningPlayer(), station, from, index, to);
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: move stack %d %s: %s"), index, fromStation ? TEXT("to the player") : TEXT("into the station"),
		sent ? TEXT("sent") : TEXT("refused"));
	if (!sent)
	{
		mErrorText->SetText(fromStation ? LOCTEXT("TakeFailed", "Nothing moved: no room in your inventory.")
			: LOCTEXT("PutFailed", "Nothing moved: this station does not take that item here."));
		mErrorUntil = FPlatformTime::Seconds() + 3.0;
	}
}

void UCargoTubeStationWidget::OnWindowTabClicked(int32 ButtonIndex)
{
	SetActiveTab(ButtonIndex);
}

void UCargoTubeStationWidget::BuildHeaderTabs()
{
	FObjectPropertyBase* containerProp = mWindow ? FindProp<FObjectPropertyBase>(mWindow, TEXT("Widget_TabsContainer")) : nullptr;
	UUserWidget* container = containerProp ? Cast<UUserWidget>(containerProp->GetObjectPropertyValue_InContainer(mWindow)) : nullptr;
	FObjectPropertyBase* canvasProp = container ? FindProp<FObjectPropertyBase>(container, TEXT("mContainer")) : nullptr;
	UCanvasPanel* bar = canvasProp ? Cast<UCanvasPanel>(canvasProp->GetObjectPropertyValue_InContainer(container)) : nullptr;
	UClass* buttonClass = LoadVanilla(CargoTubeVanillaUI::TabButton);
	if (!bar || !buttonClass)
	{
		UE_LOG(LogCargoTube, Warning, TEXT("Station UI: no tab bar to put the header tabs in (container %s, bar %s)"),
			container ? TEXT("found") : TEXT("missing"), bar ? TEXT("found") : TEXT("missing"));
		return;
	}
	// The window's own single title button: hidden, ours replace it.
	for (int32 i = 0; i < bar->GetChildrenCount(); ++i)
		if (UWidget* child = bar->GetChildAt(i)) child->SetVisibility(ESlateVisibility::Collapsed);

	const TPair<FText, const TCHAR*> tabs[] = {
		{LOCTEXT("Title", "Cargo Tube Station"), CargoTubeVanillaUI::TabIcon},
		{LOCTEXT("TransportTab", "Pioneer Transport"), CargoTubeVanillaUI::TransportTabIcon},
	};
	constexpr float TabWidth = 240.f;
	constexpr float TabHeight = 36.f;
	for (int32 i = 0; i < UE_ARRAY_COUNT(tabs); ++i)
	{
		UUserWidget* button = CreateWidget<UUserWidget>(this, buttonClass);
		if (!button) continue;
		UCanvasPanelSlot* slot = bar->AddChildToCanvas(button);
		slot->SetAnchors(FAnchors(0.f, 0.f));
		slot->SetAlignment(FVector2D::ZeroVector);
		slot->SetPosition(FVector2D(i * TabWidth, 0.f));
		slot->SetSize(FVector2D(TabWidth, TabHeight));
		CallWith<FTextProperty>(button, TEXT("SetTitle"), tabs[i].Key);
		if (UTexture2D* icon = LoadAsset<UTexture2D>(tabs[i].Value)) CallWithObject(button, TEXT("SetIcon"), icon);
		BindClick(button, TEXT("mButton"), MakeAction(ECargoUIAction::HeaderTab, i));
		mHeaderTabs.Add(button);
	}
	RefreshHeaderTabs();
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: header tabs built (%d)"), mHeaderTabs.Num());
}

void UCargoTubeStationWidget::RefreshHeaderTabs()
{
	for (int32 i = 0; i < mHeaderTabs.Num(); ++i)
		if (mHeaderTabs[i]) CallWith<FBoolProperty>(mHeaderTabs[i], TEXT("SetActive"), i == mActiveTab);
}

void UCargoTubeStationWidget::SetActiveTab(int32 tab)
{
	tab = FMath::Clamp(tab, 0, 1);
	if (tab == mActiveTab || !mTravel) return;
	mActiveTab = tab;
	const bool transport = tab == 1;
	mCanvas->SetVisibility(transport ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	mTravel->SetShown(transport);
	RefreshHeaderTabs();
	// The player inventory beside the window belongs to the station tab.
	if (mWindow) CallWith<FBoolProperty>(mWindow, TEXT("SetInventoryVisibility"), !transport);
	CargoTubeSound::PlayUI(GetOwningPlayer(), CargoTubeSound::Click);
	UE_LOG(LogCargoTube, Log, TEXT("Station UI: %s tab"), transport ? TEXT("pioneer transport") : TEXT("station"));
}

void UCargoTubeStationWidget::OnGlobalPointerDown(const FVector2D& at)
{
	if (mTravel && mActiveTab == 1) mTravel->OnPointerDown(at);
}

void UCargoTubeStationWidget::OnGlobalPointerMove(const FVector2D& at, bool leftDown)
{
	if (mTravel && mActiveTab == 1) mTravel->OnPointerMove(at, leftDown);
}

void UCargoTubeStationWidget::OnGlobalPointerUp(const FVector2D& at)
{
	if (mTravel && mActiveTab == 1) mTravel->OnPointerUp(at);
}

void UCargoTubeStationWidget::CloseWindow()
{
	if (AFGPlayerController* pc = Cast<AFGPlayerController>(GetOwningPlayer()))
		if (UFGGameUI* ui = pc->GetGameUI())
			if (ui->PopWidget(this)) return;
	RemoveFromParent();
}

#undef LOCTEXT_NAMESPACE
