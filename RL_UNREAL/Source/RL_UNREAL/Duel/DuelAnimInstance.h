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

	/** Blade clash (DuelGameMode): arm IK (two-bone, hand_r and hand_l when both hands hold the hilt) moves the sword hands by
	 *  an offset so the two blades meet at a parry or a guarded blow. Read by the AnimGraph's IK nodes (duel.BuildAnimBP). */
	UPROPERTY(BlueprintReadOnly, Category = "Duel") float ClashAlpha = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Duel") float ClashAlphaL = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Duel") FVector ClashOffsetR = FVector::ZeroVector; // hand_r's own space
	UPROPERTY(BlueprintReadOnly, Category = "Duel") FVector ClashOffsetL = FVector::ZeroVector; // hand_l's own space
	/** Moves the sword hands by Offset (component space, cm) at weight Alpha 0..1. */
	void SetClash(const FVector& ComponentOffset, float Alpha);

	/** Foot lock (duel.FootLock): a foot the animation sets down (ik_foot below duel.FootLockHeight) stays where it landed in the
	 *  world until the animation lifts it; if the animation slides it more than duel.FootMaxStretch away instead, it steps over in an arc. The
	 *  legs' two-bone IK (duel.BuildAnimBP footlock) reads these; the ik_foot bones carry the animation's own feet. */
	UPROPERTY(BlueprintReadOnly, Category = "Duel") float FootAlphaL = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Duel") float FootAlphaR = 0.f;
	UPROPERTY(BlueprintReadOnly, Category = "Duel") FVector FootTargetL = FVector::ZeroVector; // world
	UPROPERTY(BlueprintReadOnly, Category = "Duel") FVector FootTargetR = FVector::ZeroVector; // world

	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

private:
	void UpdateFootLock(float DeltaSeconds);
	bool StanceClipPlaying();
	TWeakObjectPtr<const class UAnimMontage> StanceMontage;
	bool bStanceClip = false;
	struct FFoot
	{
		enum EState { Free, Locked, Stepping } State = Free;
		float Alpha = 0.f, Since = 0.f, Step = 0.f;
		FVector Lock = FVector::ZeroVector, Target = FVector::ZeroVector, StepFrom = FVector::ZeroVector;
	};
	FFoot Feet[2];

	int32 WantMode = 0;
	float WantDirection = 0.f;
	float WantRate = 1.f;
};
