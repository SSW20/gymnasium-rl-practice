#pragma once

#include "CoreMinimal.h"
#include "Camera/PlayerCameraManager.h"
#include "DuelCameraManager.generated.h"

/**
 * The duel's camera manager: in first person (duel.FirstPerson) the view's location is the player's eye, worked out
 * while the view is built (after the root motion moved the fighter and its pose was evaluated this frame). Placing the
 * camera component instead lagged a frame: the view jittered 15-40 cm in lunges. A view layer only.
 */
UCLASS()
class ADuelCameraManager : public APlayerCameraManager
{
	GENERATED_BODY()
public:
	using APlayerCameraManager::StartCameraShake;
	/** Every shake (the hit shakes of BP_CombatCharacter, the boss clips' notifies) is scaled by duel.ShakeScale and logged. */
	virtual UCameraShakeBase* StartCameraShake(TSubclassOf<UCameraShakeBase> ShakeClass, const FAddCameraShakeParams& Params) override;
protected:
	virtual void UpdateViewTarget(FTViewTarget& OutVT, float DeltaTime) override;
private:
	/** Real time each kind of shake last started (duel.ShakeMerge). */
	TMap<TObjectPtr<UClass>, double> LastShakeAt;
};
