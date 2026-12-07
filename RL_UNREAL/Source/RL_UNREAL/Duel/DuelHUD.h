#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Duel/DuelRules.h"
#include "DuelHUD.generated.h"

class ADuelBossController;

/** HP and posture bars of both fighters, the boss's last decision, the controls and the end-of-fight banner. */
UCLASS()
class ADuelHUD : public AHUD
{
	GENERATED_BODY()
public:
	virtual void DrawHUD() override;
private:
	void Bar(float X, float Y, float Width, float Fraction, const FLinearColor& Fill, float Height = 12.f);
	/** Stamina bar (duel.Stamina): flashes red when an action was refused, dims while it rests. */
	void StaminaBar(float X, float Y, float Width, const DuelRules::FFighterLog& Log);
	/** duel.ShowMind: the boss's mind panel (top right). */
	void MindPanel(const ADuelBossController& Brain, float W);
	/** Before / after learning (key B): the untrained and the trained brain side by side (top left), and the switch banner. */
	void BrainPanel(const ADuelBossController& Brain, float W, float H);
};
