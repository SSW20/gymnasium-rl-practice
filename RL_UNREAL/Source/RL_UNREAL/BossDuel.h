#pragma once

#include "Camera/CameraActor.h"
#include "BossDuel.generated.h"

class ACombatCharacter;
class UBossLockstepComponent;
class UAnimMontage;

UCLASS()
class ABossDuel : public ACameraActor
{
	GENERATED_BODY()
public:
	ABossDuel();
protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
private:
	void ResetRound();
	void StepOpponent(float DeltaSeconds, float Distance, double Now);
	void RequestDecision(bool bDefense, int32 Phase, float Distance);
	void FinishRound();
	void PlayAttack(ACombatCharacter& Character, const TCHAR* Name, float Rate = 1.f);
	FString Outcome(int32 Result) const;
	UFUNCTION() void ApplyAction(int32 DecisionId, int32 Action);
	UFUNCTION() void Stop(int32 DecisionId);
	UFUNCTION() void CountBossParry(AActor* Attacker);

	UPROPERTY() TObjectPtr<ACombatCharacter> Boss;
	UPROPERTY() TObjectPtr<ACombatCharacter> Opponent;
	UPROPERTY() TObjectPtr<UBossLockstepComponent> Link;
	TWeakObjectPtr<UAnimMontage> OpponentAttack;
	TWeakObjectPtr<UAnimMontage> BossAttack;
	TWeakObjectPtr<UAnimMontage> LastGuarded;
	double RoundStart = 0;
	double NextDecision = 0;
	double NextOpponentAttack = 0;
	double GuardUntil = 0;
	double DecisionStarted = 0;
	float OpeningRecoveryStart = -1.f;
	float OpeningRecoverySeconds = 0.f;
	float BossHpAtDecision = 0;
	float OpponentHpAtDecision = 0;
	float BossPostureAtDecision = 0;
	bool bRoundEnded = false;
	bool bWaiting = false;
	bool bDefenseRequest = false;
	int32 PreviousDecision = 0;
	int32 Round = -1;
	int32 Move = 0;
	int32 RuleAttacks = 0;
	int32 StudyStyle = 0;
	int32 ParryCount = 0;
	int32 StudyEvaluationRounds = 0;
	int32 StudyTrainingRounds = 0;
	bool bDefenseStudy = false;
	bool bSplitScenarios = false;
	// -OpponentArchetypes: 0 aggressor, 1 turtle, 2 dodger, 3 punisher; chosen per scenario so that no single
	// boss move beats every opponent.
	bool bOpponentArchetypes = false;
	int32 OpponentArchetype = 0;
	bool bBossWasAttacking = false;
	// -OpponentParry: the opponent presses defense timed to the boss's next hit, so a real parry (which
	// costs the boss posture and can break its combo) is possible. Counters are logged per round.
	bool bOpponentParry = false;
	// -ParryCut: a successful parry cancels the attacker's montage (combo cut) and staggers it briefly.
	// -DodgeCounter: the opponent picks a random B/L/R dodge and counters right after it; more archetypes dodge.
	bool bParryCut = false;
	bool bDodgeCounter = false;
	// -NoFullCombo: opening actions 20..22 (the *_ALL full combos) are masked out.
	bool bNoFullCombo = false;
	bool bArmorBoth = false;
	// -ChainDecisions: after every hit window except the last, a multi-hit boss montage pauses for a decision
	// (continue / cut and stay / cut and retreat / cut and strafe). Reuses the opening table with Phase 2/3/8.
	bool bChainDecisions = false;
	bool bChainRequest = false;
	// -OpponentFirst: opponent starts in range and attacks immediately; boss's first decision is delayed 0.1 s.
	bool bOpponentFirst = false;
	// -OpponentCue: opening state exposes the opponent's last reaction to a boss attack (see RequestDecision).
	bool bOpponentCue = false;
	bool bHardOpponents = false;
	// -RuleBoss: the boss is driven by a hand-written rule policy (no Python link) on the withheld scenarios.
	// Attack choice: an attack is usable when the opponent is inside its reach (root-motion travel to the end of
	// its first hit window plus melee radius); otherwise approach. Defense is probabilistic.
	bool bRuleBoss = false;
	// -BossOpeningTable=<bin> -BossDefenseTable=<bin> [-TableDelta=<d>]: the boss plays a trained Q table (from
	// export_tables.py) with no Python link: greedy, or uniform among actions within d of the best (opening only).
	// Needs -DefenseStateV2 and the same state options the table was trained with.
	bool bTableBoss = false;
	float TableDelta = 0.f;
	TArray<float> BossOpening;
	TArray<float> BossDefense;
	FRandomStream BossTieRandom;
	void TableDecide(bool bDefense, bool bChain, int32 Band, int32 Sector, int32 Phase, int32 Low, const TArray<bool>& Mask);
	// -RuleOpponent: the opponent chooses attacks like the combo-rusher rule boss (see StepOpponent).
	bool bRuleOpponent = false;
	// -OppOpeningTable=<bin> -OppDefenseTable=<bin>: the opponent plays a trained Q table (greedy) from its own
	// point of view: same state rows, masks and chain/defense logic as the boss. Tables come from export_tables.py.
	bool bTableOpponent = false;
	// -OppScriptedShare=<p>: in training rounds the opponent is a scripted archetype (aggressor, turtle, dodger,
	// punisher) with probability p instead of a pool table; bTableRound is the per-round decision.
	bool bTableRound = false;
	bool bTrainingRound = false;
	float OppScriptedShare = 0.f;
	FRandomStream OppTieRandom;
	// -OppEpsilon=<p>: chance per table-opponent decision to pick a random legal action instead of the greedy one.
	float OppEpsilon = 0.f;
	TArray<float> OppOpening;
	TArray<float> OppDefense;
	TArray<TArray<float>> OppOpeningPool;
	TArray<TArray<float>> OppDefensePool;
	double NextOppDecision = 0;
	int32 OppMove = 0;
	int32 BossCue = 0;
	// Defense state: what this fighter did against the previous hit of the round (0 none/wait, 1 guard, 2 dodge).
	int32 OppReaction[4] = {}; // opponent reactions to boss attacks this round: 1 guard/parry, 2 dodge, 3 none
	bool bOpponentHabit = false;
	int32 OppOpeningLows = 2;
	// -RepeatRead: attacking again with the same attack group as the previous attack hits for RepeatScale (default 0.7);
	// the opening state's Low slot carries the previous group (Low + 2*habit + 6*group, group 0..7).
	bool bRepeatRead = false;
	float RepeatScale = 0.7f;
	int32 LastGroup[2] = {0, 0}; // 0 boss, 1 opponent
	// -ComboTotalCap=<x>: the hit scales of a multi-hit montage are shrunk so that their sum is at most x.
	float ComboTotalCap = 0.f;
	// -GuardBreak=<x>: single big attacks (SPAttack) cost a guarding defender x times the usual posture per hit.
	// -DodgePunish=<x>: an attacker whose attack is dodged loses x posture (half for single-hit attacks).
	float GuardBreak = 0.f;
	float DodgePunish = 0.f;
	// -OppPower=<x>: scripted-archetype opponents deal x times the damage (table opponents are unchanged).
	// -TypedCounter: archetypes counter much faster (punisher/turtle right after the boss attack, dodger right after
	// its dodge) and the aggressor attacks twice as often, so each type punishes a different boss habit.
	float OppPower = 0.f;
	bool bTypedCounter = false;
	// -GameCounter: the punisher (archetype 3) fights like the playable duel's counter-puncher autopilot (duel.AutoStyle 1):
	// it guards 90% of the boss's attacks for as long as they last (5% back dodge, 5% eats it), drops the guard
	// 0.02-0.1 s after an attack ends (or is cut) within 230 cm and answers at once with one of the player's combos
	// (Attack01_4 / 02_6 / 03_5_ALL, full tempo, no need to close in to 150 cm first), and opens on its own only after 2 s
	// without a boss attack. The old punisher (parries, no guard) never touched the boss's recovery.
	bool bGameCounter = false;
	// -GameReader: the parry reader (archetype 4) times its press like the playable duel's autopilot reader (duel.AutoStyle 2):
	// 0.13 s (duel.AutoReaderLead) before the hit read at the clip's visible play rate (a hold reads as the normal tempo,
	// so the game tempo does not fool it, only a delay / feint does) instead of 0.05 s at 1.0, commits within 300 cm
	// instead of 260, and parries with the player's window (duel.PlayerParryWindow 0.16 s instead of 0.10). The training
	// reader pressed after the blade had already met (it lands ~0.07 s before the clip's hit time) and was much weaker than
	// the game's: gen 36 beat it 57 / 57 in training and only 12 / 16 in the game.
	bool bGameReader = false;
	// -GameDefense: the counter-puncher and the parry reader defend through the playable duel's input rules
	// (ADuelPlayerController::Guard): a guard may cut a hit reaction past duel.HitEscape (0.25 s) and the fighter's own
	// combo between its first and last hit windows or 0.35 s past its last (duel.PlayerRecoveryCancel); and the reader, like
	// the autopilot reader, commits to a blow even while busy (its own counter, a hit reaction) and holds the button for
	// 0.45 s, so the guard comes out as soon as it may; a press that never came out by the 0.15 s check is no whiff. Before,
	// a press while busy was lost: the training reader was never fooled on a combo's later blow (8 bites in 57 rounds) while
	// the game's reader whiffed 90 times against gen 36's mix-ups in 17 rounds.
	bool bGameDefense = false;
	// -GameParry: parries follow the playable duel's duel.ParryMode 1 instead of -ParryCut: an ordinary parry costs the
	// attacker posture but leaves its attack running (a combo's later blows still come; the posture break ends it), and the
	// defender's parry reaction may be re-pressed at once for the next blow. With -ParryCut a parried boss combo was cut
	// and its next decision held 0.7 s, so mix-ups on a combo's later blows were rarely played against the parry reader
	// (gen 36: 30 of 73 mix-up decisions), while in the game the parried boss keeps attacking.
	bool bGameParry = false;
	// -GameRange: the game's distance rules for openings - Dodge_Attack_B only within 195 cm and against a wind-up / swing
	// (duel.BossBackAttackRange / BossBackAttackAnswer),
	// Dodge_Attack_F only from 195 cm (duel.BossForwardAttackMin), a groggy opponent more than 3 m away is approached
	// (duel.BossChaseGroggy).
	bool bGameRange = false;
	double ReaderHoldUntil = -1.0;
	/** -GameDefense: may the opponent guard now? Cuts an escapable hit reaction or a cancellable own attack. */
	bool FreeOpponentToDefend();
	// -MixCap=<x>: like the playable duel (duel.MixTarget, lifted by live learning to ~0.3 against most players and ~0.55
	// against a parry reader), a mix-up may only be picked while this round's share of mixed attacks is below x; above it
	// the mix decision allows only a plain blow. Without it the table mixed nearly every attack in training (gen 36 feinted
	// 357 of 395 attacks against the reader), which the game never lets it do.
	float MixCap = 0.f;
	// -MixMinShare=<x>: the other side, like the game's duel.MixMinShare: while the round's share of mixed attacks is below
	// x, half of the mix decisions allow only a delay or a feint (the table picks which). With the cap alone gen 37 learned
	// to mix only against the parry reader (2 of ~245 attacks against each other type), below the boss's 20% mix target.
	float MixMinShare = 0.f;
	int32 CapAttacks = 0;
	int32 CapPlayed = 0;
	// -LiveAdapt: the playable duel's live learning (duel.Adapt 1, duel.AdaptKeep 1) in training. Each finished boss
	// attack is judged as in ADuelBossController::ResolveAttack (+1 hit, +0.3 guarded, -1 parried, -1 punished, -0.4
	// dodged, -0.2 missed; all values decay by -AdaptDecay= each judgement), a move the boss was hit during loses
	// -AdaptRate=, a defense is judged 0.9 s on (+1 parried, -1 hit, -0.3 guard worn, +0.2 safe). The learned values are
	// added to the table's when choosing (sent to the Python learner with each request, used by the table boss here), and
	// the mix-ups' values lift the mix cap as the game's duel.MixTarget (base -MixTarget=, 0.28) is lifted. One memory per
	// opponent archetype, kept across rounds like the same player coming back. In the game a parry reader is beaten by what
	// live learning finds within the bout (mk31 settles on Attack07 with feints), which training tables could not learn
	// since they cannot tell the reader apart.
	bool bLiveAdapt = false;
	float AdaptRate = 0.3f, AdaptDecay = 0.97f, AdaptMax = 1.5f, MixTargetBase = 0.28f;
	// With -LiveAdapt also the game's variety rules (live learning alone snowballed in training: mk31 opened 99% of its
	// attacks against each scripted type with one attack and won 2 of 57 against the counter-puncher): an opening attack's
	// value drops by -RepeatPenalty= (duel.BossRepeatPenalty 0.6) per recent use (decayed by -RepeatDecay=, 0.6, per
	// attack), and the same attack opens at most -MaxRepeat= (duel.BossMaxRepeat 2) times in a row.
	float RepeatPenalty = 0.6f, RepeatDecay = 0.6f;
	int32 MaxRepeat = 2;
	float RecentUse[23] = {};
	int32 LastAttackAction = -1, LastAttackRun = 0;
	struct FAdaptMemory { float Opening[23] = {}; float Defense[5] = {}; float Mix[3] = {}; };
	FAdaptMemory AdaptMemory[8];
	FAdaptMemory& Adapt() { return AdaptMemory[FMath::Clamp(OpponentArchetype, 0, 7)]; }
	float EffectiveMixCap();
	FString AdaptToken(bool bDefense);
	float OpeningBias(int32 Action);
	int32 PendAttack = -1, PendMix = 0;
	TWeakObjectPtr<UAnimMontage> PendMontage;
	double PendAt = 0.0;
	float PendOppDamage = 0.f, PendOppPosture = 0.f, PendBossDamage = 0.f;
	bool bPendParried = false;
	int32 PendMove = -1;
	float PendMoveDamage = 0.f;
	int32 PendDefense = -1;
	double PendDefenseAt = 0.0;
	float PendDefenseDamage = 0.f, PendDefensePosture = 0.f;
	bool bPendDefenseParried = false;
	double OppDodgeAt = -1.0;
	int32 AdaptJudged[3] = {};
	void ResolveAdaptAttack();
	void ResolveAdaptMove();
	void ResolveAdaptDefense();
	bool bCounterPending = false;
	bool bCounterGuard = false;
	double CounterDueAt = -1.0;
	int32 GameCounters = 0;
	void PunishDodge(ACombatCharacter& Attacker);
	int32 OpponentHabit() const;
	int32 LastDefense = 0;
	int32 OppLastDefense = 0;
	int32 OppChainNext = 0;
	TArray<float> OppChainEnds;
	float BossHpAtOppDecision = 0.f;
	double OppThreatSeenAt = 0;
	int32 OppThreatOrdinal = -1;
	TWeakObjectPtr<UAnimMontage> OppThreatMontage;
	void StepTableOpponent(float DeltaSeconds, float Distance, double Now);
	double OpponentUsedAt[23] = {};
	FRandomStream RuleRandom;
	TArray<float> RuleReach;
	float RuleGuard = 0.30f;
	float RuleDodge = 0.25f;
	TMap<int32, double> RuleLastUsed;
	int32 RuleLastAttack = -1;
	double RuleLastAttackTime = -100.0;
	// 0 random usable attack, 1 combo rusher, 2 poker (singles, always cuts), 3 counter-puncher (waits, defends).
	int32 RuleStyle = 0;
	void RuleDecide(bool bDefense, bool bChain, float Distance, bool bLanded);
	float FlankPending = 0.f;
	double FlankUntil = 0.0;
	float FlankSign = 1.f;
	int32 OpponentCue = 0;
	int32 ChainNext = 0;
	TArray<float> ChainEnds;
	void RequestChainDecision(float Distance, int32 StepsDone, bool bLanded);
	bool bOpeningTiming = false;
	int32 OpponentDodges = 0;
	float OpponentParryPressAt = -1.f;
	int32 OpponentDecidedOrdinal = -1;
	int32 OpponentParryAttempts = 0;
	int32 OpponentParryHits = 0;
	UFUNCTION() void CountOpponentParry(AActor* Attacker);
	FRandomStream OpponentRandom;
	int32 MidEvalEvery = 0;
	int32 MidEvalRounds = 0;
	float StudyChaseSpeed = 220.f;
	float StudyAttackDelay = 0.f;
	float StudyRate = 1.f;
	FString TerminalTransition;
	bool bDefenseV2 = false;
	float DefenseReaction = 0.f;
	double ThreatSeenAt = 0;
	int32 ThreatHitOrdinal = -1;
	int32 DefenseHitStep = 0;
	int32 DefenseTimeBucket = 0;
	TWeakObjectPtr<UAnimMontage> ThreatMontage;
	// -MixDecisions: right after an opening attack starts, the boss asks a third table how to play its first blow:
	// 0 normal, 1 delay (hold the cocked wind-up 0.35-0.7 s, then snap out), 2 feint (hold, pull back, let the attack go).
	// Row {distance band, opponent's last reaction (cue 0..3), opponent habit 0..2, attack group 0..7}. Only attacks whose
	// first blow comes 0.4 s or later (a wind-up to hold) ask; same mechanics as the playable duel (DuelBossController).
	bool bMixDecisions = false;
	bool bMixRequest = false;
	int32 Mix = 0;
	int32 MixPhase = 3; // 0 winding up, 1 holding, 2 released, 3 done
	float MixHoldAt = -1.f;
	float MixHit = 0.f;
	/** Combo attacks with no wind-up to hold on the first blow: the mix-up acts on the second blow (delay = pause before it,
	 *  feint = cut the combo before it), and a pull-back stops at MixFloor (past the first blow's window). */
	bool bMixCombo = false;
	bool bMixSP = false;    // special attack: the mix-up is a longer charge (play: duel.SPCharge*)
	bool bMixDodge = false; // dodge attack: never mixes
	float MixFloor = 0.05f;
	float MixHold = 0.f;
	double MixT0 = 0.0;
	/** -MixPunish: a defense press while the boss holds a delay / feint bites. The boss keeps holding until that press's
	 *  parry window has run out (and at least -PunishReaction after the press), then snaps the held blow out (a feint
	 *  becomes a strike). A held guard is up GuardStartupSeconds after the press and still blocks it; a reader that
	 *  parried air and dropped its guard is hit. */
	bool bMixPunish = false;
	float PunishReaction = 0.1f;
	bool bMixPunishPending = false;
	bool bOppWasDefending = false;
	double OppPressAt = -1.0;
	double MixHoldStart = -1.0;
	int32 BossGroup = 0;
	FRandomStream MixRandom;
	void RequestMixDecision();
	// -ParryReader: a fifth scripted archetype (4) that reads the boss's wind-up: once per blow, 0.3 s before the hit at
	// the clip's normal tempo, it commits to a parry timed to that tempo (error +-0.03 s) and counters after a parry.
	// A parry that catches nothing (a delayed or feinted blow) drops its guard and it cannot defend for 0.4 s.
	bool bParryReader = false;
	double ReaderCheckAt = -1.0;
	double ReaderRecoverUntil = 0.0;
	int32 ReaderHitsAtPress = 0;
	int32 ReaderWhiffs = 0;
	/** The reader waits for the boss: it only attacks to counter a parry or once the boss has not attacked for 1.5 s. */
	bool bReaderCounter = false;
	double ReaderBossSeenAt = 0.0;
	void UpdateMix(double Now);
	// -GameTempo: the boss's attack play rate follows the playable duel's tempo (duel.BossTempo 1 with its defaults: wind-up
	// 0.95, swing 1.0 from 0.12 s before a hit window, recovery 1.0, a first hit no sooner than 0.5 s after the attack starts
	// with the wind-up stretched down to 0.6 at most), so blows land when they do in the game. Without it every clip plays at
	// 1.0 (a quick opener hit 0.25 s after it started, 0.35 s in the game).
	void ApplyGameTempo(double Now, float DeltaSeconds);
	bool bGameTempo = false;
	int32 TempoInstance = -1;
	double TempoStart = 0.0;
	bool bTempoLogged = false;
	// -GameReach: the playable duel's reach assist (duel.BossReachAssist 1 with its defaults: from 0.35 s before each hit
	// window the boss turns toward the opponent at 360 deg/s and slides up to 80 cm, closing toward 160 cm; not on a feint's
	// blow) and dash tracking (duel.BossDashTrack 360: the SP attacks and Dodge_Attack_F keep turning toward the opponent
	// through the wind-up and a charge hold until the dash starts). Without it a training attack turned only between attacks,
	// so a step aside made a dash or a late blow miss where the game's boss reaches.
	void ApplyGameReach(float DeltaSeconds, float Distance, const FVector& Toward);
	bool bGameReach = false;
	bool bGameStats = false; // -GameStats: the game's health / posture per side and 45 s rounds (see BeginPlay)
	int32 ReachInstance = -1;
	int32 ReachOrdinal = -1;
	float ReachUsed = 0.f;
};
