#include "BossDuel.h"

#include "Algo/Sort.h"
#include "Animation/AnimMontage.h"
#include "AnimNotifyState_AttackTrace.h"
#include "BossLockstepComponent.h"
#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"

namespace
{
constexpr int32 ScenarioCount = 24;
constexpr float RoundSeconds = 22.f;
// Index = Python OPENING_ACTIONS number. Names resolve to /Game/CombatSandbox/AM_Boss_<name>.
const TCHAR* OpeningAttacks[23] = {
	nullptr, nullptr, nullptr, nullptr, nullptr,
	TEXT("Attack01_1_ALL"), TEXT("Attack02_1_ALL"), TEXT("Attack03_1_ALL"),
	TEXT("Attack04"), TEXT("Attack05"), TEXT("Attack06"), TEXT("Attack07"),
	TEXT("SPAttack01"), TEXT("SPAttack02"), TEXT("SPAttack03"),
	TEXT("SPAttack04"), TEXT("SPAttack05"), TEXT("SPAttack06"),
	TEXT("Dodge_Attack_B"), TEXT("Dodge_Attack_F"),
	TEXT("Attack01_4_ALL"), TEXT("Attack02_6_ALL"), TEXT("Attack03_5_ALL")
};

UAnimInstance* Animation(ACombatCharacter& Character)
{
	return Character.GetMesh()->GetAnimInstance();
}

int32 SectorOf(const ACombatCharacter& Origin, const ACombatCharacter& Other)
{
	const FVector Relative = Origin.GetActorTransform().InverseTransformPositionNoScale(Other.GetActorLocation());
	const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(Relative.Y, Relative.X));
	if (FMath::Abs(Yaw) <= 45.f) return 0;
	if (FMath::Abs(Yaw) >= 135.f) return 3;
	return Yaw < 0.f ? 1 : 2;
}

float UpcomingHit(const UAnimMontage* Montage, float Position, int32* HitOrdinal = nullptr, float* HitEnd = nullptr)
{
	if (Montage)
	{
		int32 Ordinal = 0;
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
		{
			if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
			if (Event.GetTriggerTime() + Event.GetDuration() >= Position)
			{
				// Ordinal is how many hits of this montage the boss has already seen: the combo step.
				if (HitOrdinal) *HitOrdinal = Ordinal;
				if (HitEnd) *HitEnd = Event.GetTriggerTime() + Event.GetDuration();
				return Event.GetTriggerTime();
			}
			++Ordinal;
		}
	}
	return 0.f;
}

int32 AttackClass(const UAnimMontage* Montage)
{
	// Defense state: how many hit windows the attack has. 0 single hit, 1 two or three hits, 2 four or more.
	int32 Hits = 0;
	if (Montage)
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
			if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) ++Hits;
	return Hits <= 1 ? 0 : Hits <= 3 ? 1 : 2;
}

void MoveFighter(ACombatCharacter& Character, FVector Direction, float Distance)
{
	// Sweep against the level and opponent while root-motion montages remain in charge of attacks.
	FVector Next = Character.GetActorLocation() + Direction * Distance;
	Next.X = FMath::Clamp(Next.X, -1050., 1050.);
	Next.Y = FMath::Clamp(Next.Y, -850., 850.);
	Character.SetActorLocation(Next, true);
}
}

ABossDuel::ABossDuel()
{
	PrimaryActorTick.bCanEverTick = true;
}

void ABossDuel::BeginPlay()
{
	Super::BeginPlay();
	// Opened normally (editor Play): stay inert, the playable duel (ADuelGameMode) owns the level. The training
	// harness always passes -BossLockstepPort (or -RuleBoss).
	{
		int32 HarnessPort = 0;
		if (!FParse::Value(FCommandLine::Get(), TEXT("BossLockstepPort="), HarnessPort) && !FParse::Param(FCommandLine::Get(), TEXT("RuleBoss")))
		{
			SetActorTickEnabled(false);
			return;
		}
	}
	bDefenseStudy =FParse::Value(FCommandLine::Get(), TEXT("DefenseStudyEval="), StudyEvaluationRounds)
		&& FParse::Value(FCommandLine::Get(), TEXT("DefenseStudyTrain="), StudyTrainingRounds)
		&& StudyEvaluationRounds > 0 && StudyTrainingRounds > 0;
	// -SplitEval=N -SplitTrain=M: opening-table runs. Rounds [0,N) and the last N rounds replay the same
	// withheld scenarios (seeds 40000+); the M training rounds in between use fresh seeds (90000+) with
	// varied opponent speed, delay and attack rate, so evaluation scenarios are never trained on.
	if (!bDefenseStudy)
		bSplitScenarios = FParse::Value(FCommandLine::Get(), TEXT("SplitEval="), StudyEvaluationRounds)
			&& FParse::Value(FCommandLine::Get(), TEXT("SplitTrain="), StudyTrainingRounds)
			&& StudyEvaluationRounds > 0 && StudyTrainingRounds > 0;
	// Split runs face the same three opponent styles (single strikes, mixed combos, chasing combos) as the
	// defense study: the plain rule opponent was too weak, so a random opening table already won 85% of duels.
	if (bSplitScenarios) bDefenseStudy = true;
	// -DefenseStateV2: defense row becomes {distance, combo step, time-to-hit bucket, low posture}.
	// -DefenseReaction=<seconds>: the boss may only react this long after a threat first becomes visible.
	// -MidEvalEvery=K -MidEvalRounds=M: periodic greedy evaluations on the withheld scenarios while training.
	FParse::Value(FCommandLine::Get(), TEXT("MidEvalEvery="), MidEvalEvery);
	FParse::Value(FCommandLine::Get(), TEXT("MidEvalRounds="), MidEvalRounds);
	bOpponentArchetypes = FParse::Param(FCommandLine::Get(), TEXT("OpponentArchetypes"));
	bOpponentParry = FParse::Param(FCommandLine::Get(), TEXT("OpponentParry"));
	bParryCut = FParse::Param(FCommandLine::Get(), TEXT("ParryCut"));
	bDodgeCounter = FParse::Param(FCommandLine::Get(), TEXT("DodgeCounter"));
	bNoFullCombo = FParse::Param(FCommandLine::Get(), TEXT("NoFullCombo"));
	bArmorBoth = FParse::Param(FCommandLine::Get(), TEXT("ArmorBoth"));
	bOpeningTiming = FParse::Param(FCommandLine::Get(), TEXT("OpeningTiming"));
	bChainDecisions = FParse::Param(FCommandLine::Get(), TEXT("ChainDecisions"));
	bOpponentFirst = FParse::Param(FCommandLine::Get(), TEXT("OpponentFirst"));
	bOpponentCue = FParse::Param(FCommandLine::Get(), TEXT("OpponentCue"));
	bOpponentHabit = FParse::Param(FCommandLine::Get(), TEXT("OpponentHabit"));
	bMixDecisions = FParse::Param(FCommandLine::Get(), TEXT("MixDecisions"));
	bParryReader = FParse::Param(FCommandLine::Get(), TEXT("ParryReader"));
	bMixPunish = FParse::Param(FCommandLine::Get(), TEXT("MixPunish"));
	FParse::Value(FCommandLine::Get(), TEXT("PunishReaction="), PunishReaction);
	bRepeatRead = FParse::Param(FCommandLine::Get(), TEXT("RepeatRead"));
	FParse::Value(FCommandLine::Get(), TEXT("RepeatScale="), RepeatScale);
	FParse::Value(FCommandLine::Get(), TEXT("ComboTotalCap="), ComboTotalCap);
	FParse::Value(FCommandLine::Get(), TEXT("GuardBreak="), GuardBreak);
	FParse::Value(FCommandLine::Get(), TEXT("DodgePunish="), DodgePunish);
		FParse::Value(FCommandLine::Get(), TEXT("OppPower="), OppPower);
		bTypedCounter = FParse::Param(FCommandLine::Get(), TEXT("TypedCounter"));
		bGameCounter = FParse::Param(FCommandLine::Get(), TEXT("GameCounter"));
		bGameTempo = FParse::Param(FCommandLine::Get(), TEXT("GameTempo"));
		bGameReader = FParse::Param(FCommandLine::Get(), TEXT("GameReader"));
		bGameDefense = FParse::Param(FCommandLine::Get(), TEXT("GameDefense"));
		bGameParry = FParse::Param(FCommandLine::Get(), TEXT("GameParry"));
		if (bGameParry) bParryCut = false;
		bGameRange = FParse::Param(FCommandLine::Get(), TEXT("GameRange"));
		bGameReach = FParse::Param(FCommandLine::Get(), TEXT("GameReach"));
		bGameStats = FParse::Param(FCommandLine::Get(), TEXT("GameStats"));
		FParse::Value(FCommandLine::Get(), TEXT("MixCap="), MixCap);
		FParse::Value(FCommandLine::Get(), TEXT("MixMinShare="), MixMinShare);
	bHardOpponents = FParse::Param(FCommandLine::Get(), TEXT("HardOpponents"));
	bLiveAdapt = FParse::Param(FCommandLine::Get(), TEXT("LiveAdapt"));
	FParse::Value(FCommandLine::Get(), TEXT("AdaptRate="), AdaptRate);
	FParse::Value(FCommandLine::Get(), TEXT("AdaptDecay="), AdaptDecay);
	FParse::Value(FCommandLine::Get(), TEXT("MixTarget="), MixTargetBase);
	FParse::Value(FCommandLine::Get(), TEXT("RepeatPenalty="), RepeatPenalty);
	FParse::Value(FCommandLine::Get(), TEXT("RepeatDecay="), RepeatDecay);
	FParse::Value(FCommandLine::Get(), TEXT("MaxRepeat="), MaxRepeat);
	bRuleBoss = FParse::Param(FCommandLine::Get(), TEXT("RuleBoss"));
	FParse::Value(FCommandLine::Get(), TEXT("RuleGuard="), RuleGuard);
	FParse::Value(FCommandLine::Get(), TEXT("RuleDodge="), RuleDodge);
	FParse::Value(FCommandLine::Get(), TEXT("RuleStyle="), RuleStyle);
	bRuleOpponent = FParse::Param(FCommandLine::Get(), TEXT("RuleOpponent"));
		{
			FString BossOpeningPath, BossDefensePath;
			if (FParse::Value(FCommandLine::Get(), TEXT("BossOpeningTable="), BossOpeningPath)
				&& FParse::Value(FCommandLine::Get(), TEXT("BossDefenseTable="), BossDefensePath))
			{
				TArray<uint8> OpeningBytes, DefenseBytes;
				if (FFileHelper::LoadFileToArray(OpeningBytes, *BossOpeningPath) && FFileHelper::LoadFileToArray(DefenseBytes, *BossDefensePath)
					&& OpeningBytes.Num() == 4 * 4 * 10 * 48 * 23 * 4 && DefenseBytes.Num() == 4 * 9 * 3 * 9 * 5 * 4)
				{
					BossOpening.SetNumUninitialized(OpeningBytes.Num() / 4);
					FMemory::Memcpy(BossOpening.GetData(), OpeningBytes.GetData(), OpeningBytes.Num());
					BossDefense.SetNumUninitialized(DefenseBytes.Num() / 4);
					FMemory::Memcpy(BossDefense.GetData(), DefenseBytes.GetData(), DefenseBytes.Num());
					bTableBoss = true;
					FParse::Value(FCommandLine::Get(), TEXT("TableDelta="), TableDelta);
					BossTieRandom.Initialize(4242);
					UE_LOG(LogTemp, Display, TEXT("TableBoss loaded: %s | %s (delta %.2f)"), *BossOpeningPath, *BossDefensePath, TableDelta);
				}
				else UE_LOG(LogTemp, Error, TEXT("TableBoss tables could not be loaded: %s | %s"), *BossOpeningPath, *BossDefensePath);
			}
		}
	{
		// Opponent tables: -OppOpeningTable/-OppDefenseTable (one pair) or -OppPoolDir=<dir> -OppPool=a,b,c (files
		// <dir>/<name>_opening.bin and _defense.bin). With a pool, each round draws one pair at random.
		TArray<TPair<FString, FString>> Pairs;
		FString OpeningPath, DefensePath, PoolDir, PoolNames;
		if (FParse::Value(FCommandLine::Get(), TEXT("OppPoolDir="), PoolDir) && FParse::Value(FCommandLine::Get(), TEXT("OppPool="), PoolNames, false))
		{
			TArray<FString> Names;
			PoolNames.ParseIntoArray(Names, TEXT(","));
			for (const FString& Name : Names)
				Pairs.Emplace(FPaths::Combine(PoolDir, Name + TEXT("_opening.bin")), FPaths::Combine(PoolDir, Name + TEXT("_defense.bin")));
		}
		else if (FParse::Value(FCommandLine::Get(), TEXT("OppOpeningTable="), OpeningPath)
			&& FParse::Value(FCommandLine::Get(), TEXT("OppDefenseTable="), DefensePath))
			Pairs.Emplace(OpeningPath, DefensePath);
		bool bAllLoaded = Pairs.Num() > 0;
		for (const TPair<FString, FString>& Pair : Pairs)
		{
			TArray<uint8> OpeningBytes, DefenseBytes;
			if (!FFileHelper::LoadFileToArray(OpeningBytes, *Pair.Key) || !FFileHelper::LoadFileToArray(DefenseBytes, *Pair.Value)
				|| (OpeningBytes.Num() != 4 * 4 * 10 * 2 * 23 * 4 && OpeningBytes.Num() != 4 * 4 * 10 * 6 * 23 * 4 && OpeningBytes.Num() != 4 * 4 * 10 * 48 * 23 * 4) || DefenseBytes.Num() != 4 * 9 * 3 * 9 * 5 * 4)
			{
				UE_LOG(LogTemp, Error, TEXT("TableOpponent tables could not be loaded: %s | %s"), *Pair.Key, *Pair.Value);
				bAllLoaded = false;
				break;
			}
			OppOpeningLows = OpeningBytes.Num() == 4 * 4 * 10 * 48 * 23 * 4 ? 48 : OpeningBytes.Num() == 4 * 4 * 10 * 6 * 23 * 4 ? 6 : 2;
			TArray<float>& Opening = OppOpeningPool.AddDefaulted_GetRef();
			Opening.SetNumUninitialized(OpeningBytes.Num() / 4);
			FMemory::Memcpy(Opening.GetData(), OpeningBytes.GetData(), OpeningBytes.Num());
			TArray<float>& Defense = OppDefensePool.AddDefaulted_GetRef();
			Defense.SetNumUninitialized(DefenseBytes.Num() / 4);
			FMemory::Memcpy(Defense.GetData(), DefenseBytes.GetData(), DefenseBytes.Num());
			UE_LOG(LogTemp, Display, TEXT("TableOpponent loaded: %s | %s"), *Pair.Key, *Pair.Value);
		}
		if (bAllLoaded)
		{
			OppOpening = OppOpeningPool[0];
			OppDefense = OppDefensePool[0];
			bTableOpponent = true;
		}
	}
	if (bRuleBoss || bRuleOpponent)
	{
		// Reach of each opening attack: root-motion travel until its first hit window ends, plus melee radius.
		RuleReach.Init(0.f, 23);
		for (int32 i = 5; i < 23; ++i)
		{
			auto* Montage = LoadObject<UAnimMontage>(nullptr, *FString::Printf(TEXT("/Game/CombatSandbox/AM_Boss_%s"), OpeningAttacks[i]));
			if (!Montage) continue;
			float End = Montage->GetPlayLength();
			for (const FAnimNotifyEvent& Event : Montage->Notifies)
				if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
				{
					End = FMath::Min(End, Event.GetTriggerTime() + Event.GetDuration());
					break;
				}
			float First = TNumericLimits<float>::Max();
			for (const FAnimNotifyEvent& Event : Montage->Notifies)
				if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
					First = FMath::Min(First, Event.GetTriggerTime() + Event.GetDuration());
			if (First < TNumericLimits<float>::Max()) End = First;
			const FVector Travel = Montage->ExtractRootMotionFromTrackRange(0.f, End).GetTranslation();
			RuleReach[i] = FVector(Travel.X, Travel.Y, 0.f).Size() + 110.f;
			UE_LOG(LogTemp, Display, TEXT("RuleBoss reach %d %s = %.1f"), i, OpeningAttacks[i], RuleReach[i]);
		}
		// The full-combo montages yield no root-motion travel when sampled this way, but they open with the same
		// first strike as the matching single-hit montage (20..22 <-> 5..7), so they share its reach.
		for (int32 i = 20; i <= 22; ++i)
			RuleReach[i] = FMath::Max(RuleReach[i], RuleReach[i - 15]);
	}
	bDefenseV2 = FParse::Param(FCommandLine::Get(), TEXT("DefenseStateV2"));
	FParse::Value(FCommandLine::Get(), TEXT("DefenseReaction="), DefenseReaction);
	Link = NewObject<UBossLockstepComponent>(this);
	Link->RegisterComponent();
	Link->OnAction.AddDynamic(this, &ABossDuel::ApplyAction);
	Link->OnFailure.AddDynamic(this, &ABossDuel::Stop);
	ResetRound();
}

void ABossDuel::ResetRound()
{
	if (Boss) Boss->Destroy();
	if (Opponent) Opponent->Destroy();
	++Round;
	const int32 Scenario = Round % ScenarioCount;
	int32 Seed = 1701 + Scenario;
	OpponentArchetype = 0;
	bBossWasAttacking = false;
	bCounterPending = false;
	bCounterGuard = false;
	CounterDueAt = -1.0;
	GameCounters = 0;
	CapAttacks = 0;
	CapPlayed = 0;
	PendAttack = PendMove = PendDefense = -1;
	OppDodgeAt = -1.0;
	FMemory::Memzero(RecentUse);
	LastAttackAction = -1;
	LastAttackRun = 0;
	OpponentParryPressAt = -1.f;
	OpponentDecidedOrdinal = -1;
	OpponentParryAttempts = 0;
	OpponentParryHits = 0;
	OpponentDodges = 0;
	OpponentCue = 0;
	ReaderCheckAt = -1.0;
	ReaderRecoverUntil = 0.0;
	ReaderHoldUntil = -1.0;
	bReaderCounter = false;
	ReaderBossSeenAt = 0.0;
	ReaderWhiffs = 0;
	FMemory::Memzero(OppReaction, sizeof(OppReaction));
	LastDefense = 0;
	OppLastDefense = 0;
	LastGroup[0] = LastGroup[1] = 0;
	FlankPending = 0.f;
	FlankUntil = 0.0;
	if (bDefenseStudy || bSplitScenarios)
	{
		// Use the exact same withheld scenarios before and after learning. The layout mirrors
		// train_unreal_duel.py: E baseline rounds, then blocks of K training rounds each followed by
		// M mid-evaluation rounds (E for the last block). K == 0 means a single block of all training.
		const int32 E = StudyEvaluationRounds;
		const int32 K = MidEvalEvery > 0 ? MidEvalEvery : StudyTrainingRounds;
		const int32 Blocks = FMath::Max(1, StudyTrainingRounds / K);
		bool bTraining = false;
		bTrainingRound = false;
		int32 Index = Round;
		if (Round >= E)
		{
			int32 Remaining = Round - E;
			int32 TrainDone = 0;
			Index = Remaining; // past the schedule: fall back to withheld scenarios
			for (int32 Block = 0; Block < Blocks; ++Block)
			{
				if (Remaining < K) { bTraining = true; Index = TrainDone + Remaining; break; }
				Remaining -= K;
				TrainDone += K;
				const int32 EvalLength = Block == Blocks - 1 ? E : FMath::Min(E, FMath::Max(1, MidEvalRounds));
				if (Remaining < EvalLength) { Index = Remaining; break; }
				Remaining -= EvalLength;
				Index = Remaining;
			}
		}
		// -ScenarioStride=N -ScenarioOffset=k: with N parallel instances, instance k plays scenarios k, k+N, k+2N, ...
		int32 Stride = 1, Offset = 0;
		FParse::Value(FCommandLine::Get(), TEXT("ScenarioStride="), Stride);
		FParse::Value(FCommandLine::Get(), TEXT("ScenarioOffset="), Offset);
		Index = Index * FMath::Max(1, Stride) + Offset;
		bTrainingRound = bTraining;
		Seed = (bTraining ? 90000 : 40000) + Index;
		if (bDefenseStudy) StudyStyle = Index % 3;
		if (bOpponentArchetypes) OpponentArchetype = (Index / 3) % (bParryReader ? 5 : 4);
	}
	OpponentRandom.Initialize(Seed + 17);
	RuleRandom.Initialize(Seed + 31);
	OppTieRandom.Initialize(Seed + 47);
	MixRandom.Initialize(Seed + 61);
	Mix = 0;
	MixPhase = 3;
	bMixRequest = false;
	bMixPunishPending = false;
	bOppWasDefending = false;
	OppPressAt = -1.0;
	MixHoldStart = -1.0;
	FParse::Value(FCommandLine::Get(), TEXT("OppScriptedShare="), OppScriptedShare);
	bTableRound = bTableOpponent && !(bTrainingRound && OppScriptedShare > 0.f && OppTieRandom.FRand() < OppScriptedShare);
	FParse::Value(FCommandLine::Get(), TEXT("OppEpsilon="), OppEpsilon);
	RuleLastUsed.Reset();
	RuleLastAttack = -1;
	RuleLastAttackTime = -100.0;
	for (double& Used : OpponentUsedAt) Used = -100.0;
	FRandomStream ScenarioRandom(Seed);
	float StartDistance = bDefenseStudy ? ScenarioRandom.FRandRange(100.f, 640.f) : ScenarioRandom.FRandRange(145.f, 515.f);
	// -OpponentFirst: start inside the opponent's attack range so it strikes at once; the boss answers after a delay.
	if (bOpponentFirst) StartDistance = FMath::Lerp(110.f, 145.f, FMath::Frac(StartDistance / 37.f));
	const float Lateral = bDefenseStudy ? ScenarioRandom.FRandRange(-105.f, 105.f) : 0.f;
	if (bDefenseStudy || bSplitScenarios)
	{
		StudyChaseSpeed = ScenarioRandom.FRandRange(185.f, 305.f);
		StudyAttackDelay = ScenarioRandom.FRandRange(0.10f, 0.62f);
		StudyRate = ScenarioRandom.FRandRange(0.82f, 1.24f);
	}
	UClass* Fighter = LoadClass<ACombatCharacter>(nullptr,
		TEXT("/Game/Variant_Combat/Blueprints/BP_CombatCharacter.BP_CombatCharacter_C"));
	if (!Fighter) { Stop(0); return; }
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Boss = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, FVector(-StartDistance/2.f, 0, 94), FRotator::ZeroRotator, Spawn);
	Opponent = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, FVector(StartDistance/2.f, Lateral, 94), FRotator(0,180,0), Spawn);
	if (!Boss || !Opponent || !Animation(*Boss) || !Animation(*Opponent)) { Stop(0); return; }
	// -DuelHP=<x>: both fighters start with x HP instead of the blueprint default (5).
	float DuelHP = 0.f;
	if (FParse::Value(FCommandLine::Get(), TEXT("DuelHP="), DuelHP) && DuelHP > 0.f)
		for (ACombatCharacter* Character : {Boss.Get(), Opponent.Get()})
			Character->SetDuelHP(DuelHP);
	// -GameStats: the playable duel's health and posture (duel.BossStats 7.5 HP / 15 posture, duel.PlayerStats 4 / 8) instead of
	// 5 / 10 for both, and rounds of up to 45 s (the game's rounds: median 24 s, 90% within 44 s; 22 s cut them short). The
	// chain plays the opponent at the game's power with it (OppPower 1 instead of 1.8, run_pk 'gamestats'). With 5 HP each and
	// the opponent at 1.8 the parry reader beat pk48 in 47 of 57 rounds; in the game the boss wins 27-32 of 32.
	if (bGameStats)
	{
		Boss->SetDuelHP(7.5f);
		Boss->MaxPosture = Boss->Posture = 15.f;
		Opponent->SetDuelHP(4.f);
		Opponent->MaxPosture = Opponent->Posture = 8.f;
	}
	if (bGameParry) Boss->bParryKeepsAttack = Opponent->bParryKeepsAttack = true;
	Boss->OnParrySucceeded.AddDynamic(this, &ABossDuel::CountBossParry);
	Opponent->OnParrySucceeded.AddDynamic(this, &ABossDuel::CountOpponentParry);
	// -ArmorBoth: both fighters keep attacking when hit (hit reaction only when groggy), like the boss.
	Opponent->bInterruptOnHitInDuel = !(bArmorBoth || bTableRound);
	for (ACombatCharacter* Character : {Boss.Get(), Opponent.Get()})
	{
		Character->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Animation(*Character)->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
		Character->GetCharacterMovement()->bRunPhysicsWithNoController = true;
	}
	if (auto* PC = GetWorld()->GetFirstPlayerController()) PC->SetViewTarget(this);
	RoundStart = GetWorld()->GetTimeSeconds();
	NextOppDecision = RoundStart;
	OppMove = 0;
	if (OppOpeningPool.Num() > 1)
	{
		const int32 Pick = OppTieRandom.RandRange(0, OppOpeningPool.Num() - 1);
		OppOpening = OppOpeningPool[Pick];
		OppDefense = OppDefensePool[Pick];
		UE_LOG(LogTemp, Display, TEXT("OppPool round=%d pick=%d"), Round + 1, Pick);
	}
	BossCue = 0;
	OppChainEnds.Reset();
	OppChainNext = 0;
	OppThreatMontage.Reset();
	OppThreatOrdinal = -1;
	BossHpAtOppDecision = Boss->GetHealthForShowcase();
	NextDecision = bOpponentFirst ? RoundStart + 0.10 : RoundStart;
	NextOpponentAttack = bOpponentFirst ? RoundStart
		: RoundStart + (bDefenseStudy || bSplitScenarios ? StudyAttackDelay : 0.35);
	GuardUntil = -1;
	RuleAttacks = Scenario % 3;
	Move = 0;
	OpponentAttack.Reset();
	BossAttack.Reset();
	LastGuarded.Reset();
	BossHpAtDecision = Boss->GetHealthForShowcase();
	OpponentHpAtDecision = Opponent->GetHealthForShowcase();
	BossPostureAtDecision = Boss->Posture;
	DecisionStarted = RoundStart;
	OpeningRecoveryStart = -1.f;
	OpeningRecoverySeconds = 0.f;
	ParryCount = 0;
}

void ABossDuel::PlayAttack(ACombatCharacter& Character, const TCHAR* Name, float Rate)
{
	const FString Path = FString::Printf(TEXT("/Game/CombatSandbox/AM_Boss_%s"), Name);
	auto* Montage = LoadObject<UAnimMontage>(nullptr, *Path);
	auto* Anim = Animation(Character);
	if (!Montage || Anim->Montage_Play(Montage, Rate) <= 0.f) return;
	for (int32 Section = 0; Section < Montage->GetNumSections(); ++Section)
	{
		const int32 Next = Anim->Montage_GetNextSectionID(Montage, Section);
		if (Next != INDEX_NONE && Next <= Section)
			Anim->Montage_SetNextSection(Montage->GetSectionName(Section), NAME_None, Montage);
	}
	(Character.GetUniqueID() == Boss->GetUniqueID() ? BossAttack : OpponentAttack) = Montage;
	// -SingleDamageScale=<x>: the single-hit SPAttack montages deal x times the damage and posture loss.
	{
		float SingleScale = 1.f, ComboScale = 1.f;
		FParse::Value(FCommandLine::Get(), TEXT("SingleDamageScale="), SingleScale);
		// -ComboDamageScale=<x>: montages with two or more hit windows deal x times the damage and posture loss per hit.
		FParse::Value(FCommandLine::Get(), TEXT("ComboDamageScale="), ComboScale);
		Character.bComboRamp = FParse::Param(FCommandLine::Get(), TEXT("ComboRamp"));
		Character.AttackDamageScale = Montage->GetName().Contains(TEXT("SPAttack")) ? SingleScale
			: AttackClass(Montage) >= 1 ? ComboScale : 1.f;
		// -ComboTotalCap: shrink every hit of a long montage so that the sum of its hit scales stays under the cap.
		Character.ComboCapScale = 1.f;
		if (ComboTotalCap > 0.f)
		{
			int32 Hits = 0;
			for (const FAnimNotifyEvent& Event : Montage->Notifies)
				if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) ++Hits;
			float Sum = 0.f;
			for (int32 i = 0; i < Hits; ++i) Sum += Character.bComboRamp && Hits >= 2 ? 0.6f + 0.1f * FMath::Min(i, 4) : 1.f;
			if (Sum > ComboTotalCap) Character.ComboCapScale = ComboTotalCap / Sum;
		}
		if (OppPower > 0.f && &Character == Opponent.Get() && !bTableRound) Character.AttackDamageScale *= OppPower;
		Character.GuardBreakScale = GuardBreak > 0.f && Montage->GetName().Contains(TEXT("SPAttack")) ? GuardBreak : 1.f;
		// -RepeatRead: the same attack group twice in a row is read and deals less.
		int32 Group = 0;
		for (int32 i = 5; i < 23; ++i)
			if (OpeningAttacks[i] && Montage->GetName() == FString::Printf(TEXT("AM_Boss_%s"), OpeningAttacks[i]))
				Group = i <= 7 ? 1 : i <= 11 ? 2 : i <= 17 ? 3 : i <= 19 ? 4 : i - 15;
		if (&Character == Boss.Get())
		{
			// -MixDecisions: the first blow's hold point (0.2 s before the hit window) and the attack group of the row.
			BossGroup = Group;
			Mix = 0;
			MixPhase = 3;
			bMixPunishPending = false;
			MixHoldStart = -1.0;
			float FirstEnd = 0.f;
			MixHit = UpcomingHit(Montage, 0.f, nullptr, &FirstEnd);
			MixHoldAt = MixHit > 0.f ? MixHit - 0.2f : -1.f;
			bMixCombo = false;
			MixFloor = 0.05f;
			// Like play: dodge attacks never mix; special attacks mix by charging longer in their still charging pose.
			bMixSP = Montage->GetName().Contains(TEXT("SPAttack"));
			bMixDodge = Montage->GetName().Contains(TEXT("Dodge_Attack"));
			const float SecondHit = MixHit > 0.f ? UpcomingHit(Montage, FirstEnd + 0.001f) : 0.f;
			if (MixHoldAt < 0.2f && SecondHit > FirstEnd)
			{
				// Quick first blow of a combo: the mix-up acts on the second blow.
				bMixCombo = true;
				MixHit = SecondHit;
				MixFloor = FirstEnd + 0.05f;
				MixHoldAt = FMath::Max(SecondHit - 0.2f, FirstEnd);
			}
		}
		if (bRepeatRead && Group != 0)
		{
			const int32 Side = &Character == Boss.Get() ? 0 : 1;
			if (LastGroup[Side] == Group) Character.AttackDamageScale *= RepeatScale;
			LastGroup[Side] = Group;
		}
	}
	if (bChainDecisions && bTableRound && &Character == Opponent.Get())
	{
		OppChainEnds.Reset();
		OppChainNext = 0;
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
			if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
				OppChainEnds.Add(Event.GetTriggerTime() + Event.GetDuration());
		OppChainEnds.Sort();
	}
	if (bChainDecisions && &Character == Boss.Get())
	{
		// Ends of every hit window, in time order; the last one is not a decision point (nothing left to chain).
		ChainEnds.Reset();
		ChainNext = 0;
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
			if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
				ChainEnds.Add(Event.GetTriggerTime() + Event.GetDuration());
		ChainEnds.Sort();
	}
	if (bOpeningTiming && &Character == Boss.Get())
	{
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
		{
			if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
				OpeningRecoveryStart = FMath::Max(OpeningRecoveryStart, Event.GetTriggerTime() + Event.GetDuration());
		}
	}
}

void ABossDuel::StepTableOpponent(float DeltaSeconds, float Distance, double Now)
{
	// The opponent plays like the boss does: decisions every 0.28 s, defense when a hit is coming, chain
	// decisions after each hit window. Greedy over the loaded tables, from the opponent's point of view.
	auto* OppAnim = Animation(*Opponent);
	auto* BossAnim = Animation(*Boss);
	const FVector Toward = (Boss->GetActorLocation() - Opponent->GetActorLocation()).GetSafeNormal2D();
	if (!Toward.IsNearlyZero()) Opponent->SetActorRotation(Toward.Rotation());
	if (GuardUntil >= 0 && Now >= GuardUntil)
	{
		Opponent->ReleaseDefense();
		GuardUntil = -1;
	}
	if (Opponent->bGroggy) return;
	const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
	const int32 Low = int32(Opponent->Posture <= 2.f) + (bRepeatRead && OppOpeningLows == 48 ? 6 * LastGroup[1] : 0);
	const auto OpeningBest = [this](int32 B, int32 S, int32 P, int32 L, const TArray<bool>& Mask)
	{
		const int32 Base = ((((B * 4 + S) * 10 + P) * OppOpeningLows + L) * 23);
		// Greedy with random tie-breaking, like choose_opening_action in Python (unvisited rows are all zero).
		float BestValue = -FLT_MAX;
		for (int32 A = 0; A < 23; ++A)
			if (Mask[A]) BestValue = FMath::Max(BestValue, OppOpening[Base + A]);
		TArray<int32, TInlineAllocator<23>> Ties;
		for (int32 A = 0; A < 23; ++A)
			if (Mask[A] && OppOpening[Base + A] == BestValue) Ties.Add(A);
		if (OppEpsilon > 0.f && OppTieRandom.FRand() < OppEpsilon)
		{
			// Exploration like the learner's epsilon: a random legal action instead of the greedy one.
			TArray<int32, TInlineAllocator<23>> Legal;
			for (int32 A = 0; A < 23; ++A)
				if (Mask[A]) Legal.Add(A);
			if (Legal.Num()) return Legal[OppTieRandom.RandRange(0, Legal.Num() - 1)];
		}
		return Ties.Num() ? Ties[OppTieRandom.RandRange(0, Ties.Num() - 1)] : INDEX_NONE;
	};
	const UAnimMontage* Active = OppAnim->GetCurrentActiveMontage();

	// Chain decision after a finished hit window of its own multi-hit attack.
	if (Active && Active == OpponentAttack.Get() && OppChainEnds.Num() > 1 && OppChainNext < OppChainEnds.Num() - 1
		&& OppAnim->Montage_GetPosition(Active) >= OppChainEnds[OppChainNext])
	{
		const int32 Steps = ++OppChainNext;
		const bool bLanded = Boss->GetHealthForShowcase() < BossHpAtOppDecision;
		TArray<bool> Mask;
		Mask.Init(false, 23);
		for (int32 i = 0; i < 5; ++i) Mask[i] = true;
		const int32 Action = OpeningBest(Band, FMath::Clamp(Steps - 1, 0, 3), bLanded ? 3 : 2, Low, Mask);
		BossHpAtOppDecision = Boss->GetHealthForShowcase();
		if (Action != 0)
		{
			OppAnim->Montage_Stop(0.30f, OpponentAttack.Get());
			OppChainEnds.Reset();
			OppMove = Action >= 2 ? Action : 0;
			NextOppDecision = Now + 0.28;
		}
		return;
	}
	if (Active) return; // attacking, dodging or reacting

	if (Now < NextOppDecision)
	{
		if (OppMove != 0)
		{
			const FVector Side = FVector::CrossProduct(FVector::UpVector, Toward);
			const FVector Direction = OppMove == 1 ? Toward : OppMove == 2 ? -Toward : OppMove == 3 ? -Side : Side;
			MoveFighter(*Opponent, Direction, 260.f * DeltaSeconds);
		}
		return;
	}
	Opponent->ReleaseDefense();

	// Is a boss hit about to land on us?
	const UAnimMontage* BossActive = BossAnim->GetCurrentActiveMontage();
	const bool bBossAttack = BossActive && BossActive == BossAttack.Get();
	const float BossPosition = bBossAttack ? BossAnim->Montage_GetPosition(BossActive) : 0.f;
	int32 Ordinal = 0;
	const float Hit = bBossAttack ? UpcomingHit(BossActive, BossPosition, &Ordinal) : 0.f;
	const bool bThreat = bBossAttack && Hit > 0.f && Distance < 225.f && BossPosition < Hit + 0.04f
		&& Hit - BossPosition <= 0.45f && SectorOf(*Boss, *Opponent) == 0;
	if (bThreat)
	{
		if (OppThreatMontage.Get() != BossActive || OppThreatOrdinal != Ordinal)
		{
			OppThreatMontage = const_cast<UAnimMontage*>(BossActive);
			OppThreatOrdinal = Ordinal;
			OppThreatSeenAt = Now;
		}
		if (bDefenseV2 && Now - OppThreatSeenAt < DefenseReaction) return;
		const float Remaining = Hit - BossPosition;
		const int32 Step = FMath::Clamp(Ordinal, 0, 2);
		const int32 Bucket = Remaining <= 0.12f ? 0 : Remaining <= 0.22f ? 1 : 2;
		const int32 Level = Opponent->Posture <= 2.f ? 0 : Opponent->Posture <= 6.f ? 1 : 2;
		const int32 Base = ((((Band * 9 + Step + 3 * AttackClass(BossActive)) * 3 + Bucket) * 9 + Level * 3 + OppLastDefense) * 5);
		float BestDefense = -FLT_MAX;
		for (int32 A = 0; A < 5; ++A) BestDefense = FMath::Max(BestDefense, OppDefense[Base + A]);
		TArray<int32, TInlineAllocator<5>> DefenseTies;
		for (int32 A = 0; A < 5; ++A)
			if (OppDefense[Base + A] == BestDefense) DefenseTies.Add(A);
		int32 Action = DefenseTies[OppTieRandom.RandRange(0, DefenseTies.Num() - 1)];
		if (OppEpsilon > 0.f && OppTieRandom.FRand() < OppEpsilon) Action = OppTieRandom.RandRange(0, 4);
		NextOppDecision = Now + 0.28;
		OppMove = 0;
		OpponentCue = Action == 1 ? 1 : Action >= 2 ? 2 : 3; // what the boss sees of our reaction
		++OppReaction[OpponentCue];
		OppLastDefense = Action == 1 ? 1 : Action >= 2 ? 2 : 0;
		UE_LOG(LogTemp, Display, TEXT("OppAction round=%d kind=1 action=%d"), Round + 1, Action);
		if (Action == 1) Opponent->PressDefense();
		else if (Action >= 2)
		{
			static const TCHAR* Directions[] = {TEXT("B"), TEXT("L"), TEXT("R")};
			const FString Path = FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/GhostSamurai_APose_Dodge_%s_Root"), Directions[Action - 2]);
			if (Opponent->PlayDodge(LoadObject<UAnimSequenceBase>(nullptr, *Path))) PunishDodge(*Boss);
		}
		return;
	}
	OppThreatMontage.Reset();
	OppThreatOrdinal = -1;

	// Opening decision: row {band, cue of the boss's last reaction, phase, low}.
	const int32 Phase = bBossAttack ? (BossPosition < Hit ? 5 : BossPosition < Hit + 0.10f ? 6 : 7)
		: Boss->bGroggy ? 9 : GuardUntil >= 0 ? 4 : Distance > 150.f ? 1 : 0;
	TArray<bool> Mask;
	Mask.Init(true, 23);
	for (int32 i = 5; i < 23; ++i) Mask[i] = OpeningAttacks[i] != nullptr;
	const int32 Action = OpeningBest(Band, FMath::Clamp(BossCue, 0, 3), Phase, Low, Mask);
	BossHpAtOppDecision = Boss->GetHealthForShowcase();
	NextOppDecision = Now + 0.28;
	OppMove = 0;
	UE_LOG(LogTemp, Display, TEXT("OppAction round=%d kind=0 action=%d"), Round + 1, Action);
	if (Action < 5) OppMove = Action;
	else if (OpeningAttacks[Action]) PlayAttack(*Opponent, OpeningAttacks[Action]);
}

void ABossDuel::StepOpponent(float DeltaSeconds, float Distance, double Now)
{
	if (bTableRound)
	{
		StepTableOpponent(DeltaSeconds, Distance, Now);
		return;
	}
	// Counter-attackers punish the moment the boss finishes (or whiffs) an attack in range.
	const auto* BossMontage = Animation(*Boss)->GetCurrentActiveMontage();
	const bool bBossAttackingNow = BossMontage && BossMontage == BossAttack.Get();
	const bool bGameCounterType = bGameCounter && bOpponentArchetypes && OpponentArchetype == 3;
	if (bBossWasAttacking && !bBossAttackingNow && OpponentArchetype != 0 && Distance < 230.f)
	{
		NextOpponentAttack = FMath::Min(NextOpponentAttack, Now + (bTypedCounter || bGameCounterType ? OpponentRandom.FRandRange(0.02f, 0.10f)
			: OpponentRandom.FRandRange(0.05f, 0.25f)));
		if (bGameCounterType) { bCounterPending = true; CounterDueAt = -1.0; }
	}
	if (!bBossWasAttacking && bBossAttackingNow) OpponentDecidedOrdinal = -1;
	bBossWasAttacking = bBossAttackingNow;
	if (bGameCounterType)
	{
		// The game's counter-puncher keeps its guard up while the attack lasts and answers the moment it ends.
		if (!bBossAttackingNow) bCounterGuard = false;
		else if (bCounterGuard)
		{
			// Mashing the guard: it comes back as soon as a hit reaction lets it.
			const UAnimMontage* Busy = Opponent->ActionMontage(Animation(*Opponent));
			if (!Opponent->IsDefending() && !Opponent->bGroggy && (bGameDefense ? FreeOpponentToDefend() : !Busy || Opponent->IsGuardMontage(Busy)))
				Opponent->PressGuardOnly();
			GuardUntil = FMath::Max(GuardUntil, Now + 0.2);
		}
		if (bCounterPending && Now >= NextOpponentAttack)
		{
			// Like the autopilot it mashes the attack for up to 0.35 s (e.g. until a hit reaction ends).
			if (CounterDueAt < 0.0) CounterDueAt = Now;
			const UAnimMontage* Busy = Opponent->ActionMontage(Animation(*Opponent));
			if (Now - CounterDueAt > 0.35 || Distance >= 230.f) { bCounterPending = false; CounterDueAt = -1.0; }
			else if (!Opponent->bGroggy && Opponent->GetHealthForShowcase() > 0.f && (!Busy || Opponent->IsGuardMontage(Busy)))
			{
				bCounterPending = false;
				CounterDueAt = -1.0;
				Opponent->ReleaseDefense();
				GuardUntil = -1;
				static const TCHAR* PlayerCombos[] = {TEXT("Attack01_4_ALL"), TEXT("Attack02_6_ALL"), TEXT("Attack03_5_ALL")};
				PlayAttack(*Opponent, PlayerCombos[OpponentRandom.RandRange(0, 2)]);
				NextOpponentAttack = Now + StudyAttackDelay + 0.35;
				++GameCounters;
				return;
			}
		}
	}
	if (GuardUntil >= 0 && Now >= GuardUntil)
	{
		Opponent->ReleaseDefense();
		GuardUntil = -1;
	}
	const bool bReader = bParryReader && OpponentArchetype == 4;
	if (bBossAttackingNow) ReaderBossSeenAt = Now;
	if (bReader && ReaderCheckAt >= 0.0 && Now >= ReaderCheckAt)
	{
		ReaderCheckAt = -1.0;
		ReaderHoldUntil = -1.0;
		if (bGameDefense && OpponentParryHits == ReaderHitsAtPress && !Opponent->IsDefending())
		{
			// The press never came out (still in a hit reaction or an attack): no parry, no whiff.
		}
		else if (OpponentParryHits == ReaderHitsAtPress)
		{
			// The parry caught nothing (a delayed or feinted blow): the guard drops and it cannot defend for a moment.
			Opponent->ReleaseDefense();
			GuardUntil = -1;
			ReaderRecoverUntil = Now + 0.4;
			NextOpponentAttack = FMath::Max(NextOpponentAttack, ReaderRecoverUntil);
			++ReaderWhiffs;
			UE_LOG(LogTemp, Display, TEXT("ParryReader round=%d whiff=%d"), Round + 1, ReaderWhiffs);
		}
		else
		{
			NextOpponentAttack = FMath::Min(NextOpponentAttack, Now + 0.05); // parried: counter at once
			bReaderCounter = true;
		}
	}
	if (bReader && bGameDefense)
	{
		// Like the autopilot reader: the press is held for 0.45 s and its guard comes out as soon as the fighter may guard.
		if (Opponent->GetParryWindow() != 0.16f) Opponent->SetParryWindow(0.16f);
		if (OpponentParryPressAt >= 0.f && Now >= OpponentParryPressAt)
		{
			OpponentParryPressAt = -1.f;
			if (Now >= ReaderRecoverUntil)
			{
				if (Opponent->IsDefending()) Opponent->ReleaseDefense();
				ReaderHoldUntil = Now + 0.45;
				ReaderCheckAt = Now + 0.15;
				ReaderHitsAtPress = OpponentParryHits;
			}
		}
		if (Now < ReaderHoldUntil)
		{
			if (!Opponent->IsDefending() && FreeOpponentToDefend() && Opponent->PressDefense())
			{
				++OpponentParryAttempts;
				OpponentCue = 1;
				++OppReaction[1];
			}
			GuardUntil = FMath::Max(GuardUntil, ReaderHoldUntil);
			return;
		}
		UAnimMontage* ReadMontage = Animation(*Boss)->GetCurrentActiveMontage();
		if (bBossAttackingNow && ReadMontage && Distance < 300.f && OpponentParryPressAt < 0.f && ReaderCheckAt < 0.0 && Now >= ReaderRecoverUntil)
		{
			const float Position = Animation(*Boss)->Montage_GetPosition(ReadMontage);
			int32 Ordinal = 0;
			const float Hit = UpcomingHit(ReadMontage, Position, &Ordinal);
			const float Rate = Animation(*Boss)->Montage_GetPlayRate(ReadMontage);
			const float ReadTime = (Hit - Position) / FMath::Max(0.05f, (Rate > 0.5f ? Rate : 1.f) * ReadMontage->RateScale);
			if (Hit > 0.f && Hit > Position && ReadTime < 0.30f && Ordinal != OpponentDecidedOrdinal)
			{
				OpponentDecidedOrdinal = Ordinal;
				OpponentParryPressAt = Now + FMath::Max(0.f, ReadTime - 0.13f + OpponentRandom.FRandRange(-0.03f, 0.03f));
			}
		}
	}
	if (Opponent->bGroggy || Animation(*Opponent)->GetCurrentActiveMontage()) return;
	const FVector Toward = (Boss->GetActorLocation() - Opponent->GetActorLocation()).GetSafeNormal2D();
	if (!Toward.IsNearlyZero()) Opponent->SetActorRotation(Toward.Rotation());
	if (FlankPending > 0.f)
	{
		FlankUntil = Now + FlankPending;
		NextOpponentAttack = FMath::Max(NextOpponentAttack, FlankUntil);
		FlankPending = 0.f;
	}
	if (Now < FlankUntil)
	{
		// Walk around the boss at a steady distance (sliding for now; no locomotion montage yet).
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Toward);
		MoveFighter(*Opponent, Side * FlankSign, 240.f * DeltaSeconds);
		return;
	}
	auto* Attack = Animation(*Boss)->GetCurrentActiveMontage();
	if (bReader && bGameDefense) {}
	else if (bReader)
	{
		if (OpponentParryPressAt >= 0.f && Now >= OpponentParryPressAt)
		{
			OpponentParryPressAt = -1.f;
			Opponent->ReleaseDefense();
			if (Now >= ReaderRecoverUntil && Opponent->PressDefense())
			{
				++OpponentParryAttempts;
				OpponentCue = 1;
				++OppReaction[1];
				GuardUntil = Now + 0.45;
				ReaderCheckAt = Now + 0.15;
				ReaderHitsAtPress = OpponentParryHits;
			}
			return;
		}
		if (bGameReader && Opponent->GetParryWindow() != 0.16f) Opponent->SetParryWindow(0.16f);
		if (bBossAttackingNow && Distance < (bGameReader ? 300.f : 260.f) && OpponentParryPressAt < 0.f && Now >= ReaderRecoverUntil)
		{
			// Commit once per blow from the wind-up: the press is timed to the clip's normal tempo.
			const float Position = Animation(*Boss)->Montage_GetPosition(Attack);
			int32 Ordinal = 0;
			const float Hit = UpcomingHit(Attack, Position, &Ordinal);
			const float Remaining = Hit - Position;
			// The game's reader reads the clip at its visible play rate (the tempo), but a held wind-up (rate <= 0.5, a delay
			// or feint hold) still reads as the normal tempo.
			const float Rate = Animation(*Boss)->Montage_GetPlayRate(Attack);
			const float ReadTime = bGameReader ? Remaining / FMath::Max(0.05f, (Rate > 0.5f ? Rate : 1.f) * Attack->RateScale) : Remaining;
			if (Hit > 0.f && Remaining > 0.f && ReadTime < 0.30f && Ordinal != OpponentDecidedOrdinal)
			{
				OpponentDecidedOrdinal = Ordinal;
				OpponentParryPressAt = Now + FMath::Max(0.f, ReadTime - (bGameReader ? 0.13f : 0.05f) + OpponentRandom.FRandRange(-0.03f, 0.03f));
			}
		}
	}
	else if (bOpponentParry)
	{
		// Real parry: decide once per boss hit, a short time before it lands, then press defense so that the
		// 0.1s parry window is centred on the hit. Skill (timing error) and the guard/parry/dodge mix depend
		// on the archetype. Archetype 0..3 = aggressor, turtle, dodger, punisher.
		static const float ParryChanceBase[4] = {0.30f, 0.60f, 0.15f, 0.35f};
			// -HardOpponents: sharply different archetypes so that no single boss move beats all of them.
			// aggressor: almost no defense (but attacks fast); turtle: guards nearly everything; dodger: dodges
			// nearly everything and counters; punisher: precise parries with some dodging.
			static const float ParryChanceHard[4] = {0.05f, 0.10f, 0.05f, 0.60f};
			static const float GuardChanceHard[4] = {0.05f, 0.85f, 0.05f, 0.00f};
			static const float DodgeChanceHard[4] = {0.00f, 0.00f, 0.90f, 0.30f};
			static const float TimingErrorHard[4] = {0.06f, 0.04f, 0.08f, 0.02f};
			const float* ParryChance = bHardOpponents ? ParryChanceHard : ParryChanceBase;
		static const float GuardChanceBase[4] = {0.30f, 0.35f, 0.15f, 0.00f};
		static const float DodgeChanceBase[4] = {0.00f, 0.00f, 0.70f, 0.00f};
		static const float DodgeChanceCounter[4] = {0.15f, 0.00f, 0.70f, 0.45f};
		const float* DodgeChance = bHardOpponents ? DodgeChanceHard : (bDodgeCounter ? DodgeChanceCounter : DodgeChanceBase);
		static const float TimingErrorBase[4] = {0.06f, 0.03f, 0.08f, 0.04f};
			const float* TimingError = bHardOpponents ? TimingErrorHard : TimingErrorBase;
			const float* GuardChance = bHardOpponents ? GuardChanceHard : GuardChanceBase;
		if (OpponentParryPressAt >= 0.f && Now >= OpponentParryPressAt)
		{
			OpponentParryPressAt = -1.f;
			Opponent->ReleaseDefense();
			if (Opponent->PressDefense())
			{
				++OpponentParryAttempts;
				OpponentCue = 1;
				++OppReaction[1];
				GuardUntil = Now + 0.45;
			}
			return;
		}
		if (bBossAttackingNow && Distance < 230.f && OpponentParryPressAt < 0.f)
		{
			const float Position = Animation(*Boss)->Montage_GetPosition(Attack);
			int32 Ordinal = 0;
			const float Hit = UpcomingHit(Attack, Position, &Ordinal);
			const float Remaining = Hit - Position;
			if (Hit > 0.f && Remaining > 0.f && Remaining < 0.30f && Ordinal != OpponentDecidedOrdinal)
			{
				OpponentDecidedOrdinal = Ordinal;
				const int32 Type = bOpponentArchetypes ? OpponentArchetype : 0;
				const float Roll = OpponentRandom.FRand();
				if (Roll < ParryChance[Type])
				{
					const float Error = OpponentRandom.FRandRange(-TimingError[Type], TimingError[Type]);
					OpponentParryPressAt = Now + FMath::Max(0.f, Remaining - 0.05f + Error);
				}
				else if (Roll < ParryChance[Type] + GuardChance[Type])
				{
					Opponent->PressGuardOnly();
					OpponentCue = 1;
					++OppReaction[1];
					GuardUntil = Now + 0.72;
					return;
				}
				else if (Roll < ParryChance[Type] + GuardChance[Type] + DodgeChance[Type])
				{
					// With -DodgeCounter the direction is random (back/left/right) and the counter follows at once.
					const float DirRoll = bDodgeCounter ? OpponentRandom.FRand() : 0.f;
					const TCHAR* Dir = DirRoll < 0.4f ? TEXT("B") : DirRoll < 0.7f ? TEXT("L") : TEXT("R");
					const FString Path = FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/GhostSamurai_APose_Dodge_%s_Root"), Dir);
					if (Opponent->PlayDodge(LoadObject<UAnimSequenceBase>(nullptr, *Path)))
					{
						++OpponentDodges;
						OpponentCue = 2;
						++OppReaction[2];
						NextOpponentAttack = bDodgeCounter ? Now : FMath::Min(NextOpponentAttack, Now + 0.55);
						// A sideways dodge is followed by circling around the boss before the counter lands.
						if (bDodgeCounter && Dir[0] != TEXT('B'))
						{
							FlankPending = 0.40f;
							FlankSign = Dir[0] == TEXT('L') ? -1.f : 1.f;
						}
						return;
					}
				}
				else
				{
					OpponentCue = 3; // took the boss attack without any reaction
					++OppReaction[3];
				}
			}
		}
	}
	if (!bOpponentParry && !bReader && Attack && Attack == BossAttack.Get() && Attack != LastGuarded.Get() && Distance < 210.f)
	{
		LastGuarded = Attack;
		// Per-archetype answer to an incoming boss attack. Archetype 0 without the option keeps the
		// original behaviour: always guard.
		float GuardChance = 1.f, DodgeChance = 0.f;
		if (bOpponentArchetypes)
		{
			static const float Guards[4] = {0.6f, 0.95f, 0.3f, 0.f};
			static const float Dodges[4] = {0.f, 0.f, 0.7f, 0.f};
			GuardChance = Guards[OpponentArchetype];
			DodgeChance = Dodges[OpponentArchetype];
			if (bGameCounterType) { GuardChance = 0.9f; DodgeChance = 0.05f; }
		}
		const float Roll = OpponentRandom.FRand();
		if (Roll < DodgeChance)
		{
			const FString Path = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/GhostSamurai_APose_Dodge_B_Root");
			if (Opponent->PlayDodge(LoadObject<UAnimSequenceBase>(nullptr, *Path)))
			{
				PunishDodge(*Boss);
				NextOpponentAttack = FMath::Min(NextOpponentAttack, Now + (bTypedCounter ? 0.25 : 0.55));
				return;
			}
		}
		else if (Roll < DodgeChance + GuardChance)
		{
			Opponent->PressGuardOnly();
			GuardUntil = Now + 0.72;
			bCounterGuard = bGameCounterType;
			return;
		}
	}
	if (!Attack || Attack != BossAttack.Get()) LastGuarded.Reset();
	const float Range = bDefenseStudy && StudyStyle == 2 ? 177.f : 150.f;
	if (Distance > Range)
	{
		MoveFighter(*Opponent, Toward, (bDefenseStudy || bSplitScenarios ? StudyChaseSpeed : 220.f) * DeltaSeconds);
	}
	else if (Now >= NextOpponentAttack && (!bReader || bReaderCounter || Now - ReaderBossSeenAt > 1.5)
		&& (!bGameCounterType || Now - ReaderBossSeenAt > 2.0))
	{
		bReaderCounter = false;
		static const TCHAR* RuleMoves[] = {TEXT("Attack04"), TEXT("Attack05"), TEXT("Attack06")};
		if (bDefenseStudy)
		{
			if (bRuleOpponent)
			{
				// Rule-boss-like opponent: same reach logic as the combo rusher (full combos preferred, cooldown
				// 2.5 s), played to the end. Its guard/parry/dodge reactions stay the scripted archetype mix.
				TArray<int32> Usable, Combos;
				for (int32 i = 5; i < 23; ++i)
				{
					if (RuleReach[i] <= 0.f || Distance > RuleReach[i] || Now - OpponentUsedAt[i] < 2.5) continue;
					Usable.Add(i);
					if (i >= 20) Combos.Add(i);
				}
				const TArray<int32>& Pool = Combos.Num() ? Combos : Usable;
				if (Pool.Num())
				{
					const int32 Pick = Pool[OpponentRandom.RandRange(0, Pool.Num() - 1)];
					OpponentUsedAt[Pick] = Now;
					PlayAttack(*Opponent, OpeningAttacks[Pick], StudyRate);
				}
				NextOpponentAttack = Now + StudyAttackDelay + 0.35;
				return;
			}
			static const TCHAR* StudyMoves[][3] = {
				{TEXT("Attack07"), TEXT("Attack01_1_ALL"), TEXT("Attack03_1_ALL")},
				{TEXT("Attack01_4_ALL"), TEXT("Attack02_6_ALL"), TEXT("Attack02_1_ALL")},
				{TEXT("Attack03_5_ALL"), TEXT("Attack02_6_ALL"), TEXT("Attack04")}
			};
			const int32 Sequence = RuleAttacks++ % 3;
			const float Rate = StudyRate * (Sequence == 1 ? 0.86f : 1.04f);
			PlayAttack(*Opponent, StudyMoves[StudyStyle][Sequence], Rate);
			// The hard aggressor (archetype 0) attacks about twice as often.
			NextOpponentAttack = Now + ((bHardOpponents || bTypedCounter) && bOpponentArchetypes && OpponentArchetype == 0
				? 0.5 * (StudyAttackDelay + 0.35) : StudyAttackDelay + 0.35);
		}
		else
		{
			PlayAttack(*Opponent, RuleMoves[RuleAttacks++ % 3], bSplitScenarios ? StudyRate : 1.f);
			NextOpponentAttack = Now + (bSplitScenarios ? 0.55 + StudyAttackDelay : 0.85);
		}
	}
}

void ABossDuel::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Boss || !Opponent || bWaiting || bRoundEnded) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (Boss->GetHealthForShowcase() <= 0 || Opponent->GetHealthForShowcase() <= 0 || Now - RoundStart >= (bGameStats ? 45.f : RoundSeconds))
	{
		FinishRound();
		return;
	}
	if (bLiveAdapt)
	{
		// As the game: an attack is judged when its montage is over (recovery included), a defense 0.9 s on.
		if (PendAttack >= 0)
		{
			const UAnimInstance* BossAnim = Animation(*Boss);
			if (!PendMontage.IsValid() || !BossAnim || !BossAnim->Montage_IsPlaying(PendMontage.Get()) || Now - PendAt > 6.0) ResolveAdaptAttack();
		}
		if (PendDefense >= 0 && Now - PendDefenseAt > 0.9) ResolveAdaptDefense();
	}
	const FVector Delta = Opponent->GetActorLocation() - Boss->GetActorLocation();
	const float Distance = Delta.Size2D();
	const FVector Toward = Delta.GetSafeNormal2D();
	if (bOpeningTiming && OpeningRecoveryStart >= 0.f)
	{
		const auto* BossAnim = Animation(*Boss);
		const auto* ActiveAttack = BossAnim->GetCurrentActiveMontage();
		if (ActiveAttack && ActiveAttack == BossAttack.Get()
			&& BossAnim->Montage_GetPosition(ActiveAttack) >= OpeningRecoveryStart)
			OpeningRecoverySeconds += DeltaSeconds;
	}
	UpdateMix(Now);
	if (bGameTempo) ApplyGameTempo(Now, DeltaSeconds);
	if (bGameReach) ApplyGameReach(DeltaSeconds, Distance, Toward);
	StepOpponent(DeltaSeconds, Distance, Now);
	if (bChainDecisions && !Boss->bGroggy && ChainEnds.Num() > 1 && ChainNext < ChainEnds.Num() - 1)
	{
		const auto* BossAnim = Animation(*Boss);
		const auto* Playing = BossAnim->GetCurrentActiveMontage();
		if (Playing && Playing == BossAttack.Get() && BossAnim->Montage_GetPosition(Playing) >= ChainEnds[ChainNext])
		{
			const int32 StepsDone = ++ChainNext;
			const bool bLanded = Opponent->GetHealthForShowcase() < OpponentHpAtDecision;
			RequestChainDecision(Distance, StepsDone, bLanded);
			return;
		}
	}
	if (Boss->bGroggy || Animation(*Boss)->GetCurrentActiveMontage()) return;
	if (!Toward.IsNearlyZero()) Boss->SetActorRotation(Toward.Rotation());
	if (Now < NextDecision)
	{
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Toward);
		if (Move != 0)
		{
			const FVector Direction = Move == 1 ? Toward : Move == 2 ? -Toward : Move == 3 ? -Side : Side;
			MoveFighter(*Boss, Direction, 260.f * DeltaSeconds);
		}
		return;
	}
	Boss->ReleaseDefense();
	const auto* OpponentAnim = Animation(*Opponent);
	const auto* Active = OpponentAnim->GetCurrentActiveMontage();
	const bool bPlayerAttack = Active && Active == OpponentAttack.Get();
	const float Position = bPlayerAttack ? OpponentAnim->Montage_GetPosition(Active) : 0.f;
	int32 HitOrdinal = 0;
	const float Hit = bPlayerAttack ? UpcomingHit(Active, bDefenseStudy ? Position : 0.f, &HitOrdinal) : 0.f;
	const bool bThreat = bPlayerAttack && Hit > 0.f && Distance < (bDefenseStudy ? 225.f : 195.f)
		&& Position < Hit + 0.04f && (!bDefenseStudy || Hit - Position <= 0.45f)
		&& SectorOf(*Opponent, *Boss) == 0;
	int32 Phase = bThreat ? int32(Position >= Hit - 0.09f)
		: bPlayerAttack ? (Position < Hit ? 5 : Position < Hit + 0.10f ? 6 : 7)
		: Opponent->bGroggy ? 9 : GuardUntil >= 0 ? 4 : Distance > 150.f ? 1 : 0;
	if (bOpeningTiming && !bThreat && bPlayerAttack)
	{
		// Between combo hits, the next upcoming trace is startup. Recovery starts after the final trace.
		float HitEnd = -1.f;
		const float HitStart = UpcomingHit(Active, Position, nullptr, &HitEnd);
		Phase = HitEnd < 0.f ? 7 : Position < HitStart ? 5 : 6;
	}
	if (bThreat)
	{
		if (ThreatMontage.Get() != Active || ThreatHitOrdinal != HitOrdinal)
		{
			ThreatMontage = const_cast<UAnimMontage*>(Active);
			ThreatHitOrdinal = HitOrdinal;
			ThreatSeenAt = Now;
		}
		// Human-like reaction time: a threat that just became visible cannot be answered yet.
		if (bDefenseV2 && Now - ThreatSeenAt < DefenseReaction) return;
		const float Remaining = Hit - Position;
		DefenseHitStep = FMath::Clamp(HitOrdinal, 0, 2) + 3 * AttackClass(Active);
		DefenseTimeBucket = Remaining <= 0.12f ? 0 : Remaining <= 0.22f ? 1 : 2;
	}
	else
	{
		ThreatMontage.Reset();
		ThreatHitOrdinal = -1;
	}
	RequestDecision(bThreat, Phase, Distance);
}

void ABossDuel::RuleDecide(bool bDefense, bool bChain, float Distance, bool bLanded)
{
	bWaiting = true;
	bDefenseRequest = bDefense;
	bChainRequest = bChain;
	int32 Action = 0;
	if (bChain)
	{
		// Keep chaining after a landed hit; after a miss, cut and back off 60% of the time.
		Action = bLanded ? 0 : (RuleRandom.FRand() < 0.6f ? 2 : 0);
		if (RuleStyle == 2) Action = RuleRandom.FRand() < 0.5f ? 2 : 1; // poker: always cut after the first hit
	}
	else if (bDefense)
	{
		// The rule boss has no defense of its own, so give it fixed odds: guard/parry 30%, dodge 25%, else take it.
		// Odds come from -RuleGuard / -RuleDodge (defaults 0.30 / 0.25). With low posture the boss guards 15% more.
		const float Roll = RuleRandom.FRand();
		// Styles: 3 (counter-puncher) defends hard, 2 (poker) defends a little more than the default.
		const float Guard = RuleStyle == 3 ? 0.50f : RuleGuard;
		const float Dodge = RuleStyle == 3 ? 0.40f : RuleStyle == 2 ? 0.30f : RuleDodge;
		const float GuardOdds = Guard + (Boss->Posture <= 2.f ? 0.15f : 0.f);
		Action = Roll < GuardOdds ? 1 : Roll < GuardOdds + Dodge ? 2 + RuleRandom.RandRange(0, 2) : 0;
	}
	else
	{
		// An attack is usable when the opponent is inside its reach. Attacks used in the last 2.5 s are put on
		// cooldown (and never repeated back to back) unless nothing else is usable.
		const double Now = GetWorld()->GetTimeSeconds();
		TArray<int32> Usable, Fresh;
		for (int32 i = 5; i < 23; ++i)
		{
			if (RuleReach[i] <= 0.f || Distance > RuleReach[i]) continue;
			Usable.Add(i);
			const double* Last = RuleLastUsed.Find(i);
			if (i != RuleLastAttack && (!Last || Now - *Last >= 2.5)) Fresh.Add(i);
		}
		// Style 1 (combo rusher) and 3 (counter-puncher) prefer the full combos 20..22; style 2 (poker) only
		// single strikes 5..11. Fall back to every usable attack when the preferred group is empty.
		const auto Prefer = [](const TArray<int32>& From, int32 Low, int32 High)
		{
			TArray<int32> Out;
			for (int32 i : From) if (i >= Low && i <= High) Out.Add(i);
			return Out;
		};
		TArray<int32> Preferred = RuleStyle == 2 ? Prefer(Fresh.Num() ? Fresh : Usable, 5, 11)
			: (RuleStyle == 1 || RuleStyle == 3) ? Prefer(Fresh.Num() ? Fresh : Usable, 20, 22) : TArray<int32>();
		const TArray<int32>& Pool = Preferred.Num() ? Preferred : (Fresh.Num() ? Fresh : Usable);
		const auto* OpponentAnim = Animation(*Opponent);
		const bool bOpponentAttacking = OpponentAnim->GetCurrentActiveMontage()
			&& OpponentAnim->GetCurrentActiveMontage() == OpponentAttack.Get();
		if (RuleStyle == 3 && bOpponentAttacking) Action = 0; // wait out the opponent's attack
		else if (RuleStyle == 2 && Now - RuleLastAttackTime < 0.9 && RuleRandom.FRand() < 0.5f) Action = 2; // step away
		else Action = Pool.Num() ? Pool[RuleRandom.RandRange(0, Pool.Num() - 1)] : 1; // otherwise approach
		if (Action >= 5)
		{
			RuleLastUsed.Add(Action, Now);
			RuleLastAttack = Action;
			RuleLastAttackTime = Now;
		}
	}
	BossHpAtDecision = Boss->GetHealthForShowcase();
	OpponentHpAtDecision = Opponent->GetHealthForShowcase();
	ApplyAction(PreviousDecision + 1, Action);
}

void ABossDuel::TableDecide(bool bDefense, bool bChain, int32 Band, int32 Sector, int32 Phase, int32 Low, const TArray<bool>& Mask)
{
	// Same lookup as the Python learner's greedy choice, with random tie-breaking (unvisited rows are all zero).
	bWaiting = true;
	bDefenseRequest = bDefense;
	bChainRequest = bChain;
	const TArray<float>& Table = bDefense ? BossDefense : BossOpening;
	const int32 Count = bDefense ? 5 : 23;
	const int32 Base = bDefense
		? ((((Band * 9 + DefenseHitStep) * 3 + DefenseTimeBucket) * 9 + (Boss->Posture <= 2.f ? 0 : Boss->Posture <= 6.f ? 1 : 2) * 3 + LastDefense) * 5)
		: ((((Band * 4 + Sector) * 10 + Phase) * 48 + Low) * 23);
	// -LiveAdapt: the learned values are added as in the game (not to chain decisions, which the game does not have).
	const bool bLearned = bLiveAdapt && !bChain;
	auto Value = [&](int32 A) { return Table[Base + A] + (!bLearned ? 0.f : bDefense ? Adapt().Defense[A] : OpeningBias(A)); };
	float Best = -FLT_MAX;
	for (int32 A = 0; A < Count; ++A)
		if (Mask[A]) Best = FMath::Max(Best, Value(A));
	const float Threshold = bDefense ? Best : Best - TableDelta;
	TArray<int32, TInlineAllocator<23>> Ties;
	for (int32 A = 0; A < Count; ++A)
		if (Mask[A] && Value(A) >= Threshold) Ties.Add(A);
	const int32 Action = Ties.Num() ? Ties[BossTieRandom.RandRange(0, Ties.Num() - 1)] : 0;
	BossHpAtDecision = Boss->GetHealthForShowcase();
	OpponentHpAtDecision = Opponent->GetHealthForShowcase();
	ApplyAction(PreviousDecision + 1, Action);
}

void ABossDuel::PunishDodge(ACombatCharacter& Attacker)
{
	if (&Attacker == Boss.Get()) OppDodgeAt = GetWorld()->GetTimeSeconds(); // -LiveAdapt: the boss attack was dodged
	// The attacker overextended into a dodge: it loses posture, more for a multi-hit attack.
	if (DodgePunish <= 0.f) return;
	// Dodging a feint is the defender's mistake, not the attacker's.
	if (&Attacker == Boss.Get() && Mix == 2 && MixPhase < 3) return;
	const UAnimMontage* Active = Animation(Attacker)->GetCurrentActiveMontage();
	if (!Active) return;
	Attacker.ExtraPostureLoss(DodgePunish * (AttackClass(Active) >= 1 ? 1.f : 0.5f));
}

int32 ABossDuel::OpponentHabit() const
{
	// -OpponentHabit: what the opponent has done against the boss's attacks so far this round.
	// 1 = mostly guards or parries, 2 = mostly dodges, 0 = unclear.
	if (!bOpponentHabit) return 0;
	const int32 Guards = OppReaction[1], Dodges = OppReaction[2];
	return Guards >= 1 && Guards > Dodges ? 1 : Dodges >= 1 && Dodges > Guards ? 2 : 0;
}

void ABossDuel::RequestChainDecision(float Distance, int32 StepsDone, bool bLanded)
{
	if (bRuleBoss) { RuleDecide(false, true, Distance, bLanded); return; }
	bWaiting = true;
	bDefenseRequest = false;
	bChainRequest = true;
	const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
	const FString Result = TerminalTransition.IsEmpty() ? Outcome(-1) : TerminalTransition;
	TerminalTransition.Reset();
	BossHpAtDecision = Boss->GetHealthForShowcase();
	OpponentHpAtDecision = Opponent->GetHealthForShowcase();
	BossPostureAtDecision = Boss->Posture;
	DecisionStarted = GetWorld()->GetTimeSeconds();
	ParryCount = 0;
	// Only same-chain continuation or breaking off: actions 0 (continue), 1 (cut), 2 (cut+retreat), 3/4 (cut+strafe).
	TArray<bool> Mask;
	Mask.Init(false, 23);
	for (int32 i = 0; i < 5; ++i) Mask[i] = true;
	const int32 Low = int32(Boss->Posture <= 2.f) + 2 * OpponentHabit() + (bRepeatRead ? 6 * LastGroup[0] : 0);
	// Phase 3 = previous hit landed, 2 = it did not; Sector carries the number of hits already thrown.
	if (bTableBoss) { TableDecide(false, true, Band, FMath::Clamp(StepsDone - 1, 0, 3), bLanded ? 3 : 2, Low, Mask); return; }
	if (!Link->RequestDuelAction({Band, FMath::Clamp(StepsDone - 1, 0, 3), bLanded ? 3 : 2, Low}, Mask, Result)) Stop(0);
}

void ABossDuel::RequestDecision(bool bDefense, int32 Phase, float Distance)
{
	if (bRuleBoss) { RuleDecide(bDefense, false, Distance, false); return; }
	if (bLiveAdapt && !bDefense && PendMove >= 0) ResolveAdaptMove();
	bWaiting = true;
	bChainRequest = false;
	bDefenseRequest = bDefense;
	const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
	// -OpponentCue: the opening row's (otherwise constant) sector slot reports how the opponent last reacted to a
	// boss attack: 0 unknown, 1 guard/parry, 2 dodge, 3 no reaction.
	const int32 Sector = bDefense ? SectorOf(*Boss, *Opponent)
		: bOpponentCue ? OpponentCue : SectorOf(*Opponent, *Boss);
	const FString Result = TerminalTransition.IsEmpty() ? Outcome(-1) : TerminalTransition;
	TerminalTransition.Reset();
	BossHpAtDecision = Boss->GetHealthForShowcase();
	OpponentHpAtDecision = Opponent->GetHealthForShowcase();
	BossPostureAtDecision = Boss->Posture;
	DecisionStarted = GetWorld()->GetTimeSeconds();
	OpeningRecoveryStart = -1.f;
	OpeningRecoverySeconds = 0.f;
	ParryCount = 0;
	TArray<bool> Mask;
	Mask.Init(true, bDefense ? 5 : 23);
	if (!bDefense)
		for (int32 i = 5; i < Mask.Num(); ++i)
			Mask[i] = OpeningAttacks[i] != nullptr && !(bNoFullCombo && i >= 20);
	if (bLiveAdapt && !bDefense && MaxRepeat > 0 && LastAttackAction >= 5 && LastAttackRun >= MaxRepeat && Mask[LastAttackAction])
	{
		// duel.BossMaxRepeat: not the same opening attack more than MaxRepeat times in a row (when another attack is open).
		bool bOther = false;
		for (int32 A = 5; A < 23; ++A) bOther |= A != LastAttackAction && Mask[A];
		if (bOther) Mask[LastAttackAction] = false;
	}
	if (bGameRange && !bDefense)
	{
		if (Distance > 195.f || (Phase != 5 && Phase != 6)) Mask[18] = false;	// Dodge_Attack_B jumps back first: only close, answering an attack
		if (Distance < 195.f) Mask[19] = false;	// Dodge_Attack_F dashes ~7 m in
		if (Band == 3 && Phase == 9)
			for (int32 A = 0; A < 23; ++A) Mask[A] = A == 1;
	}
	const int32 Low = int32(Boss->Posture <= 2.f) + 2 * OpponentHabit() + (bRepeatRead ? 6 * LastGroup[0] : 0);
	if (bTableBoss)
	{
		TableDecide(bDefense, false, Band, FMath::Clamp(Sector, 0, 3), Phase, Low, Mask);
		return;
	}
	const FString Sent = bLiveAdapt ? Result + AdaptToken(bDefense) : Result;
	const bool bSent = bDefense && bDefenseV2
		? Link->RequestDuelAction({Band, DefenseHitStep, DefenseTimeBucket, (Boss->Posture <= 2.f ? 0 : Boss->Posture <= 6.f ? 1 : 2) * 3 + LastDefense}, Mask, Sent)
		: Link->RequestDuelAction({Band, Sector, Phase, Low}, Mask, Sent);
	if (!bSent) Stop(0);
}

void ABossDuel::ApplyAction(int32 DecisionId, int32 Action)
{
	PreviousDecision = DecisionId;
	bWaiting = false;
	// One line per boss decision so that behavior can be tallied per opponent archetype afterwards.
	// kind: 0 opening, 1 defense, 2 chain.
	UE_LOG(LogTemp, Display, TEXT("BossAction round=%d archetype=%d kind=%d action=%d"),
		Round + 1, OpponentArchetype, bChainRequest ? 2 : bDefenseRequest ? 1 : bMixRequest ? 3 : 0, Action);
	if (bMixRequest)
	{
		bMixRequest = false;
		Mix = FMath::Clamp(Action, 0, 2);
		if (Mix != 0) ++CapPlayed;
		MixPhase = Mix != 0 ? 0 : 3;
		MixHold = Mix == 1 ? MixRandom.FRandRange(0.35f, 0.7f) : 0.15f;
		if (bMixSP && Mix != 0)
		{
			// Special attack: any mix-up is a longer charge (hold at 0.55 s for 0.5-1.0 s, then the normal tempo).
			Mix = 1;
			MixHoldAt = FMath::Min(0.55f, MixHit - 0.4f);
			MixHold = MixRandom.FRandRange(0.5f, 1.0f);
		}
		if (bLiveAdapt && PendAttack >= 0) PendMix = Mix;
		return;
	}
	if (bChainRequest)
	{
		bChainRequest = false;
		if (Action == 0) return; // continue the montage untouched
		// Cut the combo with a soft blend-out so the pose does not snap, then act as in the opening.
		Animation(*Boss)->Montage_Stop(0.30f, BossAttack.Get());
		ChainEnds.Reset();
		Move = Action >= 2 ? Action : 0;
		NextDecision = GetWorld()->GetTimeSeconds() + 0.28;
		return;
	}
	Move = 0;
	NextDecision = GetWorld()->GetTimeSeconds() + 0.28;
	if (GEngine && !IsRunningDedicatedServer())
	{
		static const TCHAR* Opens[] = {TEXT("Wait"), TEXT("Approach"), TEXT("Retreat"), TEXT("Strafe left"), TEXT("Strafe right")};
		static const TCHAR* Defenses[] = {TEXT("Wait"), TEXT("Guard / parry"), TEXT("Back dodge"), TEXT("Left dodge"), TEXT("Right dodge")};
		const TCHAR* Label = bDefenseRequest ? Defenses[Action] : Action < 5 ? Opens[Action] : OpeningAttacks[Action];
		GEngine->AddOnScreenDebugMessage(842, 3.f, FColor::Yellow, FString::Printf(
			TEXT("Round %d | Boss %.0f HP vs Rule AI %.0f HP | %s: %s"), Round + 1,
			Boss->GetHealthForShowcase(), Opponent->GetHealthForShowcase(),
			bDefenseRequest ? TEXT("Defense") : TEXT("Opening"), Label));
	}
	if (bDefenseRequest)
	{
		if (bLiveAdapt)
		{
			if (PendDefense >= 0) ResolveAdaptDefense();
			PendDefense = Action;
			PendDefenseAt = GetWorld()->GetTimeSeconds();
			PendDefenseDamage = Boss->DuelDamageTaken;
			PendDefensePosture = Boss->DuelPostureTaken;
			bPendDefenseParried = false;
		}
		BossCue = Action == 1 ? 1 : Action >= 2 ? 2 : 3; // how the boss answered the opponent's attack
		LastDefense = Action == 1 ? 1 : Action >= 2 ? 2 : 0;
		if (Action == 1) Boss->PressDefense();
		else if (Action >= 2)
		{
			static const TCHAR* Directions[] = {TEXT("B"), TEXT("L"), TEXT("R")};
			const FString Path = FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/GhostSamurai_APose_Dodge_%s_Root"), Directions[Action-2]);
			if (Boss->PlayDodge(LoadObject<UAnimSequenceBase>(nullptr, *Path))) PunishDodge(*Opponent);
		}
	}
	else if (Action < 5)
	{
		Move = Action;
		if (bLiveAdapt) { PendMove = Action; PendMoveDamage = Boss->DuelDamageTaken; }
	}
	else if (OpeningAttacks[Action])
	{
		PlayAttack(*Boss, OpeningAttacks[Action]);
		if (bLiveAdapt && BossAttack.IsValid() && Animation(*Boss)->Montage_IsPlaying(BossAttack.Get()))
		{
			if (PendAttack >= 0) ResolveAdaptAttack();
			for (float& Use : RecentUse) Use *= RepeatDecay;
			RecentUse[Action] += 1.f;
			LastAttackRun = Action == LastAttackAction ? LastAttackRun + 1 : 1;
			LastAttackAction = Action;
			PendAttack = Action;
			PendMix = 0;
			PendMontage = BossAttack;
			PendAt = GetWorld()->GetTimeSeconds();
			PendOppDamage = Opponent->DuelDamageTaken;
			PendOppPosture = Opponent->DuelPostureTaken;
			PendBossDamage = Boss->DuelDamageTaken;
			bPendParried = false;
		}
		if (bMixDecisions && !bRuleBoss && !bTableBoss && BossAttack.IsValid() && MixHoldAt >= 0.2f && !bMixDodge) RequestMixDecision();
	}
}

void ABossDuel::RequestMixDecision()
{
	bWaiting = true;
	bMixRequest = true;
	bChainRequest = false;
	bDefenseRequest = false;
	const float Distance = (Opponent->GetActorLocation() - Boss->GetActorLocation()).Size2D();
	const int32 Band = Distance <= 120.f ? 0 : Distance <= 195.f ? 1 : Distance <= 300.f ? 2 : 3;
	const FString Result = TerminalTransition.IsEmpty() ? Outcome(-1) : TerminalTransition;
	TerminalTransition.Reset();
	BossHpAtDecision = Boss->GetHealthForShowcase();
	OpponentHpAtDecision = Opponent->GetHealthForShowcase();
	BossPostureAtDecision = Boss->Posture;
	DecisionStarted = GetWorld()->GetTimeSeconds();
	ParryCount = 0;
	TArray<bool> Mask;
	Mask.Init(true, 3);
	if (MixMinShare > 0.f && CapPlayed < MixMinShare * CapAttacks && MixRandom.FRand() < 0.5f) Mask[0] = false;
	++CapAttacks;
	if (MixCap > 0.f && CapPlayed >= EffectiveMixCap() * CapAttacks) Mask[1] = Mask[2] = false;
	if (!Mask[0] && !Mask[1] && !Mask[2]) Mask[0] = true;
	if (!Link->RequestDuelAction({Band, FMath::Clamp(OpponentCue, 0, 3), OpponentHabit(), FMath::Clamp(BossGroup, 0, 7)}, Mask, Result)) Stop(0);
}

bool ABossDuel::FreeOpponentToDefend()
{
	// The playable duel's guard input (ADuelPlayerController::Guard: CanAct, CanCancel, EscapeHit) with its default values.
	if (Opponent->bGroggy || Opponent->GetHealthForShowcase() <= 0.f) return false;
	UAnimInstance* Anim = Animation(*Opponent);
	UAnimMontage* Busy = const_cast<UAnimMontage*>(Opponent->ActionMontage(Anim));
	if (!Busy || Opponent->IsGuardMontage(Busy) || Opponent->IsParryReaction(Busy)) return true;
	const float Position = Anim->Montage_GetPosition(Busy);
	if (Opponent->IsHitReaction(Busy))
	{
		if (Position < 0.25f) return false; // duel.HitEscape
		Anim->Montage_Stop(0.12f, Busy);
		return true;
	}
	if (Busy != OpponentAttack.Get()) return false;
	float FirstEnd = 0.f, LastEnd = 0.f;
	int32 Count = 0;
	for (float From = 0.f; Count < 16; ++Count)
	{
		float End = 0.f;
		if (UpcomingHit(Busy, From, nullptr, &End) <= 0.f && End <= 0.f) break;
		if (Count == 0) FirstEnd = End;
		LastEnd = End;
		From = End + 0.001f;
	}
	// Between the first and the last hit window of a combo, or 0.35 s past the last (duel.PlayerRecoveryCancel).
	if (Count == 0 || !((Count >= 2 && Position >= FirstEnd && Position < LastEnd) || Position >= LastEnd + 0.35f)) return false;
	Anim->Montage_Stop(0.2f, Busy);
	return true;
}

void ABossDuel::ApplyGameTempo(double Now, float DeltaSeconds)
{
	// The same phase tempo as ADuelBossController (duel.BossTempo 1), with the game's default values.
	UAnimInstance* BossAnim = Animation(*Boss);
	UAnimMontage* Attack = BossAttack.Get();
	if (!Attack || Boss->bGroggy || BossAnim->GetCurrentActiveMontage() != Attack) return;
	const FAnimMontageInstance* Playing = BossAnim->GetActiveInstanceForMontage(Attack);
	const int32 InstanceId = Playing ? Playing->GetInstanceID() : -1;
	if (InstanceId != TempoInstance) { TempoInstance = InstanceId; TempoStart = Now; bTempoLogged = false; }
	const float Position = BossAnim->Montage_GetPosition(Attack);
	int32 Ordinal = 0;
	const float Hit = UpcomingHit(Attack, Position, &Ordinal);
	if (!bTempoLogged && Hit > 0.f && Ordinal == 0 && Position >= Hit)
	{
		bTempoLogged = true;
		UE_LOG(LogTemp, Display, TEXT("BossTempo attack=%s firsthit=%.2f"), *Attack->GetName(), float(Now - TempoStart));
	}
	// A mix-up's hold, snap or pull-back sets its own rates (its approach to the cocked pose follows the tempo).
	if (bMixPunishPending || (Mix != 0 && MixPhase >= 1 && MixPhase < 3)) return;
	constexpr float Lead = 0.12f, Swing = 1.f, Windup = 0.95f, Recover = 1.f, MinReact = 0.5f, MinRate = 0.6f;
	float Target = Hit <= 0.f ? Recover : Position < Hit - Lead ? Windup : Swing;
	if (Hit > 0.f && Ordinal == 0 && Position < Hit - Lead)
	{
		// Stretch the wind-up so the first hit never lands sooner than MinReact after the attack started.
		const float WindupLeft = Hit - Lead - Position;
		const float TimeLeft = MinReact - Lead / Swing - float(Now - TempoStart);
		if (TimeLeft > 0.01f) Target = FMath::Clamp(WindupLeft / TimeLeft, MinRate, Target);
		BossAnim->Montage_SetPlayRate(Attack, Target);
	}
	else BossAnim->Montage_SetPlayRate(Attack, FMath::FInterpTo(BossAnim->Montage_GetPlayRate(Attack), Target, DeltaSeconds, 25.f));
}

void ABossDuel::UpdateMix(double Now)
{
	// When did the opponent last press defense (each press opens a parry window)?
	const bool bOppDefending = Opponent && Opponent->IsDefending();
	if (bOppDefending && !bOppWasDefending) OppPressAt = Now;
	bOppWasDefending = bOppDefending;
	if (Mix == 0 || MixPhase >= 3) return;
	UAnimInstance* BossAnim = Animation(*Boss);
	UAnimMontage* Playing = BossAttack.Get();
	if (!Playing || Boss->bGroggy || !BossAnim->Montage_IsActive(Playing)) { MixPhase = 3; return; }
	const float Position = BossAnim->Montage_GetPosition(Playing);
	// -MixPunish: the opponent bit on the hold (pressed while the boss holds, or just before a first blow's hold; in a combo
	// a press before the hold was aimed at the blow before): hold until its parry window has run out, then strike.
	if (bMixPunish && !bMixSP && !bMixPunishPending && MixHoldStart >= 0.0 && OppPressAt >= MixHoldStart - (bMixCombo ? 0.0 : 0.2)
		&& (MixPhase == 1 || (MixPhase == 2 && Mix == 2)))
	{
		bMixPunishPending = true;
		UE_LOG(LogTemp, Display, TEXT("BossMix round=%d bite kind=%d pressed=%.2f"), Round + 1, Mix, Now - OppPressAt);
	}
	if (bMixPunishPending)
	{
		const float ToHit = FMath::Max(0.f, MixHit - Position) / 1.15f;
		const double ReleaseAt = FMath::Max(OppPressAt + PunishReaction, OppPressAt + Opponent->GetParryWindow() + 0.03 - ToHit);
		if (Now < ReleaseAt) { BossAnim->Montage_SetPlayRate(Playing, 0.06f); return; }
		bMixPunishPending = false;
		UE_LOG(LogTemp, Display, TEXT("BossMix round=%d punish kind=%d at=%.2f tohit=%.2f"), Round + 1, Mix, Position, ToHit);
		Mix = 1;
		MixPhase = 2;
		MixT0 = Now;
		BossAnim->Montage_SetPlayRate(Playing, 1.15f);
		return;
	}
	switch (MixPhase)
	{
	case 0: // normal tempo up to the cocked pose
		if (Position < MixHoldAt) return;
		MixPhase = 1;
		MixT0 = Now;
		MixHoldStart = Now;
		BossAnim->Montage_SetPlayRate(Playing, 0.06f);
		return;
	case 1: // holding the wind-up
		if (Now - MixT0 < MixHold) return;
		MixPhase = 2;
		MixT0 = Now;
		BossAnim->Montage_SetPlayRate(Playing, Mix == 1 ? (bMixSP ? 1.f : 1.15f) : -0.8f);
		return;
	default:
		if (Mix == 1)
		{
			// Delay: the blow snaps out, normal tempo from the hit window on.
			if (Position < MixHit) return;
			BossAnim->Montage_SetPlayRate(Playing, 1.f);
		}
		else
		{
			// Feint: pull back for 0.3 s (or to the clip's start), then let the attack go.
			if (Now - MixT0 < 0.3 && Position > MixFloor) return;
			BossAnim->Montage_Stop(0.3f, Playing);
			ChainEnds.Reset();
		}
		UE_LOG(LogTemp, Display, TEXT("BossMix round=%d kind=%d combo=%d at=%.2f"), Round + 1, Mix, bMixCombo ? 1 : 0, Position);
		MixPhase = 3;
		return;
	}
}

void ABossDuel::FinishRound()
{
	if (bLiveAdapt)
	{
		// The fighters are respawned next round: judge what is still pending now.
		if (PendAttack >= 0) ResolveAdaptAttack();
		if (PendMove >= 0) ResolveAdaptMove();
		if (PendDefense >= 0) ResolveAdaptDefense();
		const FAdaptMemory& M = Adapt();
		int32 Order[23];
		for (int32 A = 0; A < 23; ++A) Order[A] = A;
		Algo::Sort(Order, [&M](int32 X, int32 Y) { return M.Opening[X] > M.Opening[Y]; });
		UE_LOG(LogTemp, Display, TEXT("BossAdapt round=%d archetype=%d judged=%d/%d/%d cap=%.2f mix=%.2f/%.2f/%.2f top=%d:%.2f,%d:%.2f,%d:%.2f low=%d:%.2f"),
			Round + 1, OpponentArchetype, AdaptJudged[0], AdaptJudged[1], AdaptJudged[2], EffectiveMixCap(), M.Mix[0], M.Mix[1], M.Mix[2],
			Order[0], M.Opening[Order[0]], Order[1], M.Opening[Order[1]], Order[2], M.Opening[Order[2]], Order[22], M.Opening[Order[22]]);
		AdaptJudged[0] = AdaptJudged[1] = AdaptJudged[2] = 0;
	}
	const float BossHP = Boss->GetHealthForShowcase();
	const float OpponentHP = Opponent->GetHealthForShowcase();
	const int32 Result = BossHP > 0 && OpponentHP <= 0 ? 1 : BossHP <= 0 && OpponentHP > 0 ? 0 : 2;
	TerminalTransition = Outcome(Result);
	UE_LOG(LogTemp, Display, TEXT("Duel round=%d result=%d boss=%.2f opponent=%.2f decisions=%d archetype=%d oppParryTries=%d oppParryHits=%d oppDodges=%d"),
		Round + 1, Result, BossHP, OpponentHP, PreviousDecision, OpponentArchetype, OpponentParryAttempts, OpponentParryHits, OpponentDodges);
	if (bGameCounter && OpponentArchetype == 3) UE_LOG(LogTemp, Display, TEXT("GameCounter round=%d counters=%d boss=%.2f"), Round + 1, GameCounters, BossHP);
	if ((bRuleBoss || bTableBoss) && Round + 1 >= StudyEvaluationRounds)
	{
		bRoundEnded = true;
		FPlatformMisc::RequestExit(false);
		return;
	}
	ResetRound();
}

FString ABossDuel::Outcome(int32 Result) const
{
	const FString Base = FString::Printf(TEXT("%d %.3f %.3f %.3f %d %.3f %d"), PreviousDecision,
		OpponentHpAtDecision - Opponent->GetHealthForShowcase(), BossHpAtDecision - Boss->GetHealthForShowcase(),
		FMath::Max(0.f, BossPostureAtDecision - Boss->Posture), Result,
		GetWorld()->GetTimeSeconds() - DecisionStarted, ParryCount);
	return bOpeningTiming ? Base + FString::Printf(TEXT(" %.3f"), OpeningRecoverySeconds) : Base;
}

void ABossDuel::CountBossParry(AActor* Attacker)
{
	++ParryCount;
	if (PendDefense >= 0) bPendDefenseParried = true;
	if (bParryCut && Opponent && Animation(*Opponent))
	{
		// The boss parried the opponent: cut the opponent's combo and stagger it.
		Animation(*Opponent)->Montage_Stop(0.10f, OpponentAttack.Get());
		NextOpponentAttack = FMath::Max(NextOpponentAttack, GetWorld()->GetTimeSeconds() + 0.8);
		NextOppDecision = FMath::Max(NextOppDecision, GetWorld()->GetTimeSeconds() + 0.7);
	}
}

void ABossDuel::CountOpponentParry(AActor* Attacker)
{
	++OpponentParryHits;
	if (PendAttack >= 0) bPendParried = true;
	if (bParryCut && Boss && Animation(*Boss))
	{
		// The opponent parried the boss: cut the boss combo, then block its next decision for a stagger.
		Animation(*Boss)->Montage_Stop(0.10f, BossAttack.Get());
		NextDecision = FMath::Max(NextDecision, GetWorld()->GetTimeSeconds() + 0.7);
	}
}

float ABossDuel::EffectiveMixCap()
{
	// -LiveAdapt: the game's EffectiveMixTarget (duel.MixTarget lifted by the mix-ups' learned values, duel.AdaptMixGain 0.15).
	if (!bLiveAdapt) return MixCap;
	const FAdaptMemory& M = Adapt();
	return FMath::Clamp(MixTargetBase + 0.15f * (0.5f * (M.Mix[1] + M.Mix[2]) - M.Mix[0]), 0.15f, 0.55f);
}

FString ABossDuel::AdaptToken(bool bDefense)
{
	// " b=<action>:<value>,..." for the learned values that are not ~0 (the Python learner adds them to the table's).
	FString Token;
	for (int32 A = 0, Count = bDefense ? 5 : 23; A < Count; ++A)
	{
		const float Value = bDefense ? Adapt().Defense[A] : OpeningBias(A);
		if (FMath::Abs(Value) >= 0.005f) Token += FString::Printf(TEXT("%s%d:%.2f"), Token.IsEmpty() ? TEXT(" b=") : TEXT(","), A, Value);
	}
	return Token;
}

float ABossDuel::OpeningBias(int32 Action)
{
	// The game's opening choice: table + live learning + variety (duel.BossRepeatPenalty per recent use of an attack).
	return Adapt().Opening[Action] - (Action >= 5 ? RepeatPenalty * RecentUse[Action] : 0.f);
}

void ABossDuel::ResolveAdaptAttack()
{
	// ADuelBossController::ResolveAttack: +1 hit, +0.3 guarded, -1 parried, -1 punished, else -0.4 dodged / -0.2 missed.
	const int32 Action = PendAttack;
	PendAttack = -1;
	if (Action < 5 || !Boss || !Opponent) return;
	const bool bHit = Opponent->DuelDamageTaken - PendOppDamage > 0.01f;
	const bool bGuarded = Opponent->DuelPostureTaken - PendOppPosture > 0.01f;
	const bool bPunished = Boss->DuelDamageTaken - PendBossDamage > 0.01f;
	float Outcome = bHit ? 1.f : bGuarded ? 0.3f : 0.f;
	if (bPendParried) Outcome -= 1.f;
	if (bPunished) Outcome -= 1.f;
	if (!bHit && !bGuarded && !bPendParried && !bPunished) Outcome = OppDodgeAt >= PendAt ? -0.4f : -0.2f;
	Outcome = FMath::Clamp(Outcome, -1.5f, 1.f);
	FAdaptMemory& M = Adapt();
	for (float& V : M.Opening) V *= AdaptDecay;
	for (float& V : M.Mix) V *= AdaptDecay;
	M.Opening[Action] = FMath::Clamp(M.Opening[Action] + AdaptRate * Outcome, -AdaptMax, AdaptMax);
	M.Mix[FMath::Clamp(PendMix, 0, 2)] = FMath::Clamp(M.Mix[FMath::Clamp(PendMix, 0, 2)] + AdaptRate * Outcome, -AdaptMax, AdaptMax);
	++AdaptJudged[0];
}

void ABossDuel::ResolveAdaptMove()
{
	// ADuelBossController::ResolveMove: a move the boss was hit during loses AdaptRate.
	const int32 Action = PendMove;
	PendMove = -1;
	if (!Boss || Action < 0 || Action >= 5 || Boss->DuelDamageTaken - PendMoveDamage <= 0.01f) return;
	Adapt().Opening[Action] = FMath::Clamp(Adapt().Opening[Action] - AdaptRate, -AdaptMax, AdaptMax);
	++AdaptJudged[1];
}

void ABossDuel::ResolveAdaptDefense()
{
	// ADuelBossController::ResolveDefense: +1 parried, -1 hit, -0.3 guard worn, +0.2 safe.
	const int32 Action = PendDefense;
	PendDefense = -1;
	if (!Boss || Action < 0 || Action >= 5) return;
	const bool bHit = Boss->DuelDamageTaken - PendDefenseDamage > 0.01f;
	const bool bWorn = Boss->DuelPostureTaken - PendDefensePosture > 0.01f;
	const float Outcome = bPendDefenseParried ? 1.f : bHit ? -1.f : bWorn ? -0.3f : 0.2f;
	FAdaptMemory& M = Adapt();
	for (float& V : M.Defense) V *= AdaptDecay;
	M.Defense[Action] = FMath::Clamp(M.Defense[Action] + AdaptRate * Outcome, -AdaptMax, AdaptMax);
	++AdaptJudged[2];
}

void ABossDuel::ApplyGameReach(float DeltaSeconds, float Distance, const FVector& Toward)
{
	// The same reach assist and dash tracking as ADuelBossController, with the game's default values.
	UAnimInstance* BossAnim = Animation(*Boss);
	UAnimMontage* Attack = BossAttack.Get();
	if (!Attack || Boss->bGroggy || Toward.IsNearlyZero() || BossAnim->GetCurrentActiveMontage() != Attack) return;
	const FAnimMontageInstance* Playing = BossAnim->GetActiveInstanceForMontage(Attack);
	const int32 InstanceId = Playing ? Playing->GetInstanceID() : -1;
	const float Position = BossAnim->Montage_GetPosition(Attack);
	int32 Ordinal = 0;
	const float Hit = UpcomingHit(Attack, Position, &Ordinal);
	if (Hit <= 0.f) return;
	const float Yaw = Boss->GetActorRotation().Yaw;
	const auto TurnToward = [&](float DegreesPerSecond)
	{
		const float Error = FRotator::NormalizeAxis(Toward.Rotation().Yaw - Yaw);
		Boss->SetActorRotation(FRotator(0.f, Yaw + FMath::Clamp(Error, -DegreesPerSecond * DeltaSeconds, DegreesPerSecond * DeltaSeconds), 0.f));
	};
	constexpr float Lead = 0.35f;
	if (Position >= Hit - Lead)
	{
		if (Mix == 2 && MixPhase < 3 && Ordinal >= (bMixCombo ? 1 : 0)) return; // a feint or cut blow does not close in
		if (Ordinal != ReachOrdinal || InstanceId != ReachInstance) { ReachOrdinal = Ordinal; ReachInstance = InstanceId; ReachUsed = 0.f; }
		const float MontageDelta = DeltaSeconds * BossAnim->Montage_GetPlayRate(Attack) * Attack->RateScale;
		const float Ease = FMath::SmoothStep(Hit - Lead, Hit - Lead * 0.5f, Position);
		const float Step = FMath::Min3(320.f * MontageDelta * Ease, (Distance - 160.f) * (1.f - FMath::Exp(-12.f * MontageDelta)), 80.f - ReachUsed);
		if (Step > 0.f) { Boss->SetActorLocation(Boss->GetActorLocation() + Toward * Step, true); ReachUsed += Step; }
		if (Position < Hit) TurnToward(360.f);
	}
	else if (Ordinal == 0 && (Attack->GetName().Contains(TEXT("SPAttack")) || Attack->GetName().Contains(TEXT("Dodge_Attack_F")))
		&& Attack->ExtractRootMotionFromTrackRange(Position, Position + 0.1f).GetTranslation().Size2D() < 25.f)
		TurnToward(360.f);
}

void ABossDuel::Stop(int32 DecisionId)
{
	bRoundEnded = true;
	FPlatformMisc::RequestExit(false);
}
