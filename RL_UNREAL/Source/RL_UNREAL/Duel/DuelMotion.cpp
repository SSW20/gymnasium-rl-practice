#include "Duel/DuelMotion.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequenceBase.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarDuelMotionArbiter(TEXT("duel.MotionArbiter"), 1,
	TEXT("1: every clip either fighter starts goes through the duel's motion arbiter (priorities, transition blends); 0: played directly as before. Read at spawn."));
static TAutoConsoleVariable<float> CVarDuelMotionBlendScale(TEXT("duel.MotionBlendScale"), 1.f,
	TEXT("Scale on every transition time the arbiter picks."));
static TAutoConsoleVariable<int32> CVarDuelInertialize(TEXT("duel.Inertialize"), 0,
	TEXT("1: transitions are inertial blends instead of crossfades (needs the duel AnimBP's Inertialization node, duel.AnimBP)."));
static TAutoConsoleVariable<float> CVarDuelMotionEndBlend(TEXT("duel.MotionEndBlend"), 0.35f,
	TEXT("Seconds over which an attack's recovery hands over to the base pose at its end (the assets blend out over 0.1-0.25 s)."));
static TAutoConsoleVariable<float> CVarDuelHitHold(TEXT("duel.HitHold"), 0.3f,
	TEXT("A hit reaction is not restarted by another hit during its first this-many seconds."));

namespace DuelMotion
{
namespace
{
UAnimInstance* AnimOf(const ACombatCharacter& Character)
{
	return Character.GetMesh() ? Character.GetMesh()->GetAnimInstance() : nullptr;
}

const TCHAR* Who(const ACombatCharacter& Character)
{
	return Character.IsPlayerControlled() ? TEXT("player") : TEXT("boss");
}

FMontageBlendSettings Settings(float Seconds)
{
	FMontageBlendSettings Blend;
	Blend.Blend.BlendTime = FMath::Max(0.f, Seconds);
	Blend.BlendMode = CVarDuelInertialize.GetValueOnGameThread() != 0 ? EMontageBlendMode::Inertialization : EMontageBlendMode::Standard;
	return Blend;
}

/** Transition time from what plays now to what starts (callers' requests are the floor). Guard and parry keep their own
 *  tuned blends; walk loops, attacks and reactions got blends of 0.04-0.2 s that popped from unrelated poses. */
float ChooseBlend(ECombatMotion From, ECombatMotion To, float Requested)
{
	float Blend = Requested;
	switch (To)
	{
	case ECombatMotion::Death:      Blend = FMath::Max(Requested, 0.2f); break;
	case ECombatMotion::Groggy:     Blend = FMath::Max(Requested, 0.12f); break;
	case ECombatMotion::Hit:        Blend = FMath::Max(Requested, From == ECombatMotion::Hit ? 0.15f : 0.10f); break;
	case ECombatMotion::GuardHit:   Blend = FMath::Max(Requested, 0.08f); break;
	case ECombatMotion::Attack:
	case ECombatMotion::Dodge:      Blend = FMath::Max(Requested, From == ECombatMotion::Locomotion ? 0.22f : 0.15f); break;
	case ECombatMotion::Locomotion: Blend = FMath::Max(Requested, From == ECombatMotion::Locomotion || From == ECombatMotion::Other ? 0.25f : 0.3f); break;
	default: break;
	}
	return Blend * FMath::Max(0.f, CVarDuelMotionBlendScale.GetValueOnGameThread());
}

/** A stronger motion is not replaced by a weaker one. */
bool Refuse(const ACombatCharacter& Character, ECombatMotion From, ECombatMotion To, float FromPosition)
{
	if (To == ECombatMotion::Death) return false;
	if (From == ECombatMotion::Death) return true;
	// The stagger / deflect stays readable for the whole groggy time (a blow on a staggered fighter used to replace it).
	if (From == ECombatMotion::Groggy && Character.bGroggy && To < ECombatMotion::Groggy) return true;
	if (From == ECombatMotion::Hit && To == ECombatMotion::Hit && FromPosition < CVarDuelHitHold.GetValueOnGameThread()) return true;
	return false;
}

bool Admit(ACombatCharacter& Character, UAnimInstance& Instance, ECombatMotion Kind, const UObject* What, ECombatMotion& From)
{
	From = Current(Character);
	const UAnimMontage* Active = Instance.GetCurrentActiveMontage();
	const float Position = Active ? Instance.Montage_GetPosition(Active) : 0.f;
	if (!Refuse(Character, From, Kind, Position)) return true;
	UE_LOG(LogTemp, Display, TEXT("DuelMetric motionrefused who=%s from=%s to=%s clip=%s at=%.2f"), Who(Character), Name(From), Name(Kind), *GetNameSafe(What), Position);
	return false;
}
}

const TCHAR* Name(ECombatMotion Kind)
{
	switch (Kind)
	{
	case ECombatMotion::Locomotion: return TEXT("walk");
	case ECombatMotion::Guard:      return TEXT("guard");
	case ECombatMotion::Attack:     return TEXT("attack");
	case ECombatMotion::Dodge:      return TEXT("dodge");
	case ECombatMotion::Recoil:     return TEXT("recoil");
	case ECombatMotion::Parry:      return TEXT("parry");
	case ECombatMotion::GuardHit:   return TEXT("guardhit");
	case ECombatMotion::Hit:        return TEXT("hit");
	case ECombatMotion::Groggy:     return TEXT("groggy");
	case ECombatMotion::Death:      return TEXT("death");
	default:                        return TEXT("base");
	}
}

void Install(ACombatCharacter& Character)
{
	if (CVarDuelMotionArbiter.GetValueOnGameThread() == 0) { Character.MotionRouter = nullptr; return; }
	Character.MotionRouter = [](ACombatCharacter& Fighter, ECombatMotion Kind, UAnimSequenceBase* Clip, float BlendIn, float BlendOut, float Rate, int32 Loops, float Start)
	{
		return Play(Fighter, Kind, Clip, BlendIn, BlendOut, Rate, Loops, Start);
	};
}

ECombatMotion Current(const ACombatCharacter& Character)
{
	const UAnimInstance* Instance = AnimOf(Character);
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (!Active) return ECombatMotion::Other;
	return Active == Character.ActiveMotionMontage.Get() ? Character.ActiveMotion : ECombatMotion::Other;
}

UAnimMontage* Play(ACombatCharacter& Character, ECombatMotion Kind, UAnimSequenceBase* Clip, float BlendIn, float BlendOut, float Rate, int32 Loops, float Start)
{
	UAnimInstance* Instance = AnimOf(Character);
	ECombatMotion From;
	if (!Instance || !Clip || !Admit(Character, *Instance, Kind, Clip, From)) return nullptr;
	UAnimMontage* Montage = Instance->PlaySlotAnimationAsDynamicMontage_WithBlendSettings(Clip, TEXT("DefaultSlot"),
		Settings(ChooseBlend(From, Kind, BlendIn)), Settings(BlendOut), Rate, Loops, -1.f, Start);
	if (Montage) { Character.ActiveMotion = Kind; Character.ActiveMotionMontage = Montage; }
	return Montage;
}

UAnimMontage* PlayMontage(ACombatCharacter& Character, ECombatMotion Kind, UAnimMontage* Montage, float Rate)
{
	UAnimInstance* Instance = AnimOf(Character);
	ECombatMotion From;
	if (!Instance || !Montage || !Admit(Character, *Instance, Kind, Montage, From)) return nullptr;
	if (Instance->Montage_PlayWithBlendSettings(Montage, Settings(ChooseBlend(From, Kind, Montage->BlendIn.GetBlendTime())), Rate) <= 0.f) return nullptr;
	Character.ActiveMotion = Kind;
	Character.ActiveMotionMontage = Montage;
	return Montage;
}

void Stop(ACombatCharacter& Character, UAnimMontage* Montage, float BlendOut)
{
	UAnimInstance* Instance = AnimOf(Character);
	if (!Instance || !Montage || !Instance->Montage_IsActive(Montage)) return;
	Instance->Montage_StopWithBlendSettings(Settings(BlendOut * FMath::Max(0.f, CVarDuelMotionBlendScale.GetValueOnGameThread())), Montage);
}

void Tick(ACombatCharacter& Character)
{
	// Attack recoveries end into the base pose: hand over earlier and slower than the assets' 0.1-0.25 s blend-out.
	UAnimInstance* Instance = AnimOf(Character);
	if (!Instance || Current(Character) != ECombatMotion::Attack) return;
	UAnimMontage* Montage = Character.ActiveMotionMontage.Get();
	FAnimMontageInstance* Playing = Montage ? Instance->GetActiveInstanceForMontage(Montage) : nullptr;
	const float End = CVarDuelMotionEndBlend.GetValueOnGameThread();
	if (!Playing || Playing->IsStopped() || End <= Montage->BlendOut.GetBlendTime()) return;
	const float Rate = FMath::Max(0.05f, Playing->GetPlayRate() * Montage->RateScale);
	if ((Montage->GetPlayLength() - Playing->GetPosition()) / Rate <= End)
		Instance->Montage_StopWithBlendSettings(Settings(End), Montage);
}
}
