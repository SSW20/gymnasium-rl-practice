#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "DuelPlayerController.generated.h"

class ACombatCharacter;
class ADuelGameMode;
class UAnimSequenceBase;

/**
 * Keyboard and mouse controls for the player's fighter. The player has the boss's moves:
 *
 *   W A S D          move (relative to the camera)        Mouse            look (when lock-on is off)
 *   Left mouse       light attack, cycles Attack04..07    Tab / Middle     toggle lock-on on the boss
 *   E                heavy attack, cycles SPAttack01..06  Right mouse      hold: guard (tap just before a hit: parry)
 *   Q                full combo, cycles the 3 long combos Space            dodge (A left, D right, otherwise back)
 *   1 2 3            combo starters Attack01_1/02_1/03_1  R / F            counter strike after a dodge (B / F)
 *   Shift            run                                  Ctrl / C         crouch (hold)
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

	/** HUD: last action name and the current movement state (walk, run, crouch, guard walk). */
	FString LastActionText;
	FString StateText;
	/** Parry window the player gets: wider than the default 0.10 s so a human can time it. */
	float PlayerParryWindow = 0.30f;

private:
	ADuelGameMode* Mode() const;
	bool CanAct(ACombatCharacter& Fighter) const;
	bool CanCancel(ACombatCharacter& Fighter) const;
	void FaceBoss(ACombatCharacter& Fighter, float DeltaSeconds = -1.f);
	/** Real keyboard / mouse, or the autopilot's virtual keys when duel.AutoPlayer is on. */
	bool KeyDown(const FKey& Key) const;
	bool KeyPressed(const FKey& Key) const;
	/** Test player: approaches, strafes, attacks, guards or dodges the boss's attacks with a human-like delay. */
	void RunAutoPilot(ACombatCharacter& Fighter);
	bool bAuto = false;
	TSet<FKey> AutoDown;
	TSet<FKey> AutoPressed;
	TSet<FKey> AutoHeldLast;
	double AutoNextThink = 0.0;
	double AutoReactAt = -1.0;
	double AutoGuardUntil = -1.0;
	double AutoMoveUntil = 0.0;
	int32 AutoChoice = 0;
	TArray<FKey> AutoMoveKeys;
	FRandomStream AutoRandom{1234};
	void Attack(ACombatCharacter& Fighter, int32 Action);
	void Guard(ACombatCharacter& Fighter);
	void Dodge(ACombatCharacter& Fighter);
	/** Plays the looping 8-direction walk / run / crouch / guard-walk montage. True when the animation's root motion moves the fighter. */
	bool UpdateLocomotion(ACombatCharacter& Fighter, float Forward, float Right);

	int32 LocoKey = -1;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> GuardLoop;

	int32 LightIndex = 0;
	int32 HeavyIndex = 0;
	int32 ComboIndex = 0;
};
