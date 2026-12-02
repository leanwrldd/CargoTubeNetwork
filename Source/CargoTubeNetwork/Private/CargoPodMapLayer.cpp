#include "CargoPodMapLayer.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "CargoPod.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeTravelPanel.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "FGMapFunctionLibrary.h"
#include "FGMinimapCaptureActor.h"
#include "Rendering/DrawElements.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/SLeafWidget.h"

namespace
{
	// Same pieces and colours as the transport tab's pod dots (CargoTubeMapOverlay.cpp).
	const TCHAR* MapClassPath = TEXT("/Game/FactoryGame/Interface/UI/Minimap/Widget_Map.Widget_Map_C");
	const TCHAR* DotPath = TEXT("/Game/FactoryGame/Interface/UI/Assets/Map/MapCompass_StaticActor_Background.MapCompass_StaticActor_Background");
	const TCHAR* RingPath = TEXT("/Game/FactoryGame/Interface/UI/Assets/Map/MapCompass_Circle_Border.MapCompass_Circle_Border");
	const FLinearColor CargoColor(0.85f, 0.85f, 0.85f);
	const FLinearColor PassengerColor(0.35f, 0.85f, 1.f);
	constexpr float ScanSeconds = 0.5f;

	UWidget* ReadWidget(const UObject* obj, FName name)
	{
		const FObjectPropertyBase* prop = obj ? CastField<FObjectPropertyBase>(obj->GetClass()->FindPropertyByName(name)) : nullptr;
		UWidget* w = prop ? Cast<UWidget>(prop->GetObjectPropertyValue_InContainer(obj)) : nullptr;
		if (!w)
			if (const UUserWidget* user = Cast<UUserWidget>(obj)) w = user->GetWidgetFromName(name);
		return w;
	}

	/** World position -> 0..1 across the game's map square (as UCargoTubeTravelPanel::ToMap). */
	bool ToMap(UWorld* world, const FVector& location, FVector2D& out)
	{
		if (AFGMinimapCaptureActor* capture = UFGMapFunctionLibrary::GetMinimapCaptureActor(world))
		{
			out = UFGMapFunctionLibrary::GetNormalizedPosition(capture, location);
			return true;
		}
		FVector2D min, max;
		UFGMapFunctionLibrary::GetWorldBounds(world, min, max);
		if (max.X - min.X < 1.0 || max.Y - min.Y < 1.0) return false;
		out = FVector2D((location.X - min.X) / (max.X - min.X), (location.Y - min.Y) / (max.Y - min.Y));
		return true;
	}

	/** Same pods as the transport tab: out on the tubes. Docked and parked ones sit in their station. */
	bool IsOut(ECargoPodState s)
	{
		return s == ECargoPodState::ToSupplier || s == ECargoPodState::ToHome || s == ECargoPodState::PassengerRide
			|| s == ECargoPodState::WaitingForDock;
	}
}

class SCargoPodMapLayer : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCargoPodMapLayer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, UCargoPodMapLayer* owner)
	{
		Owner = owner;
		ForceVolatile(true);   // pods move and the map pans and zooms under us every frame
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(1.f, 1.f); }

	virtual int32 OnPaint(const FPaintArgs& args, const FGeometry& g, const FSlateRect& culling, FSlateWindowElementList& out, int32 layer,
		const FWidgetStyle& style, bool parentEnabled) const override
	{
		const UCargoPodMapLayer* o = Owner.Get();
		const UWidget* image = o ? o->MapImage.Get() : nullptr;
		UWorld* world = o ? o->GetWorld() : nullptr;
		if (!image || !world) return layer;
		const FGeometry& imageGeo = image->GetCachedGeometry();
		const FVector2D size = imageGeo.GetLocalSize();
		if (size.X < 1.0 || size.Y < 1.0) return layer;

		// Only inside the map's viewport, never over the panels around it.
		const UWidget* viewport = o->Viewport.Get();
		const bool clip = viewport && viewport->GetCachedGeometry().GetLocalSize().X >= 1.0;
		if (clip) out.PushClip(FSlateClippingZone(viewport->GetCachedGeometry()));

		for (TActorIterator<ACargoPod> it(world); it; ++it)
		{
			if (!IsOut(it->GetState())) continue;
			FVector2D n;
			if (!ToMap(world, it->GetActorLocation(), n)) continue;
			const FVector2f c(g.AbsoluteToLocal(imageGeo.LocalToAbsolute(n * size)));
			const bool passenger = it->IsPassengerPod();
			const float r = passenger ? 4.5f : 3.5f;
			FSlateDrawElement::MakeBox(out, layer, g.ToPaintGeometry(FVector2f(r * 2.f + 2.f, r * 2.f + 2.f), FSlateLayoutTransform(c - FVector2f(r + 1.f, r + 1.f))),
				&o->mRingBrush, ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, 0.7f));
			FSlateDrawElement::MakeBox(out, layer + 1, g.ToPaintGeometry(FVector2f(r * 2.f, r * 2.f), FSlateLayoutTransform(c - FVector2f(r, r))),
				&o->mDotBrush, ESlateDrawEffect::None, passenger ? PassengerColor : CargoColor);
		}

		if (clip) out.PopClip();
		return layer + 2;
	}

private:
	TWeakObjectPtr<UCargoPodMapLayer> Owner;
};

TSharedRef<SWidget> UCargoPodMapLayer::RebuildWidget()
{
	auto brush = [](UTexture2D* texture)
	{
		FSlateBrush b;
		if (texture)
		{
			b.SetResourceObject(texture);
			b.ImageSize = FVector2D(texture->GetSizeX(), texture->GetSizeY());
		}
		b.DrawAs = ESlateBrushDrawType::Image;
		return b;
	};
	mDot = LoadObject<UTexture2D>(nullptr, DotPath);
	mRing = LoadObject<UTexture2D>(nullptr, RingPath);
	mDotBrush = brush(mDot);
	mRingBrush = brush(mRing ? mRing.Get() : mDot.Get());
	mSlate = SNew(SCargoPodMapLayer, this);
	return mSlate.ToSharedRef();
}

void UCargoPodMapLayer::ReleaseSlateResources(bool releaseChildren)
{
	Super::ReleaseSlateResources(releaseChildren);
	mSlate.Reset();
}

// ------------------------------------------------------------------ subsystem

bool UCargoPodMapLayerSubsystem::ShouldCreateSubsystem(UObject* outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(outer);
}

bool UCargoPodMapLayerSubsystem::DoesSupportWorldType(const EWorldType::Type type) const
{
	return type == EWorldType::Game || type == EWorldType::PIE;
}

void UCargoPodMapLayerSubsystem::Tick(float dt)
{
	mScanIn -= dt;
	if (mScanIn > 0.f) return;
	mScanIn = ScanSeconds;

	UClass* mapClass = LoadClass<UUserWidget>(nullptr, MapClassPath);
	UWorld* world = GetWorld();
	if (!mapClass || !world) return;
	mDone.RemoveAll([](const TWeakObjectPtr<UUserWidget>& w) { return !w.IsValid(); });
	for (TObjectIterator<UUserWidget> it(RF_ClassDefaultObject | RF_ArchetypeObject, true); it; ++it)
	{
		UUserWidget* map = *it;
		if (!map->IsA(mapClass) || map->GetWorld() != world || mDone.Contains(map)) continue;
		mDone.Add(map);
		// The transport tab's own map already draws pods (UCargoTubeMapOverlay).
		if (map->GetTypedOuter<UCargoTubeTravelPanel>()) continue;
		Inject(map);
	}
}

void UCargoPodMapLayerSubsystem::Inject(UUserWidget* map)
{
	UWidget* image = ReadWidget(map, TEXT("mMap"));
	UWidget* viewport = ReadWidget(map, TEXT("mMapScrollContainer"));
	if (!image || !map->WidgetTree)
	{
		UE_LOG(LogCargoTube, Warning, TEXT("Map dots: %s has no mMap image, no pod dots on it"), *GetNameSafe(map));
		return;
	}
	// Right above the map's viewport if it sits in a panel that layers children, else on top of the whole widget.
	UPanelWidget* host = viewport ? viewport->GetParent() : nullptr;
	if (!Cast<UOverlay>(host) && !Cast<UCanvasPanel>(host)) host = Cast<UPanelWidget>(map->WidgetTree->RootWidget);
	if (!host || !host->CanAddMoreChildren())
	{
		UE_LOG(LogCargoTube, Warning, TEXT("Map dots: no panel to add to in %s"), *GetNameSafe(map));
		return;
	}

	UCargoPodMapLayer* dots = map->WidgetTree->ConstructWidget<UCargoPodMapLayer>();
	dots->MapImage = image;
	dots->Viewport = viewport;
	dots->SetVisibility(ESlateVisibility::HitTestInvisible);
	UPanelSlot* slot = host->AddChild(dots);
	if (UOverlaySlot* overlay = Cast<UOverlaySlot>(slot))
	{
		overlay->SetHorizontalAlignment(HAlign_Fill);
		overlay->SetVerticalAlignment(VAlign_Fill);
	}
	else if (UCanvasPanelSlot* canvas = Cast<UCanvasPanelSlot>(slot))
	{
		canvas->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
		canvas->SetOffsets(FMargin(0.f));
		canvas->SetZOrder(1000);
	}
	UE_LOG(LogCargoTube, Log, TEXT("Map dots: added to %s (in %s %s)"), *GetNameSafe(map), *GetNameSafe(host->GetClass()), *GetNameSafe(host));
}
