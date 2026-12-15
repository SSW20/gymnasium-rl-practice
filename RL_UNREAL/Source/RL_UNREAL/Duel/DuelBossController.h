#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "Duel/DuelRules.h"
#include "DuelBossController.generated.h"

class ACombatCharacter;
class ADuelGameMode;
class ADuelPlayerController;

/** Live learning (duel.Adapt): what the boss learned about the player during play, on top of its trained tables. Kept
 *  across restarts until the editor closes (duel.AdaptKeep), cleared by duel.AdaptReset. */
struct FDuelAdaptMemory
{
	float Opening[23] = {};  // added to the opening table's value of each action (attacks 5..22)
	int32 Worked[23] = {}, Failed[23] = {};
	float Mix[3] = {};       // normal / delay / feint: how well each has worked (moves duel.MixTarget / MixFeintShare)
	float Defense[5] = {};   // added to the defense table's value of take it / guard / dodge B L R
	int32 Lessons = 0;
	FString Model;
	// duel.AdaptByStyle: the values above are for the player's current style - parries many of the boss's attacks (1) or
	// not (0); the other style's values wait here (not fading) until the player switches back.
	float OtherOpening[23] = {}, OtherMix[3] = {}, OtherDefense[5] = {};
	int32 Style = 0;
	uint8 StylesSeen = 1;    // bit per style: its values were used (a first switch starts from a copy of the current ones)
	uint32 RecentParried = 0;  // the last attacks that met the player: bit set = parried (newest in bit 0)
	int32 RecentCount = 0;
};

/** Before / after learning (key B, duel.BossBrain): what each brain (model) did this session. Kept across restarts until
 *  the editor closes. */
struct FDuelBrainStats
{
	int32 BossBlows = 0, BossHits = 0, BossWhiffs = 0, BossStopped = 0; // the boss's hit windows: landed / swung at air / parried, guarded or dodged
	int32 PlayerBlows = 0, PlayerHits = 0, PlayerStopped = 0;           // the player's hit windows: landed / parried, guarded or dodged by the boss
	int32 Rounds = 0, BossWins = 0;
};

/**
 * AI controller of the duel boss. A Behavior Tree (built in code, see BuildTree) decides which branch runs, and each
 * branch asks this controller to look up the trained Q table (duel.BossModel, mk31 by default):
 *
 *   Selector "Boss"
 *     [Chain point]  -> Chain decision   (keep combo / cut / cut and back off / cut and strafe, after each hit window)
 *     [Blocked]      -> Wait             (groggy or playing a montage)
 *     [Cooldown]     -> Hold             (sliding approach / retreat / strafe until the next decision, 0.28 s)
 *     [Threat]       -> Defend           (guard / parry / dodge B L R from the defense table)
 *     (otherwise)    -> Opening          (wait / approach / retreat / strafe / one of 18 attacks from the opening table)
 *
 * The state rows are built exactly like the training harness (BossDuel.cpp) so that the table sees the same states.
 */
UCLASS()
class ADuelBossController : public AAIController
{
	GENERATED_BODY()
public:
	ADuelBossController();

	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;
	/** Refreshes every frame (facing, attack tempo) even while the tree waits on a montage. */
	virtual void Tick(float DeltaSeconds) override;

	/** Tables to play: DuelAI/<duel.BossModel>_*.bin in the project folder (mk31), -BossTable=<path prefix> overrides. */
	bool LoadTables();
	void BuildTree();

	// Conditions (decorators) and actions (tasks) of the tree.
	bool IsChainPoint();
	bool IsBlocked();
	bool InCooldown();
	bool IsThreat();
	void DoChain();
	void DoDefend();
	void DoOpening();
	/** Slides during the decision cooldown; true when the hold is over. */
	bool DoHold(float DeltaSeconds);

	/** Before / after learning: "untrained" plays all-zero Q tables (every decision random among the allowed actions, no
	 *  mix-ups, no live learning); SwitchModel loads another model into the boss in the middle of a fight. */
	static bool IsUntrained();
	/** "rules": a hand-written boss in place of the Q tables (same attacks, speed, health and masks), to compare the learned
	 *  one with. A map named Lvl_RuleBoss* always plays it. */
	static bool IsRules();
	static bool IsRulesMap(const UWorld* World);
	/** A map named Lvl_BlindBoss*: each round a brain of duel.BlindBrains, not shown; the player rates it after the round. */
	static bool IsBlindMap(const UWorld* World);
	static FString CurrentModel();
	void SwitchModel(const FString& Model);
	/** B / Shift+B: the next / previous brain of duel.BossLadder (untrained, then generations of the self-play lineage). */
	void StepBrain(int32 Direction);
	static TArray<FString> Ladder();
	/** Training generation of a model (the number at the end of its name: mk12 -> 12), -1 for untrained. */
	static int32 Generation(const FString& Model);
	/** Non-zero Q values of a model's tables (read once), and the tables' size. */
	static int32 LearnedCount(const FString& Model);
	static int32 TotalCount();
	static FDuelBrainStats& BrainStats(const FString& Model);
	static FDuelBrainStats& CurrentBrainStats();
	/** Q values the loaded tables hold (not zero) and their total. */
	int32 LearnedValues = 0, TotalValues = 0;
	/** The switch's banner (HUD), real time it was shown. */
	FString BrainBanner, BrainBannerSub;
	double BrainBannerAt = -100.0;

	/** Last decision, for the HUD and logs. */
	FString LastDecision;
	/** Greedy by default; >0 picks uniformly among actions within this distance of the best (opening only). */
	float TableDelta = 0.f;
	/** The boss does nothing for this long after spawning, so the player can get ready. */
	float StartFreezeSeconds = 5.f;
	/** Play rate of the boss's attack montages (1 = the speed the tables were trained at). -BossRate= overrides. */
	float AttackRate = 0.75f;
	double FrozenUntil = 0.0;

	UFUNCTION() void OnBossParried(AActor* Attacker);
	UFUNCTION() void OnPlayerParried(AActor* Attacker);

	/** The boss's mind panel (duel.ShowMind): the last opening decision's best actions with their trained and learned values. */
	struct FMindRow { int32 Action = 0; float Table = 0.f, Learned = 0.f, Again = 0.f; };
	TArray<FMindRow> MindTop;
	int32 MindChosen = -1;
	FString MindState;
	struct FLesson { FString Text; double At = 0.0; float Delta = 0.f; };
	TArray<FLesson> Lessons; // newest last
	static const FDuelAdaptMemory& Adapt();
	static bool AdaptOn();
	int32 Reactions(int32 Kind) const { return OppReaction[Kind]; }
	int32 Habit() const { return OpponentHabit(); }
	int32 MixShown() const { return MixPlayed; }
	int32 MixCounted() const { return MixAttacks; }
	/** duel.MixTarget / MixFeintShare moved by what the live learning saw of delays and feints. */
	float EffectiveMixTarget() const;
	float EffectiveFeintShare() const;

private:
	void Refresh();
	/** duel.BossHitEscape: in a hit reaction past duel.HitEscape (the player's rule), so a guard / dodge may cut it. */
	bool CanEscapeHit() const;
	int32 Choose(const TArray<float>& Table, int32 Base, int32 Count, const TArray<bool>& Mask, float Delta, const float* Bias = nullptr);
	/** Live learning: the outcome of the boss's last attack / defense, judged once it is over. */
	void UpdateAdapt();
	void ResolveAttack();
	void ResolveDefense();
	void ResolveMove();
	void AddLesson(const FString& Text, float Delta);
	/** duel.BossRepeatPenalty: how often each attack was used lately (decays by duel.BossRepeatDecay per attack). */
	float RecentUse[23] = {};
	/** duel.BossMaxRepeat: the last attack opened with and how many times in a row. */
	int32 LastAttack = -1, LastAttackRun = 0;
	double QuietSince = -1.0; // last attack by either fighter (duel.BossPatience)
	int32 PendAttack = -1, PendMix = 0;
	TWeakObjectPtr<UAnimMontage> PendMontage;
	double PendAt = 0.0;
	float PendPlayerDamage = 0.f, PendPlayerPosture = 0.f, PendBossDamage = 0.f;
	bool bPendParried = false;
	int32 PendMove = -1;        // live learning: the last move (wait / approach / retreat / strafe), judged at the next decision
	float PendMoveDamage = 0.f;
	int32 PendDefense = -1;
	double PendDefenseAt = 0.0;
	float PendDefenseDamage = 0.f, PendDefensePosture = 0.f;
	bool bPendDefenseParried = false;
	int32 OpponentHabit() const;
	int32 BossLow() const;
	void SampleReaction();
	ADuelGameMode* Mode() const;
	static float RuleReach(int32 Action);
	int32 RuleOpening(const TArray<bool>& Mask, int32 Band);
	int32 RuleDefense(float PostureShare, bool bWinded) const;
	int32 RuleChain(bool bLanded) const;
	int32 RuleMove = 0;           // a move the rules hold for a while
	double RuleMoveUntil = 0.0;
	bool bRuleAttacked = false;   // the last decision was an attack: maybe rest after it

	TArray<float> Opening; // (4,4,10,48,23)
	TArray<float> Defense; // (4,9,3,9,5)
	FRandomStream Random;
	bool bTablesLoaded = false;

	uint64 RefreshedFrame = ~0ull;
	bool bValid = false;
	double Now = 0.0;
	float Distance = 0.f;
	/** Facing turn toward the player (eased spring, duel.TurnSpring). */
	DuelRules::FYawSpring Facing;
	/** Turn-in-place clip playing (duel.BossTurnInPlace): its root motion turns the boss, stopped once it faces the player. */
	TWeakObjectPtr<UAnimMontage> TurnMontage;
	float TurnSign = 0.f;
	/** Starts / ends the turn-in-place clip; true while it turns the boss. */
	bool UpdateTurnInPlace(ACombatCharacter& B, float Error);
	FVector Toward = FVector::ZeroVector;
	TWeakObjectPtr<ACombatCharacter> Boss;
	TWeakObjectPtr<ACombatCharacter> Player;
	/** duel.Stance: the player blow (attack, hit window) the boss last turned its guard to. */
	TWeakObjectPtr<const UAnimMontage> StanceReadMontage;
	int32 StanceReadHit = -1;
	void UpdateStance();
	/** Timing mix-ups (duel.BossMix): 0 normal, 1 delayed strike, 2 feint, 3 combo cut (stops before blow MixOrdinal and
	 *  draws back), 4 combo pause (holds before blow MixOrdinal, then strikes), decided per attack (montage instance). */
	int32 Mix = 0;
	int32 MixOrdinal = 0; // the blow the mix-up acts on
	TArray<float> MixTable; // trained mix-up table (<model>_mix.bin), empty when the model has none
	float MixFloor = 0.f; // a pull-back stops here (past the previous blow's window, so no blow replays backward)
	bool MixFeintLike() const { return Mix == 2 || Mix == 3; }
	int32 MixInstance = -1;
	int32 MixPhase = 0; // 0 winding up, 1 holding, 2 released (delay: snapping out / feint: pulling back), 3 done
	int32 MixCycle = 0;
	bool bMixCharge = false; // special attack: the mix-up is a longer charge in its still charging pose
	int32 MixAttacks = 0, MixPlayed = 0; // boss attacks this bout / those given a table mix-up (duel.MixTarget)
	float MixHoldAt = 0.f;
	float MixHold = 0.f;
	double MixT0 = 0.0;
	/** duel.MixPunish: the player's last defense press (each opens a parry window) and the current hold's start. */
	double MixHoldStart = -1.0;
	bool bMixPunishPending = false;
	bool bPlayerWasDefending = false;
	double PlayerPressAt = -1.0;
	int32 MixPunishes = 0;
	/** Shapes the attack's play rate for its mix-up; true while it does (the tempo code then leaves the rate alone). */
	bool UpdateMix(UAnimInstance& BossAnim, UAnimMontage& Attack, int32 InstanceId, float Position, float Hit, int32 Ordinal, float Lead);

	// Player attack seen by the boss.
	bool bPlayerAttack = false;
	float PlayerPosition = 0.f;
	float PlayerHit = 0.f;
	int32 PlayerOrdinal = 0;
	bool bThreat = false;
	int32 Phase = 0;
	TWeakObjectPtr<UAnimMontage> ThreatMontage;
	int32 ThreatOrdinal = -1;
	double ThreatSeenAt = 0.0;
	bool bThreatAnswered = false;
	int32 DefenseHitStep = 0;
	int32 DefenseTimeBucket = 0;

	// Decision bookkeeping.
	double NextDecision = 0.0;
	int32 Move = 0;
	int32 LastDefense = 0;
	float PlayerHpAtDecision = 0.f;
	int32 OppReaction[4] = {}; // how the player answered boss attacks: 1 guard/parry, 2 dodge, 3 nothing
	int32 OpponentCue = 0;
	TWeakObjectPtr<UAnimMontage> SampledMontage;
	int32 SampledOrdinal = -1;
	int32 DecisionCount = 0;
	int32 TempoInstance = -1; // montage instance whose tempo is being shaped
	double TempoStart = 0.0;
	bool bTempoLogged = false;
	int32 AssistInstance = -1, AssistOrdinal = -1; // hit window the reach assist is working on
	float AssistUsed = 0.f;
	FTimerHandle BossRecoilTimer, PlayerRecoilTimer;
	int32 LocoMove = 0; // move whose walk loop is playing
	double LocoMovingAt = -1.0; // last time a decision asked for a move (the loop carries on briefly between decisions)
	void UpdateLocomotion();
};
