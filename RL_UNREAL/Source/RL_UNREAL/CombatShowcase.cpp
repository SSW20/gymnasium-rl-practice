#include "CombatShowcase.h"
#include "CombatCharacter.h"
#include "BossLockstepComponent.h"
#include "AnimNotifyState_AttackTrace.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TimerManager.h"

namespace
{
struct FDeflectDemo
{
	const TCHAR* Attacker;
	const TCHAR* Defender;
	int32 ContactFrame;
	float Spacing;
	float Lateral;
};

constexpr FDeflectDemo DeflectDemos[] = {
	{TEXT("LAttack_LFail"), TEXT("LAttack_DeflectL90"), 12, 220.f, 40.f},
	{TEXT("LAttack_RFail"), TEXT("LAttack_DeflectR90"), 10, 220.f, 40.f},
	{TEXT("RAttack_LFail"), TEXT("RAttack_DeflectL90"), 5, 100.f, 85.f},
	{TEXT("RAttack_RFail"), TEXT("RAttack_DeflectR90"), 3, 80.f, 85.f},
	{TEXT("LSting_RFail"), TEXT("LSting_DeflectR90"), 10, 35.f, -88.f},
	{TEXT("RSting_LFail"), TEXT("RSting_DeflectL90"), 10, 42.f, 120.f},
};

void PlayAttackOnce(ACombatCharacter& Character, UAnimMontage& Attack)
{
	auto* Anim = Character.GetMesh()->GetAnimInstance();
	if (!Anim || Anim->Montage_Play(&Attack) <= 0.f) return;
	for (int32 Section = 0; Section < Attack.GetNumSections(); ++Section)
	{
		const int32 NextSection = Anim->Montage_GetNextSectionID(&Attack, Section);
		if (NextSection != INDEX_NONE && NextSection <= Section)
		{
			Anim->Montage_SetNextSection(Attack.GetSectionName(Section), NAME_None, &Attack);
		}
	}
	FOnMontageBlendingOutStarted BlendingOut;
	BlendingOut.BindWeakLambda(&Character, [](UAnimMontage* Montage, bool bInterrupted)
	{
		UE_LOG(LogTemp, Display, TEXT("Showcase attack blend-out: %s interrupted=%d"),
			*Montage->GetName(), bInterrupted);
	});
	Anim->Montage_SetBlendingOutDelegate(BlendingOut, &Attack);
}
}

void ACombatShowcase::Label(const FString& Text)
{
	UE_LOG(LogTemp, Display, TEXT("Showcase %s"), *Text);
	if (GEngine) GEngine->AddOnScreenDebugMessage(721, 5.f, FColor::Yellow, Text);
}

void ACombatShowcase::Parried(AActor* Source)
{
	if (ShowcaseMode == 6)
	{
		const float Ms = (GetWorld()->GetTimeSeconds() - AttackParryInputTime) * 1000.f;
		Label(FString::Printf(TEXT("CONTACT +%.0f ms | PARRY | Attack01_1"), Ms));
		return;
	}
	if (!Target->DeflectOverride.Get(false))
	{
		Label(FString::Printf(TEXT("Parry succeeded - %s"),
			Target->ParryReactionOverride ? *Target->ParryReactionOverride->GetName() : TEXT("Parry01 R")));
		return;
	}
	DeflectStart = Target->GetActorLocation();
	Target->GetCharacterMovement()->bRunPhysicsWithNoController = true;
	Target->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	const auto* CombatSource = Cast<ACombatCharacter>(Source);
	Label(FString::Printf(TEXT("Deflect succeeded | %s"),
		*GetNameSafe(CombatSource ? CombatSource->DeflectDefenderReaction.Get() : nullptr)));
}

void ACombatShowcase::BeginPlay()
{
	Super::BeginPlay();
	if (FParse::Param(FCommandLine::Get(), TEXT("BossTrain")))
	{
		TrainingLink = NewObject<UBossLockstepComponent>(this);
		TrainingLink->RegisterComponent();
		TrainingLink->OnAction.AddDynamic(this, &ACombatShowcase::ApplyTrainingAction);
		TrainingLink->OnFailure.AddDynamic(this, &ACombatShowcase::EndTraining);
		GetWorldTimerManager().SetTimer(NextTimer, this, &ACombatShowcase::NextTrainingExchange, 0.5f);
		return;
	}
	GetWorldTimerManager().SetTimer(NextTimer, this, &ACombatShowcase::Next, 0.5f);
}

void ACombatShowcase::NextTrainingExchange()
{
	const FString Previous = Target && PreviousTrainingId ? FString::Printf(TEXT("%d %.3f %.3f %d"),
		PreviousTrainingId, TrainingHealth - Target->GetHealthForShowcase(),
		TrainingPosture - Target->Posture, Attacker->Posture < Attacker->MaxPosture) : TEXT("0 0 0 0");
	if (Attacker) Attacker->Destroy();
	if (Target) Target->Destroy();
	++Scene;
	static const TCHAR* Names[] = {TEXT("Attack04"), TEXT("Attack05"), TEXT("Attack06")};
	const int32 AttackIndex = Scene % 3;
	const bool bClose = Scene / 3 % 2 == 0;
	const bool bLate = Scene / 6 % 2 == 0;
	UClass* Fighter = LoadClass<ACombatCharacter>(nullptr, TEXT("/Game/Variant_Combat/Blueprints/BP_CombatCharacter.BP_CombatCharacter_C"));
	if (!Fighter) { EndTraining(0); return; }
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Attacker = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, FVector(-55, 0, 94), FRotator::ZeroRotator, Spawn);
	Target = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, FVector(bClose ? 55 : 95, 0, 94), FRotator(0,180,0), Spawn);
	if (!Attacker || !Target) { EndTraining(0); return; }
	for (ACombatCharacter* Character : {Attacker.Get(), Target.Get()})
	{
		Character->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Character->GetMesh()->GetAnimInstance()->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
		Character->GetCharacterMovement()->bRunPhysicsWithNoController = true;
	}
	TrainingHealth = Target->GetHealthForShowcase();
	TrainingPosture = Target->Posture;
	const FString Path = FString::Printf(TEXT("/Game/CombatSandbox/AM_Boss_%s"), Names[AttackIndex]);
	UAnimMontage* Attack = LoadObject<UAnimMontage>(nullptr, *Path);
	if (!Attack) { EndTraining(0); return; }
	float Contact = 0.f;
	for (const FAnimNotifyEvent& Event : Attack->Notifies)
	{
		if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) { Contact = Event.GetTriggerTime(); break; }
	}
	if (Contact <= 0.f) { EndTraining(0); return; }
	PlayAttackOnce(*Attacker, *Attack);
	GetWorldTimerManager().SetTimer(AttackTimer, FTimerDelegate::CreateWeakLambda(this, [this, bClose, bLate, Previous]
	{
		if (!TrainingLink->RequestTrainingAction({bClose ? 0 : 1, 0, bLate ? 1 : 0, 0}, Previous)) EndTraining(0);
	}), FMath::Max(0.02f, Contact - (bLate ? 0.055f : 0.28f)), false);
}

void ACombatShowcase::ApplyTrainingAction(int32 DecisionId, int32 Action)
{
	PreviousTrainingId = DecisionId;
	if (Action == 1) Target->PressDefense();
	else if (Action >= 2)
	{
		static const TCHAR* Directions[] = {TEXT("B"), TEXT("L"), TEXT("R")};
		const FString Path = FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/GhostSamurai_APose_Dodge_%s_Root"), Directions[Action - 2]);
		Target->PlayDodge(LoadObject<UAnimSequence>(nullptr, *Path));
	}
	GetWorldTimerManager().SetTimer(NextTimer, this, &ACombatShowcase::NextTrainingExchange, 0.58f);
}

void ACombatShowcase::EndTraining(int32 DecisionId)
{
	FPlatformMisc::RequestExit(false);
}

void ACombatShowcase::Next()
{
	static const TCHAR* Moves[] = {TEXT("Attack04"), TEXT("Attack05"), TEXT("Attack06"), TEXT("Attack07"),
		TEXT("Attack01_1_ALL"), TEXT("Attack02_1_ALL"), TEXT("Attack03_1_ALL"),
		TEXT("SPAttack01"), TEXT("SPAttack02"), TEXT("SPAttack03"), TEXT("SPAttack04"), TEXT("SPAttack05"), TEXT("SPAttack06"),
		TEXT("Dodge_Attack_B"), TEXT("Dodge_Attack_F"), TEXT("Attack01_4_ALL"), TEXT("Attack02_6_ALL"), TEXT("Attack03_5_ALL")};
	if (Target && DeflectStart.IsSet())
	{
		UE_LOG(LogTemp, Display, TEXT("Showcase deflect travel=%.0f cm"),
			FVector::Dist2D(Target->GetActorLocation(), DeflectStart.GetValue()));
		DeflectStart.Reset();
	}
	if (ShowcaseMode && Attacker && Target)
	{
		UE_LOG(LogTemp, Display, TEXT("Showcase travel: attacker=%.1f defender=%.1f cm"),
			FVector::Dist2D(AttackerStart, Attacker->GetActorLocation()), FVector::Dist2D(TargetStart, Target->GetActorLocation()));
	}
	if (Attacker) Attacker->Destroy();
	if (Target) Target->Destroy();
	const int32 CasesPerAttack = ShowcaseMode == 4 ? 6 : ShowcaseMode == 1 ? 3 : 4;
	const bool bDeflectOnly = ShowcaseMode == 5;
	const int32 SceneCount = ShowcaseMode == 6 ? 1 : bDeflectOnly ? UE_ARRAY_COUNT(DeflectDemos) : UE_ARRAY_COUNT(Moves) * CasesPerAttack;
	Scene = (Scene + 1) % SceneCount;
	const FDeflectDemo* Pair = bDeflectOnly ? &DeflectDemos[Scene] : nullptr;
	const int32 AttackIndex = Pair ? 0 : Scene / CasesPerAttack;
	const int32 SceneCase = Pair ? 0 : Scene % CasesPerAttack;
	const int32 Variant = Scene % 4;
	if (auto* PC = GetWorld()->GetFirstPlayerController()) PC->SetViewTarget(this);
	UClass* Fighter = LoadClass<ACombatCharacter>(nullptr, TEXT("/Game/Variant_Combat/Blueprints/BP_CombatCharacter.BP_CombatCharacter_C"));
	if (!Fighter) return;
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Attacker = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, FVector(-55,0,94), FRotator::ZeroRotator, Spawn);
	const int32 TargetYaw = ShowcaseMode == 2 ? 180 - 90 * SceneCase :
		(ShowcaseMode == 0 && !Variant ? 180 + 90 * (AttackIndex % 4) : 180);
	const FVector TargetPosition = Pair ? FVector(Pair->Spacing - 55.f, Pair->Lateral, 94) : FVector(55, 0, 94);
	Target = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, TargetPosition, FRotator(0,TargetYaw,0), Spawn);
	if (!Attacker || !Target) return;
	AttackerStart = Attacker->GetActorLocation();
	TargetStart = Target->GetActorLocation();
	Target->DeflectOverride = Pair != nullptr;
	for (ACombatCharacter* Character : {Attacker.Get(), Target.Get()})
	{
		Character->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		if (ShowcaseMode == 0) Character->GetCharacterMovement()->DisableMovement();
		else
		{
			auto* Movement = Character->GetCharacterMovement();
			Movement->bRunPhysicsWithNoController = true;
			Movement->SetMovementMode(MOVE_Walking);
			if (auto* Anim = Character->GetMesh()->GetAnimInstance())
				Anim->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
		}
	}
	Target->OnParrySucceeded.AddDynamic(this, &ACombatShowcase::Parried);
	if (Pair)
	{
		// Let root motion travel through the paired spacing without capsule depenetration.
		// The attack still uses the separate melee sphere sweep against the defender.
		Attacker->GetCapsuleComponent()->IgnoreActorWhenMoving(Target, true);
		Target->GetCapsuleComponent()->IgnoreActorWhenMoving(Attacker, true);
		for (ACombatCharacter* Character : {Attacker.Get(), Target.Get()})
		{
			Character->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
			Character->GetMesh()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
		}
		const FString AttackerPath = FString::Printf(TEXT("/Game/CombatSandbox/AS_Deflect_Attacker_%s"), Pair->Attacker);
		const FString DefenderPath = FString::Printf(
			TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Deflect/Root/GhostSamurai_%s_Root"), Pair->Defender);
		Attacker->DeflectedAttackerReaction = LoadObject<UAnimSequence>(nullptr, *AttackerPath);
		Target->GuardPose = nullptr;
		Attacker->DeflectDefenderReaction = LoadObject<UAnimSequence>(nullptr, *DefenderPath);
		const float Contact = Pair->ContactFrame / 30.f;
		Attacker->DeflectedAttackerStart = Contact;
		Label(FString::Printf(TEXT("%s | %s"), Pair->Attacker, Pair->Defender));
		if (Attacker->DeflectedAttackerReaction && Attacker->DeflectDefenderReaction)
		{
			Attacker->GetMesh()->GetAnimInstance()->PlaySlotAnimationAsDynamicMontage(
				Attacker->DeflectedAttackerReaction, TEXT("DefaultSlot"), 0.10f, 0.15f);
			GetWorldTimerManager().SetTimer(InputTimer, FTimerDelegate::CreateWeakLambda(this,
				[this]{
					const bool bArmed = Target->TryStartParry();
					UE_LOG(LogTemp, Verbose, TEXT("Deflect demo armed=%d"), bArmed);
				}), Contact - 0.05f, false);
			GetWorldTimerManager().SetTimer(AttackTimer, FTimerDelegate::CreateWeakLambda(this,
				[this]{
					UE_LOG(LogTemp, Verbose, TEXT("Deflect demo trace socket=%s attacker=%s target=%s"),
						*Attacker->GetMesh()->GetSocketLocation(TEXT("ik_hand_gun")).ToCompactString(),
						*Attacker->GetActorLocation().ToCompactString(), *Target->GetActorLocation().ToCompactString());
					Attacker->DoAttackTrace(TEXT("ik_hand_gun"));
				}), Contact, false);
		}
		GetWorldTimerManager().SetTimer(NextTimer, this, &ACombatShowcase::Next, 3.4f);
		return;
	}
	const FString Name = FString::Printf(TEXT("AM_Boss_%s"), Moves[AttackIndex]);
	UAnimMontage* Attack = LoadObject<UAnimMontage>(nullptr, *(TEXT("/Game/CombatSandbox/")+Name+TEXT(".")+Name));
	if (!Attack) return;
	if (ShowcaseMode == 6)
	{
		Target->ParryReactionOverride = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Attack/GhostSamurai_APose_Attack01_1_ALL_Root"));
		if (!Target->ParryReactionOverride) return;
		Target->ParryReactionStart = 0.17f;
		Target->PlayGuardPose();
		SourceHealthBeforeParry = Attacker->GetHealthForShowcase();
		Label(TEXT("PARRAYATTACK | Attack04 incoming"));
		for (const FAnimNotifyEvent& Event : Attack->Notifies)
		{
			if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
			const float Contact = Event.GetTriggerTime();
			GetWorldTimerManager().SetTimer(InputTimer, FTimerDelegate::CreateWeakLambda(this, [this]{
				AttackParryInputTime = GetWorld()->GetTimeSeconds();
				if (Target->PressAttackParry()) Label(TEXT("PRESS | SWING STARTED | PARRY WINDOW OPEN"));
			}), Contact - 0.05f, false);
			GetWorldTimerManager().SetTimer(AttackTimer, FTimerDelegate::CreateWeakLambda(this, [this]{
				UGameplayStatics::SetGlobalTimeDilation(this, 0.125f);
			}), Contact - 0.10f, false);
			GetWorldTimerManager().SetTimer(SpeedTimer, FTimerDelegate::CreateWeakLambda(this, [this]{
				UGameplayStatics::SetGlobalTimeDilation(this, 1.f);
				UE_LOG(LogTemp, Display, TEXT("PARRAYATTACK attacker HP %.2f -> %.2f"),
					SourceHealthBeforeParry, Attacker->GetHealthForShowcase());
			}), Contact + 0.24f, false);
			break;
		}
		PlayAttackOnce(*Attacker, *Attack);
		GetWorldTimerManager().SetTimer(NextTimer, this, &ACombatShowcase::Next, Attack->GetPlayLength() + 1.4f);
		return;
	}
	if (ShowcaseMode != 0)
	{
		const FString Prefix = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/");
		const auto LoadSequence = [&Prefix](const FString& Folder, const FString& Clip)
		{
			return LoadObject<UAnimSequence>(nullptr, *(Prefix + Folder + TEXT("/") + Clip + TEXT(".") + Clip));
		};
		FString Detail;
		if (ShowcaseMode == 2)
		{
			static const TCHAR* Directions[] = {TEXT("Front"), TEXT("Right"), TEXT("Back"), TEXT("Left")};
			Detail = FString::Printf(TEXT("Hit | %s"), Directions[SceneCase]);
		}
		else if (ShowcaseMode == 3)
		{
			const TCHAR* Side = SceneCase < 2 ? TEXT("R") : TEXT("L");
			const FString Clip = FString::Printf(TEXT("GhostSamurai_Defense%s_Loop_Root"), Side);
			Target->GuardPose = LoadSequence(FString::Printf(TEXT("Defense/Defense%s"), Side), Clip);
			Target->GuardHitOverride = LoadSequence(FString::Printf(TEXT("Defense/Defense%s"), Side),
				FString::Printf(TEXT("GhostSamurai_Defense%s_Hit0%d_Root"), Side, SceneCase % 2 + 1));
			Target->PressGuardOnly();
			Detail = FString::Printf(TEXT("Guard held | %s"), Side);
		}
		else
		{
			UAnimSequence* Dodge = nullptr;
			if (ShowcaseMode == 1)
			{
				static const TCHAR* Directions[] = {TEXT("B"), TEXT("L"), TEXT("R")};
				const FString Clip = FString::Printf(TEXT("GhostSamurai_APose_Dodge_%s_Root"), Directions[SceneCase]);
				Dodge = LoadSequence(TEXT("Dodge"), Clip);
				Detail = FString::Printf(TEXT("Dodge | %s"), Directions[SceneCase]);
			}
			else
			{
				const TCHAR* Side = SceneCase < 3 ? TEXT("R") : TEXT("L");
				const int32 Number = SceneCase % 3 + 1;
				Target->ParryReactionOverride = LoadSequence(FString::Printf(TEXT("Defense/Defense%s"), Side),
					FString::Printf(TEXT("GhostSamurai_Defense%s_Parry0%d_Root"), Side, Number));
				Target->GuardPose = LoadSequence(FString::Printf(TEXT("Defense/Defense%s"), Side),
					FString::Printf(TEXT("GhostSamurai_Defense%s_Loop_Root"), Side));
				Target->PlayGuardPose();
				Detail = FString::Printf(TEXT("Parry0%d %s"), Number, Side);
			}
			for (const FAnimNotifyEvent& Event : Attack->Notifies)
			{
				if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
				GetWorldTimerManager().SetTimer(InputTimer, FTimerDelegate::CreateWeakLambda(this,
					[this, Dodge]{
						if (ShowcaseMode == 1)
						{
							if (Target->PlayDodge(Dodge)) Label(FString::Printf(TEXT("Dodge started: %s"), *GetNameSafe(Dodge)));
						}
						else Target->PressDefense();
					}), FMath::Max(0.01f, Event.GetTriggerTime()-(ShowcaseMode == 1 ? 0.20f : 0.05f)), false);
				break;
			}
		}
		Label(Name + TEXT(" | ") + Detail);
		const float GuardLead = ShowcaseMode == 3 ? 1.0f : 0.f;
		if (GuardLead > 0.f)
		{
			UE_LOG(LogTemp, Display, TEXT("Showcase guard already held at %.3f"), GetWorld()->GetTimeSeconds());
			GetWorldTimerManager().SetTimer(AttackTimer, FTimerDelegate::CreateWeakLambda(this, [this, Attack]{
				UE_LOG(LogTemp, Display, TEXT("Showcase attack starts at %.3f"), GetWorld()->GetTimeSeconds());
				PlayAttackOnce(*Attacker, *Attack);
			}), GuardLead, false);
		}
		else PlayAttackOnce(*Attacker, *Attack);
		GetWorldTimerManager().SetTimer(NextTimer, this, &ACombatShowcase::Next, GuardLead + Attack->GetPlayLength()+1.4f);
		return;
	}
	static const TCHAR* Labels[] = {TEXT(" | Receive hit"), TEXT(" | Parry01"), TEXT(" | Basic parry"), TEXT(" | Back dodge")};
	Label(Name + Labels[Variant]);
	if (Variant)
	{
		for (const FAnimNotifyEvent& Event : Attack->Notifies)
		{
			if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
			{
				GetWorldTimerManager().SetTimer(InputTimer, FTimerDelegate::CreateWeakLambda(this,
					[this, Variant]{
						if (Variant != 3) { Target->PressDefense(); return; }
						auto* Dodge = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/GhostSamurai_APose_Dodge_B_Root.GhostSamurai_APose_Dodge_B_Root"));
						Target->GetCharacterMovement()->bRunPhysicsWithNoController = true;
						Target->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
						if (Target->PlayDodge(Dodge)) Label(TEXT("Back dodge started"));
					}), FMath::Max(0.01f, Event.GetTriggerTime()-(Variant == 3 ? 0.20f : 0.05f)), false);
				break;
			}
		}
	}
	PlayAttackOnce(*Attacker, *Attack);
	GetWorldTimerManager().SetTimer(NextTimer, this, &ACombatShowcase::Next, Attack->GetPlayLength()+1.f);
}
