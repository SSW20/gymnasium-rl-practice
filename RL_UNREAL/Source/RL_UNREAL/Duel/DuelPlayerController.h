#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Duel/DuelRules.h"
#include "Duel/DuelFPArms.h"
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
 *   T                drink a potion                       H                analysis view
 *   Enter            restart the fight                    V                first / third person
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
	/** The special attack (12-17) that E starts next: the next in the cycle that is not cooling down. */
	int32 NextSpecial() const;
	FString StateText;
	/** How far into drinking a potion the player is (0..1; negative when it is not). */
	float DrinkShare() const;
	/** Parry window the player gets: wider than the default 0.10 s so a human can time it. */
	float PlayerParryWindow = 0.30f;

	ADuelPlayerController();
	/** First person: the eye this frame (ADuelCameraManager, while the view is built); false in third person. */
	bool FirstPersonEye(float DeltaSeconds, FVector& OutEye);
	/** First-person arms (duel.FPArms) against the view being built; hides them in third person. */
	void UpdateFirstPersonArms(const struct FMinimalViewInfo& View, float DeltaSeconds);
	/** Inspection (duel.SnapTransitions): Count screenshots <Prefix>_<centiseconds>.png from now, every duel.SnapEvery frames.
	 *  Ignored while an earlier burst is still queued. */
	void SnapBurst(const FString& Prefix, int32 Count, int32 Every = 0, bool bPreempt = false, AActor* Subject = nullptr);

private:
	/** Deflect camera: the yaw the camera held before the deflect took over. */
	int32 SnapInterval = 0; // frames between the current burst's shots (0 = duel.SnapEvery)
	bool bDeflectCam = false;
	/** Lock-on framing (duel.CamFrameWidth): degrees the view is turned left of the line to the boss (eased). */
	float CamFrameYaw = 0.f;
	/** The boom's mount on the body (BP: 40 cm right, 70 up), kept on the view's side instead (duel.CamMountFollowsView). */
	TWeakObjectPtr<class USpringArmComponent> MountBoom;
	FVector BoomMount = FVector::ZeroVector;
	double BoomSeenAt = -1.0;
	FRotator DeflectCamFrom = FRotator::ZeroRotator;
	ADuelGameMode* Mode() const;
	bool CanAct(ACombatCharacter& Fighter) const;
	/** T: a potion (duel.Potions a round). The gourd is at the mouth half a second in; a blow before the swallow stops it and the potion is kept. */
	void Drink(ACombatCharacter& Fighter);
	void UpdateDrink(ACombatCharacter& Fighter);
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> DrinkMontage;
	/** The gourd in the left hand, made on first use. */
	UPROPERTY(Transient) TObjectPtr<class USceneComponent> Gourd;
	bool bSwallowed = false;
	bool bDrinkSound = false;
	bool CanCancel(ACombatCharacter& Fighter) const;
	void FaceBoss(ACombatCharacter& Fighter, float DeltaSeconds = -1.f);
	/** Real keyboard / mouse, or the autopilot's virtual keys when duel.AutoPlayer is on. */
	bool KeyDown(const FKey& Key) const;
	bool KeyPressed(const FKey& Key) const;
	/** Test player: approaches, strafes, attacks, guards or dodges the boss's attacks with a human-like delay. */
	void RunAutoPilot(ACombatCharacter& Fighter);
	/** Deterministic test scenarios (duel.Scenario): 1 guard up/down, 2 locomotion 8 directions x walk/run/crouch/guard,
	 *  3 the player's 18 attacks, 4 watch the boss's attacks. Each one requests named screenshots at fixed moments. */
	void RunScenario(ACombatCharacter& Fighter, int32 Scenario);
	void Snap(const FString& Name);
	void FlushSnaps();
	int32 ScenarioActive = 0;
	double ScenarioT0 = 0.0;
	int32 ScenarioStep = -1;
	double ScenarioBreakAt = -1.0, ScenarioPressAt = -1.0;
	double StepT0 = 0.0;
	int32 StepShots = 0;
	TWeakObjectPtr<UAnimMontage> WatchedMontage;
	int32 WatchedInstance = -1;
	int32 WatchedShots = 0;
	double WatchedEndAt = -1.0;
	TArray<FString> SnapQueue;
	TWeakObjectPtr<AActor> SnapSubject; // "{p}" in a shot name becomes its pelvis's screen position (x_y pixels)
	uint64 LastSnapFrame = 0;
	double SnapOrigin = 0.0;
	bool bAuto = false;
	TSet<FKey> AutoDown;
	TSet<FKey> AutoPressed;
	TSet<FKey> AutoHeldLast;
	double AutoNextThink = 0.0;
	double AutoReactAt = -1.0;
	double AutoGuardUntil = -1.0;
	double AutoMoveUntil = 0.0;
	int32 AutoChoice = 0;
	// duel.AutoStyle 1 / 2 (counter-puncher, parry reader)
	bool bAutoBossWasAttacking = false;
	double AutoBossSeenAt = 0.0;
	double AutoCounterAt = -1.0;
	double AutoCounterUntil = -1.0;
	double AutoReaderPressAt = -1.0;
	double AutoReaderCheckAt = -1.0;
	double AutoReaderHoldUntil = -1.0;
	double AutoReaderOpenUntil = 0.0;
	int32 AutoDecidedOrdinal = -1;
	int32 AutoReaderParries = 0;
	int32 AutoReaderWhiffs = 0;
	int32 AutoReaderCatches = 0;
	int32 AutoCounters = 0;
	TArray<FKey> AutoMoveKeys;
	FRandomStream AutoRandom{1234};
	bool Attack(ACombatCharacter& Fighter, int32 Action);
	void Guard(ACombatCharacter& Fighter);
	bool Dodge(ACombatCharacter& Fighter, int32 Direction);
	bool InRecovery(ACombatCharacter& Fighter) const;
	bool InDodgeTail(ACombatCharacter& Fighter) const;
	void StopCancelled(ACombatCharacter& Fighter, float BlendOut);
	/** Input buffer (duel.InputBuffer): one attack (Action >= 0) or dodge (Action -1, Direction) pressed while busy. */
	int32 BufferedAction = 0;
	int32 BufferedDirection = 0;
	double BufferedAt = -1.0;
	void NoteBusyPress(ACombatCharacter& Fighter, int32 Action, int32 Direction);
	void FlushBufferedPress(ACombatCharacter& Fighter);
	/** Left click: one of the three combos (Attack01_4 / 02_6 / 03_5, picked at random), one blow per click: a click
	 *  during a blow carries on to the next, otherwise the combo stops after the blow (duel.ClickComboGrace / Blend). */
	TWeakObjectPtr<UAnimMontage> ClickCombo;
	int32 ClickComboBlow = 0;
	bool bClickComboNext = false;
	bool bBufferedClick = false; // the buffered press is a left-click combo start
	void StartClickCombo(ACombatCharacter& Fighter);
	void UpdateClickCombo(ACombatCharacter& Fighter);
	/** Plays the looping 8-direction walk / run / crouch / guard-walk montage. True when the animation's root motion moves the fighter. */
	bool UpdateLocomotion(ACombatCharacter& Fighter, float Forward, float Right);

	/** Action-start snaps turn the actor at once (gameplay) and the mesh catches up over duel.PlayerSnapSmooth (visual). */
	float MeshYawOffset = 0.f;
	float MeshYawSpeed = 0.f; // degrees per second of the offset (it starts with the turn speed the body had at the snap)
	/** Lock-on facing turn (eased spring, duel.TurnSpring). */
	DuelRules::FYawSpring FacingSpring;
	/** Attack homing (magnetism) in the wind-up before each hit window: eased slide toward the boss and turn onto it. */
	void UpdateAttackHoming(ACombatCharacter& Fighter, float DeltaSeconds);
	int32 HomingOrdinal = -1, HomingInstance = -1;
	float HomingUsed = 0.f;
	FRotator MeshBaseRotation = FRotator::ZeroRotator;
	bool bMeshBaseSet = false;
	void SmoothMeshYaw(ACombatCharacter& Fighter, float DeltaSeconds);

	/** First person (duel.FirstPerson, V): the camera at the eye (damped, the head hidden); a view layer only. */
	void UpdateFirstPerson(ACombatCharacter& Fighter, bool bFirst, float DeltaSeconds);
	bool bFirstPersonApplied = false;
	bool bEyeSet = false;
	FVector EyeLocal = FVector::ZeroVector;
	float SavedFov = 90.f;
	FDuelFPArms FPArms;
	bool bHeadHidden = false; // the body's neck / head bone hidden (full-body first person)
	/** Locked on and standing: a turn-in-place clip steps the feet round when the boss gets duel.PlayerTurnMin off the facing. */
	void UpdateTurnInPlace(ACombatCharacter& Fighter, bool bMoving);
	float TurnSign = 0.f;
	/** Ran out of stamina while running: walk until it is back to 30. */
	bool bRunWinded = false;

	int32 LocoKey = -1;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> GuardLoop;

	int32 LightIndex = 0;
	int32 HeavyIndex = 0;
	int32 ComboIndex = 0;
};
