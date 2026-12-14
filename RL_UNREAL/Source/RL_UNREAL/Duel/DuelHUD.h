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
	/** Text in the editor's font at any size (Px tall), with a soft shadow; Align 0 left, 0.5 centre, 1 right. Returns its width. */
	float Label(const FString& Text, float X, float Y, float Px, const FLinearColor& Color, float Align = 0.f, bool bBold = false);
	void Bar(float X, float Y, float Width, float Fraction, const FLinearColor& Fill, float Height);
	/** Health: what was just lost stays behind in white and drains after it. Trail is the bar's own memory. */
	void HealthBar(float X, float Y, float Width, float Fraction, float& Trail, double& HurtAt, const FLinearColor& Fill, float Height);
	/** Posture: grows out from the middle, and burns brighter as it is about to break. */
	void PostureBar(float X, float Y, float Width, float Fraction, float Height);
	/** Stamina bar (duel.Stamina): flashes red when an action was refused, dims while it rests. */
	void StaminaBar(float X, float Y, float Width, const DuelRules::FFighterLog& Log, float Height);
	/** The six special attacks: the one E starts next is lit, the ones cooling down fill up again. */
	void Specials(float X, float Y, float S, const class ADuelGameMode& Gm, int32 Next);
	/** The gourds left (T), next to the special attacks; fills while one is being drunk. */
	void Potions(float X, float Y, float S, int32 Left, float Drinking);
	/** Drawing of the analysis panels, which are laid out for 1280 x 720: scaled around the corner they hang from. */
	void PanelText(const FString& Text, const FLinearColor& Color, float X, float Y, UFont* Font = nullptr, float Scale = 1.f);
	void PanelRect(const FLinearColor& Color, float X, float Y, float Width, float Height);
	float PanelScale = 1.f, PanelLeft = 0.f;
	float HelpWidth = 0.f; // the controls' widest line, as drawn last frame
	float BossTrail = 1.f, PlayerTrail = 1.f;
	double BossHurtAt = -1.0, PlayerHurtAt = -1.0;
	/** duel.ShowMind: the boss's mind panel (top right). */
	void MindPanel(const ADuelBossController& Brain, float W);
	/** Before / after learning (key B): the untrained and the trained brain side by side (top left), and the switch banner. */
	void BrainPanel(const ADuelBossController& Brain, float W, float H);
};
