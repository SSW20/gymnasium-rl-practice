#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "DuelPlayerController.generated.h"

class ACombatCharacter;
class ADuelGameMode;

/**
 * Keyboard and mouse controls for the player's fighter. The player has the boss's moves:
 *
 *   W A S D          move (relative to the camera)        Mouse            look (when lock-on is off)
 *   Left mouse       light attack, cycles Attack04..07    Tab / Middle     toggle lock-on on the boss
 *   E                heavy attack, cycles SPAttack01..06  Right mouse      hold: guard (tap just before a hit: parry)
 *   Q                full combo, cycles the 3 long combos Space            dodge (A left, D right, otherwise back)
 *   1 2 3            combo starters Attack01_1/02_1/03_1  R / F            counter strike after a dodge (B / F)
 *   Enter            restart the fight
 *
 * A guard, parry or dodge can also cancel a multi-hit attack after its first hit window, like the boss's combo cuts.
 */
UCLASS()
class ADuelPlayerController : public APlayerController
{
	GENERATED_BODY()
public:
	virtual void PlayerTick(float DeltaSeconds) override;
	virtual void OnPossess(APawn* InPawn) override;

	/** Read by the boss AI to learn how the player reacts to its attacks. */
	bool bGuardHeld = false;
	double LastGuardAt = -100.0;
	double LastDodgeAt = -100.0;
	bool bLockOn = true;

	/** HUD: last action name. */
	FString LastActionText;

private:
	ADuelGameMode* Mode() const;
	bool CanAct(ACombatCharacter& Fighter) const;
	bool CanCancel(ACombatCharacter& Fighter) const;
	void FaceBoss(ACombatCharacter& Fighter);
	void Attack(ACombatCharacter& Fighter, int32 Action);
	void Guard(ACombatCharacter& Fighter);
	void Dodge(ACombatCharacter& Fighter);

	int32 LightIndex = 0;
	int32 HeavyIndex = 0;
	int32 ComboIndex = 0;
};
