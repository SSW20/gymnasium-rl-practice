#include "Duel/DuelMotion.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequenceBase.h"
#include "HAL/IConsoleManager.h"
#include "Duel/DuelRules.h"
#include "Duel/DuelAnimInstance.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "AnimNotifyState_AttackTrace.h"
#include "NiagaraComponent.h"
#include "Components/CapsuleComponent.h"

static TAutoConsoleVariable<int32> CVarDuelMotionArbiter(TEXT("duel.MotionArbiter"), 1,
	TEXT("1: every clip either fighter starts goes through the duel's motion arbiter (priorities, transition blends); 0: played directly as before. Read at spawn."));
static TAutoConsoleVariable<float> CVarDuelMotionBlendScale(TEXT("duel.MotionBlendScale"), 1.f,
	TEXT("Scale on every transition time the arbiter picks."));
static TAutoConsoleVariable<int32> CVarDuelInertialize(TEXT("duel.Inertialize"), 1,
	TEXT("1: transitions are inertial blends instead of crossfades (needs the duel AnimBP's Inertialization node, duel.AnimBP)."));
static TAutoConsoleVariable<int32> CVarDuelInertialOverlap(TEXT("duel.InertialOverlap"), 1,
	TEXT("1: a transition requested while the fighter's previous inertial blend is still running (a later frame, within its time) crossfades instead: a second inertialization on top of a running one snapped the pose in 2 frames (walk -> SPAttack02 right after SPAttack01: head 1170 m/s^2, crossfade 70). 0: always inertial."));
static TAutoConsoleVariable<float> CVarDuelMotionEndBlend(TEXT("duel.MotionEndBlend"), 0.35f,
	TEXT("Seconds over which an attack's recovery hands over to the base pose at its end (the assets blend out over 0.1-0.25 s)."));
static TAutoConsoleVariable<float> CVarDuelSettleSpeed(TEXT("duel.SettleSpeed"), 250.f,
	TEXT("Sword-hand speed (cm/s, in the body's own space) below which a swing has followed through: a combo cut or an attack cancel may start."));
static TAutoConsoleVariable<float> CVarDuelSettleMaxWait(TEXT("duel.SettleMaxWait"), 0.35f,
	TEXT("Longest wait (montage seconds after a hit window closed) for the hand to settle before a queued cut runs anyway."));
static TAutoConsoleVariable<int32> CVarDuelLocoPhaseSync(TEXT("duel.LocoPhaseSync"), 1,
	TEXT("1: a new walk / run / guard-walk loop starts at the foot phase the previous loop had reached (normalized time) instead of its first frame."));
static TAutoConsoleVariable<float> CVarDuelHitLowPelvis(TEXT("duel.HitLowPelvis"), 45.f,
	TEXT("A fighter lying low in a dodge (pelvis under this many cm above the capsule's foot: the back roll ends flat on the ground) takes a blow without the standing hit reaction, which crossfaded in and sprang the body 70 cm up off the ground in 0.2 s (head 1600-2800 m/s^2); the damage, the hit stop and the shake stay. 0 = always react."));
static TAutoConsoleVariable<float> CVarDuelHitHold(TEXT("duel.HitHold"), 0.3f,
	TEXT("A hit reaction is not restarted by another hit during its first this-many seconds."));
static TAutoConsoleVariable<float> CVarDuelRecoverTurnTime(TEXT("duel.RecoverTurnTime"), 0.3f,
	TEXT("Montage seconds after an attack's last hit window over which the fighter's turn toward its opponent eases in (DuelMotion::TurnFreedom)."));
static TAutoConsoleVariable<int32> CVarDuelCutSlashFx(TEXT("duel.CutSlashFx"), 1,
	TEXT("1: when an attack is interrupted by a reaction (hit, guard hit, recoil, deflect / guard break, death) its sword-trail effects stop emitting (what is drawn fades), so the trail does not keep painting over the new motion."));

namespace DuelMotion
{
namespace
{
/** Per fighter: the sword hand's speed and a stop waiting for its transition point. */
struct FState
{
	FVector Hand = FVector::ZeroVector;
	bool bHasHand = false;
	float HandSpeed = 0.f;
	TWeakObjectPtr<UAnimMontage> PendingStop;
	float PendingBlend = 0.f;
	double PendingSince = 0.0;
	TFunction<void()> Then;
	/** The running inertial blend: requested at (game time), lasts until. */
	double InertialAt = -1.0;
	double InertialUntil = -1.0;
	double CrossfadeStopAt = -1.0; // a crossfaded stop (dodge tail cut): what starts in the same frame crossfades too
};
TMap<TWeakObjectPtr<const ACombatCharacter>, FState> States;

FState& StateOf(const ACombatCharacter& Character)
{
	for (auto It = States.CreateIterator(); It; ++It) if (!It.Key().IsValid()) It.RemoveCurrent();
	return States.FindOrAdd(TWeakObjectPtr<const ACombatCharacter>(&Character));
}

UAnimInstance* AnimOf(const ACombatCharacter& Character)
{
	return Character.GetMesh() ? Character.GetMesh()->GetAnimInstance() : nullptr;
}

const TCHAR* Who(const ACombatCharacter& Character)
{
	return Character.IsPlayerControlled() ? TEXT("player") : TEXT("boss");
}

static TAutoConsoleVariable<int32> CVarDuelCrossfadeReactions(TEXT("duel.CrossfadeReactions"), 1,
	TEXT("1: reactions out of a fast-moving pose crossfade instead of an inertial blend (the inertial blend shortens itself when the old pose moves fast toward the new one, so they snapped in 2-3 frames whatever their time, head 700-3800 m/s^2): a hit or the posture-break stagger out of a dodge, parry, guard hit or hit; the guard raised out of a hit; the guard hit out of a parry swing; the stagger out of anything."));

static TAutoConsoleVariable<int32> CVarDuelDodgeHitBlend(TEXT("duel.DodgeHitBlend"), 2,
	TEXT("A hit out of a dodge: 0 crossfade while the roll plays on (its local rotations swing past half a turn and the blend flips, hand 2000-4500 m/s^2 ~0.17 s in); 1 inertial (the duel AnimBP's node; Dead Blending coasts the roll out); 2 crossfade with the roll held (duel.DodgeHitRollRate; dodge -> hit body 104-206 against 174-842 rolling on, inertial 858-1058 for the back roll)."));
static TAutoConsoleVariable<float> CVarDuelDodgeHitRollRate(TEXT("duel.DodgeHitRollRate"), 0.f,
	TEXT("duel.DodgeHitBlend 2: play rate of the roll while it fades out under the hit (0 holds it)."));

static TAutoConsoleVariable<int32> CVarDuelCrossfadeWalk(TEXT("duel.CrossfadeWalk"), 2,
	TEXT("1: a walk loop handing over to another walk loop (a new direction; guard walks too) crossfades. Inertial, the new loop's root motion took over at once while the legs still blended out of the old direction, so the planted foot slid (half the walked distance around direction changes). 2: also into a walk loop from anything else (idle, attacks, dodges)."));

/** Transitions that keep their full time as a crossfade (duel.CrossfadeReactions). */
bool CrossfadeOnly(const ACombatCharacter& Character, ECombatMotion From, ECombatMotion To, const UAnimSequenceBase* Clip)
{
	if (CVarDuelCrossfadeWalk.GetValueOnGameThread() >= 2 && (To == ECombatMotion::Locomotion || To == ECombatMotion::Guard) && Clip && Clip->GetName().Contains(TEXT("_Walk_")))
		return true;
	if (CVarDuelCrossfadeWalk.GetValueOnGameThread() != 0 && From == To && (To == ECombatMotion::Locomotion || To == ECombatMotion::Guard)
		&& Clip && Clip->GetName().Contains(TEXT("_Walk_")))
	{
		const UAnimInstance* Instance = AnimOf(Character);
		const UAnimMontage* Now = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
		const UAnimSequenceBase* Old = Now && Now->SlotAnimTracks.Num() && Now->SlotAnimTracks[0].AnimTrack.AnimSegments.Num()
			? Now->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference() : nullptr;
		if (Old && Old->GetName().Contains(TEXT("_Walk_"))) return true;
	}
	if (CVarDuelCrossfadeReactions.GetValueOnGameThread() == 0) return false;
	if (const UWorld* World = Character.GetWorld(); World && FMath::IsNearlyEqual(World->GetTimeSeconds(), StateOf(Character).CrossfadeStopAt, 1e-5)) return true;
	const bool bFast = From == ECombatMotion::Dodge || From == ECombatMotion::Parry || From == ECombatMotion::GuardHit || From == ECombatMotion::Hit;
	switch (To)
	{
	case ECombatMotion::Groggy: return bFast || (Clip && Clip == Character.GroggyClip.Get()); // not the deflect-fail clips (paired)
	case ECombatMotion::Hit:    return bFast && !(From == ECombatMotion::Dodge && CVarDuelDodgeHitBlend.GetValueOnGameThread() == 1);
	case ECombatMotion::Guard:  return From == ECombatMotion::Hit;
	case ECombatMotion::GuardHit: return From == ECombatMotion::Parry; // a blow on the guard during the parry swing (hand 1900-7000 m/s^2)
	default:                    return false;
	}
}

/** Inertial only on the duel AnimBP (it has the Inertialization node; without one the request would snap). */
bool Inertial(const ACombatCharacter& Character)
{
	return CVarDuelInertialize.GetValueOnGameThread() != 0 && Cast<UDuelAnimInstance>(AnimOf(Character)) != nullptr;
}

/** Inertial for a transition requested now (Seconds long) unless another inertial blend from an earlier frame is still running:
 *  then a crossfade (it blends from the pose the running blend shows). Requests in the same frame merge into one blend. */
bool InertialFor(const ACombatCharacter& Character, float Seconds)
{
	if (!Inertial(Character)) return false;
	const UWorld* World = Character.GetWorld();
	if (!World) return true;
	FState& State = StateOf(Character);
	const double Now = World->GetTimeSeconds();
	const bool bSameFrame = FMath::IsNearlyEqual(Now, State.InertialAt, 1e-5);
	if (!bSameFrame && Now < State.InertialUntil && CVarDuelInertialOverlap.GetValueOnGameThread() != 0)
	{
		UE_LOG(LogTemp, Verbose, TEXT("DuelMetric inertialoverlap who=%s left=%.2f"), Who(Character), State.InertialUntil - Now);
		return false;
	}
	if (!bSameFrame) { State.InertialAt = Now; State.InertialUntil = Now; }
	State.InertialUntil = FMath::Max(State.InertialUntil, Now + Seconds);
	return true;
}

/** Normalized time (0..1) of the looping clip the fighter is playing now (walk loop, guard walk), or -1. */
float LoopPhase(const UAnimInstance& Instance)
{
	const UAnimMontage* Active = Instance.GetCurrentActiveMontage();
	if (!Active || Active->SlotAnimTracks.IsEmpty() || Active->SlotAnimTracks[0].AnimTrack.AnimSegments.IsEmpty()) return -1.f;
	const FAnimSegment& Segment = Active->SlotAnimTracks[0].AnimTrack.AnimSegments[0];
	const float Length = Segment.AnimEndTime - Segment.AnimStartTime;
	if (Segment.LoopingCount <= 1 || Length <= 0.f) return -1.f;
	return FMath::Fmod(Instance.Montage_GetPosition(Active), Length) / Length;
}

FMontageBlendSettings Settings(float Seconds, bool bInertial)
{
	FMontageBlendSettings Blend;
	Blend.Blend.BlendTime = FMath::Max(0.f, Seconds);
	Blend.BlendMode = bInertial ? EMontageBlendMode::Inertialization : EMontageBlendMode::Standard;
	// A crossfade eases in and out: a linear weight starts and stops moving at once, a visible kick at both ends.
	Blend.Blend.BlendOption = EAlphaBlendOption::HermiteCubic;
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
	// From a hit reaction the stagger clips start from an unrelated pose (the hit's recoil): 0.12 s read as a jump.
	case ECombatMotion::Groggy:     Blend = FMath::Max(Requested, From == ECombatMotion::Hit || From == ECombatMotion::GuardHit ? 0.2f : 0.12f); break;
	// Hit out of a dodge: the roll's speed stopped within 0.10 s (head 900-3000 m/s^2, the hit clip alone 300). Out of a
	// swing the arms were thrown across in 0.10 s (heavy attack -> hit 700-1200 against 200-540 from a stance).
	case ECombatMotion::Hit:        Blend = FMath::Max(Requested, From == ECombatMotion::Hit ? 0.15f : From == ECombatMotion::Dodge ? 0.2f
		: From == ECombatMotion::Attack ? 0.14f : 0.10f); break;
	// Out of the parry swing the sword was thrown back to the guard in 2-3 frames (hand 1900-7000 m/s^2, a guard hit from the
	// stance 200-500).
	case ECombatMotion::GuardHit:   Blend = FMath::Max(Requested, From == ECombatMotion::Parry ? 0.12f : 0.08f); break;
	case ECombatMotion::Attack:
	case ECombatMotion::Dodge:      Blend = FMath::Max(Requested, From == ECombatMotion::Locomotion ? 0.22f : 0.15f); break;
	case ECombatMotion::Guard:      Blend = From == ECombatMotion::Attack || From == ECombatMotion::Dodge ? FMath::Max(Requested, 0.2f)
		: From == ECombatMotion::Hit ? FMath::Max(Requested, 0.15f) : Requested; break;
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
	if (From == ECombatMotion::Dodge && To == ECombatMotion::Hit && CVarDuelHitLowPelvis.GetValueOnGameThread() > 0.f && Character.GetMesh() && Character.GetCapsuleComponent())
	{
		const float Pelvis = float(Character.GetMesh()->GetSocketLocation(TEXT("pelvis")).Z - (Character.GetActorLocation().Z - Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
		if (Pelvis < CVarDuelHitLowPelvis.GetValueOnGameThread()) return true;
	}
	return false;
}

/** An interrupted attack's sword trails (Niagara systems its notifies attach to the mesh) stop emitting. */
void CutSlashFx(ACombatCharacter& Character, ECombatMotion From, ECombatMotion To)
{
	if (CVarDuelCutSlashFx.GetValueOnGameThread() == 0 || From != ECombatMotion::Attack || !Character.GetMesh()) return;
	if (To != ECombatMotion::Hit && To != ECombatMotion::GuardHit && To != ECombatMotion::Recoil && To != ECombatMotion::Parry
		&& To != ECombatMotion::Groggy && To != ECombatMotion::Death) return;
	int32 Cut = 0;
	// On the body, or moved to the first-person arms' copy (DuelFPArms, a component of the character named FPArms).
	TArray<USceneComponent*> Parents = {Character.GetMesh()};
	TArray<USceneComponent*> Scene;
	Character.GetComponents<USceneComponent>(Scene);
	for (USceneComponent* C : Scene) if (C && C->GetFName() == TEXT("FPArms")) Parents.Add(C);
	for (USceneComponent* Parent : Parents)
		for (USceneComponent* Child : Parent->GetAttachChildren())
			if (UNiagaraComponent* Fx = Cast<UNiagaraComponent>(Child); Fx && Fx->IsActive()) { Fx->Deactivate(); ++Cut; }
	if (Cut) UE_LOG(LogTemp, Display, TEXT("DuelMetric slashfxcut who=%s to=%s count=%d"), Who(Character), Name(To), Cut);
}

bool Admit(ACombatCharacter& Character, UAnimInstance& Instance, ECombatMotion Kind, const UObject* What, ECombatMotion& From)
{
	From = Current(Character);
	// A motion stopped this frame to make room (a cancel stops the attack, then guards) is still what the pose comes from.
	if (From == ECombatMotion::Other && Character.ActiveMotionMontage.IsValid() && Instance.Montage_IsActive(Character.ActiveMotionMontage.Get()))
		From = Character.ActiveMotion;
	const UAnimMontage* Active = Instance.GetCurrentActiveMontage();
	const float Position = Active ? Instance.Montage_GetPosition(Active) : 0.f;
	if (!Refuse(Character, From, Kind, Position)) { CutSlashFx(Character, From, Kind); return true; }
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
	// Changing walk direction (or walk <-> run) swapped loops from their first frame, so the feet jumped to the other step.
	if (Start <= 0.f && Loops > 1 && CVarDuelLocoPhaseSync.GetValueOnGameThread() != 0 && Clip->GetPlayLength() > 0.f)
		if (const float Phase = LoopPhase(*Instance); Phase >= 0.f) Start = Phase * Clip->GetPlayLength();
	if (Kind == ECombatMotion::Hit && From == ECombatMotion::Dodge && CVarDuelDodgeHitBlend.GetValueOnGameThread() == 2)
		if (UAnimMontage* Roll = Instance->GetCurrentActiveMontage()) Instance->Montage_SetPlayRate(Roll, FMath::Max(0.f, CVarDuelDodgeHitRollRate.GetValueOnGameThread()));
	UAnimMontage* Montage = Instance->PlaySlotAnimationAsDynamicMontage_WithBlendSettings(Clip, TEXT("DefaultSlot"),
		[&] { const float In = ChooseBlend(From, Kind, BlendIn); return Settings(In, !CrossfadeOnly(Character, From, Kind, Clip) && InertialFor(Character, In)); }(), Settings(BlendOut, Inertial(Character)), Rate, Loops, -1.f, Start);
	if (Montage) { Character.ActiveMotion = Kind; Character.ActiveMotionMontage = Montage; StateOf(Character).PendingStop.Reset(); }
	// Which clip a dynamic montage (AnimMontage_N) plays, for the per-clip measurements.
	if (Montage && Kind != ECombatMotion::Locomotion)
		UE_LOG(LogTemp, Display, TEXT("DuelMetric motionclip who=%s montage=%s clip=%s"), Who(Character), *Montage->GetName(), *Clip->GetName());
	return Montage;
}

UAnimMontage* PlayMontage(ACombatCharacter& Character, ECombatMotion Kind, UAnimMontage* Montage, float Rate)
{
	UAnimInstance* Instance = AnimOf(Character);
	ECombatMotion From;
	if (!Instance || !Montage || !Admit(Character, *Instance, Kind, Montage, From)) return nullptr;
	const float In = ChooseBlend(From, Kind, Montage->BlendIn.GetBlendTime());
	if (Instance->Montage_PlayWithBlendSettings(Montage, Settings(In, !CrossfadeOnly(Character, From, Kind, nullptr) && InertialFor(Character, In)), Rate) <= 0.f) return nullptr;
	Character.ActiveMotion = Kind;
	Character.ActiveMotionMontage = Montage;
	StateOf(Character).PendingStop.Reset();
	return Montage;
}

void Stop(ACombatCharacter& Character, UAnimMontage* Montage, float BlendOut, bool bCrossfade)
{
	UAnimInstance* Instance = AnimOf(Character);
	if (!Instance || !Montage || !Instance->Montage_IsActive(Montage)) return;
	const float Out = BlendOut * FMath::Max(0.f, CVarDuelMotionBlendScale.GetValueOnGameThread());
	if (bCrossfade && Character.GetWorld()) StateOf(Character).CrossfadeStopAt = Character.GetWorld()->GetTimeSeconds();
	Instance->Montage_StopWithBlendSettings(Settings(Out, !bCrossfade && InertialFor(Character, Out)), Montage);
}

bool Settled(const ACombatCharacter& Character)
{
	const UAnimInstance* Instance = AnimOf(Character);
	if (!Instance || Current(Character) != ECombatMotion::Attack) return true;
	const UAnimMontage* Montage = Character.ActiveMotionMontage.Get();
	const float Position = Instance->Montage_GetPosition(Montage);
	float End = 0.f;
	const float Start = DuelRules::UpcomingHit(Montage, Position, nullptr, &End);
	if (Start > 0.f && Position >= Start - 0.02f && Position <= End) return false; // mid hit window: never
	if (Start > 0.f && Start - Position <= 0.08f) return true;                   // the next window is about to open
	float LastEnd = -1.f;
	for (const FAnimNotifyEvent& Event : Montage->Notifies)
		if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass) && Event.GetTriggerTime() + Event.GetDuration() < Position)
			LastEnd = FMath::Max(LastEnd, Event.GetTriggerTime() + Event.GetDuration());
	if (LastEnd < 0.f) return true; // still winding up: nothing to follow through
	if (Position - LastEnd >= CVarDuelSettleMaxWait.GetValueOnGameThread()) return true;
	const FState* State = States.Find(TWeakObjectPtr<const ACombatCharacter>(&Character));
	return State && State->bHasHand && State->HandSpeed < CVarDuelSettleSpeed.GetValueOnGameThread();
}

float TurnFreedom(const ACombatCharacter& Character)
{
	const UAnimInstance* Instance = AnimOf(Character);
	const UAnimMontage* Montage = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (!Montage || Character.GetHealthForShowcase() <= 0.f) return Montage ? 0.f : 1.f;
	const ECombatMotion Kind = Current(Character);
	if (Kind == ECombatMotion::Locomotion || Kind == ECombatMotion::Guard) return 1.f;
	if (Kind == ECombatMotion::Death) return 0.f;
	const float Position = Instance->Montage_GetPosition(Montage);
	// A stagger / deflect-fail clip holds its facing, then eases back toward the opponent over its last part (it used to
	// stay frozen until the groggy time ran out, then the next attack started 90 deg off).
	if (Kind == ECombatMotion::Groggy && Character.bGroggy)
		return Montage->GetPlayLength() > 0.f ? 0.5f * FMath::SmoothStep(0.7f, 0.95f, Position / Montage->GetPlayLength()) : 0.f;
	if (Kind == ECombatMotion::Attack || Kind == ECombatMotion::Other)
	{
		float LastEnd = -1.f;
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
			if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
				LastEnd = FMath::Max(LastEnd, Event.GetTriggerTime() + Event.GetDuration());
		if (LastEnd >= 0.f)
			return FMath::SmoothStep(0.f, 1.f, (Position - LastEnd) / FMath::Max(0.05f, CVarDuelRecoverTurnTime.GetValueOnGameThread()));
	}
	const float Length = Montage->GetPlayLength();
	return Length > 0.f ? FMath::SmoothStep(0.45f, 0.75f, Position / Length) : 1.f;
}

void StopWhenSettled(ACombatCharacter& Character, UAnimMontage* Montage, float BlendOut, TFunction<void()> Then)
{
	UAnimInstance* Instance = AnimOf(Character);
	if (!Instance || !Montage || !Instance->Montage_IsActive(Montage)) { if (Then) Then(); return; }
	if (Settled(Character))
	{
		Stop(Character, Montage, BlendOut);
		if (Then) Then();
		return;
	}
	FState& State = StateOf(Character);
	State.PendingStop = Montage;
	State.PendingBlend = BlendOut;
	State.PendingSince = Character.GetWorld()->GetTimeSeconds();
	State.Then = MoveTemp(Then);
}

void Tick(ACombatCharacter& Character, float DeltaSeconds)
{
	UAnimInstance* Instance = AnimOf(Character);
	if (!Instance) return;
	FState& State = StateOf(Character);
	const FVector Hand = Character.GetMesh()->GetBoneLocation(TEXT("hand_r"), EBoneSpaces::ComponentSpace);
	if (State.bHasHand && DeltaSeconds > 0.004f) State.HandSpeed = float((Hand - State.Hand).Size() / DeltaSeconds);
	State.Hand = Hand;
	State.bHasHand = DeltaSeconds > 0.004f; // hit stop: no speed from a frozen frame

	if (UAnimMontage* Pending = State.PendingStop.Get())
	{
		if (!Instance->Montage_IsActive(Pending)) { State.PendingStop.Reset(); if (State.Then) State.Then(); State.Then = nullptr; }
		else if (Settled(Character))
		{
			const double Waited = Character.GetWorld()->GetTimeSeconds() - State.PendingSince;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric settledcut who=%s waited=%.2f hand=%.0f"), Who(Character), Waited, State.HandSpeed);
			State.PendingStop.Reset();
			Stop(Character, Pending, State.PendingBlend);
			if (State.Then) State.Then();
			State.Then = nullptr;
		}
	}

	// Attack recoveries end into the base pose: hand over earlier and slower than the assets' 0.1-0.25 s blend-out.
	if (Current(Character) != ECombatMotion::Attack) return;
	UAnimMontage* Montage = Character.ActiveMotionMontage.Get();
	FAnimMontageInstance* Playing = Montage ? Instance->GetActiveInstanceForMontage(Montage) : nullptr;
	const float End = CVarDuelMotionEndBlend.GetValueOnGameThread();
	if (!Playing || Playing->IsStopped() || End <= Montage->BlendOut.GetBlendTime()) return;
	const float Rate = FMath::Max(0.05f, Playing->GetPlayRate() * Montage->RateScale);
	if ((Montage->GetPlayLength() - Playing->GetPosition()) / Rate <= End)
		Instance->Montage_StopWithBlendSettings(Settings(End, InertialFor(Character, End)), Montage);
}
}
