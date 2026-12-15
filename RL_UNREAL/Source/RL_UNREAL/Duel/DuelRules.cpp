#include "Duel/DuelRules.h"

#include "Misc/PackageName.h"

#include "Duel/DuelAnimInstance.h"
#include "Duel/DuelMotion.h"
#include "Duel/DuelGameMode.h"
#include "Animation/AnimMontage.h"
#include "AnimNotifyState_AttackTrace.h"
#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraSystem.h"

namespace DuelRules
{
// Environment the tables were trained in (chain tk, evaluation conditions).
constexpr float SingleScale = 1.3f;
constexpr float ComboTotalCap = 2.0f;
constexpr float RepeatScale = 0.5f;
constexpr float GuardBreak = 3.0f;

// Index = Python OPENING_ACTIONS number. Names resolve to /Game/DuelPlay/AM_Boss_<name> (copies of /Game/CombatSandbox; training uses the originals).
const TCHAR* OpeningAttacks[23] = {
	nullptr, nullptr, nullptr, nullptr, nullptr,
	TEXT("Attack01_1_ALL"), TEXT("Attack02_1_ALL"), TEXT("Attack03_1_ALL"),
	TEXT("Attack04"), TEXT("Attack05"), TEXT("Attack06"), TEXT("Attack07"),
	TEXT("SPAttack01"), TEXT("SPAttack02"), TEXT("SPAttack03"),
	TEXT("SPAttack04"), TEXT("SPAttack05"), TEXT("SPAttack06"),
	TEXT("Dodge_Attack_B"), TEXT("Dodge_Attack_F"),
	TEXT("Attack01_4_ALL"), TEXT("Attack02_6_ALL"), TEXT("Attack03_5_ALL")
};

// Per opening action, per hit window: where the blade crosses during the first half of the window, in cm across the
// attacker (- its right, + its left), the middle of hilt and tip averaged (scanned from the clips: AnimPose, root frame).
// A blow on the attacker's right arrives at the defender's left.
const TCHAR* BlowLateral[23] = {
	nullptr, nullptr, nullptr, nullptr, nullptr,
	TEXT("-70"), TEXT("16"), TEXT("-54"),
	TEXT("-47"), TEXT("-23"), TEXT("12"), TEXT("-18"),
	TEXT("-31"), TEXT("3"), TEXT("75"),
	TEXT("8"), TEXT("71"), TEXT("-46"),
	TEXT("-38"), TEXT("-73"),
	TEXT("-70,70,8,94"), TEXT("16,15,-48,-54,-42,-51"), TEXT("-55,12,-24,69,82,-76")
};

static TAutoConsoleVariable<int32> CVarDuelStance(TEXT("duel.Stance"), 0,
	TEXT("1: the guard covers one side (player: Z left, X right, or a mouse flick while locked on); it parries or blocks only blows from that side. 0: any guard stops any blow."));
static TAutoConsoleVariable<float> CVarDuelStanceCenter(TEXT("duel.StanceCenter"), 20.f,
	TEXT("A blow crossing within this many cm of the attacker's middle (overheads, thrusts) is stopped by either guard side; 0: every blow has a side."));
static TAutoConsoleVariable<int32> CVarDuelStanceFlip(TEXT("duel.StanceFlip"), 0,
	TEXT("1: swap which guard side each blow needs (if the sides read the wrong way round)."));
static TAutoConsoleVariable<float> CVarDuelStanceBlend(TEXT("duel.StanceBlend"), 0.2f,
	TEXT("Seconds the held guard takes to cross to the other side."));

bool StanceOn()
{
	return CVarDuelStance.GetValueOnGameThread() != 0;
}

int32 BlowSide(const UAnimMontage* Montage, int32 Ordinal)
{
	if (!Montage || Ordinal < 0) return -1;
	const FString Name = Montage->GetName();
	for (int32 Action = 5; Action < 23; ++Action)
	{
		if (!OpeningAttacks[Action] || Name != FString(TEXT("AM_Boss_")) + OpeningAttacks[Action]) continue;
		TArray<FString> Values;
		FString(BlowLateral[Action]).ParseIntoArray(Values, TEXT(","));
		if (!Values.IsValidIndex(Ordinal)) return -1;
		const float Lateral = FCString::Atof(*Values[Ordinal]);
		if (FMath::Abs(Lateral) < CVarDuelStanceCenter.GetValueOnGameThread()) return -1;
		const int32 Side = Lateral < 0.f ? 1 : 0;
		return CVarDuelStanceFlip.GetValueOnGameThread() ? 1 - Side : Side;
	}
	return -1;
}

int32 IncomingSide(const ACombatCharacter& Attacker, float* TimeToHit, int32* Ordinal, const UAnimMontage** Montage)
{
	const UAnimInstance* Instance = Attacker.GetMesh() ? Attacker.GetMesh()->GetAnimInstance() : nullptr;
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (!Active || !Active->GetName().StartsWith(TEXT("AM_Boss_"))) return -2;
	const float Position = Instance->Montage_GetPosition(Active);
	int32 Hit = -1;
	const float Start = UpcomingHit(Active, Position, &Hit);
	if (Hit < 0) return -2;
	if (TimeToHit) *TimeToHit = FMath::Max(0.f, (Start - Position) / FMath::Max(0.01f, Active->RateScale * Instance->Montage_GetPlayRate(Active)));
	if (Ordinal) *Ordinal = Hit;
	if (Montage) *Montage = Active;
	return BlowSide(Active, Hit);
}

UAnimSequenceBase* StanceLoop(int32 Side)
{
	return LoadObject<UAnimSequenceBase>(nullptr, Side == 1
		? TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseL/GhostSamurai_DefenseL_Loop_Root.GhostSamurai_DefenseL_Loop_Root")
		: TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Loop_Root.GhostSamurai_DefenseR_Loop_Root"));
}

void SetStance(ACombatCharacter& Fighter, int32 Side)
{
	Side = Side == 1 ? 1 : 0;
	if (Fighter.StanceSide == Side) return;
	Fighter.StanceSide = Side;
	UAnimSequenceBase* To = StanceLoop(Side);
	// Only the held loop is swapped here; a guard walk picks its side's walk itself (the player's locomotion).
	if (!To || Fighter.GuardPose != StanceLoop(1 - Side)) return;
	Fighter.GuardPose = To;
	UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	UAnimMontage* Current = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (Current && Fighter.IsGuardPoseMontage(Current) && !Fighter.IsGuardEntering())
		Fighter.PlayGuardPose(CVarDuelStanceBlend.GetValueOnGameThread(), Current);
}

bool StanceAllows(const ACombatCharacter& Defender, const AActor* Attacker)
{
	const ACombatCharacter* By = Cast<ACombatCharacter>(Attacker);
	if (!StanceOn() || !By) return true;
	int32 Hit = -1;
	const UAnimMontage* Montage = nullptr;
	const int32 Need = IncomingSide(*By, nullptr, &Hit, &Montage);
	const bool bAllowed = Need < 0 || Need == Defender.StanceSide;
	UE_LOG(LogTemp, Display, TEXT("DuelMetric stance defender=%s attack=%s hit=%d need=%d have=%d ok=%d"),
		*Defender.GetName(), *GetNameSafe(Montage), Hit, Need, Defender.StanceSide, int32(bAllowed));
	return bAllowed;
}

UAnimInstance* Anim(ACombatCharacter& Character)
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

float UpcomingHit(const UAnimMontage* Montage, float Position, int32* HitOrdinal, float* HitEnd)
{
	if (Montage)
	{
		int32 Ordinal = 0;
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
		{
			if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
			if (Event.GetTriggerTime() + Event.GetDuration() >= Position)
			{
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
	// How many hit windows the attack has: 0 single hit, 1 two or three hits, 2 four or more.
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

int32 GroupOf(int32 Action)
{
	if (Action < 5 || Action > 22) return 0;
	return Action <= 7 ? 1 : Action <= 11 ? 2 : Action <= 17 ? 3 : Action <= 19 ? 4 : Action - 15;
}

static float StepPhase(const UAnimSequenceBase* Clip)
{
	// Left foot at its highest, as a share of the loop, scanned from the bundle's walk clips (all 1.13 s; they start on
	// different steps). -1 for other clips.
	struct FEntry { const TCHAR* Name; float Phase; };
	static const FEntry Table[] = {
		{TEXT("GhostSamurai_APose_Strafe_Walk_F_Loop_Root"), 0.94f}, {TEXT("GhostSamurai_APose_Strafe_Walk_FR_Root"), 0.94f},
		{TEXT("GhostSamurai_APose_Strafe_Walk_R_Root"), 0.92f}, {TEXT("GhostSamurai_APose_Strafe_Walk_BR_Root"), 0.15f},
		{TEXT("GhostSamurai_APose_Strafe_Walk_B_Root"), 0.06f}, {TEXT("GhostSamurai_APose_Strafe_Walk_BL_Root"), 0.08f},
		{TEXT("GhostSamurai_APose_Strafe_Walk_L_Root"), 0.04f}, {TEXT("GhostSamurai_APose_Strafe_Walk_FL_Root"), 0.92f},
		{TEXT("GhostSamurai_DefenseR_Walk_F_Root"), 0.44f}, {TEXT("GhostSamurai_DefenseR_Walk_FR_Root"), 0.46f},
		{TEXT("GhostSamurai_DefenseR_Walk_R_Root"), 0.40f}, {TEXT("GhostSamurai_DefenseR_Walk_BR_Root"), 0.56f},
		{TEXT("GhostSamurai_DefenseR_Walk_B_Root"), 0.56f}, {TEXT("GhostSamurai_DefenseR_Walk_BL_Root"), 0.62f},
		{TEXT("GhostSamurai_DefenseR_Walk_L_Root"), 0.56f}, {TEXT("GhostSamurai_DefenseR_Walk_FL_Root"), 0.44f},
		{TEXT("GhostSamurai_DefenseL_Walk_F_Root"), 0.94f}, {TEXT("GhostSamurai_DefenseL_Walk_FR_Root"), 0.96f},
		{TEXT("GhostSamurai_DefenseL_Walk_R_Root"), 0.08f}, {TEXT("GhostSamurai_DefenseL_Walk_BR_Root"), 0.15f},
		{TEXT("GhostSamurai_DefenseL_Walk_B_Root"), 0.06f}, {TEXT("GhostSamurai_DefenseL_Walk_BL_Root"), 0.06f},
		{TEXT("GhostSamurai_DefenseL_Walk_L_Root"), 0.88f}, {TEXT("GhostSamurai_DefenseL_Walk_FL_Root"), 0.94f}};
	if (!Clip) return -1.f;
	const FName Name = Clip->GetFName();
	for (const FEntry& Entry : Table)
		if (Name == FName(Entry.Name)) return Entry.Phase;
	return -1.f;
}

float MatchedStart(UAnimInstance& Instance, const UAnimMontage* From, const UAnimSequenceBase* To)
{
	if (!From || !To || !Instance.Montage_IsActive(From) || From->SlotAnimTracks.Num() == 0 || From->SlotAnimTracks[0].AnimTrack.AnimSegments.Num() == 0)
		return 0.f;
	const UAnimSequenceBase* Old = From->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference();
	const float OldPhase = StepPhase(Old), NewPhase = StepPhase(To);
	if (OldPhase < 0.f || NewPhase < 0.f || Old->GetPlayLength() <= 0.f) return 0.f;
	const float Length = Old->GetPlayLength();
	const float Phase = FMath::Fmod(Instance.Montage_GetPosition(From), Length) / Length;
	return FMath::Frac(Phase - OldPhase + NewPhase + 1.f) * To->GetPlayLength();
}

UDuelAnimInstance* AnimLoco(ACombatCharacter& Character)
{
	static IConsoleVariable* Loco = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.AnimLoco"), 0,
		TEXT("1: with the duel AnimBP, walk / run / crouch are its direction blend spaces instead of looping montages (measured rougher: player 39-95 rough vs 22 with the montages; off)."));
	return Loco->GetInt() != 0 ? Cast<UDuelAnimInstance>(Anim(Character)) : nullptr;
}

static TAutoConsoleVariable<float> CVarDuelSPAreaReach(TEXT("duel.SPAreaReach"), 320.f,
	TEXT("Special attacks (SPAttack*): their hit window also sweeps a sphere this far forward from the body (cm), so the slash wave hits what it visibly reaches (the blade sweep alone missed); 0 = blade only."));
static TAutoConsoleVariable<float> CVarDuelSPAreaRadius(TEXT("duel.SPAreaRadius"), 90.f, TEXT("Radius (cm) of the special attacks' area sweep (duel.SPAreaReach)."));
static TAutoConsoleVariable<int32> CVarDuelContactFx(TEXT("duel.ContactFx"), 1,
	TEXT("1: parry, guard and hit each have their own effect: a parry bursts (NS_Slash_PowerUp_Burst_01 + sparks), a guard sparks small (NS_Damage), a landed hit draws a short tilted arc cut across the body (NS_Slash_S; NS_Slash_Hit_L flew off across the arena, NS_Slash_Stab_01 read as a beam). Read at spawn."));
static TAutoConsoleVariable<float> CVarDuelFxParryScale(TEXT("duel.FxParryScale"), 0.6f, TEXT("Size of the parry burst."));
static TAutoConsoleVariable<float> CVarDuelFxGuardScale(TEXT("duel.FxGuardScale"), 0.6f, TEXT("Size of the guard sparks (a parry's sparks stay at 1)."));
static TAutoConsoleVariable<float> CVarDuelFxHitScale(TEXT("duel.FxHitScale"), 0.4f, TEXT("Size of the hit cut."));

static TAutoConsoleVariable<int32> CVarDuelSkins(TEXT("duel.Skins"), 1, TEXT("1: the boss is a samurai and the player a ninja (/Game/DuelPlay/Skins, grab3d.com, CC0; bound to the mannequin's own bones, so nothing but the look changes); 0: the mannequin. Read at spawn."));

// The look only: the skin has SKM_Quinn's skeleton and reference pose, so animations, sockets, traces and root motion stay as they are.
void Skin(ACombatCharacter& Character, bool bBoss)
{
	if (CVarDuelSkins.GetValueOnGameThread() == 0) return;
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, bBoss ? TEXT("/Game/DuelPlay/Skins/SKM_Duel_Samurai.SKM_Duel_Samurai") : TEXT("/Game/DuelPlay/Skins/SKM_Duel_Ninja.SKM_Duel_Ninja"));
	if (!Mesh || Character.GetMesh()->GetSkeletalMeshAsset() == Mesh) return;
	Character.GetMesh()->EmptyOverrideMaterials();
	Character.GetMesh()->SetSkeletalMeshAsset(Mesh);
}

void Prepare(ACombatCharacter& Character, bool bBoss)
{
	Skin(Character, bBoss);
	if (CVarDuelContactFx.GetValueOnGameThread() != 0)
	{
		Character.ParryContactEffect = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/GhostSamurai_Bundle/VFX/Effect/Slash/NS_Slash_PowerUp_Burst_01.NS_Slash_PowerUp_Burst_01"));
		Character.HitContactEffect = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/GhostSamurai_Bundle/VFX/Effect/Slash/NS_Slash_S.NS_Slash_S"));
		Character.ParryEffectScale = CVarDuelFxParryScale.GetValueOnGameThread();
		Character.GuardEffectScale = CVarDuelFxGuardScale.GetValueOnGameThread();
		Character.HitEffectScale = CVarDuelFxHitScale.GetValueOnGameThread();
	}
	Character.GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	// The duel's AnimBP copy (duel.BuildAnimBP): Inertialization before the output and locomotion in the base pose.
	static IConsoleVariable* AnimBP = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.AnimBP"), 2,
		TEXT("1: fighters use /Game/DuelPlay/ABP_Duel_Katana (inertial transitions, blend-space locomotion) when it exists; 2 (default): its Dead Blending variant ABP_Duel_Katana_DB (duel.BuildAnimBP deadblend; a hand cut mid-swing coasts out instead of stopping dead, fast attack ends 1505 -> 654 m/s^2; falls back to 1 when missing; rebuild it after rebuilding ABP_Duel_Katana); 0: the bundle's AnimBP. Read at spawn."));
	if (AnimBP->GetInt() != 0)
	{
		UClass* Class = AnimBP->GetInt() == 2 ? LoadClass<UAnimInstance>(nullptr, TEXT("/Game/DuelPlay/ABP_Duel_Katana_DB.ABP_Duel_Katana_DB_C")) : nullptr;
		if (!Class) Class = LoadClass<UAnimInstance>(nullptr, TEXT("/Game/DuelPlay/ABP_Duel_Katana.ABP_Duel_Katana_C"));
		if (Class && Character.GetMesh()->GetAnimClass() != Class) Character.GetMesh()->SetAnimInstanceClass(Class);
	}
	DuelMotion::Install(Character);
	// Parried / guarded blows: the blades meet (arm IK) and the sparks fly where they touch.
	Character.DefendContactHook = [](ACombatCharacter& Defender, AActor* Attacker, bool bParry, FVector& EffectAt)
	{
		ADuelGameMode* Gm = Defender.GetWorld() ? Defender.GetWorld()->GetAuthGameMode<ADuelGameMode>() : nullptr;
		if (ACombatCharacter* By = Cast<ACombatCharacter>(Attacker); Gm && By) { Gm->NoteDefend(Defender, *By, bParry); Gm->StartClash(Defender, *By, bParry, EffectAt); }
	};
	// Duel stance (duel.Stance): a guard on the wrong side lets the blow through.
	Character.DefendSideHook = [](const ACombatCharacter& Defender, const AActor* Attacker) { return StanceAllows(Defender, Attacker); };
	Character.StanceSide = 0;
	// Hit reactions follow the blow's swing (DuelGameMode::HitSector).
	Character.HitSectorHook = [](const ACombatCharacter& Defender, const AActor* Source)
	{
		const ADuelGameMode* Gm = Defender.GetWorld() ? Defender.GetWorld()->GetAuthGameMode<ADuelGameMode>() : nullptr;
		return Gm ? Gm->HitSector(Defender, Source) : -1;
	};
	// Locomotion in the base pose carries the fighter by its root motion, like the montages it replaces. From montages only, the
	// engine takes the newest montage's root motion at full weight: a walk loop moved the body at full speed from its first
	// frame while the legs still blended out of the last pose, so the planted foot slid (duel.RootMotionBlend).
	static IConsoleVariable* RootBlend = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.RootMotionBlend"), 1,
		TEXT("1: root motion from everything, blended by the montages' weights (a crossfade moves the body as much as it moves the legs); 0: the newest montage's root motion only (the engine default). Read at spawn."));
	if (UAnimInstance* Instance = Anim(Character))
		Instance->SetRootMotionMode(AnimLoco(Character) || RootBlend->GetInt() != 0 ? ERootMotionMode::RootMotionFromEverything : ERootMotionMode::RootMotionFromMontagesOnly);
	// Death: the bundle's Die clips (falls in about 2.5 s, then lies still) instead of an instant ragdoll.
	static IConsoleVariable* Clips = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeathClips"), 1,
		TEXT("1: a fighter killed in the duel plays a Die clip (front hit: falls backward, Die04/Die09; from behind: falls forward, Die05/Die06); 0: ragdoll. Read at spawn."));
	static IConsoleVariable* Pick = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeathClip"), -1,
		TEXT("Death clip index within its pool (-1 random). Test only."));
	static IConsoleVariable* Stagger = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.GroggyStagger"), 1,
		TEXT("1: a posture break plays the guard-break stagger (DefenseR_Broken) instead of standing idle. Read at spawn."));
	static IConsoleVariable* StaggerScale = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.GroggyRootScale"), 0.15f,
		TEXT("Root motion scale of the guard-break stagger (the clip itself travels 3.6 m back). Read at spawn."));
	Character.GroggyClip = Stagger->GetInt() != 0 ? LoadObject<UAnimSequenceBase>(nullptr,
		TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Broken_Root.GhostSamurai_DefenseR_Broken_Root")) : nullptr;
	Character.GroggyRootScale = StaggerScale->GetFloat();
	static IConsoleVariable* StaggerBlend = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.GroggyBlend"), 0.3f,
		TEXT("Blend (a crossfade, duel.CrossfadeReactions) into the guard-break stagger, except out of a walk or the guard (0.12 s). Read at spawn."));
	Character.GroggyActionBlend = StaggerBlend->GetFloat();
	static IConsoleVariable* StaggerEnds = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.GroggyEndsWithClip"), 1,
		TEXT("1: a posture break ends when its stagger / deflect-fail clip starts blending out (the 2 s groggy time outlasted the 1.83 s stagger, so the fighter stood up and then ignored input for 0.25-0.42 s); 0: the fixed groggy time. Read at spawn."));
	Character.bGroggyEndsWithClip = StaggerEnds->GetInt() != 0;
	// Parry (duel.ParryMode 1): a parry drains the attacker's posture and its attack goes on; only the parry that empties the
	// posture is a deflect — the attacker's deflect-fail clip (its sword knocked away, then the stumble) for its whole length
	// instead of the stagger, the defender's big R2L parry. The defender's ordinary parry motion plays slower and cuts in sooner.
	static IConsoleVariable* ParryMode = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.ParryMode"), 1,
		TEXT("1: a parry drains posture without cutting the attack, the posture-breaking parry is a long deflect; 0: every parry cuts the attack (duel.ParryRecoil). Read at spawn."));
	static IConsoleVariable* ParryRate = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.ParryMotionRate"), 0.75f,
		TEXT("Play rate of the defender's parry motion (DefenseR/L_Parry01-03, 0.6-0.8 s at 1). Read at spawn."));
	static IConsoleVariable* ParryBlend = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.ParryBlendIn"), 0.06f,
		TEXT("Blend-in of the defender's parry motion (template 0.25, which hid most of the short clip). Read at spawn."));
	static IConsoleVariable* DeflectStart = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeflectParryStart"), 0.10f,
		TEXT("Clip time of the defender's deflect parry (R2L_Up) played at the clash: its sweep peaks 0.13-0.2 s in, so it lands on the contact. Read at spawn."));
	static IConsoleVariable* DeflectBlend = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeflectBlend"), 0.15f,
		TEXT("Blend from the deflected attack into its deflect-fail clip (knocked-up sword). Read at spawn."));
	static IConsoleVariable* DeflectRate = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeflectRate"), 0.9f,
		TEXT("Play rate of the deflected attacker's deflect-fail clip (1.7-1.9 s from contact at 1). Read at spawn."));
	static IConsoleVariable* DeflectPair = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeflectPair"), 1,
		TEXT("1: the defender of a deflect plays the bundle pair's defender clip (sidestep, /Game/DuelPlay/AS_Deflect_Defender_*); 0: the R2L parry. Read at spawn."));
	static IConsoleVariable* DeflectRoot = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeflectRootScale"), 1.f,
		TEXT("Root motion scale of the deflected attacker's deflect-fail clip (was the stagger's 0.15, which pinned the stumble in place). Read at spawn."));
	static IConsoleVariable* DeflectPass = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.DeflectPass"), 1.2f,
		TEXT("Seconds after a deflect during which the two capsules ignore each other, so the pair's root motion plays out (0 = never). Read at spawn."));
	Character.bParryKeepsAttack = ParryMode->GetInt() != 0;
	Character.ParryReactionRate = Character.bParryKeepsAttack ? FMath::Max(0.1f, ParryRate->GetFloat()) : 1.f;
	Character.ParryReactionBlendIn = Character.bParryKeepsAttack ? ParryBlend->GetFloat() : 0.25f;
	// The parry clips (DefenseR/L_Parry01-03) whip the blade out at up to 54 m/s and reach their block pose only 0.10-0.13 s
	// in (sweep stop, measured from the tip path): from frame 0 at the contact the defender's sword arrived 0.13-0.18 s after
	// the attacker's, so the blades never met. They start duel.ParryImpactLead clip seconds before that stop instead.
	static IConsoleVariable* ParryImpactLead = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.ParryImpactLead"), 0.08f,
		TEXT("Clip seconds before the parry clip's block pose (its sweep stop) it starts from at the contact; negative = from frame 0 (old). Read at spawn."));
	Character.BasicParryStarts.Reset();
	if (Character.bParryKeepsAttack && ParryImpactLead->GetFloat() >= 0.f)
		for (const float Stop : {0.133f, 0.100f, 0.133f, 0.100f, 0.100f, 0.100f}) // R01-03, L01-03
			Character.BasicParryStarts.Add(FMath::Max(0.f, Stop - ParryImpactLead->GetFloat()));
	Character.BreakDeflectRate = DeflectRate->GetFloat();
	Character.DeflectParryStart = DeflectStart->GetFloat();
	Character.BreakDeflectBlend = DeflectBlend->GetFloat();
	Character.BreakDeflectClips.Reset();
	Character.DeflectParryClip = nullptr;
	if (Character.bParryKeepsAttack)
	{
		// [0] blade on the attacker's left, [1] right; contact frames of the bundle's deflect pairs (CombatShowcase).
		for (const TCHAR* Clip : {TEXT("LAttack_RFail"), TEXT("RAttack_LFail")})
			Character.BreakDeflectClips.Add(LoadObject<UAnimSequenceBase>(nullptr, *FString::Printf(TEXT("/Game/CombatSandbox/AS_Deflect_Attacker_%s"), Clip)));
		// Closest blade approach of each pair played together from frame 0 (component-space blades, root motion included):
		// LAttack 13.9 cm at frame 10.5, RAttack 7.2 cm at frame 7 (the showcase's 10 / 5 were 18 / 75 cm). Both halves start
		// DuelRules::DeflectLead clip seconds before it, so the fighters have eased into the pair's spacing when it comes.
		Character.BreakDeflectStarts[0] = 10.5f / 30.f - DeflectLead;
		Character.BreakDeflectStarts[1] = 7.f / 30.f - DeflectLead;
		if (!Character.BreakDeflectClips[0] || !Character.BreakDeflectClips[1]) Character.BreakDeflectClips.Reset();
		// The defender's halves of the same pairs (DuelPlay copies of the bundle clips with root motion on: the sidestep moves
		// the capsule). Missing: the defender falls back to the R2L parry.
		Character.DeflectDefenderClips.Reset();
		if (DeflectPair->GetInt() != 0)
			for (const TCHAR* Clip : {TEXT("LAttack_DeflectR90"), TEXT("RAttack_DeflectL90")})
				Character.DeflectDefenderClips.Add(LoadObject<UAnimSequenceBase>(nullptr, *FString::Printf(TEXT("/Game/DuelPlay/AS_Deflect_Defender_%s"), Clip)));
		Character.DeflectRootScale = DeflectRoot->GetFloat();
		Character.DeflectPassSeconds = DeflectPass->GetFloat();
		Character.DeflectParryClip = LoadObject<UAnimSequenceBase>(nullptr,
			TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Parry_R2L_Up_Root.GhostSamurai_DefenseR_Parry_R2L_Up_Root"));
	}
	// Knockback: the template launched every landed hit's victim 300 cm/s upward, so blows popped fighters into the air and
	// onto each other. In the duel a hit only shoves the victim back along the ground.
	static IConsoleVariable* Launch = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.HitLaunch"), 0.f,
		TEXT("Upward knockback of a landed hit, cm/s (template 300). Read at spawn."));
	static IConsoleVariable* Shove = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.HitShove"), 250.f,
		TEXT("Backward knockback of a landed hit, cm/s (template 250). Read at spawn."));
	Character.SetHitKnockback(Shove->GetFloat(), Launch->GetFloat());
	static IConsoleVariable* Flat = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.FlatKnockback"), 1,
		TEXT("1: knockback a fighter receives has no vertical part (a low blade no longer throws the victim up). Read at spawn."));
	Character.bFlatKnockback = Flat->GetInt() != 0;
	// The katana in the hand (SM_Katana01, BlockAllDynamic) blocked pawns while the capsules pass through each other: a
	// swing that cut into the opponent made the engine push the opponent out of the blade (often upward, up to metres),
	// or the opponent stepped up onto the blade. Hits are decided by the attack traces, not by the blade's collision.
	static IConsoleVariable* Blade = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.BladeBlocksPawn"), 0,
		TEXT("1: the held katana still blocks characters (template). 0: it ignores them. Read at spawn."));
	if (Blade->GetInt() == 0)
	{
		TArray<UStaticMeshComponent*> Props;
		Character.GetComponents(Props);
		for (UStaticMeshComponent* Prop : Props)
		{
			Prop->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
			Prop->CanCharacterStepUpOn = ECB_No;
		}
	}
	Character.DeathFromFront.Reset();
	Character.DeathFromBehind.Reset();
	Character.DeathClipOverride = Pick->GetInt();
	if (Clips->GetInt() == 0) return;
	auto Load = [](int32 Index)
	{
		const FString Name = FString::Printf(TEXT("GhostSamurai_APose_Die%02d_Root"), Index);
		return LoadObject<UAnimSequenceBase>(nullptr, *FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Die/%s.%s"), *Name, *Name));
	};
	for (int32 Index : {4, 9}) if (UAnimSequenceBase* Clip = Load(Index)) Character.DeathFromFront.Add(Clip);
	for (int32 Index : {5, 6}) if (UAnimSequenceBase* Clip = Load(Index)) Character.DeathFromBehind.Add(Clip);
}

static TAutoConsoleVariable<FString> CVarDuelSPCooldown(TEXT("duel.SPCooldown"),
	TEXT("SPAttack01=6,SPAttack04=6,SPAttack05=5,SPAttack06=8"),
	TEXT("Cooldowns (s, from the attack's start) of the special attacks, for the player and the boss alike: Name=seconds, comma separated; empty = none."));

float Cooldown(int32 Action)
{
	if (Action < 5 || Action > 22 || !OpeningAttacks[Action]) return 0.f;
	TArray<FString> Entries;
	CVarDuelSPCooldown.GetValueOnGameThread().ParseIntoArray(Entries, TEXT(","));
	for (const FString& Entry : Entries)
	{
		FString Name, Seconds;
		if (Entry.TrimStartAndEnd().Split(TEXT("="), &Name, &Seconds) && Name == OpeningAttacks[Action]) return FCString::Atof(*Seconds);
	}
	return 0.f;
}

float CooldownLeft(const UWorld* World, const FFighterLog& Log, int32 Action)
{
	if (!World || Action < 0 || Action > 22) return 0.f;
	return FMath::Max(0.f, float(Log.ReadyAt[Action] - World->GetTimeSeconds()));
}

static TAutoConsoleVariable<int32> CVarDuelStamina(TEXT("duel.Stamina"), 1, TEXT("1: stamina for the player (attacks, dodges, running and blocked blows spend it); 0 off."));
static TAutoConsoleVariable<int32> CVarDuelBossStamina(TEXT("duel.BossStamina"), 0,
	TEXT("1: the boss has stamina too (with duel.Stamina): without enough its table picks a move instead of an attack or a dodge."));
static TAutoConsoleVariable<FString> CVarDuelStaminaAttack(TEXT("duel.StaminaAttack"), TEXT("14,12,22,14,20"),
	TEXT("Stamina an attack costs by kind: combo starter (1 2 3), light, special (SP), counter (R F), full combo (Q)."));
static TAutoConsoleVariable<float> CVarDuelStaminaPerHit(TEXT("duel.StaminaPerHit"), 5.f, TEXT("Extra stamina for every hit window of an attack after the first."));
static TAutoConsoleVariable<float> CVarDuelStaminaDodge(TEXT("duel.StaminaDodge"), 18.f, TEXT("Stamina a dodge costs."));
static TAutoConsoleVariable<float> CVarDuelStaminaMin(TEXT("duel.StaminaMin"), 10.f, TEXT("Stamina needed to start an attack or a dodge."));
static TAutoConsoleVariable<float> CVarDuelStaminaRegen(TEXT("duel.StaminaRegen"), 30.f, TEXT("Stamina regained per second after the rest."));
static TAutoConsoleVariable<float> CVarDuelStaminaRest(TEXT("duel.StaminaRest"), 0.6f, TEXT("Seconds after spending stamina before it starts coming back."));
static TAutoConsoleVariable<float> CVarDuelStaminaEmptyRest(TEXT("duel.StaminaEmptyRest"), 1.4f, TEXT("Rest after the stamina ran out."));

bool StaminaOn(bool bBoss)
{
	return CVarDuelStamina.GetValueOnGameThread() != 0 && (!bBoss || CVarDuelBossStamina.GetValueOnGameThread() != 0);
}

float MaxStamina(const FFighterLog& Log) { return FMath::Max(1.f, Log.StaminaMax); }

float AttackStaminaCost(int32 Action, int32 HitWindows)
{
	TArray<FString> Parts;
	CVarDuelStaminaAttack.GetValueOnGameThread().ParseIntoArray(Parts, TEXT(","));
	const int32 Kind = Action <= 7 ? 0 : Action <= 11 ? 1 : Action <= 17 ? 2 : Action <= 19 ? 3 : 4;
	const float Base = Parts.IsValidIndex(Kind) ? FCString::Atof(*Parts[Kind]) : 15.f;
	return Base + CVarDuelStaminaPerHit.GetValueOnGameThread() * FMath::Max(0, HitWindows - 1);
}

float DodgeStaminaCost() { return CVarDuelStaminaDodge.GetValueOnGameThread(); }

void ChargeHitStamina(const UWorld* World, FFighterLog& Log, float Position)
{
	int32 Swung = 0;
	for (const float End : Log.ChainEnds) if (Position >= End) ++Swung;
	for (; Log.StaminaCharged < Swung; ++Log.StaminaCharged)
		if (Log.StaminaCharged >= 1) SpendStamina(World, Log, CVarDuelStaminaPerHit.GetValueOnGameThread());
}

bool HasStamina(const FFighterLog& Log, bool bBoss)
{
	return !StaminaOn(bBoss) || Log.Stamina >= CVarDuelStaminaMin.GetValueOnGameThread();
}

void SpendStamina(const UWorld* World, FFighterLog& Log, float Cost)
{
	if (!World || Cost <= 0.f) return;
	const bool bEmpty = Log.Stamina <= Cost;
	Log.Stamina = FMath::Max(0.f, Log.Stamina - Cost);
	const double Rest = World->GetTimeSeconds() + (bEmpty ? CVarDuelStaminaEmptyRest : CVarDuelStaminaRest).GetValueOnGameThread();
	Log.StaminaRestUntil = FMath::Max(Log.StaminaRestUntil, Rest);
}

void DenyStamina(const UWorld* World, FFighterLog& Log, const TCHAR* Who, const TCHAR* What)
{
	if (!World) return;
	if (World->GetTimeSeconds() - Log.StaminaDeniedAt > 0.3)
		UE_LOG(LogTemp, Display, TEXT("DuelMetric staminadenied who=%s what=%s stamina=%.0f"), Who, What, Log.Stamina);
	Log.StaminaDeniedAt = World->GetTimeSeconds();
}

void RegenStamina(const UWorld* World, FFighterLog& Log, float DeltaSeconds, bool bGuarding, bool bAttacking)
{
	const float Max = MaxStamina(Log);
	Log.Stamina = FMath::Min(Log.Stamina, Max);
	if (!World || bAttacking || World->GetTimeSeconds() < Log.StaminaRestUntil) return;
	Log.Stamina = FMath::Min(Max, Log.Stamina + CVarDuelStaminaRegen.GetValueOnGameThread() * (bGuarding ? 0.5f : 1.f) * DeltaSeconds);
}

static TAutoConsoleVariable<float> CVarDuelPostureRegen(TEXT("duel.PostureRegen"), 0.1f,
	TEXT("Posture that comes back per second, as a share of the full bar, while a fighter does nothing (half behind a raised guard; 0 = never, as in training)."));
static TAutoConsoleVariable<float> CVarDuelPostureRest(TEXT("duel.PostureRest"), 0.7f,
	TEXT("Seconds without attacking, dodging, being hit or losing posture before duel.PostureRegen starts."));
static TAutoConsoleVariable<float> CVarDuelPotionHeal(TEXT("duel.PotionHeal"), 0.4f, TEXT("Health one potion gives back, as a share of the full bar."));

void RegenPosture(ACombatCharacter& Fighter, FFighterLog& Log, float DeltaSeconds)
{
	const float Regen = CVarDuelPostureRegen.GetValueOnGameThread();
	const double Now = Fighter.GetWorld()->GetTimeSeconds();
	const ECombatMotion Doing = DuelMotion::Current(Fighter);
	const bool bIdle = !Fighter.bGroggy && (Doing == ECombatMotion::Locomotion || Doing == ECombatMotion::Guard || Doing == ECombatMotion::Other);
	if (!bIdle || Fighter.Posture < Log.PostureSeen - 1e-3f) Log.PostureRestUntil = Now + CVarDuelPostureRest.GetValueOnGameThread();
	if (Regen > 0.f && Fighter.GetHealthForShowcase() > 0.f && Now >= Log.PostureRestUntil)
		Fighter.Posture = FMath::Min(Fighter.MaxPosture, Fighter.Posture + Regen * Fighter.MaxPosture * (Fighter.IsDefending() ? 0.5f : 1.f) * DeltaSeconds);
	Log.PostureSeen = Fighter.Posture;
}

void RegenPotion(ACombatCharacter& Fighter, FFighterLog& Log, float DeltaSeconds)
{
	if (Log.HealLeft <= 0.f) return;
	const float Step = FMath::Min(Log.HealLeft, CVarDuelPotionHeal.GetValueOnGameThread() * Fighter.GetDuelMaxHP() * DeltaSeconds / 0.5f);
	Fighter.DuelHeal(Step);
	Log.HealLeft -= Step;
}

UAnimMontage* PlayAttack(ACombatCharacter& Character, int32 Action, FFighterLog& Log, float Rate)
{
	if (Action < 5 || Action > 22 || !OpeningAttacks[Action]) return nullptr;
	const FString Path = FString::Printf(TEXT("/Game/DuelPlay/AM_Boss_%s"), OpeningAttacks[Action]);
	auto* Montage = LoadObject<UAnimMontage>(nullptr, *Path);
	UAnimInstance* Instance = Anim(Character);
	if (CooldownLeft(Character.GetWorld(), Log, Action) > 0.f) return nullptr;
	if (!Montage || !Instance || !DuelMotion::PlayMontage(Character, ECombatMotion::Attack, Montage, Rate)) return nullptr;
	if (const float Cool = Cooldown(Action); Cool > 0.f) Log.ReadyAt[Action] = Character.GetWorld()->GetTimeSeconds() + Cool;
	for (int32 Section = 0; Section < Montage->GetNumSections(); ++Section)
	{
		const int32 Next = Instance->Montage_GetNextSectionID(Montage, Section);
		if (Next != INDEX_NONE && Next <= Section)
			Instance->Montage_SetNextSection(Montage->GetSectionName(Section), NAME_None, Montage);
	}
	Log.Attack = Montage;
	Log.PunishedOrdinal = -1;

	// Damage rules of the training environment.
	const bool bSpecial = Montage->GetName().Contains(TEXT("SPAttack"));
	Character.bComboRamp = true;
	Character.AttackDamageScale = bSpecial ? SingleScale : 1.f;
	int32 Hits = 0;
	Log.ChainEnds.Reset();
	Log.ChainNext = 0;
	for (const FAnimNotifyEvent& Event : Montage->Notifies)
		if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
		{
			++Hits;
			Log.ChainEnds.Add(Event.GetTriggerTime() + Event.GetDuration());
		}
	Log.ChainEnds.Sort();
	Character.ComboCapScale = 1.f;
	float Sum = 0.f;
	for (int32 i = 0; i < Hits; ++i) Sum += Hits >= 2 ? 0.6f + 0.1f * FMath::Min(i, 4) : 1.f;
	if (Sum > ComboTotalCap) Character.ComboCapScale = ComboTotalCap / Sum;
	Character.GuardBreakScale = bSpecial ? GuardBreak : 1.f;
	Character.AreaMontage = bSpecial ? Montage : nullptr;
	Character.AreaReach = bSpecial ? CVarDuelSPAreaReach.GetValueOnGameThread() : 0.f;
	Character.AreaRadius = CVarDuelSPAreaRadius.GetValueOnGameThread();
	const int32 Group = GroupOf(Action);
	if (Group != 0)
	{
		if (Log.LastGroup == Group) Character.AttackDamageScale *= RepeatScale;
		Log.LastGroup = Group;
	}
	return Montage;
}

bool PlayDodge(ACombatCharacter& Character, int32 Direction)
{
	static const TCHAR* Directions[] = {TEXT("B"), TEXT("L"), TEXT("R")};
	const FString Path = FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/GhostSamurai_APose_Dodge_%s_Root"),
		Directions[FMath::Clamp(Direction, 0, 2)]);
	return Character.PlayDodge(LoadObject<UAnimSequenceBase>(nullptr, *Path)) != nullptr;
}

TArray<FSoftObjectPath> PreloadPaths()
{
	TArray<FSoftObjectPath> Paths;
	auto Add = [&Paths](const FString& Folder, const FString& Name) { Paths.Emplace(Folder + Name + TEXT(".") + Name); };
	for (const TCHAR* Name : OpeningAttacks)
		if (Name) Add(TEXT("/Game/DuelPlay/"), FString(TEXT("AM_Boss_")) + Name);
	const FString Root = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/");
	for (const TCHAR* Dir : {TEXT("B"), TEXT("L"), TEXT("R")}) Add(Root + TEXT("Dodge/"), FString(TEXT("GhostSamurai_APose_Dodge_")) + Dir + TEXT("_Root"));
	for (const TCHAR* Clip : {TEXT("LAttack_RFail"), TEXT("RAttack_LFail")}) Add(TEXT("/Game/CombatSandbox/"), FString(TEXT("AS_Deflect_Attacker_")) + Clip);
	static const TCHAR* Dirs[8] = {TEXT("F"), TEXT("FR"), TEXT("R"), TEXT("BR"), TEXT("B"), TEXT("BL"), TEXT("L"), TEXT("FL")};
	for (int32 Dir = 0; Dir < 8; ++Dir)
	{
		const FString Loop = Dir == 0 ? FString(TEXT("F_Loop")) : FString(Dirs[Dir]);
		Add(Root + TEXT("Movement/Walk/"), TEXT("GhostSamurai_APose_Strafe_Walk_") + Loop + TEXT("_Root"));
		Add(Root + TEXT("Movement/Run/"), TEXT("GhostSamurai_APose_Strafe_Run_") + Loop + TEXT("_Root"));
		Add(Root + TEXT("Movement/Crouch/"), TEXT("GhostSamurai_Crouch_Walk_") + Loop + TEXT("_Root"));
		Add(Root + TEXT("Defense/DefenseR/"), FString(TEXT("GhostSamurai_DefenseR_Walk_")) + Dirs[Dir] + TEXT("_Root"));
	}
	Add(Root + TEXT("Movement/Crouch/"), TEXT("GhostSamurai_Crouch_Loop_Root"));
	for (const TCHAR* Turn : {TEXT("TurnL90"), TEXT("TurnR90"), TEXT("TurnL180"), TEXT("TurnR180")})
		Add(Root + TEXT("Movement/"), FString::Printf(TEXT("GhostSamurai_APose_%s_Root"), Turn));
	for (int32 Index : {4, 5, 6, 9}) Add(Root + TEXT("Die/"), FString::Printf(TEXT("GhostSamurai_APose_Die%02d_Root"), Index));
	Add(Root + TEXT("Defense/DefenseR/"), TEXT("GhostSamurai_DefenseR_Broken_Root"));
	Add(Root + TEXT("Defense/DefenseR/"), TEXT("GhostSamurai_DefenseR_Parry_R2L_Up_Root"));
	for (const TCHAR* Clip : {TEXT("LAttack_DeflectR90"), TEXT("RAttack_DeflectL90")}) Add(TEXT("/Game/DuelPlay/"), FString(TEXT("AS_Deflect_Defender_")) + Clip);
	if (FPackageName::DoesPackageExist(TEXT("/Game/DuelPlay/AS_Duel_Drink"))) Add(TEXT("/Game/DuelPlay/"), TEXT("AS_Duel_Drink"));
	Add(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Common/EquipAndUnarm/"), TEXT("GhostSamurai_APose_Unarm_1_Root"));
	// Niagara systems (NS_*) the attack montages and hits fire: slash trails/bursts and the damage effect.
	Add(TEXT("/Game/Variant_Combat/VFX/"), TEXT("NS_Damage"));
	TArray<FAssetData> Effects;
	UAssetManager::Get().GetAssetRegistry().GetAssetsByPath(TEXT("/Game/GhostSamurai_Bundle/VFX/Effect/Slash"), Effects, true);
	for (const FAssetData& Effect : Effects)
		if (Effect.AssetClassPath.GetAssetName() == TEXT("NiagaraSystem")) Paths.Add(Effect.GetSoftObjectPath());
	return Paths;
}

static TAutoConsoleVariable<float> CVarDuelDodgePunishLead(TEXT("duel.DodgePunishLead"), 0.6f,
	TEXT("A dodge only costs the attacker posture when one of its hit windows is open or opens within this many seconds (montage time)."));
static TAutoConsoleVariable<float> CVarDuelDodgePunishRange(TEXT("duel.DodgePunishRange"), 350.f,
	TEXT("... and the attacker is within this distance (cm) of the dodger."));
static TAutoConsoleVariable<float> CVarDuelDodgePunish(TEXT("duel.DodgePunish"), 0.f,
	TEXT("Posture an attacker loses when its attack is dodged (training rule: 4, half for single hits). 0 = a dodge only evades (user: rolling must not drain the boss's posture)."));

void PunishDodge(ACombatCharacter& Attacker, const ACombatCharacter& Dodger, FFighterLog& AttackerLog)
{
	const float Punish = CVarDuelDodgePunish.GetValueOnGameThread();
	if (Punish <= 0.f) return;
	// In training a dodge was only ever chosen against an incoming attack, so "the attacker loses posture" meant "its attack
	// was evaded". The player can dodge at any time: only punish a real evasion — the attacker is in one of its attacks,
	// a hit window is open or about to open, it is in reach — and only once per hit window.
	const UAnimInstance* Instance = Anim(Attacker);
	UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (!Active || Active != AttackerLog.Attack.Get()) return;
	const float Position = Instance->Montage_GetPosition(Active);
	int32 Ordinal = -1;
	float HitEnd = 0.f;
	const float HitStart = UpcomingHit(Active, Position, &Ordinal, &HitEnd);
	if (Ordinal < 0 || HitStart - Position > CVarDuelDodgePunishLead.GetValueOnGameThread()) return;
	if (FVector::Dist2D(Attacker.GetActorLocation(), Dodger.GetActorLocation()) > CVarDuelDodgePunishRange.GetValueOnGameThread()) return;
	if (AttackerLog.PunishedOrdinal == Ordinal) return;
	AttackerLog.PunishedOrdinal = Ordinal;
	const float Loss = Punish * (AttackClass(Active) >= 1 ? 1.f : 0.5f);
	Attacker.ExtraPostureLoss(Loss);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric dodgepunish attacker=%s attack=%s idx=%d lead=%.2f loss=%.1f"), *Attacker.GetName(), *Active->GetName(),
		Ordinal, HitStart - Position, Loss);
}
}

static TAutoConsoleVariable<float> CVarDuelTurnSpring(TEXT("duel.TurnSpring"), 9.f,
	TEXT("Stiffness (rad/s) of the fighters' facing turn: a critically damped spring, so a turn speeds up and settles instead of starting and stopping at full rate (the turn-rate CVars stay its top speed). 0 = constant-rate turns."));

namespace DuelRules
{
void FYawSpring::Observe(float Yaw, float DeltaSeconds)
{
	if (bHasLast && DeltaSeconds > 0.f) Velocity = FMath::Clamp(FRotator::NormalizeAxis(Yaw - Last) / DeltaSeconds, -1440.f, 1440.f);
	Last = Yaw;
	bHasLast = true;
}

float FYawSpring::Assist(float Yaw, float Target, float DeltaSeconds, float MaxRate)
{
	const float Stiffness = FMath::Max(1.f, CVarDuelTurnSpring.GetValueOnGameThread());
	if (MaxRate <= 0.f || DeltaSeconds <= 0.f) { Assisting = 0.f; return Yaw; }
	const float Error = FRotator::NormalizeAxis(Target - Yaw);
	float Moved = 0.f;
	for (float Left = DeltaSeconds; Left > 1e-5f;)
	{
		const float Dt = FMath::Min(Left, 1.f / 60.f);
		Assisting += (Stiffness * Stiffness * (Error - Moved) - 2.f * Stiffness * Assisting) * Dt;
		Assisting = FMath::Clamp(Assisting, -MaxRate, MaxRate);
		Moved += Assisting * Dt;
		Left -= Dt;
	}
	return Yaw + Moved;
}

float FYawSpring::Step(float Yaw, float Target, float DeltaSeconds, float MaxRate)
{
	if (MaxRate <= 0.f) return Target;
	const float Error = FRotator::NormalizeAxis(Target - Yaw);
	const float Stiffness = CVarDuelTurnSpring.GetValueOnGameThread();
	if (Stiffness <= 0.f || DeltaSeconds <= 0.f)
		return Yaw + FMath::Clamp(Error, -MaxRate * DeltaSeconds, MaxRate * DeltaSeconds);
	// Semi-implicit Euler in sub-steps of at most 1/60 s (stable for any frame time).
	float Speed = Velocity, Moved = 0.f;
	for (float Left = DeltaSeconds; Left > 1e-5f;)
	{
		const float Dt = FMath::Min(Left, 1.f / 60.f);
		Speed += (Stiffness * Stiffness * (Error - Moved) - 2.f * Stiffness * Speed) * Dt;
		Speed = FMath::Clamp(Speed, -MaxRate, MaxRate);
		Moved += Speed * Dt;
		Left -= Dt;
	}
	Velocity = Speed;
	return Yaw + Moved;
}
}
