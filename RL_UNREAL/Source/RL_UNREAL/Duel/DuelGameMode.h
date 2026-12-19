#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Duel/DuelRules.h"
#include "DuelGameMode.generated.h"

class ACombatCharacter;
class ADuelBossController;
class UAnimMontage;
class UDuelSound;

/**
 * Playable duel: you (third person, same moves as the boss) against the boss driven by the trained Q table through a
 * Behavior Tree. Spawns the sky/sun, the boss and its AI controller, tracks the result and reloads the level after
 * a fight. Inert when the project runs as a training harness (-BossLockstepPort / -RuleBoss / -BossOpeningTable).
 */
UCLASS()
class ADuelGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	/** The fighter's sword, from the guard to the tip (world). */
	static bool Blade(const ACombatCharacter& Fighter, FVector& Base, FVector& Tip);
	/** The fight is decided (banner shown, restart pending). */
	bool IsOver() const { return bOver; }
	ADuelGameMode();

	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;

	DuelRules::FFighterLog PlayerLog;
	DuelRules::FFighterLog BossLog;

	UPROPERTY(Transient) TObjectPtr<ACombatCharacter> Boss;
	UPROPERTY(Transient) TObjectPtr<ADuelBossController> BossBrain;
	/** Every sound of the duel (duel.Sound). */
	UPROPERTY() TObjectPtr<UDuelSound> Sound;

	/** "" while fighting, otherwise the banner shown by the HUD. */
	FString Banner;
	ACombatCharacter* PlayerCharacter() const;
	void Restart();
	/** Blind comparison: the round is over and the player has not rated the boss yet (keys 1-5). */
	bool AwaitingRating() const;
	void Rate(int32 Score);
	/** The rating given this round (0 = none yet). */
	int32 Rating = 0;
	/** Seconds the round has been over (for the rating prompt). */
	float OverFor() const;
	/** Distance between the fighters as drawn (called by the HUD, after every actor has moved this frame). */
	void NoteDrawnGap(float Gap) { ++DrawnFrames; DrawnMin = FMath::Min(DrawnMin, Gap); if (Gap < DrawnCloseLimit) ++DrawnClose; }
	int32 DrawnFrames = 0, DrawnClose = 0;
	float DrawnMin = 1e9f, DrawnCloseLimit = 70.f;
	/** Closest the two bodies (pelvis / spine_03 / head, 2D) came, frames under duel.BodyGap before the push, pushes. */
	float BodyMin = 1e9f;
	int32 BodyPushes = 0;
	double BodyCloseLogged = -1.0;

private:
	bool bHarness = false;
	/** Keeps the duel's animations (DuelRules::PreloadPaths) streamed in and referenced for the whole match. */
	TSharedPtr<struct FStreamableHandle> PreloadHandle;
	double PreloadStart = 0.0;
	bool bHeldBlack = false;
	bool bEffectsWarmed = false;
	TArray<TWeakObjectPtr<class UNiagaraSystem>> WarmingEffects;
	bool bOver = false;
	double OverAt = 0.0;
	double RoundStartAt = 0.0;
	bool bFadingOut = false;
	bool bSheathed = false;
	double LoserLow = 1e6; // its head above the floor, last frame
	bool bEndSound = false;
	double SheathSoundAt = 0.0;
	FVector ClashAt = FVector::ZeroVector; // where the blades of the running clash meet (its sound)
	// Hit stop: a landed hit freezes the world for duel.HitStop real seconds.
	float LastHp[2] = {-1.f, -1.f};
	double HitStopUntil = 0.0;
	double HitStopStart = 0.0;
	float SavedDilation = 1.f;
	bool bHitStopping = false;
	void UpdateHitStop(ACombatCharacter* Player);
	// A blow that landed, until its blade gets to the body: the rules take the hit up to ~0.14 s before it is seen to touch.
	float BlowSize[2] = {0.f, 0.f}; // by victim (boss, player); 0 = none under way
	float BlowLeft[2] = {0.f, 0.f};
	float BlowLast[2] = {0.f, 0.f};
	void UpdateBlows(float DeltaSeconds);
	void BlowLands(int32 Who);
public:
	/** Freezes the world (8% speed) for Seconds of real time; used for landed hits and parries. */
	void TriggerHitStop(float Seconds);
	/** Deflect (the posture-breaking parry): the world slows to duel.DeflectSlowmo over the clash and eases back, and the
	 *  two fighters ease into the bundle pair's relative spacing (duel.DeflectAlign). False when slow motion is off. */
	bool StartDeflect(ACombatCharacter& Defender, ACombatCharacter& Attacker);
	/** Deflect camera weight 0..1 (eases in, holds through the slow motion, eases out with it) and the clash point it frames. */
	float DeflectCamWeight() const;
	FVector DeflectFocus() const;
	/** Yaw from the defender to the attacker at the clash (the deflect camera's base, so it does not swing as they pass). */
	float DeflectYaw = 0.f;
	/** Blade clash (parried or guarded blow): both sword arms reach (IK) so the blades meet where they pass closest, held
	 *  through the impact and released; EffectAt becomes the contact point (the sparks). duel.Clash*. */
	void StartClash(ACombatCharacter& Defender, ACombatCharacter& Attacker, bool bParry, FVector& EffectAt);
	/** Hit reaction side from the attacker's swing (duel.HitBySwing): the blade travelling across the defender toward its left
	 *  came from its right (1), toward its right from its left (3), otherwise front (0); a blow from behind stays back (2). */
	int32 HitSector(const ACombatCharacter& Defender, const AActor* Attacker) const;
	/** A blow was parried or blocked: a block costs the defender stamina (duel.StaminaGuard, x the attack's guard-break
	 *  scale); without enough the guard breaks. */
	void NoteDefend(ACombatCharacter& Defender, ACombatCharacter& Attacker, bool bParry);
private:
	bool bFixedStepSet = false;
	/** Runs after every actor ticked and the poses were evaluated (the bones then show what the IK was given). */
	void UpdateClash(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	void ClashImpact();
	FDelegateHandle ClashTickHandle;
	/** Each fighter's sword tip relative to its capsule (world axes) at the last two post-tick frames: the swing's motion. */
	FVector SwingTip[2] = {FVector::ZeroVector, FVector::ZeroVector}, SwingVel[2] = {FVector::ZeroVector, FVector::ZeroVector};
	bool bSwingTip[2] = {false, false};
	/** Spacing guard (duel.MinSpacing): each fighter's location after the last post-tick (for this frame's approach). */
	FVector SpacingLast[2] = {FVector::ZeroVector, FVector::ZeroVector};
	bool bSpacingLast[2] = {false, false};
	void KeepSpacing();
	/** Offsets for both sword hands (world, cm) from the blades as animated without them; false if unknown. */
	bool ClashOffsets(FVector Offset[2], FVector* Contact = nullptr, float* Gap = nullptr, float* Natural = nullptr) const;
	TWeakObjectPtr<ACombatCharacter> ClashFighters[2]; // defender, attacker
	FVector ClashApplied[2] = {FVector::ZeroVector, FVector::ZeroVector}; // world offset the hands got last frame
	FVector ClashLocal[2] = {FVector::ZeroVector, FVector::ZeroVector}; // the clash offsets in each fighter's mesh space
	bool bClashSolved = false;
	TWeakObjectPtr<UAnimMontage> ClashMontages[2]; // what each fighter played when the release began
	bool bClashReleaseSeen = false;
	float ClashCutAt = -1.f; // real seconds into the clash when one of them switched to another motion (-1: not yet)
	float ClashDelay = 0.f; // game seconds before the arms start to reach
	/** Parry / guard: the contact fires when the blade touches the defender's body, the blades cross ~0.1 s later. The arms,
	 *  the hit stop wait for that (natural gap stops shrinking), at most duel.ClashWaitMax game seconds. */
	bool bClashWaitCross = false;
	bool bClashSoundDue = false; // the arms are still reaching for the blades' touch
	void ClashSound();
	float ClashWaitLeft = 0.f, ClashWaitLast = 0.f, ClashWaited = 0.f;
	double ClashStart = -1.0; // real seconds
	float ClashHoldFor = 0.f;
	float ClashStartGap = 0.f, ClashMinGap = 0.f;
	float ClashGameSince = 0.f, ClashNaturalMin = 0.f, ClashNaturalAt = 0.f; // the blades as animated (no IK): closest, when (game s)
	bool bClashParry = false;
	bool bClashDeflect = false;
	void UpdateDeflect(float DeltaSeconds);
	TWeakObjectPtr<ACombatCharacter> DeflectFighters[2]; // defender, attacker
	FVector DeflectShift[2] = {FVector::ZeroVector, FVector::ZeroVector};
	float DeflectAlignLeft = 0.f; // game seconds
	float DeflectTurn = 0.f; // degrees the defender still turns to the pair's relative facing
	double SlowStart = 0.0;
	float SlowSaved = 1.f;
	float SlowDilation = 1.f;
	bool bSlowing = false;
	void SpawnScenery();
	/** The temple yard (duel.Garden); false when it is off or missing. */
	bool SpawnGarden();
	void SpawnBoss();

	/** Measurements for tuning the animations (logged as "DuelMetric ..."): hit windows that whiff, turning pops. */
	struct FWindowTrack
	{
		TWeakObjectPtr<UAnimMontage> Montage;
		int32 Window = -1;
		float TargetHp = 0.f;
		float TargetPosture = 0.f;
		int32 TargetParries = 0;
		float MinDistance = 0.f;
		float WindowEnd = 0.f;
		float LastPosition = 0.f;
		bool bTargetDodging = false;
	};
	struct FTurnTrack
	{
		float LastYaw = 0.f;
		bool bHasYaw = false;
		float MaxStep = 0.f;
		int32 Pops = 0;
		float IdleTurn = 0.f; // degrees turned in the current in-place turn (no montage playing)
		float IdleTurnTime = 0.f;
		// Lifts: the fighter's capsule rising above the arena floor (knockback launch, standing on the opponent).
		float FloorZ = 0.f;
		bool bHasFloor = false;
		float Rise = 0.f;       // highest rise in the current lift
		float AirTime = 0.f;
		bool bOnPawn = false;   // stood on the opponent during the current lift
		int32 Lifts = 0;
		float MaxRise = 0.f;
		FString LiftStart;
		float LiftGap = 0.f;
		float LiftVz = 0.f;
		// Transition smoothness: acceleration of the body (head, pelvis) and the sword hand in the mesh's own space, peak
		// over the 0.3 s after the active montage changes vs. every other frame (pops = unexplained jolts).
		FVector Bones[3][2];
		int32 BoneFrames = 0;
		float BoneDelta = 0.f; // delta time between the two stored frames
		TWeakObjectPtr<UAnimMontage> LastActive;
		int32 LastLoco = 0; // base-pose locomotion mode (duel AnimBP)
		bool bHadActive = false;
		FString TransFrom, TransTo;
		double TransAt = -1.0;
		float TransBody = 0.f, TransHand = 0.f;
		float TransPeakAt = 0.f; // seconds after the change where the body peak came
		int32 TransSeq = 0; // matches the duel.SnapTransitions screenshots (tr<seq>_...)
		TArray<float> TransBodyPeaks, TransHandPeaks, SteadyBody, SteadyHand;
	};
	void TrackSmooth(ACombatCharacter& Fighter, FTurnTrack& Track, float DeltaSeconds);
	void FlushTransition(FTurnTrack& Track, const TCHAR* Who);
	FWindowTrack BossWindow, PlayerWindow;
	FTurnTrack BossTurn, PlayerTurn;
	int32 Windows[2] = {}, Hits[2] = {}, Guarded[2] = {}, Whiffs[2] = {}, Dodged[2] = {}, Cut[2] = {}, Parried[2] = {};
	double NextSummary = 0.0;
	double LastFrameReal = 0.0;
	int32 Hitches = 0;
	void TrackWindows(ACombatCharacter& Attacker, ACombatCharacter& Target, const DuelRules::FFighterLog& Log, FWindowTrack& Track, int32 Who);
	void TrackTurn(ACombatCharacter& Fighter, FTurnTrack& Track, float DeltaSeconds);
	void LogSummary();
};
