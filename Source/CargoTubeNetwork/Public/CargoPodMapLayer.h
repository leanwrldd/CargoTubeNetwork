#pragma once

#include "CoreMinimal.h"
#include "Components/Widget.h"
#include "Styling/SlateBrush.h"
#include "Subsystems/WorldSubsystem.h"
#include "CargoPodMapLayer.generated.h"

class UTexture2D;
class UUserWidget;

/**
 * Pods out on the tubes as small dots on the game's own map (the M map, and any other Widget_Map), drawn the same way
 * as the transport tab's dots: light grey for cargo pods, cyan for pioneer transport.
 *
 * Not an actor representation: the game draws every moving representation in its vehicle marker frame (tried
 * 2026-12-01, pods came out as tractor-sized markers). Instead UCargoPodMapLayerSubsystem puts one of these into each
 * live Widget_Map, and it projects pod positions through that map's image every frame, like UCargoTubeMapOverlay.
 * Hit-test invisible, so the map keeps its panning, zooming and clicks.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoPodMapLayer : public UWidget
{
	GENERATED_BODY()

public:
	/** The map picture to project through (Widget_Map's mMap) and the viewport to clip to (mMapScrollContainer). */
	TWeakObjectPtr<UWidget> MapImage;
	TWeakObjectPtr<UWidget> Viewport;

	virtual void ReleaseSlateResources(bool releaseChildren) override;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend class SCargoPodMapLayer;
	TSharedPtr<class SCargoPodMapLayer> mSlate;

	UPROPERTY(Transient) TObjectPtr<UTexture2D> mDot;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> mRing;
	FSlateBrush mDotBrush;
	FSlateBrush mRingBrush;
};

/**
 * Local machines only (not dedicated servers): finds every live Widget_Map in this world twice a second and adds a
 * UCargoPodMapLayer to the ones that have none. Skips the transport tab's map, which draws its own pods.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoPodMapLayerSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* outer) const override;
	virtual void Tick(float dt) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UCargoPodMapLayerSubsystem, STATGROUP_Tickables); }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type type) const override;

private:
	void Inject(UUserWidget* map);

	float mScanIn = 0.f;
	TArray<TWeakObjectPtr<UUserWidget>> mDone;
};
