#include "Duel/DuelAnimInstance.h"

#include "HAL/IConsoleManager.h"
#include "Components/SkeletalMeshComponent.h"

static TAutoConsoleVariable<float> CVarDuelLocoTurnRate(TEXT("duel.LocoDirectionRate"), 540.f,
	TEXT("Degrees per second the locomotion blend direction follows the input (the blend space eases on top)."));

void UDuelAnimInstance::SetLocomotion(int32 Mode, float Direction, float Rate)
{
	WantMode = Mode;
	WantDirection = FRotator::NormalizeAxis(Direction);
	WantRate = Rate;
}

void UDuelAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const bool bWasMoving = IsMoving();
	LocoMode = WantMode;
	LocoRate = WantRate;
	// Starting to move: take the wanted direction at once (the mode switch blends in); while moving, turn toward it.
	if (!bWasMoving || !IsMoving()) { LocoDirection = WantDirection; return; }
	const float Delta = FRotator::NormalizeAxis(WantDirection - LocoDirection);
	const float Step = CVarDuelLocoTurnRate.GetValueOnGameThread() * DeltaSeconds;
	LocoDirection = FRotator::NormalizeAxis(LocoDirection + FMath::Clamp(Delta, -Step, Step));
}

void UDuelAnimInstance::SetClash(const FVector& ComponentOffset, float Alpha)
{
	const USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	if (!Mesh || Alpha <= 0.f) { ClashAlpha = ClashAlphaL = 0.f; return; }
	// The IK effectors are in each hand's own space (offset from the hand as this frame's animation puts it), so the
	// hands follow the clip and only the clash offset is added; the IK keeps each hand's rotation, so the blade moves rigidly.
	const FTransform Right = Mesh->GetSocketTransform(TEXT("hand_r"), RTS_Component);
	const FTransform Left = Mesh->GetSocketTransform(TEXT("hand_l"), RTS_Component);
	ClashOffsetR = Right.InverseTransformVectorNoScale(ComponentOffset);
	ClashOffsetL = Left.InverseTransformVectorNoScale(ComponentOffset);
	// The left hand follows only while it holds the hilt (two-handed grip: the hands ~15 cm apart).
	const float Grip = FMath::Clamp((32.f - FVector::Dist(Right.GetLocation(), Left.GetLocation())) / 12.f, 0.f, 1.f);
	ClashAlpha = FMath::Clamp(Alpha, 0.f, 1.f);
	ClashAlphaL = ClashAlpha * Grip;
}
