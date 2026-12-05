#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "DuelAnimInstance.generated.h"

/**
 * Parent class of the duel's AnimBP copy (/Game/DuelPlay/ABP_Duel_Katana, built by duel.BuildAnimBP). Locomotion lives in
 * the AnimBP's base pose instead of looping montages: a blend list picks idle / walk / run / crouch walk / crouch idle
 * (inertial switch) and each moving mode is an 8-direction blend space over LocoDirection, so a change of direction
 * blends continuously through the neighbouring directions instead of swapping clips. The controllers call
 * SetLocomotion every frame; the direction is eased here (wrap-aware) so it never jumps.
 */
UCLASS()
class UDuelAnimInstance : public UAnimInstance
{
	GENERATED_BODY()
public:
	enum EMode : int32 { Idle = 0, Walk = 1, Run = 2, CrouchWalk = 3, CrouchIdle = 4 };

	/** Read by the AnimGraph. */
	UPROPERTY(BlueprintReadOnly, Category = "Duel") int32 LocoMode = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Duel") float LocoDirection = 0.f; // degrees from facing: 0 forward, 90 right, ±180 back
	UPROPERTY(BlueprintReadOnly, Category = "Duel") float LocoRate = 1.f;

	/** Mode (EMode), direction relative to the fighter's facing (degrees, + right) and play rate wanted this frame. */
	void SetLocomotion(int32 Mode, float Direction, float Rate = 1.f);
	bool IsMoving() const { return LocoMode == Walk || LocoMode == Run || LocoMode == CrouchWalk; }

	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

private:
	int32 WantMode = 0;
	float WantDirection = 0.f;
	float WantRate = 1.f;
};
