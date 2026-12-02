#include "CargoTubeMapOverlay.h"

#include "CargoTubeStation.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

namespace CargoMapStyle
{
	// Vanilla map icon pieces (the shapes the game's own map markers are made of) and the mod's station icon.
	const TCHAR* MarkerBg = TEXT("/Game/FactoryGame/Interface/UI/Assets/Map/MapCompass_StaticActor_Background.MapCompass_StaticActor_Background");
	const TCHAR* MarkerBorder = TEXT("/Game/FactoryGame/Interface/UI/Assets/Map/MapCompass_StaticActor_Border.MapCompass_StaticActor_Border");
	const TCHAR* Ring = TEXT("/Game/FactoryGame/Interface/UI/Assets/Map/MapCompass_Circle_Border.MapCompass_Circle_Border");
	const TCHAR* StationIcon = TEXT("/CargoTubeNetwork/Icons/IC_CargoTubeStation_64.IC_CargoTubeStation_64");

	const FLinearColor Orange(0.78f, 0.29f, 0.05f);
	const FLinearColor Bright(1.f, 0.62f, 0.15f);
	const FLinearColor TubeLine(0.93f, 0.66f, 0.38f, 0.95f);
	const FLinearColor TubeShadow(0.f, 0.f, 0.f, 0.55f);
	const FLinearColor Unreachable(0.42f, 0.42f, 0.42f, 0.9f);
	const FLinearColor Cyan(0.35f, 0.85f, 1.f);
	const FLinearColor Supplier(0.45f, 0.9f, 0.4f);
	constexpr float Marker = 24.f;
	constexpr float MarkerBig = 32.f;
}

/** Draws FCargoMapScene; all state lives on the owning UCargoTubeMapOverlay. */
class SCargoTubeMapOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCargoTubeMapOverlay) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, UCargoTubeMapOverlay* owner)
	{
		Owner = owner;
		ForceVolatile(true);   // animated (pulses, rings) and follows the map's pan and zoom every frame
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(100.f, 100.f); }

	virtual int32 OnPaint(const FPaintArgs& args, const FGeometry& g, const FSlateRect& culling, FSlateWindowElementList& out, int32 layer,
		const FWidgetStyle& style, bool parentEnabled) const override
	{
		const UCargoTubeMapOverlay* o = Owner.Get();
		if (!o) return layer;
		const FCargoMapScene& scene = o->Scene;
		const FVector2f size(g.GetLocalSize());
		o->mPainted.Reset();

		// Projection: through the game's map image, else fitted to the box (no map image: draw our own backdrop).
		FVector2D probe;
		const bool mapped = o->Projection && o->Projection(FVector2D(0.5, 0.5), probe);
		FVector2D fitMin(0.0, 0.0), fitMax(1.0, 1.0);
		if (!mapped)
		{
			FBox2D box(ForceInit);
			for (const FCargoMapScene::FStation& s : scene.Stations) box += s.Pos;
			for (const TArray<FVector2D>& tube : scene.Tubes) for (const FVector2D& p : tube) box += p;
			if (box.bIsValid)
			{
				const FVector2D centre = box.GetCenter();
				const double half = FMath::Max(FMath::Max(box.GetExtent().X, box.GetExtent().Y), 0.004) * 1.15;
				fitMin = centre - FVector2D(half, half);
				fitMax = centre + FVector2D(half, half);
			}
			FSlateDrawElement::MakeBox(out, layer, g.ToPaintGeometry(), &o->mWhiteBrush, ESlateDrawEffect::None, FLinearColor(0.02f, 0.025f, 0.03f, 1.f));
			const int32 lines = 12;
			for (int32 i = 1; i < lines; ++i)
			{
				const float x = size.X * i / lines, y = size.Y * i / lines;
				FSlateDrawElement::MakeLines(out, layer, g.ToPaintGeometry(), {FVector2f(x, 0.f), FVector2f(x, size.Y)}, ESlateDrawEffect::None, FLinearColor(1, 1, 1, 0.04f), true, 1.f);
				FSlateDrawElement::MakeLines(out, layer, g.ToPaintGeometry(), {FVector2f(0.f, y), FVector2f(size.X, y)}, ESlateDrawEffect::None, FLinearColor(1, 1, 1, 0.04f), true, 1.f);
			}
		}
		const float fitScale = FMath::Min(size.X, size.Y);
		const FVector2f fitOffset((size.X - fitScale) * 0.5f, (size.Y - fitScale) * 0.5f);
		auto toLocal = [&](const FVector2D& n) -> FVector2f
		{
			if (mapped)
			{
				FVector2D abs;
				o->Projection(n, abs);
				return FVector2f(g.AbsoluteToLocal(abs));
			}
			const FVector2D t = (n - fitMin) / (fitMax - fitMin);
			return fitOffset + FVector2f(t) * fitScale;
		};
		const double time = FSlateApplication::Get().GetCurrentTime();
		++layer;

		// Tubes: a dark casing under a warm line, so they read on any terrain.
		for (const TArray<FVector2D>& tube : scene.Tubes)
		{
			if (tube.Num() < 2) continue;
			TArray<FVector2f> pts;
			pts.Reserve(tube.Num());
			for (const FVector2D& p : tube) pts.Add(toLocal(p));
			FSlateDrawElement::MakeLines(out, layer, g.ToPaintGeometry(), pts, ESlateDrawEffect::None, CargoMapStyle::TubeShadow, true, 4.5f);
			FSlateDrawElement::MakeLines(out, layer + 1, g.ToPaintGeometry(), MoveTemp(pts), ESlateDrawEffect::None, CargoMapStyle::TubeLine, true, 2.f);
		}
		layer += 2;
		for (const FVector2D& j : scene.Junctions)
		{
			const FVector2f c = toLocal(j);
			FSlateDrawElement::MakeBox(out, layer, g.ToPaintGeometry(FVector2f(9.f, 9.f), FSlateLayoutTransform(c - FVector2f(4.5f, 4.5f))), &o->mWhiteBrush,
				ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, 0.8f));
			FSlateDrawElement::MakeBox(out, layer + 1, g.ToPaintGeometry(FVector2f(5.f, 5.f), FSlateLayoutTransform(c - FVector2f(2.5f, 2.5f))), &o->mWhiteBrush,
				ESlateDrawEffect::None, CargoMapStyle::TubeLine);
		}
		layer += 2;

		// Selected route: a glow, a bright core and light pulses running from here to there.
		if (scene.Route.Num() >= 2)
		{
			TArray<FVector2f> pts;
			pts.Reserve(scene.Route.Num());
			for (const FVector2D& p : scene.Route) pts.Add(toLocal(p));
			FSlateDrawElement::MakeLines(out, layer, g.ToPaintGeometry(), pts, ESlateDrawEffect::None, FLinearColor(1.f, 0.5f, 0.1f, 0.22f), true, 11.f);
			FSlateDrawElement::MakeLines(out, layer + 1, g.ToPaintGeometry(), pts, ESlateDrawEffect::None, CargoMapStyle::Bright, true, 3.5f);
			// Pulses: evenly spaced along the route's screen length, moving at a constant screen speed.
			float total = 0.f;
			TArray<float> cumulative;
			cumulative.Add(0.f);
			for (int32 i = 1; i < pts.Num(); ++i) cumulative.Add(total += FVector2f::Distance(pts[i - 1], pts[i]));
			if (total > 1.f)
			{
				constexpr float Spacing = 70.f;
				const float phase = FMath::Fmod(static_cast<float>(time) * 90.f, Spacing);
				int32 seg = 1;
				for (float d = phase; d < total; d += Spacing)
				{
					while (seg < pts.Num() - 1 && cumulative[seg] < d) ++seg;
					const float segLen = FMath::Max(cumulative[seg] - cumulative[seg - 1], 0.001f);
					const FVector2f p = FMath::Lerp(pts[seg - 1], pts[seg], (d - cumulative[seg - 1]) / segLen);
					FSlateDrawElement::MakeBox(out, layer + 2, g.ToPaintGeometry(FVector2f(7.f, 7.f), FSlateLayoutTransform(p - FVector2f(3.5f, 3.5f))),
						&o->mRingBrush, ESlateDrawEffect::None, FLinearColor(1.f, 0.95f, 0.8f, 0.95f));
				}
			}
		}
		layer += 3;

		// Pods out on the tubes: small dots (passenger pods in cyan).
		for (const FCargoMapScene::FPod& pod : scene.Pods)
		{
			const FVector2f c = toLocal(pod.Pos);
			const float r = pod.Passenger ? 4.5f : 3.5f;
			FSlateDrawElement::MakeBox(out, layer, g.ToPaintGeometry(FVector2f(r * 2.f + 2.f, r * 2.f + 2.f), FSlateLayoutTransform(c - FVector2f(r + 1.f, r + 1.f))),
				&o->mRingBrush, ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, 0.7f));
			FSlateDrawElement::MakeBox(out, layer + 1, g.ToPaintGeometry(FVector2f(r * 2.f, r * 2.f), FSlateLayoutTransform(c - FVector2f(r, r))),
				&o->mMarkerBgBrush, ESlateDrawEffect::None, pod.Passenger ? CargoMapStyle::Cyan : FLinearColor(0.85f, 0.85f, 0.85f));
		}
		layer += 2;

		// Stations: the game's marker shape, our station icon, labels with a shadow.
		const TSharedRef<FSlateFontMeasure> measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		auto drawStation = [&](const FCargoMapScene::FStation& s, int32 at)
		{
			const FVector2f c = toLocal(s.Pos);
			if (c.X < -40.f || c.Y < -40.f || c.X > size.X + 40.f || c.Y > size.Y + 40.f) return;
			o->mPainted.Emplace(s.Id, g.LocalToAbsolute(FVector2D(c)));
			const bool hovered = s.Id != 0 && s.Id == scene.Hovered;
			const bool big = s.Current || s.Selected || s.Supplier || hovered;
			const float m = big ? CargoMapStyle::MarkerBig : CargoMapStyle::Marker;
			if (s.Current || s.Selected || s.Supplier)
			{
				// Expanding ring: "you are here" in white, the destination in orange.
				const float t = FMath::Fmod(static_cast<float>(time) * (s.Current ? 0.8f : 1.1f), 1.f);
				const float rr = m * (0.7f + 1.1f * t);
				FLinearColor ring = s.Current ? FLinearColor::White : s.Selected ? CargoMapStyle::Bright : CargoMapStyle::Supplier;
				ring.A = 0.85f * (1.f - t);
				FSlateDrawElement::MakeBox(out, at, g.ToPaintGeometry(FVector2f(rr * 2.f, rr * 2.f), FSlateLayoutTransform(c - FVector2f(rr, rr))),
					&o->mRingBrush, ESlateDrawEffect::None, ring);
			}
			const FLinearColor plate = s.Selected ? CargoMapStyle::Bright : s.Current ? FLinearColor::White
				: s.Supplier ? CargoMapStyle::Supplier : s.Reachable ? FLinearColor(0.93f, 0.93f, 0.93f) : CargoMapStyle::Unreachable;
			FSlateDrawElement::MakeBox(out, at + 1, g.ToPaintGeometry(FVector2f(m + 4.f, m + 4.f), FSlateLayoutTransform(c - FVector2f(m * 0.5f + 2.f, m * 0.5f + 2.f))),
				&o->mMarkerBorderBrush, ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, 0.75f));
			FSlateDrawElement::MakeBox(out, at + 2, g.ToPaintGeometry(FVector2f(m, m), FSlateLayoutTransform(c - FVector2f(m * 0.5f, m * 0.5f))),
				&o->mMarkerBgBrush, ESlateDrawEffect::None, plate);
			const float icon = m * 0.62f;
			FSlateDrawElement::MakeBox(out, at + 3, g.ToPaintGeometry(FVector2f(icon, icon), FSlateLayoutTransform(c - FVector2f(icon * 0.5f, icon * 0.5f))),
				&o->mIconBrush, ESlateDrawEffect::None, FLinearColor(0.06f, 0.06f, 0.06f));

			if (!(big || scene.AllLabels)) return;
			FSlateFontInfo font = o->Font;
			font.Size = big ? 11.f : 9.f;
			const FString label = s.Current ? FString::Printf(TEXT("%s  (you are here)"), *s.Name)
				: s.Supplier ? FString::Printf(TEXT("%s  (fetching from)"), *s.Name) : s.Name;
			const FVector2f textSize(measure->Measure(label, font));
			const FVector2f at2 = c + FVector2f(m * 0.5f + 6.f, -textSize.Y * 0.5f);
			// Backing plate keeps names readable over bright terrain.
			FSlateDrawElement::MakeBox(out, at + 4, g.ToPaintGeometry(textSize + FVector2f(10.f, 4.f), FSlateLayoutTransform(at2 - FVector2f(5.f, 2.f))),
				&o->mWhiteBrush, ESlateDrawEffect::None, FLinearColor(0.f, 0.f, 0.f, big ? 0.72f : 0.5f));
			const FLinearColor ink = s.Selected ? CargoMapStyle::Bright : s.Supplier ? CargoMapStyle::Supplier : s.Reachable ? FLinearColor::White : CargoMapStyle::Unreachable;
			FSlateDrawElement::MakeText(out, at + 5, g.ToPaintGeometry(textSize, FSlateLayoutTransform(at2)), label, font, ESlateDrawEffect::None, ink);
		};
		// Plain ones first, the highlighted ones on top.
		for (const FCargoMapScene::FStation& s : scene.Stations)
			if (!s.Current && !s.Selected && !s.Supplier && (s.Id == 0 || s.Id != scene.Hovered)) drawStation(s, layer);
		layer += 6;
		for (const FCargoMapScene::FStation& s : scene.Stations)
			if (s.Current || s.Selected || s.Supplier || (s.Id != 0 && s.Id == scene.Hovered)) drawStation(s, layer);
		return layer + 6;
	}

	TWeakObjectPtr<UCargoTubeMapOverlay> Owner;
};

UCargoTubeMapOverlay::UCargoTubeMapOverlay(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetVisibility(ESlateVisibility::HitTestInvisible);
	SetClipping(EWidgetClipping::ClipToBounds);
}

TSharedRef<SWidget> UCargoTubeMapOverlay::RebuildWidget()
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
	mMarkerBg = LoadObject<UTexture2D>(nullptr, CargoMapStyle::MarkerBg);
	mMarkerBorder = LoadObject<UTexture2D>(nullptr, CargoMapStyle::MarkerBorder);
	mRing = LoadObject<UTexture2D>(nullptr, CargoMapStyle::Ring);
	mStationIcon = LoadObject<UTexture2D>(nullptr, CargoMapStyle::StationIcon);
	mMarkerBgBrush = brush(mMarkerBg);
	mMarkerBorderBrush = brush(mMarkerBorder ? mMarkerBorder.Get() : mMarkerBg.Get());
	mRingBrush = brush(mRing ? mRing.Get() : mMarkerBg.Get());
	mIconBrush = brush(mStationIcon);
	mWhiteBrush = FSlateBrush();
	mWhiteBrush.DrawAs = ESlateBrushDrawType::Image;
	if (!Font.FontObject) Font = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	mSlate = SNew(SCargoTubeMapOverlay, this);
	return mSlate.ToSharedRef();
}

void UCargoTubeMapOverlay::ReleaseSlateResources(bool releaseChildren)
{
	Super::ReleaseSlateResources(releaseChildren);
	mSlate.Reset();
}

int32 UCargoTubeMapOverlay::FindStationAt(const FVector2D& absolute, float radius) const
{
	int32 best = 0;
	double bestSq = FMath::Square(radius);
	for (const TPair<int32, FVector2D>& p : mPainted)
	{
		const double d = FVector2D::DistSquared(p.Value, absolute);
		if (d <= bestSq && p.Key != 0)
		{
			bestSq = d;
			best = p.Key;
		}
	}
	return best;
}
