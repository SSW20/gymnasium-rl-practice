#include "Duel/DuelRules.h"

#include "Animation/AnimMontage.h"
#include "AnimNotifyState_AttackTrace.h"
#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace DuelRules
{
// Environment the tables were trained in (chain tk, evaluation conditions).
constexpr float SingleScale = 1.3f;
constexpr float ComboTotalCap = 2.0f;
constexpr float RepeatScale = 0.5f;
constexpr float GuardBreak = 3.0f;
constexpr float DodgePunish = 4.0f;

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

void Prepare(ACombatCharacter& Character)
{
	Character.GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	if (UAnimInstance* Instance = Anim(Character)) Instance->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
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

UAnimMontage* PlayAttack(ACombatCharacter& Character, int32 Action, FFighterLog& Log, float Rate)
{
	if (Action < 5 || Action > 22 || !OpeningAttacks[Action]) return nullptr;
	const FString Path = FString::Printf(TEXT("/Game/DuelPlay/AM_Boss_%s"), OpeningAttacks[Action]);
	auto* Montage = LoadObject<UAnimMontage>(nullptr, *Path);
	UAnimInstance* Instance = Anim(Character);
	if (!Montage || !Instance || Instance->Montage_Play(Montage, Rate) <= 0.f) return nullptr;
	for (int32 Section = 0; Section < Montage->GetNumSections(); ++Section)
	{
		const int32 Next = Instance->Montage_GetNextSectionID(Montage, Section);
		if (Next != INDEX_NONE && Next <= Section)
			Instance->Montage_SetNextSection(Montage->GetSectionName(Section), NAME_None, Montage);
	}
	Log.Attack = Montage;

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

void PunishDodge(ACombatCharacter& Attacker)
{
	const UAnimInstance* Instance = Anim(Attacker);
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (!Active) return;
	Attacker.ExtraPostureLoss(DodgePunish * (AttackClass(Active) >= 1 ? 1.f : 0.5f));
}
}
