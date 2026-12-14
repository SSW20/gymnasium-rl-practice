#include "Duel/DuelSound.h"

#include "Algo/Find.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "AnimationRuntime.h"
#include "AnimNotifyState_AttackTrace.h"
#include "CombatCharacter.h"
#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"

static TAutoConsoleVariable<int32> CVarDuelSound(TEXT("duel.Sound"), 1, TEXT("1: the duel's sounds; 0: silent."));
static TAutoConsoleVariable<float> CVarDuelSoundVolume(TEXT("duel.SoundVolume"), 1.f, TEXT("Volume of every duel sound."));
static TAutoConsoleVariable<float> CVarDuelSoundWind(TEXT("duel.SoundWind"), 0.35f, TEXT("Volume of the wind behind the duel (0 = none). Read when the level starts."));
static TAutoConsoleVariable<float> CVarDuelSoundSteps(TEXT("duel.SoundSteps"), 0.9f, TEXT("Volume of the footsteps."));

namespace
{
// Where the blade is fastest in the swing files (SWING_PEAK in Tools/make_duel_sounds.py).
constexpr float SwingPeak = 0.16f;
// A swing sounds from this long before its hit window. The boss's holds (delays, feints) stop the blade earlier than that.
constexpr float SwingLead = 0.10f;
// The engine plays a mono file at about a third of its level per speaker; this brings the duel to a usual game level.
constexpr float Master = 1.2f;

struct FFamily { const TCHAR* Name; int32 Count; float Volume; float PitchSpread; };
const FFamily Table[] = {
	{TEXT("Swing_Light"), 4, 0.7f, 0.06f}, {TEXT("Swing_Heavy"), 4, 0.8f, 0.05f},
	{TEXT("Guard"), 6, 0.8f, 0.03f}, {TEXT("Parry"), 6, 0.85f, 0.025f}, {TEXT("Deflect"), 4, 1.f, 0.015f},
	{TEXT("Hit"), 4, 0.95f, 0.06f}, {TEXT("HitHeavy"), 4, 1.f, 0.04f}, {TEXT("Break"), 2, 0.9f, 0.03f},
	{TEXT("Dodge"), 3, 0.85f, 0.06f}, {TEXT("Step"), 6, 1.2f, 0.03f},
	{TEXT("Sheath"), 0, 0.8f, 0.f}, {TEXT("Round_Start"), 0, 0.75f, 0.f}, {TEXT("Round_Win"), 0, 0.8f, 0.f}, {TEXT("Round_Lose"), 0, 0.8f, 0.f},
	{TEXT("Amb_Wind"), 0, 1.f, 0.f},
};

const TCHAR* Who(bool bBoss) { return bBoss ? TEXT("boss") : TEXT("player"); }
}

void UDuelSound::Prepare()
{
	for (const FFamily& Family : Table)
		for (int32 i = 1; i <= FMath::Max(1, Family.Count); ++i)
		{
			const FString Name = Family.Count ? FString::Printf(TEXT("%s_%d"), Family.Name, i) : FString(Family.Name);
			const FString Package = TEXT("/Game/DuelPlay/Audio/") + Name;
			if (!FPackageName::DoesPackageExist(Package)) continue;
			if (USoundBase* Sound = LoadObject<USoundBase>(nullptr, *(Package + TEXT(".") + Name))) 
			{
				Loaded.Add(Sound);
				Families.FindOrAdd(Family.Name).Add(Sound);
				UGameplayStatics::PrimeSound(Sound); // otherwise its first use is 0.1 s late (the data is read then)
			}
		}
	UE_LOG(LogTemp, Display, TEXT("DuelMetric soundload count=%d"), Loaded.Num());
	Attenuation = NewObject<USoundAttenuation>(this);
	FSoundAttenuationSettings& Settings = Attenuation->Attenuation;
	Settings.bAttenuate = true;
	Settings.bSpatialize = true;
	Settings.DistanceAlgorithm = EAttenuationDistanceModel::NaturalSound;
	Settings.AttenuationShape = EAttenuationShape::Sphere;
	Settings.AttenuationShapeExtents = FVector(500.f, 0.f, 0.f); // the camera stands about 3.5 m behind the player
	Settings.FalloffDistance = 4000.f;
	if (const float Volume = CVarDuelSoundWind.GetValueOnGameThread(); Volume > 0.f)
		if ((Wind = Play(TEXT("Amb_Wind"), nullptr, Volume)) != nullptr) Wind->FadeIn(2.f, Wind->VolumeMultiplier);
}

UAudioComponent* UDuelSound::Play(FName Family, const FVector* At, float Volume, float Pitch, const TCHAR* By, float StartTime)
{
	const TArray<USoundBase*>* Sounds = Families.Find(Family);
	if (!Sounds || Sounds->IsEmpty() || CVarDuelSound.GetValueOnGameThread() == 0) return nullptr;
	const FFamily* Entry = Algo::FindByPredicate(Table, [Family](const FFamily& F) { return Family == F.Name; });
	int32& Last = LastPick.FindOrAdd(Family, -1);
	int32 Pick = FMath::RandRange(0, Sounds->Num() - 1);
	if (Pick == Last) Pick = (Pick + 1) % Sounds->Num();
	Last = Pick;
	const float Loud = Volume * Entry->Volume * Master * FMath::Max(0.f, CVarDuelSoundVolume.GetValueOnGameThread());
	const float Tone = Pitch * (1.f + FMath::FRandRange(-Entry->PitchSpread, Entry->PitchSpread));
	USoundBase* Sound = (*Sounds)[Pick];
	UAudioComponent* Component = At ? UGameplayStatics::SpawnSoundAtLocation(this, Sound, *At, FRotator::ZeroRotator, Loud, Tone, StartTime, Attenuation)
		: UGameplayStatics::SpawnSound2D(this, Sound, Loud, Tone, StartTime);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric sound name=%s who=%s vol=%.2f pitch=%.2f from=%.2f audio=%.3f"), *Sound->GetName(), By, Loud, Tone, StartTime, GetWorld()->GetAudioTimeSeconds());
	return Component;
}

void UDuelSound::NoteDeflect() { DeflectAt = GetWorld()->GetRealTimeSeconds(); }

void UDuelSound::Contact(const ACombatCharacter& Defender, const FVector& At, bool bParry, bool bDeflect)
{
	Play(bDeflect ? TEXT("Deflect") : bParry ? TEXT("Parry") : TEXT("Guard"), &At, 1.f, 1.f, Who(!Defender.IsPlayerControlled()));
	Breaks();
}

void UDuelSound::Blow(const ACombatCharacter& Victim, bool bHeavy)
{
	const FVector Chest = Victim.GetMesh()->GetBoneLocation(TEXT("spine_03"));
	Play(bHeavy ? TEXT("HitHeavy") : TEXT("Hit"), &Chest, 1.f, 1.f, Who(!Victim.IsPlayerControlled()));
	Breaks();
}

void UDuelSound::Breaks()
{
	for (int32 i = 0; i < 2; ++i)
	{
		const ACombatCharacter* Character = Fighters[i].Character.Get();
		if (Fighters[i].BreakDue < 0.0 || !Character) continue;
		Fighters[i].BreakDue = -1.0;
		const FVector Chest = Character->GetMesh()->GetBoneLocation(TEXT("spine_03"));
		Play(TEXT("Break"), &Chest, 1.f, 1.f, Who(i == 0));
	}
}

void UDuelSound::Update(ACombatCharacter* Boss, ACombatCharacter* Player)
{
	// From the boss's arrival on: before it the player still gets its duel health (a drop from the template's, not a blow).
	if (Families.IsEmpty() || !Boss || !Player) return;
	Watch(*Boss, Fighters[0], true);
	Watch(*Player, Fighters[1], false);
	const double Now = GetWorld()->GetTimeSeconds();
	if ((Fighters[0].BreakDue >= 0.0 && Now > Fighters[0].BreakDue) || (Fighters[1].BreakDue >= 0.0 && Now > Fighters[1].BreakDue)) Breaks();
}

void UDuelSound::Watch(const ACombatCharacter& Character, FFighter& State, bool bBoss)
{
	const float Hp = Character.GetHealthForShowcase();
	if (State.Character.Get() != &Character) { State = FFighter(); State.Character = &Character; }
	if (Character.bGroggy && !State.bGroggy && GetWorld()->GetRealTimeSeconds() - DeflectAt > 0.5) State.BreakDue = GetWorld()->GetTimeSeconds() + 0.2;
	State.bGroggy = Character.bGroggy;

	UAnimMontage* Motion = Character.ActiveMotionMontage.Get();
	if (Motion != State.Motion.Get())
	{
		State.Motion = Motion;
		const FVector At = Character.GetActorLocation();
		if (Motion && Character.ActiveMotion == ECombatMotion::Dodge) Play(TEXT("Dodge"), &At, 1.f, 1.f, Who(bBoss));
	}
	WatchSwings(Character, State, bBoss);
	if (Hp > 0.f) WatchFeet(Character, State, bBoss);
}

void UDuelSound::WatchSwings(const ACombatCharacter& Character, FFighter& State, bool bBoss)
{
	UAnimInstance* Instance = Character.GetMesh()->GetAnimInstance();
	UAnimMontage* Montage = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	const FAnimMontageInstance* Playing = Montage ? Instance->GetActiveInstanceForMontage(Montage) : nullptr;
	if (!Playing) return;
	if (Playing->GetInstanceID() != State.SwingInstance) { State.SwingInstance = Playing->GetInstanceID(); State.SwingsDone = 0; }
	const float Position = Playing->GetPosition();
	const float Rate = Playing->GetPlayRate() * Montage->RateScale;
	int32 Ordinal = -1;
	for (const FAnimNotifyEvent& Event : Montage->Notifies)
	{
		if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
		if (++Ordinal >= 32) break;
		const float Start = Event.GetTriggerTime();
		if (State.SwingsDone & (1u << Ordinal) || Position < Start - SwingLead || Rate < 0.3f) continue;
		State.SwingsDone |= 1u << Ordinal;
		if (Position > Start + Event.GetDuration()) continue; // jumped over it
		const FString Name = Montage->GetName();
		const bool bHeavy = Name.Contains(TEXT("SPAttack")) || Name.Contains(TEXT("Dodge_Attack"));
		// The file's loudest point, whatever the frame and the play rate: a blow that lands does so ~0.02 s into the window, one
		// that misses has its blade fastest ~0.08 s into it, so the middle suits both.
		const float Until = (Start + FMath::Min(0.055f, 0.6f * Event.GetDuration()) - Position) / Rate;
		const FVector At = Character.GetMesh()->GetBoneLocation(TEXT("hand_r"));
		Play(bHeavy ? TEXT("Swing_Heavy") : TEXT("Swing_Light"), &At, bBoss ? 1.f : 0.85f, bBoss ? 0.94f : 1.04f, Who(bBoss), FMath::Max(0.f, SwingPeak - Until));
	}
}

void UDuelSound::WatchFeet(const ACombatCharacter& Character, FFighter& State, bool bBoss)
{
	static const FName Bones[2][2] = {{TEXT("foot_l"), TEXT("ball_l")}, {TEXT("foot_r"), TEXT("ball_r")}};
	const USkeletalMeshComponent* Mesh = Character.GetMesh();
	if (!State.bSoles)
	{
		// The sole under the heel, the ball and the toe tip, from the reference pose, where the feet stand on z = 0.
		const USkeletalMesh* Asset = Mesh->GetSkeletalMeshAsset();
		if (!Asset) return;
		const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
		for (int32 i = 0; i < 2; ++i)
		{
			const int32 FootBone = Skeleton.FindBoneIndex(Bones[i][0]), BallBone = Skeleton.FindBoneIndex(Bones[i][1]);
			if (FootBone == INDEX_NONE || BallBone == INDEX_NONE) return;
			const FTransform Foot = FAnimationRuntime::GetComponentSpaceTransformRefPose(Skeleton, FootBone);
			const FTransform Ball = FAnimationRuntime::GetComponentSpaceTransformRefPose(Skeleton, BallBone);
			const FVector Ahead = (Ball.GetLocation() - Foot.GetLocation()).GetSafeNormal2D();
			const auto Ground = [](const FVector& P) { return FVector(P.X, P.Y, 0.0); };
			State.Sole[i][0] = Foot.InverseTransformPosition(Ground(Foot.GetLocation() - 5.0 * Ahead));
			State.Sole[i][1] = Ball.InverseTransformPosition(Ground(Ball.GetLocation()));
			State.Sole[i][2] = Ball.InverseTransformPosition(Ground(Ball.GetLocation() + 6.0 * Ahead));
		}
		State.bSoles = true;
	}
	const float Volume = CVarDuelSoundSteps.GetValueOnGameThread();
	const double Now = GetWorld()->GetTimeSeconds();
	const double Delta = GetWorld()->GetDeltaSeconds();
	if (Delta < 1e-4) return;
	const double Floor = Character.GetActorLocation().Z - Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	for (int32 i = 0; i < 2; ++i)
	{
		const FTransform Foot = Mesh->GetSocketTransform(Bones[i][0]), Ball = Mesh->GetSocketTransform(Bones[i][1]);
		const FVector Points[3] = {Foot.TransformPosition(State.Sole[i][0]), Ball.TransformPosition(State.Sole[i][1]), Ball.TransformPosition(State.Sole[i][2])};
		FFoot& S = State.Feet[i];
		const double Low = FMath::Min3(Points[0].Z, Points[1].Z, Points[2].Z) - Floor;
		const double High = FMath::Max3(Points[0].Z, Points[1].Z, Points[2].Z) - Floor;
		// The slower end of the foot: the one it stands on, whether the heel or the toes come down first.
		const double Speed = FMath::Min(FVector::Dist(Points[0], S.Heel), FVector::Dist(Points[1], S.Ball)) / Delta;
		const double Sink = (Low - S.Low) / Delta;
		const bool bSeen = S.bSeen;
		S.bSeen = true; S.Heel = Points[0]; S.Ball = Points[1]; S.Low = Low;
		if (!bSeen) continue;
		if (!S.bSwing)
		{
			S.StoodLow = FMath::Min(S.StoodLow, Low);
			S.StoodHigh = FMath::Min(S.StoodHigh, High);
			if (Speed > 150.0) { S.bSwing = true; S.TopLow = Low; S.TopHigh = High; S.Fastest = Speed; }
			continue;
		}
		S.TopLow = FMath::Max(S.TopLow, Low);
		S.TopHigh = FMath::Max(S.TopHigh, High);
		S.Fastest = FMath::Max(S.Fastest, Speed);
		// It lands when its swing stops near the floor. Height alone does not tell: the toes brush past the floor in the middle of
		// a swing, and the poses stand up to 4 cm apart in height.
		if (Low > 5.0 || Sink > 20.0 || Speed > FMath::Clamp(0.3 * S.Fastest, 90.0, 130.0)) continue;
		// One sound a step: not for a foot that slid or only turned on its toes, nor for the second foot of one landing.
		const bool bStep = S.TopHigh - S.StoodHigh >= 4.0 && S.TopLow - S.StoodLow >= 1.5 && Now - State.StepAt >= 0.15;
		S.bSwing = false; S.StoodLow = Low; S.StoodHigh = High;
		if (!bStep) continue;
		State.StepAt = Now;
		// Walking ~150 cm/s, running ~450, lunges and dodges more.
		const float Pace = float(Character.GetVelocity().Size2D());
		if (Volume > 0.f) Play(TEXT("Step"), &Points[1], Volume * FMath::GetMappedRangeValueClamped(FVector2f(60.f, 600.f), FVector2f(0.35f, 1.f), Pace), bBoss ? 0.92f : 1.f, Who(bBoss));
	}
}
