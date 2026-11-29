#include "CargoPassengerHud.h"

#include "Blueprint/WidgetTree.h"
#include "CargoPod.h"
#include "CargoTubeStation.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"

#define LOCTEXT_NAMESPACE "CargoPassengerHud"

namespace
{
	const TCHAR* FontPath = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");
	const TCHAR* BoxPath = TEXT("/Game/FactoryGame/Interface/UI/Assets/Shared/WindowWidget/RectangleBackground_Rounded.RectangleBackground_Rounded");
	const FLinearColor Orange(0.78f, 0.29f, 0.05f);
	const FLinearColor White(1.f, 1.f, 1.f);
	const FLinearColor Muted(0.55f, 0.55f, 0.55f);
	constexpr float Width = 440.f;

	FText Clock(float seconds)
	{
		const int32 s = FMath::Max(0, FMath::RoundToInt(seconds));
		return FText::FromString(FString::Printf(TEXT("%d:%02d"), s / 60, s % 60));
	}
}

TSharedRef<SWidget> UCargoPassengerHud::RebuildWidget()
{
	if (WidgetTree && !mBuilt) BuildTree();
	return Super::RebuildWidget();
}

void UCargoPassengerHud::BuildTree()
{
	mBuilt = true;
	SetVisibility(ESlateVisibility::HitTestInvisible);
	FSlateFontInfo font = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	if (UObject* fontObject = LoadObject<UObject>(nullptr, FontPath)) font = FSlateFontInfo(fontObject, 10.f, TEXT("Regular"));
	auto text = [&](float size, const FLinearColor& color, FName face = TEXT("Regular"))
	{
		UTextBlock* t = WidgetTree->ConstructWidget<UTextBlock>();
		FSlateFontInfo f = font;
		f.Size = size;
		if (f.FontObject) f.TypefaceFontName = face;
		t->SetFont(f);
		t->SetColorAndOpacity(FSlateColor(color));
		return t;
	};
	auto boxBrush = [](const FLinearColor& tint)
	{
		FSlateBrush b;
		if (UTexture2D* tex = LoadObject<UTexture2D>(nullptr, BoxPath))
		{
			b.SetResourceObject(tex);
			b.DrawAs = ESlateBrushDrawType::Box;
			b.Margin = FMargin(0.4f);
		}
		b.TintColor = FSlateColor(tint);
		return b;
	};

	UCanvasPanel* canvas = WidgetTree->ConstructWidget<UCanvasPanel>();
	WidgetTree->RootWidget = canvas;

	UBorder* panel = WidgetTree->ConstructWidget<UBorder>();
	panel->SetBrush(boxBrush(FLinearColor(0.015f, 0.015f, 0.015f, 0.82f)));
	panel->SetPadding(FMargin(18.f, 12.f));
	UVerticalBox* column = WidgetTree->ConstructWidget<UVerticalBox>();
	panel->SetContent(column);

	UTextBlock* header = text(9.f, Orange, TEXT("SemiBold"));
	header->SetText(LOCTEXT("Header", "PIONEER TRANSPORT"));
	column->AddChildToVerticalBox(header);

	mDestination = text(18.f, White);
	mDestination->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	mDestination->SetClipping(EWidgetClipping::ClipToBounds);
	column->AddChildToVerticalBox(mDestination)->SetPadding(FMargin(0.f, 2.f, 0.f, 6.f));

	UHorizontalBox* stats = WidgetTree->ConstructWidget<UHorizontalBox>();
	mSpeed = text(11.f, Orange);
	stats->AddChildToHorizontalBox(mSpeed)->SetVerticalAlignment(VAlign_Center);
	USpacer* spacer = WidgetTree->ConstructWidget<USpacer>();
	stats->AddChildToHorizontalBox(spacer)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	mEta = text(11.f, White);
	stats->AddChildToHorizontalBox(mEta)->SetVerticalAlignment(VAlign_Center);
	column->AddChildToVerticalBox(stats);

	// Route progress: an orange fill and a dark rest, sized by fill weights.
	USizeBox* barBox = WidgetTree->ConstructWidget<USizeBox>();
	barBox->SetHeightOverride(6.f);
	UHorizontalBox* bar = WidgetTree->ConstructWidget<UHorizontalBox>();
	UImage* fill = WidgetTree->ConstructWidget<UImage>();
	fill->SetBrush(boxBrush(Orange));
	mFillSlot = bar->AddChildToHorizontalBox(fill);
	mFillSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UImage* rest = WidgetTree->ConstructWidget<UImage>();
	rest->SetBrush(boxBrush(FLinearColor(1.f, 1.f, 1.f, 0.08f)));
	mEmptySlot = bar->AddChildToHorizontalBox(rest);
	mEmptySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	barBox->SetContent(bar);
	column->AddChildToVerticalBox(barBox)->SetPadding(FMargin(0.f, 6.f, 0.f, 6.f));

	mStatus = text(9.f, Muted);
	mStatus->SetText(LOCTEXT("Look", "Move the mouse to look around"));
	column->AddChildToVerticalBox(mStatus);

	USizeBox* sized = WidgetTree->ConstructWidget<USizeBox>();
	sized->SetWidthOverride(Width);
	sized->SetContent(panel);
	UCanvasPanelSlot* slot = canvas->AddChildToCanvas(sized);
	slot->SetAnchors(FAnchors(0.5f, 0.f));
	slot->SetAlignment(FVector2D(0.5f, 0.f));
	slot->SetPosition(FVector2D(0.f, 48.f));
	slot->SetAutoSize(true);
}

void UCargoPassengerHud::NativeTick(const FGeometry& geometry, float dt)
{
	Super::NativeTick(geometry, dt);
	const ACargoPod* pod = mPod.Get();
	if (!pod || !mDestination) return;
	const ACargoTubeStation* destination = pod->GetPassengerDestination();
	mDestination->SetText(destination ? FText::FromString(destination->GetStationName()) : LOCTEXT("Somewhere", "Destination"));
	mSpeed->SetText(FText::Format(LOCTEXT("Speed", "{0} km/h"), FText::AsNumber(FMath::RoundToInt(pod->GetSpeedCmPerSec() * 0.036f))));
	const float eta = pod->GetPassengerEtaSeconds();
	switch (pod->GetState())
	{
	case ECargoPodState::PassengerBoarding: mStatus->SetText(LOCTEXT("Boarding", "Sealing the hatch...")); break;
	case ECargoPodState::Undocking: mStatus->SetText(LOCTEXT("Undocking", "Departing")); break;
	case ECargoPodState::Docking:
	case ECargoPodState::PassengerArrived: mStatus->SetText(LOCTEXT("Arriving", "Arriving")); break;
	default: mStatus->SetText(LOCTEXT("Look", "Move the mouse to look around")); break;
	}
	mEta->SetText(eta < 0.f ? FText::GetEmpty() : FText::Format(LOCTEXT("Eta", "Arrival in {0}"), Clock(eta)));
	// Ease the bar between replicated steps.
	mShownProgress = FMath::FInterpTo(mShownProgress, pod->GetPassengerProgress(), dt, 4.f);
	FSlateChildSize fillSize(ESlateSizeRule::Fill);
	fillSize.Value = FMath::Max(mShownProgress, 0.0001f);
	FSlateChildSize restSize(ESlateSizeRule::Fill);
	restSize.Value = FMath::Max(1.f - mShownProgress, 0.0001f);
	mFillSlot->SetSize(fillSize);
	mEmptySlot->SetSize(restSize);
}

#undef LOCTEXT_NAMESPACE
