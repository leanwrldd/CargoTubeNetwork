#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "CargoPassengerHud.generated.h"

class ACargoPod;
class UHorizontalBoxSlot;
class UTextBlock;

/**
 * Pioneer transport: the strip at the top of the screen while riding (destination, speed, time to arrival, a progress
 * bar along the route). Native, no widget asset; added to the viewport by the pod on the rider's machine only.
 */
UCLASS()
class CARGOTUBENETWORK_API UCargoPassengerHud : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetPod(ACargoPod* pod) { mPod = pod; }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeTick(const FGeometry& geometry, float dt) override;

private:
	void BuildTree();

	TWeakObjectPtr<ACargoPod> mPod;
	bool mBuilt = false;
	float mShownProgress = 0.f;

	UPROPERTY(Transient) TObjectPtr<UTextBlock> mDestination;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mSpeed;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mEta;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> mStatus;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBoxSlot> mFillSlot;
	UPROPERTY(Transient) TObjectPtr<UHorizontalBoxSlot> mEmptySlot;
};
