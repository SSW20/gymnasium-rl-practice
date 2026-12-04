#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "DuelHUD.generated.h"

/** HP and posture bars of both fighters, the boss's last decision, the controls and the end-of-fight banner. */
UCLASS()
class ADuelHUD : public AHUD
{
	GENERATED_BODY()
public:
	virtual void DrawHUD() override;
private:
	void Bar(float X, float Y, float Width, float Fraction, const FLinearColor& Fill);
};
