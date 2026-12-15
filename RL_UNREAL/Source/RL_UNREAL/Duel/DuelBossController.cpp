#include "Duel/DuelBossController.h"

#include "Duel/DuelAnimInstance.h"
#include "Duel/DuelMotion.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTree/Tasks/BTTask_Wait.h"
#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Duel/DuelBTNodes.h"
#include "Duel/DuelGameMode.h"
#include "Duel/DuelPlayerController.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "TimerManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<float> CVarDuelStanceWindupRate(TEXT("duel.StanceWindupRate"), 0.7f, TEXT("duel.Stance: the boss's wind-ups play at this times duel.BossWindupRate (time to read the blow's side)."));
static TAutoConsoleVariable<float> CVarDuelStanceMinReact(TEXT("duel.StanceMinReact"), 1.0f, TEXT("duel.Stance: real seconds from the start of a boss attack to its first hit at least (instead of duel.BossMinReact when larger)."));
static TAutoConsoleVariable<float> CVarDuelStanceMinWindupRate(TEXT("duel.StanceMinWindupRate"), 0.4f, TEXT("duel.Stance: slowest a quick opener's wind-up is stretched to reach duel.StanceMinReact (lower reads as slow motion)."));
static TAutoConsoleVariable<float> CVarDuelBossStanceMiss(TEXT("duel.BossStanceMiss"), 0.f, TEXT("duel.Stance: chance (0-1) the boss turns its guard to the wrong side of a player blow."));
// Timing mix-ups: the boss may hold its cocked wind-up and strike late (delay), or hold, pull the blade back and let the attack
// go (feint); in a combo it may stop before a later blow and draw back (combo cut) or hold there and then strike (combo pause).
// Made from the attack clips by play rate alone (a reversed wind-up retracts).
static TAutoConsoleVariable<int32> CVarDuelBossMix(TEXT("duel.BossMix"), 1, TEXT("1: the boss mixes timing mix-ups into some of its attacks (duel.BossMixChance)."));
static TAutoConsoleVariable<float> CVarDuelBossMixChance(TEXT("duel.BossMixChance"), 0.3f, TEXT("Chance a boss attack gets a mix-up; the kind is drawn by duel.MixDelayWeight / MixFeintWeight / MixCutWeight / MixPauseWeight among those the attack allows."));
static TAutoConsoleVariable<float> CVarDuelMixDelayWeight(TEXT("duel.MixDelayWeight"), 1.f, TEXT("Weight of a delayed first blow (attacks with a long enough wind-up)."));
static TAutoConsoleVariable<float> CVarDuelMixFeintWeight(TEXT("duel.MixFeintWeight"), 0.6f, TEXT("Weight of a feint (attacks with a long enough wind-up)."));
static TAutoConsoleVariable<float> CVarDuelMixCutWeight(TEXT("duel.MixCutWeight"), 1.2f, TEXT("Weight of a combo cut: stop before a later blow and draw back (combos)."));
static TAutoConsoleVariable<float> CVarDuelMixPauseWeight(TEXT("duel.MixPauseWeight"), 0.8f, TEXT("Weight of a combo pause: hold before a later blow, then strike (combos)."));
static TAutoConsoleVariable<int32> CVarDuelBossMixForce(TEXT("duel.BossMixForce"), -1, TEXT("Tests: -1 by the chance; 0 normal, 1 delay, 2 feint, 3 combo cut, 4 combo pause every time (normal where the attack can't); 5 cycle 0..4."));
static TAutoConsoleVariable<int32> CVarDuelBossMixTable(TEXT("duel.BossMixTable"), 1, TEXT("1: when the boss model has a trained mix table (<model>_mix.bin, the mk chain), it picks normal / delay / feint for attacks with a wind-up to hold, and normal / combo pause / combo cut on the second blow of combos with a quick first blow, from that table (greedy, then duel.MixKeepDelay / MixKeepFeint) instead of by chance."));
static TAutoConsoleVariable<float> CVarDuelMixTarget(TEXT("duel.MixTarget"), 0.28f, TEXT("With a mix table: share of all boss attacks that get a mix-up. A table pick is played only while the bout's share is below this (the table says where, this says how often)."));
static TAutoConsoleVariable<float> CVarDuelMixMinShare(TEXT("duel.MixMinShare"), 0.2f, TEXT("With a mix table: while the bout's share of boss attacks given a mix-up is below this, the table's plain picks become its better mix-up (delay or feint), so a table that learned to mix only against parry readers still mixes (quick openers get no mix decision, so this is the share's floor only roughly). 0: off."));
static TAutoConsoleVariable<int32> CVarDuelMixKindFromTable(TEXT("duel.MixKindFromTable"), 1,
	TEXT("With a mix table: 1 a played mix-up is the kind the table picked (delay / feint; in a combo: pause / cut), as in training (the pk chain learned delays against most opponents and feints against the parry reader); 0 the kind is drawn by duel.MixFeintShare (mk31 picked a feint nearly everywhere). duel.MixTarget still says how often."));
static TAutoConsoleVariable<float> CVarDuelMixFeintShare(TEXT("duel.MixFeintShare"), 0.4f, TEXT("With a mix table: chance that a played mix-up is a feint / combo cut, else a delay / combo pause (0.28 x 0.4: feint 11%, delay 17% of attacks)."));
static TAutoConsoleVariable<FString> CVarDuelBossModel(TEXT("duel.BossModel"), TEXT("mk31"), TEXT("Boss Q tables DuelAI/<name>_*.bin (else Saved/Training/models/<name>), read when the boss spawns (mk31: mix-ups and its own defense; mk30: mk29 defense; tk23: the previous boss, generation 23; untrained: all-zero tables, random choices - key B / duel.BossBrain switch it live). -BossTable=<prefix> overrides."));
static TAutoConsoleVariable<float> CVarDuelSPChargeAt(TEXT("duel.SPChargeAt"), 0.55f, TEXT("Special attacks: a mix-up holds the still charging pose at this montage time (at most 0.4 s before the hit) instead of the cocked pose."));
static TAutoConsoleVariable<float> CVarDuelSPChargeMin(TEXT("duel.SPChargeMin"), 0.5f, TEXT("Special attacks: shortest extra charge of a mix-up (s)."));
static TAutoConsoleVariable<float> CVarDuelSPChargeMax(TEXT("duel.SPChargeMax"), 1.0f, TEXT("Special attacks: longest extra charge of a mix-up (s)."));
static TAutoConsoleVariable<float> CVarDuelComboCutBack(TEXT("duel.ComboCutBack"), 0.35f, TEXT("Blend from a cut combo to standing (s)."));
static TAutoConsoleVariable<float> CVarDuelMixHoldLead(TEXT("duel.MixHoldLead"), 0.08f, TEXT("The hold starts this many montage seconds before the swing (duel.BossSwingLead before the hit window)."));
static TAutoConsoleVariable<float> CVarDuelMixMinWindup(TEXT("duel.MixMinWindup"), 0.2f, TEXT("Attacks whose hold point comes sooner than this (montage seconds; the quick starters) never delay or feint."));
static TAutoConsoleVariable<float> CVarDuelMixHoldRate(TEXT("duel.MixHoldRate"), 0.06f, TEXT("Play rate while holding the cocked wind-up (0 = frozen)."));
static TAutoConsoleVariable<float> CVarDuelDelayMin(TEXT("duel.DelayMin"), 0.35f, TEXT("Shortest hold of a delayed strike (s)."));
static TAutoConsoleVariable<float> CVarDuelDelayMax(TEXT("duel.DelayMax"), 0.7f, TEXT("Longest hold of a delayed strike (s)."));
static TAutoConsoleVariable<float> CVarDuelDelaySnapRate(TEXT("duel.DelaySnapRate"), 1.15f, TEXT("Play rate from the end of the hold to the hit window (the delayed blow snaps out)."));
static TAutoConsoleVariable<int32> CVarDuelMixPunish(TEXT("duel.MixPunish"), 1,
	TEXT("1: a defense press while the boss holds a delayed strike or a feint (or a combo pause / cut) bites: the boss keeps holding until that press's parry window has run out, at least duel.PunishReaction after the press, then snaps the held blow out (a feint becomes a strike). A guard held on from the press is up by then and blocks it; a parry tapped and let go is hit (the -MixPunish training environment). 0: mix-ups ignore presses."));
static TAutoConsoleVariable<float> CVarDuelPunishReaction(TEXT("duel.PunishReaction"), 0.1f, TEXT("duel.MixPunish: the boss's reaction time to a press during its hold (s)."));
static TAutoConsoleVariable<float> CVarDuelFeintHold(TEXT("duel.FeintHold"), 0.15f, TEXT("Hold before a feint pulls back (s)."));
static TAutoConsoleVariable<float> CVarDuelFeintBackRate(TEXT("duel.FeintBackRate"), 0.8f, TEXT("Play rate (backward) of the feint's pull-back."));
static TAutoConsoleVariable<float> CVarDuelFeintBackSeconds(TEXT("duel.FeintBackSeconds"), 0.3f, TEXT("How long the feint pulls back before letting the attack go (s)."));
static TAutoConsoleVariable<float> CVarDuelFeintBlendOut(TEXT("duel.FeintBlendOut"), 0.3f, TEXT("Blend from the pulled-back wind-up to standing (s)."));
static TAutoConsoleVariable<float> CVarDuelBossRepeatPenalty(TEXT("duel.BossRepeatPenalty"), 0.6f,
	TEXT("Variety: an attack's value drops by this much per recent use (opening choice), so the boss does not open with the same attack again and again. 0 = off."));
static TAutoConsoleVariable<float> CVarDuelBossRepeatDecay(TEXT("duel.BossRepeatDecay"), 0.6f,
	TEXT("How much of an attack's recent use is kept after each boss attack (0.6: the last one counts 1, the one before 0.6, ...; an attack used every time weighs up to penalty / (1 - decay) less)."));
static TAutoConsoleVariable<float> CVarDuelBossPatience(TEXT("duel.BossPatience"), 3.f,
	TEXT("Seconds without an attack from either fighter after which the boss stops waiting / backing off (twice as long: circling too) and closes in or attacks; against a player standing still the table waited forever (0 = off)."));
static TAutoConsoleVariable<int32> CVarDuelBossMaxRepeat(TEXT("duel.BossMaxRepeat"), 2,
	TEXT("Variety: the boss opens with the same attack at most this many times in a row (then the table's next best is taken; 0 = no limit). The learned value could outgrow duel.BossRepeatPenalty: Attack02_6 52 of 100 attacks."));
static TAutoConsoleVariable<int32> CVarDuelBossGuardDecides(TEXT("duel.BossGuardDecides"), 1,
	TEXT("1: the boss keeps deciding while it holds its guard (counter, dodge, keep guarding at the next blow); 0: a held guard blocks decisions until the guard pose ends."));
static TAutoConsoleVariable<int32> CVarDuelBossHitEscape(TEXT("duel.BossHitEscape"), 1,
	TEXT("1: the boss may cut its hit reaction past duel.HitEscape to guard or dodge the player's next blow, as the player can (0: every blow of a player combo lands)."));
static TAutoConsoleVariable<int32> CVarDuelBossOnly(TEXT("duel.BossOnly"), 0, TEXT("Tests: 5..22 makes every boss attack this opening action (0 = the table decides)."));
static TAutoConsoleVariable<int32> CVarDuelBossIdle(TEXT("duel.BossIdle"), 0, TEXT("1: the boss stands still (animation tests)."));
static TAutoConsoleVariable<int32> CVarDuelBossCycle(TEXT("duel.BossCycle"), 0, TEXT("1: every opening decision plays the next attack 5..22 in order (animation tests)."));
static TAutoConsoleVariable<int32> CVarDuelBossTurnInPlace(TEXT("duel.BossTurnInPlace"), 1,
	TEXT("1: standing still with the player more than duel.BossTurnMin degrees off, the boss turns with the bundle's turn clips (TurnL/R 90 / 180, root motion: the feet step round) instead of pivoting on the spot; any action cuts the clip."));
static TAutoConsoleVariable<float> CVarDuelBossTurnMin(TEXT("duel.BossTurnMin"), 50.f, TEXT("Facing error (degrees) from which a standing boss turns with a turn clip."));
static TAutoConsoleVariable<float> CVarDuelBossTurnClipAssist(TEXT("duel.BossTurnClipAssist"), 0.75f,
	TEXT("Share of duel.BossTurnRate the facing assist adds on top of a turn clip's root motion."));
static TAutoConsoleVariable<float> CVarDuelBossTurnClipRate(TEXT("duel.BossTurnClipRate"), 1.3f, TEXT("Play rate of the boss's turn-in-place clips."));
static TAutoConsoleVariable<float> CVarDuelBossTurnRate(TEXT("duel.BossTurnRate"), 480.f, TEXT("Degrees per second the boss turns toward the player when free (0 = snap)."));
// Attack tempo by phase instead of one slow-motion rate: a slow, readable wind-up, a crisp swing, a moderate recovery.
static TAutoConsoleVariable<int32> CVarDuelBossTempo(TEXT("duel.BossTempo"), 1, TEXT("1: boss attack play rate follows the phase (WindupRate / SwingRate / RecoverRate); 0: constant AttackRate."));
static TAutoConsoleVariable<float> CVarDuelBossWindupRate(TEXT("duel.BossWindupRate"), 0.95f, TEXT("Boss attack play rate until SwingLead seconds before a hit window."));
static TAutoConsoleVariable<float> CVarDuelBossSwingRate(TEXT("duel.BossSwingRate"), 1.0f, TEXT("Boss attack play rate from SwingLead before a hit window to its end."));
static TAutoConsoleVariable<float> CVarDuelBossRecoverRate(TEXT("duel.BossRecoverRate"), 1.0f, TEXT("Boss attack play rate after the last hit window."));
static TAutoConsoleVariable<float> CVarDuelBossSwingLead(TEXT("duel.BossSwingLead"), 0.12f, TEXT("Montage seconds before a hit window where the swing tempo starts."));
// Reach assist (tracking): shortly before and during each hit window the boss closes in on the player and keeps turning toward them,
// like attack tracking in action games, so swings from 2-3 m no longer cut thin air. The tables were trained without it.
static TAutoConsoleVariable<int32> CVarDuelBossReachAssist(TEXT("duel.BossReachAssist"), 1, TEXT("1: boss attacks track the player before each hit window."));
static TAutoConsoleVariable<float> CVarDuelBossReach(TEXT("duel.BossReach"), 160.f, TEXT("Distance (cm) the reach assist closes in to."));
static TAutoConsoleVariable<float> CVarDuelBossBackAttackRange(TEXT("duel.BossBackAttackRange"), 195.f,
	TEXT("Dodge_Attack_B (jumps back, then strikes; reach 110 cm) is only opened with within this distance (cm); 0: anywhere. From farther 130 of 131 missed."));
static TAutoConsoleVariable<int32> CVarDuelBossBackAttackAnswer(TEXT("duel.BossBackAttackAnswer"), 1,
	TEXT("1: Dodge_Attack_B (jumps ~5 m back by its first hit at ~1.1 s) only answers a player who is winding up or swinging. Opened against a player standing close it missed 16 of 16; against a wind-up it hit 4, was parried 2, dodged 3, missed 4 of 13."));
static TAutoConsoleVariable<float> CVarDuelBossForwardAttackMin(TEXT("duel.BossForwardAttackMin"), 195.f,
	TEXT("Dodge_Attack_F (dashes ~7 m forward, strikes at ~1.2 s) is only opened from this distance (cm) or farther; 0: anywhere. From closer it overshot the player: 17 of 36 missed, none of the 7 from close range hit."));
static TAutoConsoleVariable<int32> CVarDuelBossChaseGroggy(TEXT("duel.BossChaseGroggy"), 1,
	TEXT("1: a groggy player more than 3 m away is chased (approach) instead of attacked from there (24 of 27 such attacks missed)."));
static TAutoConsoleVariable<float> CVarDuelBossAssistSpeed(TEXT("duel.BossAssistSpeed"), 320.f, TEXT("Reach assist top slide speed (cm per second of montage time; eased in, so it travels about as far as the old constant 240)."));
static TAutoConsoleVariable<float> CVarDuelBossAssistMax(TEXT("duel.BossAssistMax"), 80.f, TEXT("Most the reach assist slides per hit window (cm)."));
static TAutoConsoleVariable<float> CVarDuelBossAssistLead(TEXT("duel.BossAssistLead"), 0.35f, TEXT("Montage seconds before a hit window where tracking starts."));
static TAutoConsoleVariable<float> CVarDuelBossDashTrack(TEXT("duel.BossDashTrack"), 360.f, TEXT("Dash attacks (SPAttack01-06, Dodge_Attack_F): degrees per second the boss keeps turning toward the player through the wind-up and a charge hold, until the dash itself starts (0 = off: the dash runs from wherever the boss faced when the attack began)."));
static TAutoConsoleVariable<float> CVarDuelBossTrackTurn(TEXT("duel.BossTrackTurn"), 360.f, TEXT("Degrees per second the boss turns toward the player while tracking."));
static TAutoConsoleVariable<int32> CVarDuelBossGuardClips(TEXT("duel.BossGuardClips"), 1, TEXT("1: the boss raises / lowers its guard with the transition clips (read when the boss spawns)."));
static TAutoConsoleVariable<float> CVarDuelBossLocoGrace(TEXT("duel.BossLocoGrace"), 0.2f, TEXT("Seconds the boss's walk loop carries on after a move decision ends, so the next decision's move continues it instead of restarting it (0 = stop at once)."));
static TAutoConsoleVariable<int32> CVarDuelBossLocoAnim(TEXT("duel.BossLocoAnim"), 1, TEXT("1: the boss's approach / retreat / strafe moves play the strafe-walk loops (root motion) instead of sliding."));
static TAutoConsoleVariable<float> CVarDuelBossMoveSpeed(TEXT("duel.BossMoveSpeed"), 260.f, TEXT("Boss move speed in cm/s (training: 260)."));
static TAutoConsoleVariable<float> CVarDuelParryStop(TEXT("duel.ParryStop"), 0.08f, TEXT("Real seconds the world nearly freezes on a parry (0 = off)."));
static TAutoConsoleVariable<float> CVarDuelParryRecoil(TEXT("duel.ParryRecoil"), 0.7f, TEXT("Seconds a parried attacker plays its recoil clip before blending out (0 = just stop the attack)."));
static TAutoConsoleVariable<float> CVarDuelBossMinWindupRate(TEXT("duel.BossMinWindupRate"), 0.6f, TEXT("Slowest the BossMinReact stretch plays a wind-up (was 0.25: quick openers read as slow motion)."));
static TAutoConsoleVariable<float> CVarDuelBossMinReact(TEXT("duel.BossMinReact"), 0.5f, TEXT("Real seconds from the start of a boss attack to its first hit at least (the wind-up of quick openers is stretched)."));

// Live learning: during play the boss judges every attack and defense it made (hit you, guarded, parried, punished, missed)
// and adds what it learned to its trained table values, so a move the player keeps answering loses its pull and one that
// keeps landing gains it. Delays and feints are judged too: those that work raise duel.MixTarget / MixFeintShare.
static TAutoConsoleVariable<int32> CVarDuelAdapt(TEXT("duel.Adapt"), 1, TEXT("1: the boss learns from the player during play (its table values plus what each of its moves did)."));
static TAutoConsoleVariable<float> CVarDuelAdaptRate(TEXT("duel.AdaptRate"), 0.3f, TEXT("Live learning: value change per judged move (outcome -1..+1 times this; the trained tables' best and second best differ by about 0.15-0.7)."));
static TAutoConsoleVariable<float> CVarDuelAdaptMax(TEXT("duel.AdaptMax"), 1.5f, TEXT("Live learning: largest learned value up or down."));
static TAutoConsoleVariable<float> CVarDuelAdaptDecay(TEXT("duel.AdaptDecay"), 0.97f, TEXT("Live learning: every judged move, all learned values shrink by this factor (old lessons fade, so a changed habit is relearned)."));
static TAutoConsoleVariable<int32> CVarDuelAdaptByStyle(TEXT("duel.AdaptByStyle"), 1,
	TEXT("Live learning: 1 keeps two memories - for a player who parries many attacks (45%+ of the last 20 that met the player) and for one who does not (30% or less) - and uses the one that fits now. With one memory, two parried tries erased what beat a parrying player, and when that player came back the boss had not found it again 12 rounds later."));
static TAutoConsoleVariable<float> CVarDuelAdaptMixGain(TEXT("duel.AdaptMixGain"), 0.15f, TEXT("Live learning: how far delays / feints that work (vs normal attacks) move duel.MixTarget and MixFeintShare."));
static TAutoConsoleVariable<int32> CVarDuelAdaptKeep(TEXT("duel.AdaptKeep"), 1, TEXT("1: what the boss learned carries over restarts (until the editor closes); 0: every bout starts fresh."));
static FAutoConsoleCommand CmdDuelAdaptReset(TEXT("duel.AdaptReset"), TEXT("Forget what the boss learned about the player."), FConsoleCommandDelegate::CreateLambda([]()
{
	const_cast<FDuelAdaptMemory&>(ADuelBossController::Adapt()) = FDuelAdaptMemory();
	UE_LOG(LogTemp, Display, TEXT("DuelMetric adapt reset"));
}));

static TAutoConsoleVariable<FString> CVarDuelBossLadder(TEXT("duel.BossLadder"), TEXT("untrained,mk0,mk6,mk12,tk23,mk31,pk32,pk33,pk35,pk36,pk39"),
	TEXT("Brains key B steps through (Shift+B back): 'untrained' (all-zero Q tables) and generations of the boss's self-play lineage (mk0..mk31 is one line of checkpoints; tk23 is its generation 23; pk32, pk33 continue it with the punish of a bitten mix-up; pk35, pk36 also trained against the game's counter-puncher at the game's tempo; pk39 also with the game's parry reader, mix cap and floor, guard input and parry rule). Tables from DuelAI/, else Saved/Training/models/."));
static TAutoConsoleVariable<int32> CVarDuelMixWithoutTable(TEXT("duel.MixWithoutTable"), 0,
	TEXT("A model with no learned mix table (before the mk chain, generation 28 and earlier): 0 plays every blow plainly (it never learned delays / feints); 1 mixes by chance (duel.BossMixChance) as tk23 used to."));

namespace
{
	FDuelAdaptMemory GAdapt;
	TMap<FString, FDuelAdaptMemory> GAdaptStash; // what the boss learned under each model (B switches back and forth)
	TMap<FString, FDuelBrainStats> GBrainStats;  // what each brain did this session (BOSS BRAIN panel)
	TMap<FString, int32> GLearnedCount;          // non-zero Q values of each model
	FString GLastTrained = TEXT("mk31");
	const TCHAR* UntrainedModel = TEXT("untrained");
	const TCHAR* RulesModel = TEXT("rules");
	FString GBeforeRules; // duel.BossModel before a rule-boss or blind map set it, put back when another map starts
	TArray<FString> GBlindQueue; // blind comparison: the brains of the next rounds (shuffled blocks, each brain once a block)
	constexpr int32 OpeningValues = 4 * 4 * 10 * 48 * 23, DefenseValues = 4 * 9 * 3 * 9 * 5, MixValues = 4 * 4 * 3 * 8 * 3;

	/** Path prefix of a model's tables: DuelAI/<name> (shipped with the project), else the training checkpoints. */
	FString ModelPrefix(const FString& Model)
	{
		const FString Shipped = FPaths::Combine(FPaths::ProjectDir(), TEXT("DuelAI"), Model);
		return FPaths::FileExists(Shipped + TEXT("_opening.bin")) ? Shipped : FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Training"), TEXT("models"), Model);
	}

	/** The live-learning memory of Model (kept per model, so switching brains does not wipe what the trained one learned). */
	void UseAdaptMemory(const FString& Model)
	{
		if (CVarDuelAdaptKeep.GetValueOnGameThread() == 0) { GAdapt = FDuelAdaptMemory(); GAdapt.Model = Model; return; }
		if (GAdapt.Model == Model) return;
		if (!GAdapt.Model.IsEmpty()) GAdaptStash.Add(GAdapt.Model, GAdapt);
		if (const FDuelAdaptMemory* Kept = GAdaptStash.Find(Model)) GAdapt = *Kept;
		else { GAdapt = FDuelAdaptMemory(); GAdapt.Model = Model; }
	}
}
const FDuelAdaptMemory& ADuelBossController::Adapt() { return GAdapt; }
bool ADuelBossController::AdaptOn() { return CVarDuelAdapt.GetValueOnGameThread() != 0 && !IsUntrained() && !IsRules(); }
bool ADuelBossController::IsUntrained() { return CVarDuelBossModel.GetValueOnGameThread() == UntrainedModel; }
bool ADuelBossController::IsRules() { return CVarDuelBossModel.GetValueOnGameThread() == RulesModel; }
static TAutoConsoleVariable<FString> CVarDuelBlindBrains(TEXT("duel.BlindBrains"), TEXT("rules,mk31"),
	TEXT("Blind comparison (a map named Lvl_BlindBoss*): the brains drawn for the rounds, each once per block of rounds in a shuffled order."));
bool ADuelBossController::IsBlindMap(const UWorld* World) { return World && World->GetMapName().Contains(TEXT("Lvl_BlindBoss")); }
bool ADuelBossController::IsRulesMap(const UWorld* World) { return World && World->GetMapName().Contains(TEXT("Lvl_RuleBoss")); }
FString ADuelBossController::CurrentModel() { return CVarDuelBossModel.GetValueOnGameThread(); }
FDuelBrainStats& ADuelBossController::BrainStats(const FString& Model) { return GBrainStats.FindOrAdd(Model); }
FDuelBrainStats& ADuelBossController::CurrentBrainStats() { return BrainStats(CurrentModel()); }

TArray<FString> ADuelBossController::Ladder()
{
	TArray<FString> Models;
	CVarDuelBossLadder.GetValueOnGameThread().ParseIntoArray(Models, TEXT(","));
	for (FString& Model : Models) Model.TrimStartAndEndInline();
	Models.RemoveAll([](const FString& Model) { return Model.IsEmpty(); });
	return Models;
}

int32 ADuelBossController::Generation(const FString& Model)
{
	int32 Digits = Model.Len();
	while (Digits > 0 && FChar::IsDigit(Model[Digits - 1])) --Digits;
	return Model != UntrainedModel && Digits < Model.Len() ? FCString::Atoi(*Model.Mid(Digits)) : -1;
}

int32 ADuelBossController::LearnedCount(const FString& Model)
{
	if (Model == UntrainedModel || Model == RulesModel) return 0;
	if (const int32* Known = GLearnedCount.Find(Model)) return *Known;
	int32 Count = 0;
	for (const TCHAR* Part : {TEXT("_opening.bin"), TEXT("_defense.bin"), TEXT("_mix.bin")})
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *(ModelPrefix(Model) + Part), FILEREAD_Silent)) continue;
		const float* Values = reinterpret_cast<const float*>(Bytes.GetData());
		for (int32 i = 0; i < Bytes.Num() / 4; ++i) Count += Values[i] != 0.f;
	}
	return GLearnedCount.Add(Model, Count);
}

int32 ADuelBossController::TotalCount() { return OpeningValues + DefenseValues + MixValues; }

static FAutoConsoleCommand CmdDuelBossBrain(TEXT("duel.BossBrain"),
	TEXT("Switches the boss's brain in the middle of a fight: no argument = the next brain of duel.BossLadder (key B), 'prev' = the one before (Shift+B), 'untrained' (all-zero Q tables: random choices), 'trained' (the last trained model, mk31) or a model name."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
{
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		UWorld* World = Context.World();
		ADuelGameMode* Gm = World && World->IsGameWorld() ? Cast<ADuelGameMode>(World->GetAuthGameMode()) : nullptr;
		if (!Gm || !Gm->BossBrain) continue;
		if (Args.Num() == 0) Gm->BossBrain->StepBrain(1);
		else if (Args[0] == TEXT("prev")) Gm->BossBrain->StepBrain(-1);
		else Gm->BossBrain->SwitchModel(Args[0] == TEXT("trained") ? GLastTrained : Args[0]);
	}
}));

using namespace DuelRules;

namespace
{
constexpr float DecisionInterval = 0.28f;  // seconds between the boss's decisions
constexpr float DefenseReaction = 0.15f;   // a threat must have been visible this long before the boss answers
constexpr int32 OpeningLows = 48;
}

ADuelBossController::ADuelBossController()
{
	// Every frame (Tick: Refresh + locomotion): the facing turn, the wind-up tracking and the attack tempo used to run only
	// when the behavior tree polled the boss (~every 4th frame), so the boss turned in 6-degree steps.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	Random.Initialize(4242);
}

ADuelGameMode* ADuelBossController::Mode() const
{
	return GetWorld() ? Cast<ADuelGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
}

bool ADuelBossController::LoadTables()
{
	if (IsUntrained())
	{
		// Before any learning: Q tables of zeros. The greedy pick then ties every allowed action and draws one at random (the
		// mix table's ties keep the plain attack, so no delays or feints); the hand-written rules (masks, repeat penalty,
		// patience, stamina) stay, so only what was learned is gone.
		Opening.Init(0.f, 4 * 4 * 10 * OpeningLows * 23);
		Defense.Init(0.f, 4 * 9 * 3 * 9 * 5);
		MixTable.Init(0.f, 4 * 4 * 3 * 8 * 3);
		LearnedValues = 0;
		TotalValues = TotalCount();
		UE_LOG(LogTemp, Display, TEXT("DuelBoss: untrained brain (all-zero Q tables, %d values)"), TotalValues);
		return true;
	}
	if (IsRules())
	{
		// The hand-written boss (RuleOpening / RuleDefense / RuleChain) reads no table; its mix-ups are drawn by chance.
		Opening.Init(0.f, 4 * 4 * 10 * OpeningLows * 23);
		Defense.Init(0.f, DefenseValues);
		MixTable.Reset();
		LearnedValues = 0;
		TotalValues = TotalCount();
		UE_LOG(LogTemp, Display, TEXT("DuelBoss: rule-based brain (no Q tables)"));
		return true;
	}
	FString Prefix;
	if (!FParse::Value(FCommandLine::Get(), TEXT("BossTable="), Prefix))
		Prefix = ModelPrefix(CVarDuelBossModel.GetValueOnGameThread());
	FParse::Value(FCommandLine::Get(), TEXT("BossDelta="), TableDelta);
	TArray<uint8> OpeningBytes, DefenseBytes;
	if (!FFileHelper::LoadFileToArray(OpeningBytes, *(Prefix + TEXT("_opening.bin")))
		|| !FFileHelper::LoadFileToArray(DefenseBytes, *(Prefix + TEXT("_defense.bin")))
		|| OpeningBytes.Num() != 4 * 4 * 10 * OpeningLows * 23 * 4 || DefenseBytes.Num() != 4 * 9 * 3 * 9 * 5 * 4)
	{
		UE_LOG(LogTemp, Error, TEXT("DuelBoss: Q tables could not be loaded from %s_opening.bin / _defense.bin"), *Prefix);
		return false;
	}
	Opening.SetNumUninitialized(OpeningBytes.Num() / 4);
	FMemory::Memcpy(Opening.GetData(), OpeningBytes.GetData(), OpeningBytes.Num());
	Defense.SetNumUninitialized(DefenseBytes.Num() / 4);
	FMemory::Memcpy(Defense.GetData(), DefenseBytes.GetData(), DefenseBytes.Num());
	// Optional mix-up table (mk chain): 4 bands x 4 cues x 3 habits x 8 attack groups x 3 (normal, delay, feint).
	TArray<uint8> MixBytes;
	MixTable.Reset();
	if (FFileHelper::LoadFileToArray(MixBytes, *(Prefix + TEXT("_mix.bin")), FILEREAD_Silent) && MixBytes.Num() == 4 * 4 * 3 * 8 * 3 * 4)
	{
		MixTable.SetNumUninitialized(MixBytes.Num() / 4);
		FMemory::Memcpy(MixTable.GetData(), MixBytes.GetData(), MixBytes.Num());
	}
	else if (CVarDuelMixWithoutTable.GetValueOnGameThread() == 0)
		MixTable.Init(0.f, MixValues); // never learned mix-ups: its ties keep every blow plain
	LearnedValues = 0;
	for (const TArray<float>* Table : {&Opening, &Defense, &MixTable})
		for (float V : *Table) LearnedValues += V != 0.f;
	TotalValues = TotalCount();
	GLastTrained = CVarDuelBossModel.GetValueOnGameThread();
	GLearnedCount.Add(GLastTrained, LearnedValues);
	UE_LOG(LogTemp, Display, TEXT("DuelBoss: loaded Q tables %s (delta %.2f, mix table %s, %d of %d values learned)"), *Prefix, TableDelta,
		MixTable.Num() ? TEXT("yes") : TEXT("no"), LearnedValues, TotalValues);
	return true;
}

void ADuelBossController::SwitchModel(const FString& Model)
{
	const FString Before = CVarDuelBossModel.GetValueOnGameThread();
	CVarDuelBossModel->Set(*Model, ECVF_SetByConsole);
	if (!LoadTables())
	{
		CVarDuelBossModel->Set(*Before, ECVF_SetByConsole);
		bTablesLoaded = LoadTables();
		return;
	}
	bTablesLoaded = true;
	UseAdaptMemory(Model);
	MindTop.Reset();
	MindChosen = -1;
	const bool bUntrained = IsUntrained();
	const TArray<FString> Steps = Ladder();
	const int32 Gen = Generation(Model), Last = Steps.Num() ? Generation(Steps.Last()) : -1;
	BrainBanner = IsRules() ? FString(TEXT("BOSS BRAIN: RULES")) : bUntrained ? FString(TEXT("BOSS BRAIN: UNTRAINED"))
		: Gen >= 0 && Last >= Gen ? FString::Printf(TEXT("BOSS BRAIN: GENERATION %d of %d"), Gen, Last)
		: FString::Printf(TEXT("BOSS BRAIN: %s"), *Model);
	BrainBannerSub = IsRules() ? FString(TEXT("hand-written rules, nothing learned")) : bUntrained ? FString::Printf(TEXT("empty Q-table (0 of %d values) - every decision is a coin flip"), TotalValues)
		: FString::Printf(TEXT("%s: %d of %d Q-values learned by self-play%s"), *Model, LearnedValues, TotalValues,
			MixTable.ContainsByPredicate([](float V) { return V != 0.f; }) ? TEXT(", mix-ups learned") : TEXT(""));
	BrainBannerAt = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	UE_LOG(LogTemp, Display, TEXT("DuelMetric brain model=%s learned=%d/%d"), *Model, LearnedValues, TotalValues);
}

void ADuelBossController::StepBrain(int32 Direction)
{
	if (IsRulesMap(GetWorld()) || IsBlindMap(GetWorld())) return; // these maps choose the boss themselves
	const TArray<FString> Steps = Ladder();
	if (Steps.Num() == 0) { SwitchModel(IsUntrained() ? GLastTrained : FString(UntrainedModel)); return; }
	const int32 At = Steps.IndexOfByKey(CurrentModel());
	// Off the ladder: forward starts at its first brain (untrained), back at its last.
	const int32 Next = At == INDEX_NONE ? (Direction > 0 ? 0 : Steps.Num() - 1) : (At + Direction + Steps.Num()) % Steps.Num();
	SwitchModel(Steps[Next]);
}

void ADuelBossController::BuildTree()
{
	UBehaviorTree* Tree = NewObject<UBehaviorTree>(this, TEXT("BT_DuelBoss"));
	UBTComposite_Selector* Root = NewObject<UBTComposite_Selector>(Tree, TEXT("Selector_Boss"));
	Root->NodeName = TEXT("Boss (Q-table policy)");
	Tree->RootNode = Root;

	const auto AddChild = [Tree, Root](UBTTaskNode* Task, TOptional<EDuelCondition> Condition)
	{
		FBTCompositeChild& Child = Root->Children.AddDefaulted_GetRef();
		Child.ChildTask = Task;
		if (Condition.IsSet())
		{
			UBTDecorator_DuelCondition* Decorator = NewObject<UBTDecorator_DuelCondition>(Tree);
			Decorator->Condition = Condition.GetValue();
			Child.Decorators.Add(Decorator);
			Child.DecoratorOps.Add(FBTDecoratorLogic(EBTDecoratorLogic::And, 1));
			Child.DecoratorOps.Add(FBTDecoratorLogic(EBTDecoratorLogic::Test, 0));
		}
	};
	const auto Act = [Tree](EDuelAct What)
	{
		UBTTask_DuelAct* Task = NewObject<UBTTask_DuelAct>(Tree);
		Task->Act = What;
		return Task;
	};
	UBTTask_Wait* Wait = NewObject<UBTTask_Wait>(Tree);
	Wait->WaitTime = 0.02f;
	Wait->RandomDeviation = 0.f;
	AddChild(Act(EDuelAct::Chain), EDuelCondition::ChainPoint);
	AddChild(Wait, EDuelCondition::Blocked);
	AddChild(Act(EDuelAct::Hold), EDuelCondition::Cooldown);
	AddChild(Act(EDuelAct::Defend), EDuelCondition::Threat);
	AddChild(Act(EDuelAct::Opening), TOptional<EDuelCondition>());
	RunBehaviorTree(Tree);
}

void ADuelBossController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	ACombatCharacter* Fighter = Cast<ACombatCharacter>(InPawn);
	if (!Fighter) return;
	Boss = Fighter;
	// Same raise / lower transition clips as the player (visual only; guard startup and parry timing are the trained ones).
	if (CVarDuelBossGuardClips.GetValueOnGameThread() != 0)
	{
		const FString DefenseRoot = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/");
		Fighter->GuardEnter = LoadObject<UAnimSequenceBase>(nullptr, *(DefenseRoot + TEXT("GhostSamurai_APose2DefenseR_Root.GhostSamurai_APose2DefenseR_Root")));
		Fighter->GuardExit = LoadObject<UAnimSequenceBase>(nullptr, *(DefenseRoot + TEXT("GhostSamurai_DefenseR2APose_Root.GhostSamurai_DefenseR2APose_Root")));
	}
	Fighter->OnParrySucceeded.AddDynamic(this, &ADuelBossController::OnBossParried);
	if (ACombatCharacter* Opponent = Mode() ? Mode()->PlayerCharacter() : nullptr)
		Opponent->OnParrySucceeded.AddDynamic(this, &ADuelBossController::OnPlayerParried);
	FParse::Value(FCommandLine::Get(), TEXT("BossRate="), AttackRate);
	if (IsRulesMap(GetWorld()))
	{
		if (!IsRules()) { if (GBeforeRules.IsEmpty()) GBeforeRules = CurrentModel(); CVarDuelBossModel->Set(RulesModel, ECVF_SetByConsole); }
	}
	else if (IsBlindMap(GetWorld()))
	{
		// Blind comparison: the player is not told which brain this round has (the HUD hides every sign of it).
		if (GBlindQueue.Num() == 0)
		{
			CVarDuelBlindBrains.GetValueOnGameThread().ParseIntoArray(GBlindQueue, TEXT(","));
			for (FString& Brain : GBlindQueue) Brain.TrimStartAndEndInline();
			GBlindQueue.RemoveAll([](const FString& Brain) { return Brain.IsEmpty(); });
			GBlindQueue.Append(TArray<FString>(GBlindQueue)); // two of each a block
			for (int32 I = GBlindQueue.Num() - 1; I > 0; --I) GBlindQueue.Swap(I, FMath::RandRange(0, I));
		}
		if (GBlindQueue.Num())
		{
			if (GBeforeRules.IsEmpty()) GBeforeRules = CurrentModel();
			CVarDuelBossModel->Set(*GBlindQueue[0], ECVF_SetByConsole);
			GBlindQueue.RemoveAt(0);
		}
	}
	else if (!GBeforeRules.IsEmpty())
	{
		if (IsRules()) CVarDuelBossModel->Set(*GBeforeRules, ECVF_SetByConsole);
		GBeforeRules.Reset();
	}
	bTablesLoaded = LoadTables();
	if (!bTablesLoaded) return;
	UseAdaptMemory(CVarDuelBossModel.GetValueOnGameThread());
	FrozenUntil = GetWorld()->GetTimeSeconds() + StartFreezeSeconds;
	NextDecision = FrozenUntil + 0.6;
	QuietSince = FrozenUntil;
	BuildTree();
}

void ADuelBossController::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Boss.IsValid()) Facing.Observe(Boss->GetActorRotation().Yaw, DeltaSeconds);
	if (bTablesLoaded && Boss.IsValid())
	{
		Refresh();
		UpdateAdapt();
		UpdateLocomotion();
		UpdateStance();
	}
}

bool ADuelBossController::UpdateMix(UAnimInstance& BossAnim, UAnimMontage& Attack, int32 InstanceId, float Position, float Hit, int32 Ordinal, float Lead)
{
	if (InstanceId != MixInstance)
	{
		// A feint pulling back blends out on its own (backward play reaches the montage's blend-out before its start).
		if (MixFeintLike() && MixPhase == 2) UE_LOG(LogTemp, Display, TEXT("DuelMetric mix feintend (blended out)"));
		// A new attack: decide its mix-up once, at its start. Delay and feint act on the first blow and need a wind-up long
		// enough to hold; combo cut and pause act on a random later blow of a combo.
		MixInstance = InstanceId;
		if (Hit > 0.f && Ordinal == 0) ++MixAttacks;
		MixPhase = 0;
		bMixPunishPending = false;
		MixHoldStart = -1.0;
		Mix = 0;
		MixOrdinal = 0;
		MixFloor = 0.05f;
		const float HoldLead = Lead + CVarDuelMixHoldLead.GetValueOnGameThread();
		TArray<FVector2f, TInlineAllocator<8>> Hits; // (start, end) of each hit window
		for (float From = 0.f; Hits.Num() < 16;)
		{
			float End = 0.f;
			const float Start = UpcomingHit(&Attack, From, nullptr, &End);
			if (Start <= 0.f && End <= 0.f) break;
			Hits.Add(FVector2f(Start, End));
			From = End + 0.001f;
		}
		const bool bOpener = Hits.Num() > 0 && Hits[0].X - HoldLead >= CVarDuelMixMinWindup.GetValueOnGameThread();
		const bool bCombo = Hits.Num() >= 2;
		const int32 Force = CVarDuelBossMixForce.GetValueOnGameThread();
		// A trained mix table (the mk chain) decides the first blow of attacks with a wind-up to hold, like in training:
		// row {distance band, player's last reaction, player habit, attack group}, greedy (ties: normal).
		// Combos with a quick first blow: the table decides their second blow (delay -> combo pause, feint -> combo cut).
		const bool bTable = (bOpener || bCombo) && Force < 0 && MixTable.Num() == 4 * 4 * 3 * 8 * 3 && CVarDuelBossMixTable.GetValueOnGameThread() != 0;
		if (bTable && CVarDuelBossMix.GetValueOnGameThread() != 0 && Hit > 0.f && Ordinal == 0)
		{
			const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
			const ADuelGameMode* Gm = Mode();
			const int32 Row = (((Band * 4 + FMath::Clamp(OpponentCue, 0, 3)) * 3 + OpponentHabit()) * 8 + FMath::Clamp(Gm ? Gm->BossLog.LastGroup : 0, 0, 7)) * 3;
			for (int32 K = 1; K < 3; ++K)
				if (MixTable[Row + K] > MixTable[Row + Mix]) Mix = K;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric mixtable row=%d values=%.3f/%.3f/%.3f"), Row / 3, MixTable[Row], MixTable[Row + 1], MixTable[Row + 2]);
			// The table says where a mix-up pays and which (duel.MixKindFromTable; else drawn by MixFeintShare); duel.MixTarget
			// says how often. Trained against a
			// reader that always bites, it picks one on a third to a half of all attacks (depending on the opponent), mostly
			// feints, so a pick is played only while the bout's share of mix-ups actually shown (counted when the hold starts;
			// a combo cut short before its second blow shows none) is below the target.
			const int32 Picked = Mix;
			if (Mix != 0)
				Mix = MixPlayed >= EffectiveMixTarget() * MixAttacks ? 0
					: CVarDuelMixKindFromTable.GetValueOnGameThread() != 0 ? Picked
					: FMath::FRand() < EffectiveFeintShare() ? 2 : 1;
			// duel.MixMinShare: below the floor (attacks before this one), a plain pick becomes a mix-up. Only half of them did
			// at first, and gen 12, whose table never picks one against most players, stayed at 15% (a third of the attacks are
			// quick openers with no mix decision).
			else if (MixPlayed < CVarDuelMixMinShare.GetValueOnGameThread() * (MixAttacks - 1))
				Mix = CVarDuelMixKindFromTable.GetValueOnGameThread() != 0 ? (MixTable[Row + 2] > MixTable[Row + 1] ? 2 : 1)
					: FMath::FRand() < EffectiveFeintShare() ? 2 : 1;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric mixpick picked=%d played=%d share=%d/%d"), Picked, Mix, MixPlayed, MixAttacks);
			if (!bOpener && Mix != 0) Mix = Mix == 1 ? 4 : 3;
		}
		else if (CVarDuelBossMix.GetValueOnGameThread() != 0 && Hit > 0.f && Ordinal == 0 && (bOpener || bCombo))
		{
			// With a trained mix table, delay and feint come from the table only (the branch above).
			const bool bTableKinds = MixTable.Num() > 0 && CVarDuelBossMixTable.GetValueOnGameThread() != 0 && Force < 0;
			const bool Allowed[5] = {true, bOpener && !bTableKinds, bOpener && !bTableKinds, bCombo, bCombo};
			if (Force == 5) Mix = MixCycle++ % 5;
			else if (Force >= 0) Mix = FMath::Clamp(Force, 0, 4);
			else if (FMath::FRand() < CVarDuelBossMixChance.GetValueOnGameThread())
			{
				const float Weights[5] = {0.f, CVarDuelMixDelayWeight.GetValueOnGameThread(), CVarDuelMixFeintWeight.GetValueOnGameThread(),
					CVarDuelMixCutWeight.GetValueOnGameThread(), CVarDuelMixPauseWeight.GetValueOnGameThread()};
				float Sum = 0.f;
				for (int32 K = 1; K < 5; ++K) Sum += Allowed[K] ? FMath::Max(0.f, Weights[K]) : 0.f;
				float Roll = FMath::FRand() * Sum;
				for (int32 K = 1; K < 5 && Sum > 0.f; ++K)
				{
					if (!Allowed[K] || Weights[K] <= 0.f) continue;
					Mix = K;
					if ((Roll -= Weights[K]) < 0.f) break;
				}
			}
			if (!Allowed[Mix]) Mix = 0;
		}
		if (Mix >= 3)
		{
			MixOrdinal = bTable ? 1 : FMath::RandRange(1, Hits.Num() - 1);
			MixFloor = Hits[MixOrdinal - 1].Y + 0.05f;
		}
		// Dodge attacks never mix. Special attacks (SPAttack*) open with a still charging pose (about 0.4-0.9 s): their
		// mix-up is a longer charge there (any kind), released at the normal tempo, instead of a hold at the cocked pose.
		const FString AttackName = Attack.GetName();
		if (AttackName.Contains(TEXT("Dodge_Attack"))) Mix = 0;
		bMixCharge = Mix != 0 && AttackName.Contains(TEXT("SPAttack")) && Hits.Num() > 0;
		if (bMixCharge)
		{
			Mix = 1;
			MixOrdinal = 0;
		}
		// Hold at the cocked pose before the blow, or right where the previous blow's window closes when they follow tightly.
		MixHoldAt = bMixCharge ? FMath::Min(CVarDuelSPChargeAt.GetValueOnGameThread(), Hits[0].X - 0.4f)
			: Hits.IsValidIndex(MixOrdinal) ? FMath::Max(Hits[MixOrdinal].X - HoldLead, MixOrdinal > 0 ? Hits[MixOrdinal - 1].Y : 0.f) : 0.f;
		static const TCHAR* Kinds[5] = {TEXT("normal"), TEXT("delay"), TEXT("feint"), TEXT("combocut"), TEXT("combopause")};
		UE_LOG(LogTemp, Display, TEXT("DuelMetric mix attack=%s kind=%s blow=%d/%d holdat=%.2f"), *AttackName, bMixCharge ? TEXT("charge") : Kinds[Mix], MixOrdinal, Hits.Num(), MixHoldAt);
	}
	if (Mix == 0 || MixPhase >= 3) return false;
	// duel.MixPunish: the player bit on the hold (pressed while the boss holds, or just before a first blow's hold; in a
	// combo a press before the hold was aimed at the blow before): hold on until that parry window has run out, then strike.
	if (CVarDuelMixPunish.GetValueOnGameThread() != 0 && !bMixCharge && Player.IsValid() && Ordinal == MixOrdinal)
	{
		if (!bMixPunishPending && MixHoldStart >= 0.0 && PlayerPressAt >= MixHoldStart - (MixOrdinal > 0 ? 0.0 : 0.2) && (MixPhase == 1 || (MixPhase == 2 && MixFeintLike())))
		{
			bMixPunishPending = true;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric mix bite attack=%s kind=%d pressed=%.2f"), *Attack.GetName(), Mix, Now - PlayerPressAt);
		}
		if (bMixPunishPending)
		{
			const float ToHit = FMath::Max(0.f, Hit - Position) / FMath::Max(0.1f, CVarDuelDelaySnapRate.GetValueOnGameThread());
			const double ReleaseAt = FMath::Max(PlayerPressAt + CVarDuelPunishReaction.GetValueOnGameThread(),
				PlayerPressAt + Player->GetParryWindow() + 0.03 - ToHit);
			BossAnim.Montage_SetPlayRate(&Attack, CVarDuelMixHoldRate.GetValueOnGameThread());
			if (Now < ReleaseAt) return true;
			bMixPunishPending = false;
			++MixPunishes;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric mix punish attack=%s kind=%d at=%.2f tohit=%.2f n=%d"), *Attack.GetName(), Mix, Position, ToHit, MixPunishes);
			if (MixFeintLike()) Mix = Mix == 3 ? 4 : 1;
			MixPhase = 2;
			MixT0 = Now;
			return true;
		}
	}
	switch (MixPhase)
	{
	case 0: // normal tempo up to the cocked pose of the chosen blow
		if (Ordinal > MixOrdinal) { MixPhase = 3; return false; }
		if (Ordinal < MixOrdinal || Position < MixHoldAt) return false;
		MixPhase = 1;
		MixT0 = Now;
		MixHoldStart = Now;
		++MixPlayed;
		if (PendAttack >= 0) PendMix = MixFeintLike() ? 2 : 1;
		MixHold = bMixCharge ? FMath::FRandRange(CVarDuelSPChargeMin.GetValueOnGameThread(), CVarDuelSPChargeMax.GetValueOnGameThread())
			: !MixFeintLike() ? FMath::FRandRange(CVarDuelDelayMin.GetValueOnGameThread(), CVarDuelDelayMax.GetValueOnGameThread()) : CVarDuelFeintHold.GetValueOnGameThread();
		BossAnim.Montage_SetPlayRate(&Attack, CVarDuelMixHoldRate.GetValueOnGameThread());
		UE_LOG(LogTemp, Display, TEXT("DuelMetric mix hold attack=%s blow=%d at=%.2f for=%.2fs"), *Attack.GetName(), MixOrdinal, Position, MixHold);
		return true;
	case 1: // holding the wind-up
		BossAnim.Montage_SetPlayRate(&Attack, CVarDuelMixHoldRate.GetValueOnGameThread());
		if (Now - MixT0 < MixHold) return true;
		MixPhase = 2;
		MixT0 = Now;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric mix release attack=%s kind=%s at=%.2f"), *Attack.GetName(), MixFeintLike() ? TEXT("back") : TEXT("strike"), Position);
		return true;
	case 2:
		if (bMixCharge)
		{
			// Longer charge over: the attack goes on at its normal tempo.
			MixPhase = 3;
			return false;
		}
		if (!MixFeintLike())
		{
			// The delayed blow snaps out, then the normal tempo takes over at the hit window.
			BossAnim.Montage_SetPlayRate(&Attack, CVarDuelDelaySnapRate.GetValueOnGameThread());
			if (Position < Hit) return true;
			MixPhase = 3;
			return false;
		}
		// Feint / combo cut: pull the blade back (the wind-up played backward, never back into the previous blow's window),
		// then let the attack go.
		BossAnim.Montage_SetPlayRate(&Attack, -CVarDuelFeintBackRate.GetValueOnGameThread());
		if (Now - MixT0 < CVarDuelFeintBackSeconds.GetValueOnGameThread() && Position > MixFloor) return true;
		MixPhase = 3;
		if (Boss.IsValid()) DuelMotion::Stop(*Boss.Get(), &Attack, Mix == 3 ? CVarDuelComboCutBack.GetValueOnGameThread() : CVarDuelFeintBlendOut.GetValueOnGameThread());
		UE_LOG(LogTemp, Display, TEXT("DuelMetric mix feintend attack=%s kind=%s at=%.2f"), *Attack.GetName(), Mix == 3 ? TEXT("combocut") : TEXT("feint"), Position);
		return true;
	default:
		return false;
	}
}

void ADuelBossController::UpdateStance()
{
	// duel.Stance: the boss turns its guard to each of the player's blows as it winds up (its table knows no sides);
	// duel.BossStanceMiss is the chance it reads a blow the wrong way.
	if (!Boss.IsValid()) return;
	if (!DuelRules::StanceOn() || !Player.IsValid())
	{
		if (Boss->StanceSide != 0) DuelRules::SetStance(*Boss, 0);
		return;
	}
	int32 Hit = -1;
	const UAnimMontage* Montage = nullptr;
	const int32 Need = DuelRules::IncomingSide(*Player, nullptr, &Hit, &Montage);
	if (Need < 0 || (Montage == StanceReadMontage.Get() && Hit == StanceReadHit)) return;
	StanceReadMontage = Montage;
	StanceReadHit = Hit;
	const bool bMiss = FMath::FRand() < CVarDuelBossStanceMiss.GetValueOnGameThread();
	DuelRules::SetStance(*Boss, bMiss ? 1 - Need : Need);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric stanceswitch who=boss side=%d need=%d attack=%s hit=%d"), Boss->StanceSide, Need, *GetNameSafe(Montage), Hit);
}

void ADuelBossController::OnUnPossess()
{
	if (ACombatCharacter* Fighter = Boss.Get()) Fighter->OnParrySucceeded.RemoveDynamic(this, &ADuelBossController::OnBossParried);
	Super::OnUnPossess();
}

namespace
{
// A parried attack used to stop in 0.1 s and pop back to idle. Instead the attacker recoils with the deflect-fail clip of the
// side its sword is on (the attacker half of the bundle's deflect pairs, from the contact frame), held for ParryRecoil seconds.
void CutParriedAttack(UWorld& World, ACombatCharacter& Attacker, UAnimMontage* Attack, FTimerHandle& Timer)
{
	UAnimInstance* Instance = Anim(Attacker);
	if (!Instance || !Attack || Attacker.bGroggy || Instance->GetCurrentActiveMontage() != Attack) return; // a posture break plays its own stagger
	const float Hold = CVarDuelParryRecoil.GetValueOnGameThread();
	const FVector Weapon = Attacker.GetMesh()->GetSocketLocation(TEXT("weapon_r"));
	const bool bRight = Attacker.GetActorTransform().InverseTransformPositionNoScale(Weapon).Y >= 0.0;
	static const TCHAR* Clips[2] = {TEXT("LAttack_RFail"), TEXT("RAttack_LFail")};
	static const float Contacts[2] = {10.f / 30.f, 5.f / 30.f}; // contact frames of the deflect pairs (CombatShowcase)
	UAnimSequenceBase* Recoil = Hold > 0.f ? LoadObject<UAnimSequenceBase>(nullptr,
		*FString::Printf(TEXT("/Game/CombatSandbox/AS_Deflect_Attacker_%s"), Clips[bRight])) : nullptr;
	UAnimMontage* Playing = Recoil ? DuelMotion::Play(Attacker, ECombatMotion::Recoil, Recoil, 0.08f, 0.30f, 1.f, 1, Contacts[bRight]) : nullptr;
	if (!Playing) { DuelMotion::Stop(Attacker, Attack, 0.10f); return; }
	TWeakObjectPtr<UAnimInstance> WeakInstance = Instance;
	TWeakObjectPtr<UAnimMontage> WeakMontage = Playing;
	World.GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateLambda([WeakInstance, WeakMontage]
	{
		if (WeakInstance.IsValid() && WeakMontage.IsValid()) WeakInstance->Montage_Stop(0.30f, WeakMontage.Get());
	}), Hold, false);
	UE_LOG(LogTemp, Display, TEXT("DuelParryRecoil %s clip=%s"), *Attacker.GetName(), *Recoil->GetName());
}
}

namespace
{
// duel.ParryMode 1 (bParryKeepsAttack): an ordinary parry leaves the attack running (posture only), the deflect (the parry
// that broke the posture) already plays its clips in CombatCharacter. Mode 0: every parry cuts the attack with a recoil.
// Returns true when the parry was a deflect.
bool ResolveParry(UWorld& World, ADuelGameMode* Gm, ACombatCharacter& Defender, ACombatCharacter& Attacker,
	UAnimMontage* Attack, FTimerHandle& Timer, const TCHAR* Who)
{
	const bool bDeflect = Defender.bLastParryDeflected;
	if (!Defender.bParryKeepsAttack) CutParriedAttack(World, Attacker, Attack, Timer);
	// A deflect plays in slow motion (the sword knocked away, the sidestep) instead of the hit stop.
	if (Gm && !(bDeflect && Gm->StartDeflect(Defender, Attacker)))
		Gm->TriggerHitStop(CVarDuelParryStop.GetValueOnGameThread() * (bDeflect ? 2.f : 1.f));
	UE_LOG(LogTemp, Display, TEXT("DuelMetric parry by=%s deflect=%d attacker_posture=%.1f keeps_attack=%d"),
		Who, bDeflect, Attacker.Posture, Defender.bParryKeepsAttack && !bDeflect);
	return bDeflect;
}
}

void ADuelBossController::OnBossParried(AActor* Attacker)
{
	// The boss parried the player.
	ADuelGameMode* Gm = Mode();
	if (Gm && Player.IsValid() && Boss.IsValid())
	{
		ResolveParry(*GetWorld(), Gm, *Boss.Get(), *Player.Get(), Gm->PlayerLog.Attack.Get(), PlayerRecoilTimer, TEXT("boss"));
		bPendDefenseParried = true;
	}
}

void ADuelBossController::OnPlayerParried(AActor* Attacker)
{
	// The player parried the boss: with a recoil (mode 0) its next decision waits for it; a deflect leaves it groggy anyway.
	ADuelGameMode* Gm = Mode();
	if (!Gm || !Boss.IsValid() || !Player.IsValid()) return;
	ResolveParry(*GetWorld(), Gm, *Player.Get(), *Boss.Get(), Gm->BossLog.Attack.Get(), BossRecoilTimer, TEXT("player"));
	bPendParried = true;
	if (!Player->bParryKeepsAttack) NextDecision = FMath::Max(NextDecision, GetWorld()->GetTimeSeconds() + 0.7);
}

int32 ADuelBossController::OpponentHabit() const
{
	// What the player has done against the boss's attacks so far: 1 mostly guards or parries, 2 mostly dodges.
	const int32 Guards = OppReaction[1], Dodges = OppReaction[2];
	return Guards >= 1 && Guards > Dodges ? 1 : Dodges >= 1 && Dodges > Guards ? 2 : 0;
}

int32 ADuelBossController::BossLow() const
{
	ADuelGameMode* Gm = Mode();
	return int32(Boss->Posture <= 0.2f * Boss->MaxPosture) + 2 * OpponentHabit() + 6 * (Gm ? Gm->BossLog.LastGroup : 0);
}

void ADuelBossController::SampleReaction()
{
	// Once per boss hit, an instant before it lands: how does the player answer? (the opening table's cue slot)
	ADuelGameMode* Gm = Mode();
	ADuelPlayerController* PlayerController = Player.IsValid() ? Cast<ADuelPlayerController>(Player->GetController()) : nullptr;
	UAnimInstance* Instance = Anim(*Boss.Get());
	UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (!Gm || !PlayerController || !Active || Active != Gm->BossLog.Attack.Get() || Distance >= 230.f) return;
	int32 Ordinal = 0;
	const float Position = Instance->Montage_GetPosition(Active);
	const float Hit = UpcomingHit(Active, Position, &Ordinal);
	const float Remaining = Hit - Position;
	if (Hit <= 0.f || Remaining <= 0.f || Remaining > 0.06f) return;
	if (SampledMontage.Get() == Active && SampledOrdinal == Ordinal) return;
	SampledMontage = Active;
	SampledOrdinal = Ordinal;
	const bool bGuard = PlayerController->bGuardHeld || Now - PlayerController->LastGuardAt < 0.6;
	const bool bDodge = Now - PlayerController->LastDodgeAt < 0.7;
	OpponentCue = bGuard ? 1 : bDodge ? 2 : 3;
	++OppReaction[OpponentCue];
}

void ADuelBossController::Refresh()
{
	if (RefreshedFrame == GFrameCounter) return;
	RefreshedFrame = GFrameCounter;
	bValid = false;
	ADuelGameMode* Gm = Mode();
	if (!Gm) return;
	if (!Player.IsValid()) Player = Gm->PlayerCharacter();
	if (!Boss.IsValid() || !Player.IsValid()) return;
	ACombatCharacter& B = *Boss.Get();
	ACombatCharacter& P = *Player.Get();
	if (B.GetHealthForShowcase() <= 0.f || P.GetHealthForShowcase() <= 0.f) return;
	bValid = true;
	Now = GetWorld()->GetTimeSeconds();
	const FVector Delta = P.GetActorLocation() - B.GetActorLocation();
	Distance = Delta.Size2D();
	Toward = Delta.GetSafeNormal2D();
	SampleReaction();
	const bool bPlayerDefending = P.IsDefending();
	if (bPlayerDefending && !bPlayerWasDefending) PlayerPressAt = Now;
	bPlayerWasDefending = bPlayerDefending;

	// The player's attack as the boss sees it (training harness: Tick, boss branch).
	UAnimInstance* PlayerAnim = Anim(P);
	const UAnimMontage* Active = PlayerAnim ? PlayerAnim->GetCurrentActiveMontage() : nullptr;
	bPlayerAttack = Active && Active == Gm->PlayerLog.Attack.Get();
	if (bPlayerAttack) QuietSince = Now;
	PlayerPosition = bPlayerAttack ? PlayerAnim->Montage_GetPosition(Active) : 0.f;
	PlayerOrdinal = 0;
	PlayerHit = bPlayerAttack ? UpcomingHit(Active, PlayerPosition, &PlayerOrdinal) : 0.f;
	bThreat = bPlayerAttack && PlayerHit > 0.f && Distance < 225.f && PlayerPosition < PlayerHit + 0.04f
		&& PlayerHit - PlayerPosition <= 0.45f && SectorOf(P, B) == 0;
	// The start freeze gives the player time to get ready; it ends as soon as the player engages (an attack, or closing in),
	// so the first seconds are not free hits on a boss that cannot defend.
	if (Now < FrozenUntil && (bPlayerAttack || Distance < 200.f))
	{
		UE_LOG(LogTemp, Display, TEXT("DuelMetric freezebreak left=%.2f attack=%d dist=%.0f"), FrozenUntil - Now, bPlayerAttack ? 1 : 0, Distance);
		FrozenUntil = Now;
		NextDecision = FMath::Min(NextDecision, Now);
	}
	// When each blow first became a threat (the reaction time counts from here, not from when the tree got to look at it:
	// after a decision's 0.28 s cooldown plus the 0.15 s reaction the blow had already landed), and whether it was answered.
	if (!bThreat) { ThreatMontage.Reset(); ThreatOrdinal = -1; }
	else if (ThreatMontage.Get() != Active || ThreatOrdinal != PlayerOrdinal)
	{
		ThreatMontage = const_cast<UAnimMontage*>(Active);
		ThreatOrdinal = PlayerOrdinal;
		ThreatSeenAt = Now;
		bThreatAnswered = false;
	}
	const ADuelPlayerController* PlayerController = Cast<ADuelPlayerController>(P.GetController());
	const bool bPlayerGuard = PlayerController && (PlayerController->bGuardHeld || P.IsDefending());
	Phase = bThreat ? int32(PlayerPosition >= PlayerHit - 0.09f)
		: bPlayerAttack ? (PlayerPosition < PlayerHit ? 5 : PlayerPosition < PlayerHit + 0.10f ? 6 : 7)
		: P.bGroggy ? 9 : bPlayerGuard ? 4 : Distance > 150.f ? 1 : 0;

	// Attack tempo by phase (play rate eased so the change never pops); the first-hit delay is logged either way.
	if (UAnimInstance* BossAnim = Anim(B))
	{
		UAnimMontage* Attack = BossAnim->GetCurrentActiveMontage();
		if (Attack && Attack == Gm->BossLog.Attack.Get())
		{
			const bool bTempo = CVarDuelBossTempo.GetValueOnGameThread() != 0;
			const FAnimMontageInstance* Playing = BossAnim->GetActiveInstanceForMontage(Attack);
			const int32 InstanceId = Playing ? Playing->GetInstanceID() : -1;
			if (InstanceId != TempoInstance) { TempoInstance = InstanceId; TempoStart = Now; bTempoLogged = false; }
			const float Position = BossAnim->Montage_GetPosition(Attack);
			int32 Ordinal = 0;
			const float Hit = UpcomingHit(Attack, Position, &Ordinal);
			if (!bTempoLogged && Hit > 0.f && Ordinal == 0 && Position >= Hit)
			{
				bTempoLogged = true;
				UE_LOG(LogTemp, Display, TEXT("DuelMetric tempo attack=%s firsthit=%.2fs tempo=%d"), *Attack->GetName(), float(Now - TempoStart), int32(bTempo));
			}
			// Dash attacks run 4-5 m in a straight line from the facing they have when the dash starts, and an attack turns only
			// from the reach assist on (0.35 s before the hit): a player who stepped aside during the wind-up or a charge hold was
			// missed by 2-3 m (SPAttack06 missed 47 of 107, SPAttack01 26 of 77). Keep facing the player until the dash starts.
			if (const float DashTurn = CVarDuelBossDashTrack.GetValueOnGameThread(); DashTurn > 0.f && Hit > 0.f && Ordinal == 0 && !B.bGroggy
				&& !Toward.IsNearlyZero() && Position < Hit - CVarDuelBossAssistLead.GetValueOnGameThread()
				&& (Attack->GetName().Contains(TEXT("SPAttack")) || Attack->GetName().Contains(TEXT("Dodge_Attack_F")))
				&& Attack->ExtractRootMotionFromTrackRange(Position, Position + 0.1f).GetTranslation().Size2D() < 25.f)
				B.SetActorRotation(FRotator(0.f, Facing.Assist(B.GetActorRotation().Yaw, Toward.Rotation().Yaw, GetWorld()->GetDeltaSeconds(), DashTurn), 0.f));
			if (CVarDuelBossReachAssist.GetValueOnGameThread() != 0 && Hit > 0.f && !B.bGroggy && !Toward.IsNearlyZero()
				&& !(MixFeintLike() && MixInstance == InstanceId && Ordinal >= MixOrdinal)) // a feint or cut blow does not close in
			{
				// Track from AssistLead before the hit window until it closes (UpcomingHit keeps returning the open window).
				if (Ordinal != AssistOrdinal || InstanceId != AssistInstance) { AssistOrdinal = Ordinal; AssistInstance = InstanceId; AssistUsed = 0.f; }
				if (Position >= Hit - CVarDuelBossAssistLead.GetValueOnGameThread())
				{
					const float MontageDelta = GetWorld()->GetDeltaSeconds() * BossAnim->Montage_GetPlayRate(Attack) * Attack->RateScale;
					// Eased: the slide speeds up over the first half of the lead and slows as the gap closes (it used to start and
					// stop at full speed).
					const float Lead = CVarDuelBossAssistLead.GetValueOnGameThread();
					const float Ease = FMath::SmoothStep(Hit - Lead, Hit - Lead * 0.5f, Position);
					const float Step = FMath::Min3(CVarDuelBossAssistSpeed.GetValueOnGameThread() * MontageDelta * Ease,
						(Distance - CVarDuelBossReach.GetValueOnGameThread()) * (1.f - FMath::Exp(-12.f * MontageDelta)),
						CVarDuelBossAssistMax.GetValueOnGameThread() - AssistUsed);
					if (Step > 0.f) { MoveFighter(B, Toward, Step); AssistUsed += Step; }
					if (Position < Hit)
						B.SetActorRotation(FRotator(0.f, Facing.Assist(B.GetActorRotation().Yaw, Toward.Rotation().Yaw, GetWorld()->GetDeltaSeconds(), CVarDuelBossTrackTurn.GetValueOnGameThread()), 0.f));
				}
			}
			const float Lead = CVarDuelBossSwingLead.GetValueOnGameThread();
			const float Swing = FMath::Max(0.1f, CVarDuelBossSwingRate.GetValueOnGameThread());
			// duel.Stance: the player reads each blow's side from the wind-up, so the wind-ups play slower and the first hit comes later.
			const bool bStance = DuelRules::StanceOn();
			const float Windup = CVarDuelBossWindupRate.GetValueOnGameThread() * (bStance ? CVarDuelStanceWindupRate.GetValueOnGameThread() : 1.f);
			float Target = Hit <= 0.f ? CVarDuelBossRecoverRate.GetValueOnGameThread() : Position < Hit - Lead ? Windup : Swing;
			if (UpdateMix(*BossAnim, *Attack, InstanceId, Position, Hit, Ordinal, Lead)) {}
			else if (!bTempo) {}
			else if (Hit > 0.f && Ordinal == 0 && Position < Hit - Lead)
			{
				// Stretch the wind-up so the first hit never lands sooner than BossMinReact after the attack started.
				const float WindupLeft = Hit - Lead - Position;
				const float MinReact = FMath::Max(CVarDuelBossMinReact.GetValueOnGameThread(), bStance ? CVarDuelStanceMinReact.GetValueOnGameThread() : 0.f);
				const float MinRate = bStance ? FMath::Min(CVarDuelBossMinWindupRate.GetValueOnGameThread(), CVarDuelStanceMinWindupRate.GetValueOnGameThread()) : CVarDuelBossMinWindupRate.GetValueOnGameThread();
				const float TimeLeft = MinReact - Lead / Swing - float(Now - TempoStart);
				if (TimeLeft > 0.01f) Target = FMath::Clamp(WindupLeft / TimeLeft, MinRate, Target);
				BossAnim->Montage_SetPlayRate(Attack, Target); // exact while stretching
			}
			else
			{
				const float Current = BossAnim->Montage_GetPlayRate(Attack);
				BossAnim->Montage_SetPlayRate(Attack, FMath::FInterpTo(Current, Target, GetWorld()->GetDeltaSeconds(), 25.f));
			}
		}
	}

	// Face the player whenever the boss is free to act; through the recovery of an attack, a dodge or a parry the turn eases
	// in on top of the clip (it used to wait for the clip's end, so the next attack started facing away).
	const float Rate = CVarDuelBossTurnRate.GetValueOnGameThread();
	if (Toward.IsNearlyZero()) {}
	else if (!IsBlocked())
	{
		const float Error = FRotator::NormalizeAxis(Toward.Rotation().Yaw - B.GetActorRotation().Yaw);
		if (!UpdateTurnInPlace(B, Error) && (Facing.StopAssist(), true))
			B.SetActorRotation(FRotator(0.f, Facing.Step(B.GetActorRotation().Yaw, Toward.Rotation().Yaw, GetWorld()->GetDeltaSeconds(), Rate), 0.f));
	}
	else if (const float Freedom = Now >= FrozenUntil ? DuelMotion::TurnFreedom(B) : 0.f; Freedom > 0.f)
		B.SetActorRotation(FRotator(0.f, Facing.Assist(B.GetActorRotation().Yaw, Toward.Rotation().Yaw, GetWorld()->GetDeltaSeconds(), Rate * Freedom), 0.f));
}

bool ADuelBossController::UpdateTurnInPlace(ACombatCharacter& B, float Error)
{
	UAnimInstance* Instance = Anim(B);
	if (!Instance) return false;
	UAnimMontage* Turning = TurnMontage.Get();
	if (Turning && !Instance->Montage_IsActive(Turning)) { TurnMontage.Reset(); Turning = nullptr; }
	if (Turning)
	{
		// Facing the player (or past it): hand back to the eased facing spring.
		const FAnimMontageInstance* Playing = Instance->GetActiveInstanceForMontage(Turning);
		if (Playing && !Playing->IsStopped() && (FMath::Abs(Error) < 12.f || FMath::Sign(Error) != TurnSign || Move != 0))
		{
			DuelMotion::Stop(B, Turning, 0.25f);
			UE_LOG(LogTemp, Display, TEXT("DuelMetric turninplace end=%.0f"), Error);
		}
		if (!Playing || Playing->IsStopped()) return false; // blending out: the facing spring takes over
		// The clip alone turns ~90 deg in 0.7 s: attacks started facing away (whiffs 1/6 -> 5/7). The eased facing assist runs on
		// top of the clip's root motion, so the turn completes about as fast as the plain pivot while the feet step round.
		const float Target = B.GetActorRotation().Yaw + Error;
		B.SetActorRotation(FRotator(0.f, Facing.Assist(B.GetActorRotation().Yaw, Target, GetWorld()->GetDeltaSeconds(),
			CVarDuelBossTurnRate.GetValueOnGameThread() * CVarDuelBossTurnClipAssist.GetValueOnGameThread()), 0.f));
		return true;
	}
	if (CVarDuelBossTurnInPlace.GetValueOnGameThread() == 0 || FMath::Abs(Error) < CVarDuelBossTurnMin.GetValueOnGameThread()
		|| Move != 0 || LocoMove != 0 || B.bGroggy || Instance->GetCurrentActiveMontage()) return false;
	const TCHAR* Clip = Error > 0.f ? (Error > 135.f ? TEXT("TurnR180") : TEXT("TurnR90")) : (Error < -135.f ? TEXT("TurnL180") : TEXT("TurnL90"));
	const FString Name = FString::Printf(TEXT("GhostSamurai_APose_%s_Root"), Clip);
	UAnimSequenceBase* Sequence = LoadObject<UAnimSequenceBase>(nullptr,
		*FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Movement/%s.%s"), *Name, *Name));
	UAnimMontage* Montage = Sequence ? DuelMotion::Play(B, ECombatMotion::Locomotion, Sequence, 0.2f, 0.25f, CVarDuelBossTurnClipRate.GetValueOnGameThread()) : nullptr;
	if (!Montage) return false;
	TurnMontage = Montage;
	TurnSign = FMath::Sign(Error);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric turninplace clip=%s error=%.0f"), Clip, Error);
	return true;
}

bool ADuelBossController::IsBlocked()
{
	Refresh();
	if (!bValid) return true;
	UAnimInstance* Instance = Anim(*Boss.Get());
	if (Now < FrozenUntil || CVarDuelBossIdle.GetValueOnGameThread() != 0) return true; // the boss stands still for the first seconds of the fight
	// The guard-lower clip and the turn-in-place clip never block a decision.
	const UAnimMontage* Action = Instance ? Boss->ActionMontage(Instance) : nullptr;
	if (Boss->bGroggy) return true;
	// Nor does the held guard: the boss kept guarding under a stream of blows (each guard hit returns to the guard pose) and
	// made no decision for up to 14 s; the tables decide every 0.28 s, guarding included, so it may counter between blows.
	if (!Action || Action == TurnMontage.Get() || (CVarDuelBossGuardDecides.GetValueOnGameThread() != 0 && Boss->IsGuardPoseMontage(Action))) return false;
	// Like the player (duel.HitEscape): past the escape point of a hit reaction the boss may answer the next blow of a combo
	// (guard or dodge, DoDefend) instead of taking every one of them.
	return !(bThreat && CanEscapeHit());
}

bool ADuelBossController::CanEscapeHit() const
{
	static IConsoleVariable* Escape = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.HitEscape"));
	if (CVarDuelBossHitEscape.GetValueOnGameThread() == 0 || !Escape || Escape->GetFloat() < 0.f || !Boss.IsValid() || Boss->bGroggy) return false;
	UAnimInstance* Instance = Anim(*Boss.Get());
	const UAnimMontage* Active = Instance ? Boss->ActionMontage(Instance) : nullptr;
	return Active && Boss->IsHitReaction(Active) && Instance->Montage_GetPosition(Active) >= Escape->GetFloat();
}

bool ADuelBossController::InCooldown()
{
	Refresh();
	return bValid && Now < NextDecision;
}

bool ADuelBossController::IsChainPoint()
{
	Refresh();
	ADuelGameMode* Gm = Mode();
	if (!bValid || !Gm || Boss->bGroggy) return false;
	DuelRules::FFighterLog& Log = Gm->BossLog;
	if (Log.ChainEnds.Num() < 2 || Log.ChainNext >= Log.ChainEnds.Num() - 1) return false;
	UAnimInstance* Instance = Anim(*Boss.Get());
	const UAnimMontage* Playing = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	return Playing && Playing == Log.Attack.Get() && Instance->Montage_GetPosition(Playing) >= Log.ChainEnds[Log.ChainNext];
}

bool ADuelBossController::IsThreat()
{
	Refresh();
	if (!bValid || !bThreat || bThreatAnswered) return false;
	ADuelGameMode* Gm = Mode();
	UAnimInstance* PlayerAnim = Anim(*Player.Get());
	const UAnimMontage* Active = PlayerAnim ? PlayerAnim->GetCurrentActiveMontage() : nullptr;
	const float Remaining = PlayerHit - PlayerPosition;
	DefenseHitStep = FMath::Clamp(PlayerOrdinal, 0, 2) + 3 * AttackClass(Active);
	DefenseTimeBucket = Remaining <= 0.12f ? 0 : Remaining <= 0.22f ? 1 : 2;
	(void)Gm;
	return true;
}

int32 ADuelBossController::Choose(const TArray<float>& Table, int32 Base, int32 Count, const TArray<bool>& Mask, float Delta, const float* Bias)
{
	// Same lookup as the Python learner's greedy choice, random among ties (unvisited rows are all zero); Bias: what the live
	// learning added to each action.
	const auto Value = [&](int32 A) { return Table[Base + A] + (Bias ? Bias[A] : 0.f); };
	float Best = -FLT_MAX;
	for (int32 A = 0; A < Count; ++A)
		if (Mask[A]) Best = FMath::Max(Best, Value(A));
	TArray<int32, TInlineAllocator<23>> Ties;
	for (int32 A = 0; A < Count; ++A)
		if (Mask[A] && Value(A) >= Best - Delta) Ties.Add(A);
	return Ties.Num() ? Ties[Random.RandRange(0, Ties.Num() - 1)] : 0;
}

void ADuelBossController::DoChain()
{
	Refresh();
	ADuelGameMode* Gm = Mode();
	if (!bValid || !Gm || !bTablesLoaded) return;
	DuelRules::FFighterLog& Log = Gm->BossLog;
	const int32 Steps = ++Log.ChainNext;
	const bool bLanded = Player->GetHealthForShowcase() < PlayerHpAtDecision;
	const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
	TArray<bool> Mask;
	Mask.Init(false, 23);
	for (int32 i = 0; i < 5; ++i) Mask[i] = true;
	const int32 Row = (((Band * 4 + FMath::Clamp(Steps - 1, 0, 3)) * 10 + (bLanded ? 3 : 2)) * OpeningLows + BossLow()) * 23;
	int32 Action = IsRules() ? RuleChain(bLanded) : Choose(Opening, Row, 23, Mask, TableDelta);
	if (CVarDuelBossCycle.GetValueOnGameThread() != 0) Action = 0; // watch whole combos
	PlayerHpAtDecision = Player->GetHealthForShowcase();
	static const TCHAR* Names[] = {TEXT("keep combo"), TEXT("cut combo"), TEXT("cut + retreat"), TEXT("cut + strafe left"), TEXT("cut + strafe right")};
	LastDecision = FString::Printf(TEXT("chain %d: %s"), Steps, Names[Action]);
	UE_LOG(LogTemp, Display, TEXT("DuelBoss kind=2 action=%d (%s)"), Action, *LastDecision);
	if (Action == 0) return;
	// The cut waits for the swing's follow-through (DuelMotion transition point) instead of stopping at the window's end.
	DuelMotion::StopWhenSettled(*Boss.Get(), Log.Attack.Get(), 0.30f);
	Log.ChainEnds.Reset();
	Move = Action >= 2 ? Action : 0;
	NextDecision = Now + DecisionInterval;
}

void ADuelBossController::DoDefend()
{
	Refresh();
	if (!bValid || !bTablesLoaded) return;
	Boss->ReleaseDefense();
	if (Now - ThreatSeenAt < DefenseReaction) return; // human-like reaction time
	bThreatAnswered = true; // one answer per blow
	const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
	const float Share = Boss->Posture / FMath::Max(1.f, Boss->MaxPosture); // the tables were trained with 10 posture
	const int32 Level = Share <= 0.2f ? 0 : Share <= 0.6f ? 1 : 2;
	const int32 Row = ((((Band * 9 + DefenseHitStep) * 3 + DefenseTimeBucket) * 9) + Level * 3 + LastDefense) * 5;
	TArray<bool> Mask;
	Mask.Init(true, 5);
	// Out of stamina (duel.BossStamina): no dodge, the table's best of taking it or guarding.
	ADuelGameMode* StaminaGm = Mode();
	const bool bWinded = StaminaGm && !HasStamina(StaminaGm->BossLog, true);
	if (bWinded) Mask[2] = Mask[3] = Mask[4] = false;
	const int32 Action = IsRules() ? RuleDefense(Share, bWinded) : Choose(Defense, Row, 5, Mask, 0.f, AdaptOn() ? GAdapt.Defense : nullptr);
	if (AdaptOn() && PendDefense < 0)
	{
		// Judged 0.9 s later (ResolveDefense): parried the player, took the blow, or came out clean.
		PendDefense = Action;
		PendDefenseAt = Now;
		PendDefenseDamage = Boss->DuelDamageTaken;
		PendDefensePosture = Boss->DuelPostureTaken;
		bPendDefenseParried = false;
	}
	PlayerHpAtDecision = Player->GetHealthForShowcase();
	Move = 0;
	NextDecision = Now + DecisionInterval;
	LastDefense = Action == 1 ? 1 : Action >= 2 ? 2 : 0;
	static const TCHAR* Names[] = {TEXT("take it"), TEXT("guard / parry"), TEXT("back dodge"), TEXT("left dodge"), TEXT("right dodge")};
	LastDecision = FString::Printf(TEXT("defense: %s"), Names[Action]);
	UE_LOG(LogTemp, Display, TEXT("DuelBoss kind=1 action=%d (%s)"), Action, *LastDecision);
	if (Action >= 1 && CanEscapeHit())
	{
		// Cut the hit reaction (as the player's EscapeHit) so the guard / dodge can play.
		UAnimInstance* Instance = Anim(*Boss.Get());
		UAnimMontage* Reaction = Instance ? const_cast<UAnimMontage*>(Boss->ActionMontage(Instance)) : nullptr;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric hitescape who=boss at=%.2f answer=%d"), Reaction ? Instance->Montage_GetPosition(Reaction) : -1.f, Action);
		DuelMotion::Stop(*Boss.Get(), Reaction, 0.12f);
	}
	if (Action == 1) Boss->PressDefense();
	else if (Action >= 2 && PlayDodge(*Boss.Get(), Action - 2))
		if (ADuelGameMode* Gm = Mode())
		{
			if (StaminaOn(true)) SpendStamina(GetWorld(), Gm->BossLog, DodgeStaminaCost());
			PunishDodge(*Player.Get(), *Boss.Get(), Gm->PlayerLog);
		}
}

void ADuelBossController::DoOpening()
{
	Refresh();
	ADuelGameMode* Gm = Mode();
	if (!bValid || !Gm || !bTablesLoaded) return;
	if (PendMove >= 0) ResolveMove();
	Boss->ReleaseDefense();
	const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
	TArray<bool> Mask;
	Mask.Init(true, 23);
	// Attacks still cooling down (duel.SPCooldown) are masked: the table's next-best action is taken instead.
	FString Cooling;
	for (int32 A = 5; A < 23; ++A)
		if (CooldownLeft(GetWorld(), Gm->BossLog, A) > 0.f) { Mask[A] = false; Cooling += FString::Printf(TEXT(" %d"), A); }
	// Out of stamina (duel.BossStamina): every attack is masked, the table moves (waits, backs off, circles) to catch its breath.
	const bool bWinded = !HasStamina(Gm->BossLog, true);
	if (bWinded)
	{
		for (int32 A = 5; A < 23; ++A) Mask[A] = false;
		// Catching its breath it cannot strike, so walking up to the player (close / mid range) only stood it in reach doing
		// nothing (40 of 125 winded decisions were "approach").
		if (Band <= 1) Mask[1] = false;
		DenyStamina(GetWorld(), Gm->BossLog, TEXT("boss"), TEXT("attack"));
	}
	// Patience: the table answers a player who stands still at range with "wait" (it never met one in training), so nothing
	// happened until the player moved. After duel.BossPatience seconds without an attack from either side the boss stops
	// waiting and backing off; after twice that it stops circling too, so it closes in and strikes.
	const float Patience = CVarDuelBossPatience.GetValueOnGameThread();
	const float Quiet = QuietSince >= 0.0 ? float(Now - FMath::Max(QuietSince, FrozenUntil)) : 0.f;
	if (Patience > 0.f && !bWinded && Quiet > Patience)
	{
		Mask[0] = Mask[2] = false;
		if (Quiet > 2.f * Patience) Mask[3] = Mask[4] = false;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric patience quiet=%.1f band=%d"), Quiet, Band);
	}
	// Dodge_Attack_B jumps back before it strikes: opened from 2 m or more it missed 130 of 131 times (the table picked it
	// mostly in the very far band, rows trained little). Only from close / mid range.
	if (const float BackRange = CVarDuelBossBackAttackRange.GetValueOnGameThread(); BackRange > 0.f && Distance > BackRange) Mask[18] = false;
	// Dodge_Attack_F is the mirror: a ~7 m dash-in, so from close / mid range it flew past the player and struck the air
	// (mindist 210-350 cm on its misses). A gap closer: only from far.
	if (const float FwdMin = CVarDuelBossForwardAttackMin.GetValueOnGameThread(); FwdMin > 0.f && Distance < FwdMin) Mask[19] = false;
	// Dodge_Attack_B leaps away and strikes where the player was: only as an answer to a player's attack (wind-up / swing),
	// whose step carries them after it.
	if (CVarDuelBossBackAttackAnswer.GetValueOnGameThread() != 0 && Phase != 5 && Phase != 6) Mask[18] = false;
	// A groggy player in the very far band: every attack from there cut the air (24 of 27 in the mk31 / pk39 parry-reader runs;
	// the player does not walk in while groggy, so even the reach assist cannot close the gap, and these table rows were
	// barely trained: their best was often Dodge_Attack_B, which jumps back first). Close in to punish instead.
	if (CVarDuelBossChaseGroggy.GetValueOnGameThread() != 0 && Band == 3 && Phase == 9 && !bWinded)
	{
		for (int32 A = 0; A < 23; ++A) Mask[A] = A == 1;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric chasegroggy distance=%.0f"), Distance);
	}
	// Variety: not the same attack more than duel.BossMaxRepeat times in a row (when another attack is open).
	if (const int32 MaxRepeat = CVarDuelBossMaxRepeat.GetValueOnGameThread(); MaxRepeat > 0 && LastAttack >= 5 && LastAttackRun >= MaxRepeat && Mask[LastAttack])
	{
		bool bOther = false;
		for (int32 A = 5; A < 23; ++A) bOther |= A != LastAttack && Mask[A];
		if (bOther) Mask[LastAttack] = false;
	}
	const int32 Row = (((Band * 4 + FMath::Clamp(OpponentCue, 0, 3)) * 10 + Phase) * OpeningLows + BossLow()) * 23;
	const float* Learned = AdaptOn() ? GAdapt.Opening : nullptr;
	// Variety: recently used attacks weigh less (duel.BossRepeatPenalty), on top of what the live learning added.
	// (Not for the untrained brain: on its all-zero table a used attack would stay below the moves until the boss attacked
	// again, which it then never did.)
	const float RepeatPenalty = IsUntrained() ? 0.f : FMath::Max(0.f, CVarDuelBossRepeatPenalty.GetValueOnGameThread());
	float Again[23] = {}, Bias[23] = {};
	for (int32 A = 0; A < 23; ++A)
	{
		Again[A] = A >= 5 ? -RepeatPenalty * RecentUse[A] : 0.f;
		Bias[A] = (Learned ? Learned[A] : 0.f) + Again[A];
	}
	int32 Action = IsRules() ? RuleOpening(Mask, Band) : Choose(Opening, Row, 23, Mask, TableDelta, Bias);
	if (IsRules()) MindTop.Reset();
	else
	{
		// Mind panel: the three best legal actions of this row, trained value + learned value.
		TArray<FMindRow> Rows;
		for (int32 A = 0; A < 23; ++A)
			if (Mask[A]) Rows.Add({A, Opening[Row + A], Learned ? Learned[A] : 0.f, Again[A]});
		Rows.Sort([](const FMindRow& X, const FMindRow& Y) { return X.Table + X.Learned + X.Again > Y.Table + Y.Learned + Y.Again; });
		Rows.SetNum(FMath::Min(3, Rows.Num()));
		MindTop = Rows;
		static const TCHAR* Bands[] = {TEXT("close"), TEXT("mid"), TEXT("far"), TEXT("very far")};
		static const TCHAR* Cues[] = {TEXT("-"), TEXT("guarded"), TEXT("dodged"), TEXT("took it")};
		static const TCHAR* Phases[] = {TEXT("idle"), TEXT("idle, far"), TEXT("-"), TEXT("-"), TEXT("guarding"), TEXT("winding up"),
			TEXT("swinging"), TEXT("recovering"), TEXT("-"), TEXT("groggy")};
		MindState = FString::Printf(TEXT("you: %s, %s | last answer: %s%s%s"), Bands[Band], Phases[FMath::Clamp(Phase, 0, 9)],
			Cues[FMath::Clamp(OpponentCue, 0, 3)], BossLow() % 2 ? TEXT(" | my posture low") : TEXT(""),
			AdaptOn() && CVarDuelAdaptByStyle.GetValueOnGameThread() != 0 && GAdapt.Style ? TEXT(" | you parry a lot") : TEXT(""));
	}
	if (!Cooling.IsEmpty())
	{
		int32 Wanted = 0;
		for (int32 A = 1; A < 23; ++A) if (Opening[Row + A] > Opening[Row + Wanted]) Wanted = A;
		if (!Mask[Wanted]) UE_LOG(LogTemp, Display, TEXT("DuelMetric cooldown who=boss wanted=%s took=%d"), OpeningAttacks[Wanted], Action);
	}
	if (CVarDuelBossCycle.GetValueOnGameThread() != 0)
	{
		static int32 CycleIndex = 0;
		Action = Distance > 200.f ? 1 : 5 + (CycleIndex++ % 18);
	}
	if (const int32 Only = CVarDuelBossOnly.GetValueOnGameThread(); Only >= 5 && Only <= 22) Action = Distance > 200.f ? 1 : Only;
	PlayerHpAtDecision = Player->GetHealthForShowcase();
	Move = 0;
	NextDecision = Now + DecisionInterval;
	++DecisionCount;
	static const TCHAR* Moves[] = {TEXT("wait"), TEXT("approach"), TEXT("retreat"), TEXT("strafe left"), TEXT("strafe right")};
	LastDecision = FString::Printf(TEXT("opening: %s%s"), Action < 5 ? Moves[Action] : OpeningAttacks[Action], bWinded ? TEXT("  (catching breath)") : TEXT(""));
	UE_LOG(LogTemp, Display, TEXT("DuelBoss kind=0 action=%d (%s) band=%d cue=%d phase=%d low=%d"), Action, *LastDecision, Band, OpponentCue, Phase, BossLow());
	MindChosen = Action;
	if (Action < 5)
	{
		Move = Action;
		if (AdaptOn()) { PendMove = Action; PendMoveDamage = Boss->DuelDamageTaken; }
	}
	else if (PlayAttack(*Boss.Get(), Action, Gm->BossLog, AttackRate))
	{
		const float Decay = FMath::Clamp(CVarDuelBossRepeatDecay.GetValueOnGameThread(), 0.f, 0.95f);
		for (float& Use : RecentUse) Use *= Decay;
		RecentUse[Action] += 1.f;
		QuietSince = Now;
		LastAttackRun = Action == LastAttack ? LastAttackRun + 1 : 1;
		LastAttack = Action;
		if (StaminaOn(true)) { SpendStamina(GetWorld(), Gm->BossLog, AttackStaminaCost(Action, 1)); Gm->BossLog.StaminaCharged = 0; }
		if (AdaptOn())
		{
			// Judged when the attack is over (ResolveAttack).
			if (PendAttack >= 0) ResolveAttack();
			PendAttack = Action;
			PendMix = 0;
			PendMontage = Gm->BossLog.Attack;
			PendAt = Now;
			PendPlayerDamage = Player->DuelDamageTaken;
			PendPlayerPosture = Player->DuelPostureTaken;
			PendBossDamage = Boss->DuelDamageTaken;
			bPendParried = false;
		}
	}
}

static TAutoConsoleVariable<float> CVarDuelRuleAttack(TEXT("duel.RuleAttack"), 0.95f,
	TEXT("Rule-based boss: chance per decision (0.28 s) that it attacks when an attack reaches the player; else it circles."));
static TAutoConsoleVariable<float> CVarDuelRuleRest(TEXT("duel.RuleRest"), 0.2f,
	TEXT("Rule-based boss: chance that it steps away or circles (0.6-1.2 s) after its attack; more when its posture is low."));
static TAutoConsoleVariable<float> CVarDuelRuleGuard(TEXT("duel.RuleGuard"), 0.7f, TEXT("Rule-based boss: chance to guard / parry a blow."));
static TAutoConsoleVariable<float> CVarDuelRuleDodge(TEXT("duel.RuleDodge"), 0.25f, TEXT("Rule-based boss: chance to dodge a blow (the rest it takes)."));

float ADuelBossController::RuleReach(int32 Action)
{
	// How far a blow opened from standing reaches: the clip's travel up to the end of its first hit window, plus the sword.
	static TMap<int32, float> Known;
	if (const float* Reach = Known.Find(Action)) return *Reach;
	const UAnimMontage* Montage = LoadObject<UAnimMontage>(nullptr, *FString::Printf(TEXT("/Game/DuelPlay/AM_Boss_%s"), OpeningAttacks[Action]));
	float End = 0.f;
	if (Montage) UpcomingHit(Montage, 0.f, nullptr, &End);
	const float Reach = Montage ? float(FMath::Max(0.0, Montage->ExtractRootMotionFromTrackRange(0.f, End).GetTranslation().Size2D())) + 140.f : 0.f;
	UE_LOG(LogTemp, Display, TEXT("DuelBoss rule reach %s = %.0f"), OpeningAttacks[Action], Reach);
	return Known.Add(Action, Reach);
}

int32 ADuelBossController::RuleOpening(const TArray<bool>& Mask, int32 Band)
{
	// What an ordinary hand-written boss does, with what the table boss sees (distance, what the player is doing, its own
	// posture) and the same masks: hit a groggy or recovering player, step off or circle after an attack, keep out of a
	// swing, else a weighted random attack that reaches, else walk up.
	const bool bGroggy = Phase == 9, bRecovering = Phase == 7, bSwinging = Phase == 5 || Phase == 6;
	const float Share = Boss->Posture / FMath::Max(1.f, Boss->MaxPosture);
	const auto Hold = [&](int32 What, float Seconds) { RuleMove = What; RuleMoveUntil = Now + Seconds; return What; };
	const auto Circle = [] { return FMath::RandBool() ? 3 : 4; };
	if (bGroggy || bRecovering) RuleMoveUntil = 0.0;
	if (Now < RuleMoveUntil && Mask[RuleMove]) return RuleMove;
	if (bRuleAttacked)
	{
		bRuleAttacked = false;
		if (!bGroggy && !bRecovering && FMath::FRand() < CVarDuelRuleRest.GetValueOnGameThread() + (Share < 0.35f ? 0.25f : 0.f))
		{
			const int32 Away = Band == 0 && Mask[2] && FMath::RandBool() ? 2 : Circle();
			if (Mask[Away]) return Hold(Away, FMath::FRandRange(0.6f, 1.2f));
		}
	}
	float Weight[23] = {}, Sum = 0.f;
	for (int32 A = 5; A < 23; ++A)
	{
		if (!Mask[A] || RuleReach(A) < Distance) continue;
		const int32 Kind = A <= 7 ? 0 : A <= 11 ? 1 : A <= 17 ? 2 : A <= 19 ? 3 : 4; // starter, single, special, dodge attack, full combo
		static const float ByBand[4][5] = {{2.f, 3.f, 0.5f, 2.f, 2.f}, {2.f, 2.5f, 1.f, 2.f, 2.5f}, {1.f, 1.f, 2.f, 2.f, 1.f}, {1.f, 1.f, 1.5f, 2.f, 1.f}};
		Weight[A] = ByBand[Band][Kind];
		if (bGroggy) Weight[A] *= Kind == 4 ? 4.f : 1.f;        // the longest punish
		if (bRecovering) Weight[A] *= Kind <= 1 ? 3.f : 0.5f;   // the quickest one
		if (Phase == 4) Weight[A] *= Kind == 2 ? 2.5f : 1.f;    // specials break a guard
		Weight[A] /= 1.f + 2.f * RecentUse[A];
		Sum += Weight[A];
	}
	if (bSwinging && Mask[3] && Band <= 1 && FMath::FRand() < 0.4f) return Hold(Circle(), 0.4f);
	const float Chance = bGroggy || bRecovering ? 1.f : Band == 3 ? 0.35f : CVarDuelRuleAttack.GetValueOnGameThread();
	if (Sum > 0.f && FMath::FRand() < Chance)
	{
		float Roll = FMath::FRand() * Sum;
		for (int32 A = 5; A < 23; ++A)
			if (Weight[A] > 0.f && (Roll -= Weight[A]) <= 0.f) { bRuleAttacked = true; return A; }
	}
	if (Band >= 2 && Mask[1]) return 1;
	if (Mask[3] && (Sum > 0.f || !Mask[1])) return Hold(Circle(), 0.5f);
	return Mask[1] ? 1 : 0;
}

int32 ADuelBossController::RuleDefense(float PostureShare, bool bWinded) const
{
	float Guard = CVarDuelRuleGuard.GetValueOnGameThread(), Dodge = CVarDuelRuleDodge.GetValueOnGameThread();
	if (PostureShare < 0.25f && !bWinded) Swap(Guard, Dodge); // a blocked blow would break it
	const float Roll = FMath::FRand();
	return Roll < Guard ? 1 : !bWinded && Roll < Guard + Dodge ? FMath::RandRange(2, 4) : 0;
}

int32 ADuelBossController::RuleChain(bool bLanded) const
{
	// A combo that lands goes on; one that does not is cut, sometimes with a step back, more than half of the time.
	const float Roll = FMath::FRand();
	return bLanded || Roll < 0.45f ? 0 : Roll < 0.75f ? 1 : 2;
}

float ADuelBossController::EffectiveMixTarget() const
{
	const float Base = CVarDuelMixTarget.GetValueOnGameThread();
	if (!AdaptOn()) return Base;
	const float Lift = 0.5f * (GAdapt.Mix[1] + GAdapt.Mix[2]) - GAdapt.Mix[0];
	return FMath::Clamp(Base + CVarDuelAdaptMixGain.GetValueOnGameThread() * Lift, 0.15f, 0.55f);
}

float ADuelBossController::EffectiveFeintShare() const
{
	const float Base = CVarDuelMixFeintShare.GetValueOnGameThread();
	if (!AdaptOn()) return Base;
	return FMath::Clamp(Base + 1.5f * CVarDuelAdaptMixGain.GetValueOnGameThread() * (GAdapt.Mix[2] - GAdapt.Mix[1]), 0.1f, 0.9f);
}

void ADuelBossController::AddLesson(const FString& Text, float Delta)
{
	Lessons.Add({Text, GetWorld()->GetTimeSeconds(), Delta});
	if (Lessons.Num() > 5) Lessons.RemoveAt(0);
	++GAdapt.Lessons;
}

void ADuelBossController::UpdateAdapt()
{
	if (!Boss.IsValid() || !Player.IsValid()) return;
	const double T = GetWorld()->GetTimeSeconds();
	const bool bOver = Boss->GetHealthForShowcase() <= 0.f || Player->GetHealthForShowcase() <= 0.f;
	if (PendAttack >= 0)
	{
		UAnimInstance* Instance = Anim(*Boss.Get());
		const bool bPlaying = Instance && PendMontage.IsValid() && Instance->Montage_IsPlaying(PendMontage.Get());
		if (bOver || !bPlaying || T - PendAt > 6.0) ResolveAttack();
	}
	if (PendDefense >= 0 && (bOver || T - PendDefenseAt > 0.9)) ResolveDefense();
}

void ADuelBossController::ResolveAttack()
{
	// Outcome of the attack from its start to its end (recovery included): +1 it hit the player, +0.3 it was guarded (posture),
	// -1 the player parried it, -1 the player hit the boss meanwhile (punished), else -0.4 dodged / -0.2 missed.
	const int32 Action = PendAttack;
	PendAttack = -1;
	if (Action < 5 || !Boss.IsValid() || !Player.IsValid()) return;
	const ADuelPlayerController* PlayerController = Cast<ADuelPlayerController>(Player->GetController());
	const bool bHit = Player->DuelDamageTaken - PendPlayerDamage > 0.01f;
	const bool bGuarded = Player->DuelPostureTaken - PendPlayerPosture > 0.01f;
	const bool bPunished = Boss->DuelDamageTaken - PendBossDamage > 0.01f;
	const bool bDodged = PlayerController && PlayerController->LastDodgeAt >= PendAt;
	float Outcome = bHit ? 1.f : bGuarded ? 0.3f : 0.f;
	if (bPendParried) Outcome -= 1.f;
	if (bPunished) Outcome -= 1.f;
	FString Why = bPendParried ? (bHit ? TEXT("hit, then parried") : TEXT("parried")) : bPunished ? (bHit ? TEXT("traded hits") : TEXT("punished")) : bHit ? TEXT("hit you") : bGuarded ? TEXT("guarded") : TEXT("");
	if (Outcome == 0.f && Why.IsEmpty()) { Outcome = bDodged ? -0.4f : -0.2f; Why = bDodged ? TEXT("dodged") : TEXT("missed"); }
	Outcome = FMath::Clamp(Outcome, -1.5f, 1.f);
	// Which kind of player is this now? The share of the last 20 attacks that met the player which it parried: the parry
	// reader 0.58-0.61 (no 20-attack window below 0.35, even once the boss had found what beats it), the counter-puncher
	// 0.26 (median window 0.20). Over 12 attacks the reader's share dipped to 0.33 and the boss dropped what it had found;
	// presses (parry tries) do not tell them apart: 0.87 and 0.66 (the counter-puncher holds its guard).
	const bool bPressed = bPendParried || PlayerPressAt >= PendAt;
	if (Why != TEXT("missed"))
	{
		constexpr int32 Window = 20;
		GAdapt.RecentParried = ((GAdapt.RecentParried << 1) | uint32(bPendParried)) & ((1u << Window) - 1);
		GAdapt.RecentCount = FMath::Min(GAdapt.RecentCount + 1, Window);
		const float Share = float(FMath::CountBits(uint64(GAdapt.RecentParried))) / float(GAdapt.RecentCount);
		const int32 Style = GAdapt.RecentCount < 10 ? GAdapt.Style : Share >= 0.45f ? 1 : Share <= 0.3f ? 0 : GAdapt.Style;
		if (CVarDuelAdaptByStyle.GetValueOnGameThread() != 0 && Style != GAdapt.Style)
		{
			// The first time a style shows, it starts from what was learned so far (the first 10 attacks are judged before the
			// style is known, and they were lost with the switch).
			if (!(GAdapt.StylesSeen & (1 << Style)))
			{
				FMemory::Memcpy(GAdapt.OtherOpening, GAdapt.Opening, sizeof(GAdapt.Opening));
				FMemory::Memcpy(GAdapt.OtherMix, GAdapt.Mix, sizeof(GAdapt.Mix));
				FMemory::Memcpy(GAdapt.OtherDefense, GAdapt.Defense, sizeof(GAdapt.Defense));
				GAdapt.StylesSeen |= 1 << Style;
			}
			for (int32 A = 0; A < 23; ++A) Swap(GAdapt.Opening[A], GAdapt.OtherOpening[A]);
			for (int32 A = 0; A < 3; ++A) Swap(GAdapt.Mix[A], GAdapt.OtherMix[A]);
			for (int32 A = 0; A < 5; ++A) Swap(GAdapt.Defense[A], GAdapt.OtherDefense[A]);
			GAdapt.Style = Style;
			AddLesson(Style ? TEXT("you parry a lot now: back to what worked then") : TEXT("you stopped parrying: back to what worked then"), 0.f);
			UE_LOG(LogTemp, Display, TEXT("DuelMetric adaptstyle style=%d parried=%.2f"), Style, Share);
		}
	}
	const float Rate = CVarDuelAdaptRate.GetValueOnGameThread(), Max = CVarDuelAdaptMax.GetValueOnGameThread();
	const float Decay = CVarDuelAdaptDecay.GetValueOnGameThread();
	for (float& V : GAdapt.Opening) V *= Decay;
	for (float& V : GAdapt.Mix) V *= Decay;
	const float Before = GAdapt.Opening[Action];
	GAdapt.Opening[Action] = FMath::Clamp(Before + Rate * Outcome, -Max, Max);
	GAdapt.Mix[PendMix] = FMath::Clamp(GAdapt.Mix[PendMix] + Rate * Outcome, -Max, Max);
	++(Outcome > 0.f ? GAdapt.Worked : GAdapt.Failed)[Action];
	static const TCHAR* Kinds[] = {TEXT(""), TEXT(" (delay)"), TEXT(" (feint)")};
	FString Name = OpeningAttacks[Action];
	Name.ReplaceInline(TEXT("_ALL"), TEXT(""));
	const float Delta = GAdapt.Opening[Action] - Before * Decay;
	AddLesson(FString::Printf(TEXT("%s%s %s  %+.2f"), *Name, Kinds[PendMix], *Why, Delta), Delta);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric adapt kind=attack action=%d mix=%d why=%s outcome=%.2f value=%.2f target=%.2f feint=%.2f pressed=%d style=%d"),
		Action, PendMix, *Why, Outcome, GAdapt.Opening[Action], EffectiveMixTarget(), EffectiveFeintShare(), int32(bPressed), GAdapt.Style);
}

void ADuelBossController::ResolveDefense()
{
	// +1 the boss parried the player, -1 it was hit, -0.5 its guard took posture, +0.2 it came out clean.
	const int32 Action = PendDefense;
	PendDefense = -1;
	if (!Boss.IsValid()) return;
	const bool bHit = Boss->DuelDamageTaken - PendDefenseDamage > 0.01f;
	const bool bWorn = Boss->DuelPostureTaken - PendDefensePosture > 0.01f;
	const float Outcome = bPendDefenseParried ? 1.f : bHit ? -1.f : bWorn ? -0.3f : 0.2f;
	const float Rate = CVarDuelAdaptRate.GetValueOnGameThread(), Max = CVarDuelAdaptMax.GetValueOnGameThread();
	for (float& V : GAdapt.Defense) V *= CVarDuelAdaptDecay.GetValueOnGameThread();
	GAdapt.Defense[Action] = FMath::Clamp(GAdapt.Defense[Action] + Rate * Outcome, -Max, Max);
	static const TCHAR* Names[] = {TEXT("take it"), TEXT("guard"), TEXT("dodge back"), TEXT("dodge left"), TEXT("dodge right")};
	const TCHAR* Why = bPendDefenseParried ? TEXT("parried you") : bHit ? TEXT("got hit") : bWorn ? TEXT("guard worn") : TEXT("safe");
	if (Outcome != 0.2f) AddLesson(FString::Printf(TEXT("defense %s: %s  %+.2f"), Names[Action], Why, Rate * Outcome), Rate * Outcome);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric adapt kind=defense action=%d why=%s outcome=%.2f value=%.2f"), Action, Why, Outcome, GAdapt.Defense[Action]);
}

void ADuelBossController::ResolveMove()
{
	// A move is judged at the next decision: -1 if the player hit the boss meanwhile, else nothing. Only attacks were judged,
	// so against a player who parries most blows every attack sank below the moves and the boss circled while the player hit
	// it (pk39 against the parry reader, live learning kept: 541 strafes and 170 attacks in 16 rounds, won 3).
	const int32 Action = PendMove;
	PendMove = -1;
	if (!Boss.IsValid() || Action < 0 || Action >= 5 || Boss->DuelDamageTaken - PendMoveDamage <= 0.01f) return;
	const float Rate = CVarDuelAdaptRate.GetValueOnGameThread(), Max = CVarDuelAdaptMax.GetValueOnGameThread();
	const float Before = GAdapt.Opening[Action];
	GAdapt.Opening[Action] = FMath::Clamp(Before - Rate, -Max, Max);
	static const TCHAR* Moves[] = {TEXT("wait"), TEXT("approach"), TEXT("retreat"), TEXT("strafe left"), TEXT("strafe right")};
	AddLesson(FString::Printf(TEXT("%s: hit while moving  %+.2f"), Moves[Action], GAdapt.Opening[Action] - Before), GAdapt.Opening[Action] - Before);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric adapt kind=move action=%d why=hit while moving value=%.2f"), Action, GAdapt.Opening[Action]);
}

void ADuelBossController::UpdateLocomotion()
{
	// The trained moves slide the boss at 260 cm/s (MoveFighter). Here the strafe-walk loop of the move carries it instead:
	// its root motion (176.5 cm/s at rate 1) is played at 260/176.5, so the speed matches training and the feet stop sliding.
	ACombatCharacter* B = Boss.Get();
	UAnimInstance* Instance = B ? Anim(*B) : nullptr;
	if (!Instance) return;
	const bool bFree = CVarDuelBossLocoAnim.GetValueOnGameThread() != 0 && bValid && Move != 0
		&& !B->bGroggy && !B->ActionMontage(Instance) && Now >= FrozenUntil && CVarDuelBossIdle.GetValueOnGameThread() == 0;
	// Between two decisions (a few frames) the loop carries on, so a move that goes on keeps its stride: it used to stop and
	// restart from the loop's first frame at every decision (about every 0.3 s).
	bool bMoving = bFree && Now < NextDecision;
	if (bMoving) LocoMovingAt = Now;
	else if (bFree && LocoMovingAt >= 0.0 && Now - LocoMovingAt < CVarDuelBossLocoGrace.GetValueOnGameThread()) bMoving = true;
	UAnimMontage* Loco = B->LocomotionMontage.Get();
	if (UDuelAnimInstance* Duel = DuelRules::AnimLoco(*B))
	{
		// AnimBP locomotion: the strafe walk blend space at the training speed (root motion from the base pose).
		if (Loco) { DuelMotion::Stop(*B, Loco, 0.25f); B->LocomotionMontage.Reset(); }
		static const float Angles[5] = {0.f, 0.f, 180.f, -90.f, 90.f};
		Duel->SetLocomotion(bMoving ? UDuelAnimInstance::Walk : UDuelAnimInstance::Idle, Angles[FMath::Clamp(Move, 0, 4)],
			CVarDuelBossMoveSpeed.GetValueOnGameThread() / 176.5f);
		LocoMove = bMoving ? Move : 0;
		return;
	}
	if (!bMoving)
	{
		if (Loco) DuelMotion::Stop(*B, Loco, 0.25f);
		B->LocomotionMontage.Reset();
		LocoMove = 0;
		return;
	}
	if (Loco && Move == LocoMove && Instance->Montage_IsActive(Loco)) return;
	static const TCHAR* Dirs[5] = {nullptr, TEXT("F_Loop"), TEXT("B"), TEXT("L"), TEXT("R")};
	const FString Name = FString::Printf(TEXT("GhostSamurai_APose_Strafe_Walk_%s_Root"), Dirs[FMath::Clamp(Move, 1, 4)]);
	UAnimSequenceBase* Sequence = LoadObject<UAnimSequenceBase>(nullptr,
		*FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Movement/Walk/%s.%s"), *Name, *Name));
	const float Rate = CVarDuelBossMoveSpeed.GetValueOnGameThread() / 176.5f;
	// A new direction picks up on the same step instead of the loop's first frame.
	const float Start = Loco && Instance->Montage_IsActive(Loco) ? DuelRules::MatchedStart(*Instance, Loco, Sequence) : 0.f;
	B->LocomotionMontage = Sequence ? DuelMotion::Play(*B, ECombatMotion::Locomotion, Sequence, 0.2f, 0.25f, Rate, 100000, Start) : nullptr;
	LocoMove = Move;
}

bool ADuelBossController::DoHold(float DeltaSeconds)
{
	Refresh();
	if (!bValid || Now >= NextDecision || IsBlocked()) return true;
	// A blow seen for the reaction time ends the hold (circling / approaching does not keep the boss from answering it).
	if (bThreat && !bThreatAnswered && Now - ThreatSeenAt >= DefenseReaction) { NextDecision = Now; return true; }
	UpdateLocomotion();
	if (Move != 0 && DeltaSeconds > 0.f && !Boss->LocomotionMontage.IsValid() && !DuelRules::AnimLoco(*Boss.Get()))
	{
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Toward);
		const FVector Direction = Move == 1 ? Toward : Move == 2 ? -Toward : Move == 3 ? -Side : Side;
		MoveFighter(*Boss.Get(), Direction, 260.f * DeltaSeconds);
	}
	return false;
}
