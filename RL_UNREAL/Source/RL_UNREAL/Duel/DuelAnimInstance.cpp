#include "Duel/DuelAnimInstance.h"

#include "HAL/IConsoleManager.h"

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
