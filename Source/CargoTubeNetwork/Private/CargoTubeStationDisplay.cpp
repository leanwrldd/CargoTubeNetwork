#include "CargoTubeStationDisplay.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Camera/PlayerCameraManager.h"
#include "CargoPod.h"
#include "CargoTubeConstants.h"
#include "CargoTubeNetwork.h"
#include "CargoTubeSettings.h"
#include "CargoTubeStation.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/Font.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FGTimeSubsystem.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Resources/FGItemDescriptor.h"
#include "Styling/CoreStyle.h"

namespace CargoBoard
{
	FLinearColor Hex(const TCHAR* hex) { return FLinearColor::FromSRGBColor(FColor::FromHex(hex)); }

	// Night-sky airport board: deep navy, warm amber and white type, pastel status colours.
	const FLinearColor Screen = Hex(TEXT("0C1430"));
	const FLinearColor Header = Hex(TEXT("142050"));
	const FLinearColor Footer = Hex(TEXT("091027"));
	const FLinearColor Stripe = Hex(TEXT("111B3E"));
	const FLinearColor Tile = Hex(TEXT("1B2650"));
	const FLinearColor TileEdge = Hex(TEXT("070C1F"));
	const FLinearColor Pill = Hex(TEXT("1F2D63"));
	const FLinearColor Dim = Hex(TEXT("2A3870"));
	const FLinearColor Accent = Hex(TEXT("FF9F43"));
	const FLinearColor Amber = Hex(TEXT("FFC53D"));
	const FLinearColor White = Hex(TEXT("F5F2EA"));
	const FLinearColor Muted = Hex(TEXT("8391BE"));
	const FLinearColor Green = Hex(TEXT("5EE58E"));
	const FLinearColor Sky = Hex(TEXT("62CBFF"));
	const FLinearColor Orange = Hex(TEXT("FF8B4A"));
	const FLinearColor Red = Hex(TEXT("FF5D72"));
	const FLinearColor Lavender = Hex(TEXT("BBA6FF"));
	const FLinearColor Grey = Hex(TEXT("8A93B5"));
	const FLinearColor Heart = Hex(TEXT("FF74A6"));
	// Mascot.
	const FLinearColor PodBody = Hex(TEXT("FFA048"));
	const FLinearColor PodBand = Hex(TEXT("E5782A"));
	const FLinearColor PodShine = Hex(TEXT("FFD69A"));
	const FLinearColor PodEye = Hex(TEXT("1E1B33"));
	const FLinearColor PodCheek = Hex(TEXT("FF7EAA"));

	const TCHAR* const MonoFontPath = TEXT("/Engine/EngineFonts/DroidSansMono.DroidSansMono");
	const TCHAR* const UiFontPath = TEXT("/Game/FactoryGame/Interface/Font/DescriptionText.DescriptionText");
	const TCHAR* const CubePath = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* const FrameMaterialPath = TEXT("/CargoTubeNetwork/Materials/M_CT_Steel_Dark.M_CT_Steel_Dark");
	const TCHAR* const TrimMaterialPath = TEXT("/CargoTubeNetwork/Materials/M_CT_Paint_Orange.M_CT_Paint_Orange");
	const TCHAR* const Alphabet = TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");

	// Board size on the wall, cm. It sits between the service-level flange (lip top 6.05 m) and the hall window
	// sills (8.22 m), clear of the pilasters at x = +-4 m (Art/Models/build_cargotube_models.py, build_station_base).
	constexpr float ScreenWidthCm = 600.f;
	constexpr float ScreenHeightCm = ScreenWidthCm * UCargoTubeStationDisplayWidget::CanvasHeight / UCargoTubeStationDisplayWidget::CanvasWidth;
	constexpr float BorderCm = 10.f;
	constexpr float HousingDepthCm = 12.f;
	constexpr float StandoffCm = 8.f;   // clears the orange band round the hall (5 cm proud)
	constexpr float CentreZCm = 713.f;
	constexpr float WallYCm = CargoTube::StationDepthCm * 0.5f - 55.f;   // flat outer wall (ST_WYO)

	constexpr float NearCm = 6000.f;    // full frame rate inside this
	constexpr float FarCm = 15000.f;    // hidden beyond this
	constexpr float PageSeconds = 8.f;
	constexpr int32 MaxRows = 12;

	// Row layout (canvas px): flap cells per column and where each column starts.
	constexpr float CellW = 28.f, CellH = 48.f, CellGap = 3.f;
	constexpr int32 CodeCells = 5, PlaceCells = 14, CargoCells = 11, StatusCells = 9, EtaCells = 5;
	constexpr float CodeX = 22.f;
	constexpr float PlaceX = 195.f;
	constexpr float IconX = 647.f;
	constexpr float CargoX = 705.f;
	constexpr float LedX = 1064.f;
	constexpr float StatusX = 1088.f;
	constexpr float EtaX = 1385.f;
	constexpr float RowsTop = 116.f;
	constexpr float RowPitch = 72.f;
	constexpr float FooterTop = 412.f;

	enum class EFlapKey : int32 { Code, Place, Cargo, Status, Eta, Count };

	FName RowKey(int32 slot, EFlapKey field)
	{
		static TArray<FName> keys = []
		{
			TArray<FName> out;
			for (int32 s = 0; s < UCargoTubeStationDisplayWidget::RowsPerPage; ++s)
				for (int32 f = 0; f < static_cast<int32>(EFlapKey::Count); ++f)
					out.Add(FName(*FString::Printf(TEXT("row%d.%d"), s, f)));
			return out;
		}();
		return keys[slot * static_cast<int32>(EFlapKey::Count) + static_cast<int32>(field)];
	}
	const FName NoticeKey(TEXT("notice"));
	const FName HoursKey(TEXT("hours"));
	const FName MinutesKey(TEXT("minutes"));

	FString Upper(const FString& s) { return s.ToUpper(); }

	/** "IH" for "Iron Hub": the first letter of the first two words, else the first two letters; "CT" with none. */
	FString StationCode(const ACargoTubeStation* station)
	{
		const FString& name = station ? station->GetStationName() : FString();
		TArray<FString> words;
		name.ParseIntoArrayWS(words);
		FString code;
		for (const FString& word : words)
		{
			for (TCHAR c : word)
				if (FChar::IsAlnum(c)) { code.AppendChar(FChar::ToUpper(c)); break; }
			if (code.Len() == 2) return code;
		}
		bool skippedFirst = false;
		for (TCHAR c : name)
		{
			if (!FChar::IsAlnum(c)) continue;
			if (!skippedFirst && code.Len() == 1) { skippedFirst = true; continue; }   // already the first word's letter
			code.AppendChar(FChar::ToUpper(c));
			if (code.Len() == 2) return code;
		}
		return code.Len() == 2 ? code : FString(TEXT("CT"));
	}

	FString Clock(float seconds)
	{
		if (seconds <= 0.f) return TEXT("DUE");
		const int32 s = FMath::CeilToInt(seconds);
		if (s >= 3600) return FString::Printf(TEXT("%dH%02d"), s / 3600, (s % 3600) / 60);
		return FString::Printf(TEXT("%d:%02d"), s / 60, s % 60);
	}

	FString Amount(const ACargoTubeStation* station, int32 units)
	{
		if (!station || !station->IsFluidStation()) return FText::AsNumber(units).ToString();
		FNumberFormattingOptions format;
		format.SetMaximumFractionalDigits(1);
		return FText::AsNumber(units / 1000.f, &format).ToString() + TEXT(" m3");
	}

	FString ItemName(TSubclassOf<UFGItemDescriptor> item)
	{
		return item ? UFGItemDescriptor::GetItemName(item).ToString() : FString();
	}

	bool AtHome(ECargoPodState state)
	{
		return state == ECargoPodState::IdleAtHome || state == ECargoPodState::Parking || state == ECargoPodState::Unparking
			|| state == ECargoPodState::Unloading;
	}

	/** Pods by owning station (pods are spawned with their home station as owner, which replicates). */
	TMap<const AActor*, TArray<const ACargoPod*>> PodsByStation(UWorld* world)
	{
		TMap<const AActor*, TArray<const ACargoPod*>> out;
		for (TActorIterator<ACargoPod> it(world); it; ++it)
			if (IsValid(*it) && it->GetOwner()) out.FindOrAdd(it->GetOwner()).Add(*it);
		for (auto& pair : out)
			pair.Value.Sort([](const ACargoPod& a, const ACargoPod& b) { return a.GetUniqueID() < b.GetUniqueID(); });
		return out;
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Widget
// ---------------------------------------------------------------------------------------------------------------

struct UCargoTubeStationDisplayWidget::FPainter
{
	const FGeometry& Geometry;
	FSlateWindowElementList& Out;
	int32 Layer;
	const UCargoTubeStationDisplayWidget& W;

	// Layers: elements of different kinds on one layer may batch out of order, so each pass gets its own.
	enum : int32 { Back = 0, Panel = 1, Tiles = 2, Ink = 3, Over = 4, Top = 5 };

	FPaintGeometry Rect(float x, float y, float w, float h) const
	{
		return Geometry.ToPaintGeometry(FVector2f(w, h), FSlateLayoutTransform(FVector2f(x, y)));
	}
	void Box(float x, float y, float w, float h, const FLinearColor& c, int32 layer) const
	{
		FSlateDrawElement::MakeBox(Out, Layer + layer, Rect(x, y, w, h), W.mSolidBrush.Get(), ESlateDrawEffect::None, c);
	}
	void Round(float x, float y, float w, float h, float r, const FLinearColor& c, int32 layer) const
	{
		FSlateDrawElement::MakeBox(Out, Layer + layer, Rect(x, y, w, h), W.RoundBrush(FMath::Min(r, FMath::Min(w, h) * 0.5f)), ESlateDrawEffect::None, c);
	}
	void Image(float x, float y, float w, float h, const FSlateBrush* brush, int32 layer) const
	{
		if (brush) FSlateDrawElement::MakeBox(Out, Layer + layer, Rect(x, y, w, h), brush, ESlateDrawEffect::None, FLinearColor::White);
	}
	void Text(float x, float y, const FString& s, const FSlateFontInfo& font, const FLinearColor& c, int32 layer) const
	{
		if (!s.IsEmpty()) FSlateDrawElement::MakeText(Out, Layer + layer, Rect(x, y, 4000.f, 400.f), s, font, ESlateDrawEffect::None, c);
	}
	FVector2f Measure(const FString& s, const FSlateFontInfo& font) const
	{
		if (s.IsEmpty() || !FSlateApplication::IsInitialized()) return FVector2f::ZeroVector;
		const FVector2D size = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(s, font);
		return FVector2f(size.X, size.Y);
	}
	/** Text centred on (cx, cy). */
	void TextCentred(float cx, float cy, const FString& s, const FSlateFontInfo& font, const FLinearColor& c, int32 layer) const
	{
		const FVector2f size = Measure(s, font);
		Text(cx - size.X * 0.5f, cy - size.Y * 0.5f, s, font, c, layer);
	}
};

void UCargoTubeStationDisplayWidget::EnsureFonts()
{
	using namespace CargoBoard;
	if (mFontsReady) return;
	mFontsReady = true;
	mSolidBrush = MakeUnique<FSlateColorBrush>(FLinearColor::White);

	UObject* mono = LoadObject<UObject>(nullptr, MonoFontPath);
	UObject* ui = LoadObject<UObject>(nullptr, UiFontPath);
	if (!mono) UE_LOG(LogCargoTube, Warning, TEXT("Station display: %s did not load, using the Slate mono font"), MonoFontPath);
	if (!ui) UE_LOG(LogCargoTube, Warning, TEXT("Station display: %s did not load, using the Slate default font"), UiFontPath);
	auto monoFont = [mono](float size) { return mono ? FSlateFontInfo(mono, size) : FCoreStyle::GetDefaultFontStyle("Mono", size); };
	auto uiFont = [ui](float size, const TCHAR* typeface)
	{
		return ui ? FSlateFontInfo(ui, size, FName(typeface)) : FCoreStyle::GetDefaultFontStyle(FName(typeface), size);
	};
	mMono = monoFont(26.f);
	mMonoBig = monoFont(38.f);
	mClockFont = monoFont(30.f);
	mTitleFont = uiFont(30.f, TEXT("Bold"));
	mNameFont = uiFont(26.f, TEXT("Bold"));
	mSmallFont = uiFont(15.f, TEXT("Regular"));
	mLabelFont = uiFont(13.f, TEXT("SemiBold"));
	mTickerFont = uiFont(21.f, TEXT("SemiBold"));
	mBadgeFont = uiFont(11.f, TEXT("Bold"));
	mZzzFont = uiFont(16.f, TEXT("Bold"));
	mDetailFont = uiFont(18.f, TEXT("Regular"));
	mStockFont = uiFont(19.f, TEXT("Bold"));
}

const FSlateBrush* UCargoTubeStationDisplayWidget::RoundBrush(float radius) const
{
	using namespace CargoBoard;
	const int32 key = FMath::Max(0, FMath::RoundToInt(radius * 2.f));   // half-pixel steps
	if (const TUniquePtr<FSlateBrush>* found = mRoundBrushes.Find(key)) return found->Get();
	return mRoundBrushes.Add(key, MakeUnique<FSlateRoundedBoxBrush>(FLinearColor::White, key * 0.5f)).Get();
}

const FSlateBrush* UCargoTubeStationDisplayWidget::IconBrush(UTexture2D* icon) const
{
	using namespace CargoBoard;
	if (!icon) return nullptr;
	if (const TUniquePtr<FSlateBrush>* found = mIconBrushes.Find(icon)) return found->Get();
	TUniquePtr<FSlateBrush> brush = MakeUnique<FSlateBrush>();
	brush->SetResourceObject(icon);
	brush->ImageSize = FVector2D(64.f, 64.f);
	brush->DrawAs = ESlateBrushDrawType::Image;
	return mIconBrushes.Add(icon, MoveTemp(brush)).Get();
}

float UCargoTubeStationDisplayWidget::TextWidth(const FString& text, const FSlateFontInfo& font) const
{
	using namespace CargoBoard;
	if (text.IsEmpty() || !FSlateApplication::IsInitialized()) return 0.f;
	return static_cast<float>(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(text, font).X);
}

FString UCargoTubeStationDisplayWidget::Fit(const FString& text, const FSlateFontInfo& font, float maxWidth) const
{
	using namespace CargoBoard;
	if (TextWidth(text, font) <= maxWidth) return text;
	FString out = text;
	while (out.Len() > 1 && TextWidth(out + TEXT("..."), font) > maxWidth) out.LeftChopInline(1);
	return out.TrimEnd() + TEXT("...");
}

void UCargoTubeStationDisplayWidget::SetFlap(FName key, const FString& text, double now)
{
	using namespace CargoBoard;
	FFlap& flap = mFlaps.FindOrAdd(key);
	if (flap.Target == text && flap.ChangedAt > -100.0) return;
	flap.Previous = flap.ChangedAt > -100.0 ? flap.Target : FString();   // a brand-new field flips in from blank
	flap.Target = text;
	flap.ChangedAt = now;
}

void UCargoTubeStationDisplayWidget::UpdatePage(double now)
{
	using namespace CargoBoard;
	mPageCount = FMath::Max(1, FMath::DivideAndRoundUp(mData.Rows.Num(), RowsPerPage));
	if (mPage >= mPageCount)
	{
		mPage = 0;
		mPageSince = now;
	}
	else if (mPageCount > 1 && now - mPageSince >= PageSeconds)
	{
		mPage = (mPage + 1) % mPageCount;
		mPageSince = now;
	}
	for (int32 slot = 0; slot < RowsPerPage; ++slot)
	{
		const int32 index = mPage * RowsPerPage + slot;
		static const FCargoBoardRow Empty;
		const FCargoBoardRow& row = mData.Rows.IsValidIndex(index) ? mData.Rows[index] : Empty;
		SetFlap(RowKey(slot, EFlapKey::Code), row.Code, now);
		SetFlap(RowKey(slot, EFlapKey::Place), row.Place, now);
		SetFlap(RowKey(slot, EFlapKey::Cargo), row.Cargo, now);
		SetFlap(RowKey(slot, EFlapKey::Status), row.Status, now);
		SetFlap(RowKey(slot, EFlapKey::Eta), row.Eta, now);
	}
}

void UCargoTubeStationDisplayWidget::SetData(FCargoBoardData&& data, double now)
{
	using namespace CargoBoard;
	EnsureFonts();
	mData = MoveTemp(data);
	mHeldIcons.Reset();
	for (const FCargoBoardRow& row : mData.Rows)
		if (row.Icon) mHeldIcons.AddUnique(row.Icon);
	UpdatePage(now);
	SetFlap(NoticeKey, mData.Rows.IsEmpty() ? mData.Notice : FString(), now);
	SetFlap(HoursKey, mData.Hours >= 0 ? FString::Printf(TEXT("%02d"), mData.Hours) : FString(), now);
	SetFlap(MinutesKey, mData.Hours >= 0 ? FString::Printf(TEXT("%02d"), mData.Minutes) : FString(), now);
}

void UCargoTubeStationDisplayWidget::PaintFlaps(FPainter& p, FName key, float x, float y, int32 cells, float cellW, float cellH,
	float gap, const FSlateFontInfo& font, const FLinearColor& color, bool alignRight) const
{
	using namespace CargoBoard;
	const FFlap* flap = mFlaps.Find(key);
	auto pad = [cells, alignRight](const FString& s)
	{
		const FString cut = s.Left(cells);
		return alignRight ? cut.LeftPad(cells) : cut.RightPad(cells);
	};
	const FString target = pad(flap ? flap->Target : FString());
	const FString previous = pad(flap ? flap->Previous : FString());
	const double now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	const double elapsed = flap ? now - flap->ChangedAt : 100.0;
	const uint32 seed = GetTypeHash(key);
	const int32 alphabetLen = FCString::Strlen(Alphabet);

	for (int32 i = 0; i < cells; ++i)
	{
		const float cx = x + i * (cellW + gap);
		p.Round(cx, y, cellW, cellH, 4.f, Tile, FPainter::Tiles);
		TCHAR ch = target[i];
		// Real split-flaps only turn the tiles whose letter changes, each settling a moment after its left neighbour.
		const double settle = 0.18 + i * 0.045 + ((seed + i * 13) % 5) * 0.035;
		const bool flipping = previous[i] != target[i] && elapsed < settle;
		if (flipping) ch = Alphabet[(seed + i * 7 + static_cast<uint32>(now * 24.0)) % alphabetLen];
		if (ch != TEXT(' '))
		{
			const FString glyph(1, &ch);
			const FVector2f size = p.Measure(glyph, font);
			p.Text(cx + (cellW - size.X) * 0.5f, y + (cellH - size.Y) * 0.5f + 1.f, glyph, font, color, FPainter::Ink);
		}
		if (flipping) p.Box(cx, y, cellW, cellH * 0.5f, FLinearColor(0.f, 0.f, 0.f, 0.35f), FPainter::Over);
		p.Box(cx, y + cellH * 0.5f - 1.f, cellW, 2.f, TileEdge, FPainter::Over);   // the flap's hinge line
	}
}

void UCargoTubeStationDisplayWidget::PaintHeart(FPainter& p, float x, float y, float pixel, const FLinearColor& color) const
{
	using namespace CargoBoard;
	static const TCHAR* Rows[] = { TEXT(".XX.XX."), TEXT("XXXXXXX"), TEXT("XXXXXXX"), TEXT(".XXXXX."), TEXT("..XXX.."), TEXT("...X...") };
	for (int32 r = 0; r < UE_ARRAY_COUNT(Rows); ++r)
		for (int32 c = 0; Rows[r][c]; ++c)
			if (Rows[r][c] == TEXT('X')) p.Box(x + c * pixel, y + r * pixel, pixel, pixel, color, FPainter::Ink);
}

void UCargoTubeStationDisplayWidget::PaintMascot(FPainter& p, float x, float y, double t) const
{
	using namespace CargoBoard;
	// A little cargo pod with a face. Bobs gently, blinks every few seconds, naps while the station is closed.
	const bool asleep = mData.Kind == FCargoBoardData::EKind::Closed;
	const float bob = asleep ? FMath::Sin(t * 1.2) * 1.f : FMath::Sin(t * 2.4) * 2.f;
	const float by = y + 18.f + bob;

	if (mData.bPodsMoving && !asleep)   // speed lines behind it
		for (int32 k = 0; k < 3; ++k)
		{
			const float len = 9.f + 5.f * FMath::Sin(t * 9.0 + k * 1.7);
			p.Round(x + 13.f - len, by + 12.f + k * 9.f, len, 3.f, 1.5f, Sky * FLinearColor(1.f, 1.f, 1.f, 0.8f), FPainter::Panel);
		}

	// Antenna with a blinking tip.
	p.Box(x + 46.f, by - 10.f, 2.f, 10.f, PodEye, FPainter::Panel);
	const bool tipOn = asleep ? false : FMath::Fmod(t, 1.4) < 0.7;
	p.Round(x + 43.f, by - 16.f, 8.f, 8.f, 4.f, tipOn ? Green : Dim, FPainter::Tiles);

	p.Round(x + 14.f, by, 66.f, 44.f, 22.f, PodBody, FPainter::Panel);
	p.Round(x + 20.f, by + 30.f, 54.f, 6.f, 3.f, PodBand, FPainter::Tiles);
	p.Round(x + 27.f, by + 5.f, 22.f, 6.f, 3.f, PodShine, FPainter::Tiles);

	const bool blink = asleep || FMath::Fmod(t + x * 0.01, 4.3) < 0.14;
	for (const float ex : { 34.f, 53.f })
	{
		if (blink) p.Round(x + ex - 1.f, by + 17.f, 9.f, 3.f, 1.5f, PodEye, FPainter::Ink);
		else
		{
			p.Round(x + ex, by + 12.f, 7.f, 11.f, 3.5f, PodEye, FPainter::Ink);
			p.Box(x + ex + 1.f, by + 13.f, 2.f, 2.f, White, FPainter::Over);
		}
	}
	p.Round(x + 24.f, by + 22.f, 9.f, 5.f, 2.5f, PodCheek, FPainter::Ink);
	p.Round(x + 62.f, by + 22.f, 9.f, 5.f, 2.5f, PodCheek, FPainter::Ink);
	// ":3" mouth, a pixel "w".
	static const TCHAR* Mouth[] = { TEXT("X.....X"), TEXT(".X.X.X."), TEXT("..X.X..") };
	for (int32 r = 0; r < 3; ++r)
		for (int32 c = 0; c < 7; ++c)
			if (Mouth[r][c] == TEXT('X')) p.Box(x + 40.f + c * 2.f, by + 23.f + r * 2.f, 2.f, 2.f, PodEye, FPainter::Ink);

	if (asleep)
		for (int32 k = 0; k < 2; ++k)
		{
			const float phase = FMath::Fmod(t * 0.45 + k * 0.5, 1.0);
			const FLinearColor c = Lavender * FLinearColor(1.f, 1.f, 1.f, 1.f - phase);
			p.Text(x + 74.f + phase * 10.f + k * 6.f, by - 8.f - phase * 16.f - k * 4.f, TEXT("z"), mZzzFont, c, FPainter::Ink);
		}
}

int32 UCargoTubeStationDisplayWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace CargoBoard;
	LayerId = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	if (!mFontsReady || !mSolidBrush) return LayerId;

	// Draw on a fixed canvas, scaled to whatever size the widget component gives us.
	const float scale = AllottedGeometry.GetLocalSize().X / CanvasWidth;
	const FGeometry canvas = AllottedGeometry.MakeChild(FVector2f(CanvasWidth, CanvasHeight), FSlateLayoutTransform(scale));
	FPainter p{canvas, OutDrawElements, LayerId + 1, *this};
	const double t = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	const float W = CanvasWidth, H = CanvasHeight;
	const bool board = mData.Kind == FCargoBoardData::EKind::Arrivals || mData.Kind == FCargoBoardData::EKind::Departures;

	// --- background and header
	p.Box(0.f, 0.f, W, H, Screen, FPainter::Back);
	p.Box(0.f, 0.f, W, 84.f, Header, FPainter::Back);
	p.Box(0.f, 84.f, W, 2.f, Accent, FPainter::Panel);
	PaintMascot(p, 12.f, 6.f, t);
	p.Text(108.f, 6.f, mData.Title, mTitleFont, Amber, FPainter::Ink);
	p.Text(110.f, 51.f, Fit(mData.Subtitle, mSmallFont, 380.f), mSmallFont, Muted, FPainter::Ink);

	if (!mData.StationName.IsEmpty())
	{
		const FString name = Fit(mData.StationName, mNameFont, 480.f);
		const float pw = TextWidth(name, mNameFont) + 64.f;
		const float px = 800.f - pw * 0.5f;
		p.Round(px, 15.f, pw, 54.f, 27.f, Pill, FPainter::Panel);
		p.Round(px + 16.f, 38.f, 8.f, 8.f, 4.f, Accent, FPainter::Tiles);
		p.Round(px + pw - 24.f, 38.f, 8.f, 8.f, 4.f, Accent, FPainter::Tiles);
		p.TextCentred(800.f, 42.f, name, mNameFont, White, FPainter::Ink);
	}

	if (mData.Hours >= 0)   // HH:MM in flap tiles, the colon blinks
	{
		constexpr float cw = 32.f, ch = 54.f, gap = 4.f, cy = 15.f;
		PaintFlaps(p, HoursKey, 1400.f, cy, 2, cw, ch, gap, mClockFont, Amber, false);
		if (FMath::Fmod(t, 1.0) < 0.6)
		{
			p.Round(1477.f, cy + 15.f, 7.f, 7.f, 3.5f, Amber, FPainter::Ink);
			p.Round(1477.f, cy + 32.f, 7.f, 7.f, 3.5f, Amber, FPainter::Ink);
		}
		PaintFlaps(p, MinutesKey, 1494.f, cy, 2, cw, ch, gap, mClockFont, Amber, false);
	}

	// --- flight rows, or a notice
	if (board && !mData.Rows.IsEmpty())
	{
		const bool departures = mData.Kind == FCargoBoardData::EKind::Departures;
		p.Text(CodeX, 92.f, TEXT("FLIGHT"), mLabelFont, Muted, FPainter::Ink);
		p.Text(PlaceX, 92.f, departures ? TEXT("TO") : TEXT("FROM"), mLabelFont, Muted, FPainter::Ink);
		p.Text(IconX, 92.f, TEXT("CARGO"), mLabelFont, Muted, FPainter::Ink);
		p.Text(LedX, 92.f, TEXT("STATUS"), mLabelFont, Muted, FPainter::Ink);
		p.Text(EtaX, 92.f, departures ? TEXT("ARRIVES") : TEXT("ETA"), mLabelFont, Muted, FPainter::Ink);

		for (int32 slot = 0; slot < RowsPerPage; ++slot)
		{
			const float top = RowsTop + slot * RowPitch;
			const float ty = top + 9.f;
			if (slot % 2 == 1) p.Round(10.f, top, W - 20.f, 66.f, 10.f, Stripe, FPainter::Back);
			const int32 index = mPage * RowsPerPage + slot;
			const FCargoBoardRow* row = mData.Rows.IsValidIndex(index) ? &mData.Rows[index] : nullptr;
			const FLinearColor statusColor = row ? row->StatusColor : White;

			PaintFlaps(p, RowKey(slot, EFlapKey::Code), CodeX, ty, CodeCells, CellW, CellH, CellGap, mMono, White, false);
			PaintFlaps(p, RowKey(slot, EFlapKey::Place), PlaceX, ty, PlaceCells, CellW, CellH, CellGap, mMono, White, false);
			PaintFlaps(p, RowKey(slot, EFlapKey::Cargo), CargoX, ty, CargoCells, CellW, CellH, CellGap, mMono, White, false);
			PaintFlaps(p, RowKey(slot, EFlapKey::Status), StatusX, ty, StatusCells, CellW, CellH, CellGap, mMono, statusColor, false);
			PaintFlaps(p, RowKey(slot, EFlapKey::Eta), EtaX, ty, EtaCells, CellW, CellH, CellGap, mMono, Amber, true);

			p.Round(IconX, ty, 48.f, 48.f, 8.f, Tile, FPainter::Tiles);
			if (row && row->bPassenger)   // a tiny pioneer: helmet, visor, suit
			{
				p.Round(IconX + 15.f, ty + 6.f, 18.f, 18.f, 9.f, Amber, FPainter::Ink);
				p.Round(IconX + 18.f, ty + 12.f, 12.f, 6.f, 3.f, PodEye, FPainter::Over);
				p.Round(IconX + 11.f, ty + 26.f, 26.f, 17.f, 8.f, Accent, FPainter::Ink);
			}
			else if (row && row->Icon)
			{
				p.Image(IconX + 4.f, ty + 4.f, 40.f, 40.f, IconBrush(row->Icon), FPainter::Ink);
				if (row->Count > 0)
				{
					const FString count = FText::AsNumber(row->Count).ToString();
					const float bw = TextWidth(count, mBadgeFont) + 10.f;
					p.Round(IconX + 52.f - bw, ty + 34.f, bw, 18.f, 9.f, Amber, FPainter::Over);
					p.TextCentred(IconX + 52.f - bw * 0.5f, ty + 43.f, count, mBadgeFont, PodEye, FPainter::Top);
				}
			}

			// Status LED: steady, or breathing while something is happening at a dock.
			const float cy = ty + CellH * 0.5f;
			if (row && !row->Status.IsEmpty())
			{
				float glow = 1.f;
				if (row->bPulse) glow = 0.45f + 0.55f * (0.5f + 0.5f * FMath::Sin(t * 6.0));
				p.Round(LedX - 4.f, cy - 11.f, 22.f, 22.f, 11.f, statusColor * FLinearColor(1.f, 1.f, 1.f, 0.22f * glow), FPainter::Tiles);
				p.Round(LedX + 1.f, cy - 6.f, 12.f, 12.f, 6.f, statusColor * FLinearColor(1.f, 1.f, 1.f, glow), FPainter::Ink);
			}
			else p.Round(LedX + 1.f, cy - 6.f, 12.f, 12.f, 6.f, Dim, FPainter::Ink);
		}

		if (mPageCount > 1)
			for (int32 i = 0; i < mPageCount; ++i)
				p.Round(W - 30.f - (mPageCount - 1 - i) * 16.f, 400.f, 8.f, 8.f, 4.f, i == mPage ? Amber : Dim, FPainter::Panel);
	}
	else
	{
		const FFlap* notice = mFlaps.Find(NoticeKey);
		const int32 cells = FMath::Clamp(notice ? notice->Target.Len() : 0, 1, 18);
		constexpr float cw = 42.f, ch = 66.f, gap = 5.f;
		const float total = cells * (cw + gap) - gap;
		PaintFlaps(p, NoticeKey, (W - total) * 0.5f, 168.f, cells, cw, ch, gap, mMonoBig,
			mData.Kind == FCargoBoardData::EKind::NotConnected ? Red : Amber, false);
		p.TextCentred(W * 0.5f, 278.f, mData.NoticeDetail, mDetailFont, Muted, FPainter::Ink);
		// Little dotted divider under the notice, for the cosy look.
		for (int32 i = -6; i <= 6; ++i)
			p.Round(W * 0.5f + i * 18.f - 3.f, 312.f, 6.f, 6.f, 3.f, i == 0 ? Heart : Dim, FPainter::Panel);
	}

	// --- footer: stock and the ticker
	p.Box(0.f, FooterTop, W, H - FooterTop, Footer, FPainter::Back);
	p.Box(0.f, FooterTop, W, 2.f, Dim, FPainter::Panel);
	if (mData.StockFill >= 0.f)
	{
		p.Text(22.f, FooterTop + 7.f, mData.StockLabel, mLabelFont, Muted, FPainter::Ink);
		p.Round(22.f, FooterTop + 34.f, 300.f, 16.f, 8.f, Tile, FPainter::Panel);
		const float fill = FMath::Clamp(mData.StockFill, 0.f, 1.f);
		if (fill > 0.f) p.Round(22.f, FooterTop + 34.f, FMath::Max(16.f, 300.f * fill), 16.f, 8.f, mData.StockColor, FPainter::Tiles);
		p.Text(336.f, FooterTop + 25.f, Fit(mData.StockText, mStockFont, 210.f), mStockFont, White, FPainter::Ink);
	}
	p.Box(560.f, FooterTop + 12.f, 2.f, 44.f, Dim, FPainter::Panel);

	if (!mData.Ticker.IsEmpty())
	{
		constexpr float left = 578.f, right = 1588.f, speed = 85.f, heartGap = 56.f;
		const FGeometry clip = canvas.MakeChild(FVector2f(right - left, H - FooterTop - 4.f), FSlateLayoutTransform(FVector2f(left, FooterTop + 2.f)));
		OutDrawElements.PushClip(FSlateClippingZone(clip));
		TArray<float> widths;
		float total = 0.f;
		for (const FString& message : mData.Ticker)
		{
			widths.Add(TextWidth(message, mTickerFont));
			total += widths.Last() + heartGap;
		}
		const float lineH = p.Measure(TEXT("Ag"), mTickerFont).Y;
		const float midY = FooterTop + (H - FooterTop) * 0.5f + 1.f;
		float x = left + 12.f - FMath::Fmod(static_cast<float>(t) * speed, FMath::Max(total, 1.f));
		for (int32 guard = 0; x < right && guard < 64; ++guard)
			for (int32 i = 0; i < mData.Ticker.Num() && x < right; ++i)
			{
				if (x + widths[i] > left) p.Text(x, midY - lineH * 0.5f, mData.Ticker[i], mTickerFont, Amber, FPainter::Ink);
				x += widths[i];
				PaintHeart(p, x + (heartGap - 21.f) * 0.5f, midY - 9.f, 3.f, Heart);
				x += heartGap;
			}
		OutDrawElements.PopClip();
	}
	return p.Layer + FPainter::Top + 1;
}

// ---------------------------------------------------------------------------------------------------------------
// Component
// ---------------------------------------------------------------------------------------------------------------

UCargoTubeStationDisplayComponent::UCargoTubeStationDisplayComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickInterval = 0.2f;
	SetMobility(EComponentMobility::Movable);
}

FVector UCargoTubeStationDisplayComponent::StationLocalLocation()
{
	using namespace CargoBoard;
	return FVector(0.f, WallYCm + StandoffCm + HousingDepthCm, CentreZCm);
}

void UCargoTubeStationDisplayComponent::BeginPlay()
{
	using namespace CargoBoard;
	Super::BeginPlay();
	Build();
}

UStaticMeshComponent* UCargoTubeStationDisplayComponent::AddBox(UStaticMesh* mesh, UMaterialInterface* material, const FVector& centre, const FVector& size)
{
	using namespace CargoBoard;
	UStaticMeshComponent* box = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
	box->SetMobility(EComponentMobility::Movable);
	box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	box->SetGenerateOverlapEvents(false);
	box->SetStaticMesh(mesh);
	if (material) box->SetMaterial(0, material);
	box->SetupAttachment(this);
	box->SetRelativeLocation(centre);
	box->SetRelativeScale3D(size / 100.f);   // the engine cube is 1 m, centred
	box->RegisterComponent();
	mFrame.Add(box);
	return box;
}

void UCargoTubeStationDisplayComponent::Build()
{
	using namespace CargoBoard;
	UStaticMesh* cube = LoadObject<UStaticMesh>(nullptr, CubePath);
	UMaterialInterface* steel = LoadObject<UMaterialInterface>(nullptr, FrameMaterialPath);
	UMaterialInterface* trim = LoadObject<UMaterialInterface>(nullptr, TrimMaterialPath);
	if (!cube) UE_LOG(LogCargoTube, Warning, TEXT("Station display: %s did not load; the board has no frame"), CubePath);

	// Frame: a dark housing standing off the wall on two arms, an orange lip round the screen.
	const float hw = ScreenWidthCm * 0.5f + BorderCm, hh = ScreenHeightCm * 0.5f + BorderCm;
	if (cube)
	{
		AddBox(cube, steel, FVector(-HousingDepthCm * 0.5f, 0.f, 0.f), FVector(HousingDepthCm, hw * 2.f, hh * 2.f));
		AddBox(cube, trim, FVector(1.5f, 0.f, hh - 2.f), FVector(3.f, hw * 2.f, 4.f));
		AddBox(cube, trim, FVector(1.5f, 0.f, -hh + 2.f), FVector(3.f, hw * 2.f, 4.f));
		AddBox(cube, trim, FVector(1.5f, hw - 2.f, 0.f), FVector(3.f, 4.f, hh * 2.f - 8.f));
		AddBox(cube, trim, FVector(1.5f, -hw + 2.f, 0.f), FVector(3.f, 4.f, hh * 2.f - 8.f));
		for (const float y : { -ScreenWidthCm * 0.35f, ScreenWidthCm * 0.35f })
			AddBox(cube, steel, FVector(-HousingDepthCm - StandoffCm * 0.5f, y, 0.f), FVector(StandoffCm, 40.f, hh * 1.4f));
	}

	// Screen: faces +X; the widget's canvas is scaled down to the screen size.
	mScreen = NewObject<UWidgetComponent>(GetOwner(), NAME_None, RF_Transient);
	mScreen->SetupAttachment(this);
	mScreen->SetMobility(EComponentMobility::Movable);
	mScreen->SetWidgetSpace(EWidgetSpace::World);
	mScreen->SetWidgetClass(UCargoTubeStationDisplayWidget::StaticClass());
	mScreen->SetDrawSize(FVector2D(UCargoTubeStationDisplayWidget::CanvasWidth, UCargoTubeStationDisplayWidget::CanvasHeight));
	mScreen->SetPivot(FVector2D(0.5f, 0.5f));
	mScreen->SetBlendMode(EWidgetBlendMode::Opaque);
	mScreen->SetTwoSided(false);
	mScreen->SetBackgroundColor(Screen);
	mScreen->SetTickWhenOffscreen(false);
	mScreen->SetWindowFocusable(false);
	mScreen->SetRedrawTime(1.f / 24.f);
	mScreen->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	mScreen->SetGenerateOverlapEvents(false);
	mScreen->SetCastShadow(false);
	mScreen->SetRelativeLocation(FVector(0.6f, 0.f, 0.f));
	const float s = ScreenWidthCm / UCargoTubeStationDisplayWidget::CanvasWidth;
	mScreen->SetRelativeScale3D(FVector(1.f, s, s));
	mScreen->RegisterComponent();
	mScreen->InitWidget();
	mWidget = Cast<UCargoTubeStationDisplayWidget>(mScreen->GetUserWidgetObject());
	if (!mWidget) UE_LOG(LogCargoTube, Warning, TEXT("Station display: the screen widget was not created"));
	mScreen->SetVisibility(false);
	mScreen->SetComponentTickEnabled(false);
	mScreenShown = false;
}

bool UCargoTubeStationDisplayComponent::UpdateVisibility()
{
	using namespace CargoBoard;
	const ACargoTubeStation* station = Cast<ACargoTubeStation>(GetOwner());
	const APlayerController* pc = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	bool show = false, facing = false, powered = false;
	float dist = 0.f;
	if (station && mScreen && mWidget && pc && pc->PlayerCameraManager)
	{
		const FVector toCamera = pc->PlayerCameraManager->GetCameraLocation() - GetComponentLocation();
		dist = toCamera.Size();
		facing = FVector::DotProduct(GetForwardVector(), toCamera) > 0.f;
		powered = station->HasGridPower();
		// Only from in front, within range, and on a live grid (a station without power has a dark screen).
		show = dist < FarCm && facing && powered;
	}
	if (show != mScreenShown && mScreen)
	{
		UE_LOG(LogCargoTube, Log, TEXT("%s display %s (%.0f m, %s, %s)"), station ? *station->GetName() : TEXT("?"),
			show ? TEXT("on") : TEXT("off"), dist / 100.f, facing ? TEXT("facing") : TEXT("behind"), powered ? TEXT("powered") : TEXT("no power"));
		mScreenShown = show;
		mScreen->SetVisibility(show);
		mScreen->SetComponentTickEnabled(show);
		// Pod state changes were not watched while hidden: start over rather than show ETAs from stale timings.
		if (show) mPodWatch.Reset();
	}
	if (show) mScreen->SetRedrawTime(dist < NearCm ? 1.f / 24.f : 0.5f);
	return show;
}

void UCargoTubeStationDisplayComponent::TickComponent(float dt, ELevelTick tickType, FActorComponentTickFunction* thisTickFunction)
{
	using namespace CargoBoard;
	Super::TickComponent(dt, tickType, thisTickFunction);
	if (!UpdateVisibility()) return;
	const double now = GetWorld()->GetTimeSeconds();
	mWidget->SetData(Gather(now), now);
	// Forget pods that are gone.
	for (auto it = mPodWatch.CreateIterator(); it; ++it)
		if (!it->Key.IsValid()) it.RemoveCurrent();
}

void UCargoTubeStationDisplayComponent::WatchPod(const ACargoPod* pod, double now)
{
	using namespace CargoBoard;
	FPodWatch& watch = mPodWatch.FindOrAdd(pod);
	const ECargoPodState state = pod->GetState();
	if (!watch.bSeen)
	{
		watch.bSeen = true;
		watch.State = state;
		return;   // mid-trip when first seen: no timing until its next change
	}
	if (state == watch.State) return;
	if (AtHome(watch.State) && !AtHome(state)) watch.TripStart = now;
	if (AtHome(state)) watch.TripStart = -1.0;
	watch.State = state;
	watch.Since = now;
}

FCargoBoardData UCargoTubeStationDisplayComponent::Gather(double now)
{
	using namespace CargoBoard;
	FCargoBoardData data;
	ACargoTubeStation* station = Cast<ACargoTubeStation>(GetOwner());
	if (!station) return data;
	data.StationName = Upper(station->GetStationName());
	if (AFGTimeOfDaySubsystem* time = AFGTimeOfDaySubsystem::Get(GetWorld()))
	{
		data.Hours = time->GetHours();
		data.Minutes = time->GetMinutes();
	}
	const FString name = station->GetStationName();
	const ECargoStationMode mode = station->GetMode();

	if (mode == ECargoStationMode::Off)
	{
		data.Kind = FCargoBoardData::EKind::Closed;
		data.Title = TEXT("CLOSED");
		data.Subtitle = TEXT("See you soon!");
		data.Notice = TEXT("OUT OF SERVICE");
		data.NoticeDetail = TEXT("Flip the standby switch in the station window to reopen");
		data.Ticker = { FString::Printf(TEXT("%s is closed for now"), *name), TEXT("All pods are taking a nap"), TEXT("Sweet dreams, little pods") };
	}
	else if (!station->IsLinkedToTube())
	{
		data.Kind = FCargoBoardData::EKind::NotConnected;
		data.Title = TEXT("NO TUBE");
		data.Subtitle = TEXT("Not on a tube yet");
		data.Notice = TEXT("NO TUBE LINK");
		data.NoticeDetail = TEXT("Build a Cargo Tube through the station to open it");
		data.Ticker = { FString::Printf(TEXT("Welcome to %s"), *name), TEXT("This station is not on a Cargo Tube yet"), TEXT("Pods cannot reach it until one runs through") };
	}
	else
	{
		if (mode == ECargoStationMode::Request) GatherArrivals(station, data, now);
		else GatherDepartures(station, data, now);
		AddPassengers(station, data);
	}

	// Stock bar: Request against the target, otherwise how full the slots are.
	const TSubclassOf<UFGItemDescriptor> item = station->GetItem();
	if (mode == ECargoStationMode::Request && item)
	{
		const int32 stock = station->GetStock();
		const int32 target = station->GetTarget();
		data.StockLabel = TEXT("STOCK");
		data.StockText = Amount(station, stock) + TEXT(" / ") + Amount(station, target);
		data.StockFill = target > 0 ? static_cast<float>(stock) / target : 0.f;
		data.StockColor = data.StockFill >= 0.5f ? Green : data.StockFill >= 0.2f ? Amber : Red;
	}
	else
	{
		const int32 slots = FMath::Max(1, station->GetInventorySlots());
		const int32 used = station->GetUsedSlots();
		data.StockLabel = FString::Printf(TEXT("STOCK  -  %d / %d SLOTS"), used, slots);
		data.StockText = Amount(station, station->GetStock());
		data.StockFill = static_cast<float>(used) / slots;
		data.StockColor = Sky;
	}
	return data;
}

void UCargoTubeStationDisplayComponent::GatherArrivals(ACargoTubeStation* station, FCargoBoardData& data, double now)
{
	using namespace CargoBoard;
	data.Kind = FCargoBoardData::EKind::Arrivals;
	data.Title = TEXT("ARRIVALS");
	const TSubclassOf<UFGItemDescriptor> item = station->GetItem();
	const FString itemName = ItemName(item);
	ACargoTubeStation* supplier = station->GetCurrentSupplier() ? station->GetCurrentSupplier() : station->GetLinkedSupplier();
	const FString from = supplier ? Upper(supplier->GetStationName()) : FString(TEXT("--"));
	data.Subtitle = item ? FString::Printf(TEXT("Requesting %s"), *itemName) : FString(TEXT("No item selected"));

	const FCargoTubeSettings& settings = FCargoTubeSettings::Get(this);
	const float oneWay = station->GetOneWaySeconds();
	const float roundTrip = station->GetRoundTripSeconds();
	const FString code = StationCode(station);
	const TMap<const AActor*, TArray<const ACargoPod*>> pods = PodsByStation(GetWorld());
	if (const TArray<const ACargoPod*>* mine = pods.Find(station))
		for (int32 i = 0; i < mine->Num(); ++i)
		{
			const ACargoPod* pod = (*mine)[i];
			WatchPod(pod, now);
			const FPodWatch& watch = mPodWatch.FindChecked(pod);
			const ECargoPodState state = pod->GetState();
			const int32 cargo = pod->GetCargoCount();
			FCargoBoardRow row;
			row.Code = FString::Printf(TEXT("%s%d"), *code, 101 + i);
			row.Place = from;
			const TSubclassOf<UFGItemDescriptor> shown = cargo > 0 && pod->GetCargoItem() ? pod->GetCargoItem() : item;
			row.Cargo = Upper(ItemName(shown));
			row.Icon = shown ? UFGItemDescriptor::GetSmallIcon(shown) : nullptr;
			row.Count = cargo;

			// ETA home: from when it left (round trip less the rest at home), or from when it turned for home.
			float eta = 0.f;
			bool hasEta = false;
			if (state == ECargoPodState::ToHome && watch.Since >= 0.0 && oneWay > 0.f)
			{
				eta = oneWay - static_cast<float>(now - watch.Since);
				hasEta = true;
			}
			else if (!AtHome(state) && watch.TripStart >= 0.0 && roundTrip > 0.f)
			{
				eta = roundTrip - settings.PodTransferSeconds - static_cast<float>(now - watch.TripStart);
				hasEta = true;
			}

			switch (state)
			{
			case ECargoPodState::IdleAtHome: row.Status = TEXT("AT GATE"); row.StatusColor = Green; break;
			case ECargoPodState::Parking:
			case ECargoPodState::Unparking: row.Status = TEXT("TAXIING"); row.StatusColor = Lavender; break;
			case ECargoPodState::Undocking:
				if (cargo > 0) { row.Status = TEXT("DEPARTED"); row.StatusColor = Sky; }
				else { row.Status = TEXT("DEPARTING"); row.StatusColor = Amber; row.bPulse = true; }
				break;
			case ECargoPodState::ToSupplier: row.Status = TEXT("OUTBOUND"); row.StatusColor = Sky; data.bPodsMoving = true; break;
			case ECargoPodState::WaitingForDock: row.Status = TEXT("HOLDING"); row.StatusColor = Orange; row.bPulse = true; break;
			case ECargoPodState::Docking:
				if (cargo > 0) { row.Status = TEXT("LANDING"); row.StatusColor = Green; row.bPulse = true; }
				else { row.Status = TEXT("DOCKING"); row.StatusColor = Amber; row.bPulse = true; }
				break;
			case ECargoPodState::Loading: row.Status = TEXT("BOARDING"); row.StatusColor = Amber; row.bPulse = true; break;
			case ECargoPodState::ToHome:
				data.bPodsMoving = true;
				if (hasEta && eta < 25.f) { row.Status = TEXT("APPROACH"); row.StatusColor = Green; row.bPulse = true; }
				else { row.Status = TEXT("EN ROUTE"); row.StatusColor = Sky; }
				break;
			case ECargoPodState::Unloading: row.Status = TEXT("ARRIVED"); row.StatusColor = Green; break;
			default: row.Status = TEXT("EN ROUTE"); row.StatusColor = Sky; break;   // passenger states: never on a station's own pods
			}

			if (state == ECargoPodState::Unloading || (state == ECargoPodState::Docking && cargo > 0)) row.Eta = TEXT("NOW");
			else if (hasEta && !AtHome(state)) row.Eta = Clock(eta);
			else row.Eta = TEXT("--");
			if (data.Rows.Num() < MaxRows) data.Rows.Add(MoveTemp(row));
		}

	if (!item) { data.Notice = TEXT("NO ITEM SET"); data.NoticeDetail = TEXT("Pick an item in the station window"); }
	else { data.Notice = TEXT("NO FLIGHTS"); data.NoticeDetail = TEXT("Pods will appear here once they are ready"); }

	data.Ticker.Add(FString::Printf(TEXT("Welcome to %s!"), *station->GetStationName()));
	if (item && supplier) data.Ticker.Add(FString::Printf(TEXT("Now arriving: %s from %s"), *itemName, *supplier->GetStationName()));
	else if (item) data.Ticker.Add(FString::Printf(TEXT("No supplier has %s right now, sorry!"), *itemName));
	if (station->GetThroughputPerMin() > 0.f)
		data.Ticker.Add(FString::Printf(TEXT("Deliveries about %.1f per minute"), station->GetThroughputPerMin()));
	if (roundTrip > 0.f) data.Ticker.Add(FString::Printf(TEXT("Round trip about %s"), *Clock(roundTrip)));
	data.Ticker.Add(TEXT("Please mind the gap between the pod and the platform"));
	data.Ticker.Add(TEXT("Thank you for travelling with CargoTube"));
}

void UCargoTubeStationDisplayComponent::AddPassengers(ACargoTubeStation* station, FCargoBoardData& data)
{
	using namespace CargoBoard;
	// Passenger pods (pioneer transport) have no home station. Arrivals list the ones heading here, departures the
	// ones boarding here. They go first: VIPs.
	const bool departures = data.Kind == FCargoBoardData::EKind::Departures;
	const FVector dock = station->GetDockLocation();
	TArray<FCargoBoardRow> rows;
	for (TActorIterator<ACargoPod> it(GetWorld()); it; ++it)
	{
		const ACargoPod* pod = *it;
		if (!IsValid(pod) || !pod->IsPassengerPod()) continue;
		const ECargoPodState state = pod->GetState();
		const ACargoTubeStation* destination = pod->GetPassengerDestination();
		const float eta = pod->GetPassengerEtaSeconds();
		FCargoBoardRow row;
		row.Code = FString::Printf(TEXT("PX%d"), 101 + rows.Num());
		row.Cargo = TEXT("PIONEER");
		row.bPassenger = true;
		row.SortKey = -1;
		if (!departures && destination == station)
		{
			const ACharacter* rider = pod->GetPassenger();
			const APlayerState* player = rider ? rider->GetPlayerState() : nullptr;
			row.Place = player ? Upper(player->GetPlayerName()) : FString(TEXT("PIONEER"));
			switch (state)
			{
			case ECargoPodState::PassengerBoarding: row.Status = TEXT("BOARDING"); row.StatusColor = Amber; row.bPulse = true; break;
			case ECargoPodState::PassengerArrived: row.Status = TEXT("WELCOME"); row.StatusColor = Green; row.bPulse = true; break;
			default:
				data.bPodsMoving = true;
				if (eta >= 0.f && eta < 25.f) { row.Status = TEXT("APPROACH"); row.StatusColor = Green; row.bPulse = true; }
				else { row.Status = TEXT("EN ROUTE"); row.StatusColor = Sky; }
				break;
			}
			row.Eta = state == ECargoPodState::PassengerArrived ? FString(TEXT("NOW")) : eta >= 0.f ? Clock(eta) : FString(TEXT("--"));
		}
		else if (departures && destination && destination != station && state == ECargoPodState::PassengerBoarding
			&& FVector::DistSquared(pod->GetActorLocation(), dock) < FMath::Square(2000.f))
		{
			row.Place = Upper(destination->GetStationName());
			row.Status = TEXT("BOARDING");
			row.StatusColor = Amber;
			row.bPulse = true;
			row.Eta = TEXT("NOW");
		}
		else continue;
		rows.Add(MoveTemp(row));
	}
	if (rows.IsEmpty()) return;
	data.Rows.Insert(rows, 0);
	if (data.Rows.Num() > MaxRows) data.Rows.SetNum(MaxRows);
	data.Ticker.Insert(rows.Num() == 1 ? FString(TEXT("Passenger service today, please make way for the pioneer"))
		: FString::Printf(TEXT("%d passenger flights today, please make way"), rows.Num()), 1);
}

void UCargoTubeStationDisplayComponent::GatherDepartures(ACargoTubeStation* station, FCargoBoardData& data, double now)
{
	using namespace CargoBoard;
	data.Kind = FCargoBoardData::EKind::Departures;
	data.Title = TEXT("DEPARTURES");

	// Request stations this one serves: linked here, or picking it automatically (both replicate).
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
	data.Subtitle = served.IsEmpty() ? FString(TEXT("Waiting for requests"))
		: FString::Printf(TEXT("Supplying %d station%s"), served.Num(), served.Num() == 1 ? TEXT("") : TEXT("s"));

	const TMap<const AActor*, TArray<const ACargoPod*>> pods = PodsByStation(GetWorld());
	for (ACargoTubeStation* requester : served)
	{
		const TArray<const ACargoPod*>* theirs = pods.Find(requester);
		if (!theirs) continue;
		const FString code = StationCode(requester);
		const FString to = Upper(requester->GetStationName());
		const float oneWay = requester->GetOneWaySeconds();
		for (int32 i = 0; i < theirs->Num(); ++i)
		{
			const ACargoPod* pod = (*theirs)[i];
			WatchPod(pod, now);
			const FPodWatch& watch = mPodWatch.FindChecked(pod);
			const ECargoPodState state = pod->GetState();
			const int32 cargo = pod->GetCargoCount();
			FCargoBoardRow row;
			row.Code = FString::Printf(TEXT("%s%d"), *code, 101 + i);
			row.Place = to;
			const TSubclassOf<UFGItemDescriptor> shown = cargo > 0 && pod->GetCargoItem() ? pod->GetCargoItem() : requester->GetItem();
			row.Cargo = Upper(ItemName(shown));
			row.Icon = shown ? UFGItemDescriptor::GetSmallIcon(shown) : nullptr;
			row.Count = cargo;
			row.Eta = TEXT("--");

			if (AtHome(state))
			{
				row.Status = TEXT("SCHEDULED"); row.StatusColor = Grey; row.SortKey = 5;
			}
			else if (cargo == 0 && (state == ECargoPodState::Undocking || state == ECargoPodState::ToSupplier))
			{
				row.Status = TEXT("INBOUND"); row.StatusColor = Sky; row.SortKey = 2;
				data.bPodsMoving = true;
				if (watch.TripStart >= 0.0 && oneWay > 0.f)
				{
					row.SortEta = oneWay - static_cast<float>(now - watch.TripStart);
					row.Eta = Clock(row.SortEta);
				}
				else row.SortEta = 1e6f;
			}
			else if (cargo == 0 && state == ECargoPodState::WaitingForDock)
			{
				row.Status = TEXT("HOLDING"); row.StatusColor = Orange; row.bPulse = true; row.SortKey = 1; row.Eta = TEXT("DUE");
			}
			else if (cargo == 0 && state == ECargoPodState::Docking)
			{
				row.Status = TEXT("ARRIVING"); row.StatusColor = Green; row.bPulse = true; row.SortKey = 1; row.Eta = TEXT("NOW");
			}
			else if (state == ECargoPodState::Loading)
			{
				row.Status = TEXT("BOARDING"); row.StatusColor = Amber; row.bPulse = true; row.SortKey = 0; row.Eta = TEXT("NOW");
			}
			else if (state == ECargoPodState::Undocking)
			{
				row.Status = TEXT("DEPARTING"); row.StatusColor = Amber; row.bPulse = true; row.SortKey = 3;
			}
			else
			{
				row.Status = TEXT("DEPARTED"); row.StatusColor = Green * FLinearColor(0.75f, 0.75f, 0.75f, 1.f); row.SortKey = 4;
				if (state == ECargoPodState::ToHome) data.bPodsMoving = true;
			}
			data.Rows.Add(MoveTemp(row));
		}
	}
	data.Rows.StableSort([](const FCargoBoardRow& a, const FCargoBoardRow& b)
	{
		if (a.SortKey != b.SortKey) return a.SortKey < b.SortKey;
		return a.SortEta < b.SortEta;
	});
	if (data.Rows.Num() > MaxRows) data.Rows.SetNum(MaxRows);

	data.Notice = TEXT("NO DEPARTURES");
	data.NoticeDetail = served.IsEmpty() ? TEXT("No station is requesting from here yet") : TEXT("Waiting for pods to be scheduled");

	data.Ticker.Add(FString::Printf(TEXT("Welcome to %s!"), *station->GetStationName()));
	data.Ticker.Add(served.IsEmpty() ? FString(TEXT("Waiting for a station to request something"))
		: FString::Printf(TEXT("Today we are serving %d station%s"), served.Num(), served.Num() == 1 ? TEXT("") : TEXT("s")));
	if (station->GetThroughputPerMin() > 0.f)
		data.Ticker.Add(FString::Printf(TEXT("Sending about %.1f items per minute"), station->GetThroughputPerMin()));
	data.Ticker.Add(TEXT("Pods depart as soon as they are loaded"));
	data.Ticker.Add(TEXT("Have a productive shift, Pioneer!"));
}
