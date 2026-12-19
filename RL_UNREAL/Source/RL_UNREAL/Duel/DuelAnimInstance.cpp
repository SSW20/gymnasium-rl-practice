#include "Duel/DuelAnimInstance.h"

#include "HAL/IConsoleManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "CombatCharacter.h"
#include "Animation/AnimMontage.h"

static TAutoConsoleVariable<float> CVarDuelLocoTurnRate(TEXT("duel.LocoDirectionRate"), 540.f,
	TEXT("Degrees per second the locomotion blend direction follows the input (the blend space eases on top)."));

static TAutoConsoleVariable<int32> CVarDuelFootLock(TEXT("duel.FootLock"), 1,
	TEXT("1: a foot the animation sets down stays planted in the world (leg IK) until the animation lifts it, so blends that gather or spread the stance (idle <-> walk, attack -> walk) step instead of sliding. Needs the AnimBP's leg IK (duel.BuildAnimBP footlock)."));
static TAutoConsoleVariable<float> CVarDuelFootLockHeight(TEXT("duel.FootLockHeight"), 10.5f, TEXT("Animated ankle (ik_foot) height (cm) under which a foot plants (the clips: 4-9 down, 14-23 swinging)."));
static TAutoConsoleVariable<float> CVarDuelFootReleaseHeight(TEXT("duel.FootReleaseHeight"), 13.f, TEXT("Animated ankle height (cm) over which a planted foot lets go."));
static TAutoConsoleVariable<float> CVarDuelFootMaxStretch(TEXT("duel.FootMaxStretch"), 22.f, TEXT("A planted foot steps over to the animation's foot when that has moved this far away (cm, horizontal); one foot steps at a time."));
static TAutoConsoleVariable<float> CVarDuelFootStepTime(TEXT("duel.FootStepTime"), 0.22f, TEXT("Seconds a planted foot the animation slid away (past duel.FootMaxStretch) takes to step over to it."));
static TAutoConsoleVariable<float> CVarDuelFootStepHeight(TEXT("duel.FootStepHeight"), 8.f, TEXT("Height (cm) of that step's arc."));
static TAutoConsoleVariable<float> CVarDuelFootLockMaxSpeed(TEXT("duel.FootLockMaxSpeed"), 350.f, TEXT("Over this ground speed (cm/s: lunges, dodges, runs; the walks are 176-260) the feet follow the animation."));
static TAutoConsoleVariable<float> CVarDuelFootReleaseTime(TEXT("duel.FootReleaseTime"), 0.15f, TEXT("Seconds a released foot takes to ease back to the animation (it may not plant again before)."));

void UDuelAnimInstance::SetLocomotion(int32 Mode, float Direction, float Rate)
{
	WantMode = Mode;
	WantDirection = FRotator::NormalizeAxis(Direction);
	WantRate = Rate;
}

bool UDuelAnimInstance::StanceClipPlaying()
{
	// Only the stances and walks hold their feet: attacks, hits, parries and dodges place their own feet (sliding steps among
	// them), and holding those fought the clip (attack slide 50 -> 180 cm/s).
	const UAnimMontage* Montage = GetCurrentActiveMontage();
	if (!Montage) return true;
	if (Montage != StanceMontage.Get())
	{
		StanceMontage = Montage;
		const UAnimSequenceBase* Clip = Montage->SlotAnimTracks.Num() && Montage->SlotAnimTracks[0].AnimTrack.AnimSegments.Num()
			? Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference() : nullptr;
		const FString Name = Clip ? Clip->GetName() : Montage->GetName();
		bStanceClip = Name.Contains(TEXT("_Walk_")) || Name.Contains(TEXT("Idle")) || Name.Contains(TEXT("2Defense")) || Name.Contains(TEXT("2APose"))
			|| (Name.Contains(TEXT("Defense")) && Name.Contains(TEXT("_Loop")));
	}
	return bStanceClip;
}

void UDuelAnimInstance::UpdateFootLock(float DeltaSeconds)
{
	const USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	const ACharacter* Owner = Cast<ACharacter>(GetOwningActor());
	const bool bOn = CVarDuelFootLock.GetValueOnGameThread() != 0 && Mesh && Owner && Owner->GetWorld() && Owner->GetWorld()->IsGameWorld()
		&& Owner->GetCharacterMovement() && Mesh->GetBoneIndex(TEXT("ik_foot_l")) != INDEX_NONE;
	// Lunges, dodges, knockbacks and runs carry the body faster than a planted foot can step after it (and their clips set
	// their own feet): let go, easing back, instead of dragging the leg until it snaps.
	const bool bHold = bOn && !Owner->GetCharacterMovement()->IsFalling() && Owner->GetVelocity().Size2D() <= CVarDuelFootLockMaxSpeed.GetValueOnGameThread()
		&& !(Cast<ACombatCharacter>(Owner) && Cast<ACombatCharacter>(Owner)->GetHealthForShowcase() <= 0.f) && StanceClipPlaying();
	static const FName Bones[2] = {TEXT("ik_foot_l"), TEXT("ik_foot_r")};
	const float ReleaseTime = FMath::Max(0.01f, CVarDuelFootReleaseTime.GetValueOnGameThread());
	const float MaxStretch = CVarDuelFootMaxStretch.GetValueOnGameThread();
	const float StepTime = FMath::Max(0.05f, CVarDuelFootStepTime.GetValueOnGameThread());
	for (int32 i = 0; i < 2; ++i)
	{
		FFoot& Foot = Feet[i];
		const FFoot& Other = Feet[1 - i];
		Foot.Since += DeltaSeconds;
		if (!bOn) { Foot.State = FFoot::Free; Foot.Alpha = 0.f; continue; }
		// The animation's own foot: the ik_foot bone of the last pose (the leg IK moves foot_l / foot_r, never these).
		const FVector Local = Mesh->GetSocketTransform(Bones[i], RTS_Component).GetLocation();
		const FVector World = Mesh->GetComponentTransform().TransformPosition(Local);
		const float Stretch = FVector::Dist2D(World, Foot.Lock);
		if (Foot.State != FFoot::Free && FVector::Dist2D(World, Foot.Target) > 150.f) { Foot.State = FFoot::Free; Foot.Alpha = 0.f; } // teleported (round reset)
		if (Foot.State != FFoot::Free && (!bHold || Stretch > 3.f * MaxStretch)) { Foot.State = FFoot::Free; Foot.Since = 0.f; }
		if (!bHold && Foot.State == FFoot::Free) { Foot.Alpha = FMath::Max(0.f, Foot.Alpha - DeltaSeconds / ReleaseTime); if (Foot.Alpha <= 0.f) Foot.Lock = Foot.Target = World; continue; }
		switch (Foot.State)
		{
		case FFoot::Locked:
			// Hold the foot's place on the ground, its height stays the animation's (a heel lifting before the step lifts the
			// ankle; pinning that too sank the toes into the floor).
			Foot.Target = FVector(Foot.Lock.X, Foot.Lock.Y, World.Z);
			if (Local.Z > CVarDuelFootReleaseHeight.GetValueOnGameThread()) { Foot.State = FFoot::Free; Foot.Since = 0.f; } // the animation steps
			else if (Stretch > MaxStretch && (Other.State != FFoot::Stepping || Stretch > 2.f * MaxStretch))
			{
				// The animation slid this foot away while it stayed down (a blend gathering or spreading the stance): step it
				// over in an arc, one foot at a time, instead of dragging it.
				Foot.State = FFoot::Stepping; Foot.StepFrom = Foot.Lock; Foot.Step = 0.f;
			}
			break;
		case FFoot::Stepping:
		{
			Foot.Step = FMath::Min(1.f, Foot.Step + DeltaSeconds / StepTime);
			Foot.Target = FMath::Lerp(FVector(Foot.StepFrom.X, Foot.StepFrom.Y, World.Z), World, FMath::SmoothStep(0.f, 1.f, Foot.Step))
				+ FVector::UpVector * CVarDuelFootStepHeight.GetValueOnGameThread() * FMath::Sin(PI * Foot.Step);
			if (Foot.Step >= 1.f)
			{
				Foot.Lock = World; Foot.Since = 0.f;
				Foot.State = Local.Z < CVarDuelFootLockHeight.GetValueOnGameThread() ? FFoot::Locked : FFoot::Free;
				if (Foot.State == FFoot::Free) Foot.Alpha = 0.f; // already on the animation's foot
			}
			break;
		}
		default:
			if (Local.Z < CVarDuelFootLockHeight.GetValueOnGameThread() && Foot.Since >= ReleaseTime)
			{
				Foot.State = FFoot::Locked; Foot.Lock = Foot.Target = World; Foot.Since = 0.f;
			}
			break;
		}
		Foot.Alpha = Foot.State != FFoot::Free ? 1.f : FMath::Max(0.f, Foot.Alpha - DeltaSeconds / ReleaseTime);
		if (Foot.State == FFoot::Free && Foot.Alpha <= 0.f) Foot.Lock = Foot.Target = World;
	}
	FootAlphaL = FMath::SmoothStep(0.f, 1.f, Feet[0].Alpha);
	FootAlphaR = FMath::SmoothStep(0.f, 1.f, Feet[1].Alpha);
	FootTargetL = Feet[0].Target;
	FootTargetR = Feet[1].Target;
}

void UDuelAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	UpdateFootLock(DeltaSeconds);
	const bool bWasMoving = IsMoving();
	LocoMode = WantMode;
	LocoRate = WantRate;
	// Starting to move: take the wanted direction at once (the mode switch blends in); while moving, turn toward it.
	if (!bWasMoving || !IsMoving()) { LocoDirection = WantDirection; return; }
	const float Delta = FRotator::NormalizeAxis(WantDirection - LocoDirection);
	const float Step = CVarDuelLocoTurnRate.GetValueOnGameThread() * DeltaSeconds;
	LocoDirection = FRotator::NormalizeAxis(LocoDirection + FMath::Clamp(Delta, -Step, Step));
}

void UDuelAnimInstance::SetClash(const FVector& ComponentOffset, float Alpha)
{
	const USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	if (!Mesh || Alpha <= 0.f) { ClashAlpha = ClashAlphaL = 0.f; return; }
	// The IK effectors are in each hand's own space (offset from the hand as this frame's animation puts it), so the
	// hands follow the clip and only the clash offset is added; the IK keeps each hand's rotation, so the blade moves rigidly.
	const FTransform Right = Mesh->GetSocketTransform(TEXT("hand_r"), RTS_Component);
	const FTransform Left = Mesh->GetSocketTransform(TEXT("hand_l"), RTS_Component);
	ClashOffsetR = Right.InverseTransformVectorNoScale(ComponentOffset);
	ClashOffsetL = Left.InverseTransformVectorNoScale(ComponentOffset);
	// The left hand follows only while it holds the hilt (two-handed grip: the hands ~15 cm apart).
	const float Grip = FMath::Clamp((32.f - FVector::Dist(Right.GetLocation(), Left.GetLocation())) / 12.f, 0.f, 1.f);
	ClashAlpha = FMath::Clamp(Alpha, 0.f, 1.f);
	ClashAlphaL = ClashAlpha * Grip;
}
