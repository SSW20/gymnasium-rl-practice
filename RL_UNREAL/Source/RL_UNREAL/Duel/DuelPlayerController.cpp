#include "Duel/DuelPlayerController.h"

#include "Animation/AnimInstance.h"
#include "Camera/CameraComponent.h"
#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Duel/DuelGameMode.h"
#include "Duel/DuelRules.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputCoreTypes.h"

using namespace DuelRules;

ADuelGameMode* ADuelPlayerController::Mode() const
{
	return GetWorld() ? Cast<ADuelGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
}

void ADuelPlayerController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	if (ACombatCharacter* Fighter = Cast<ACombatCharacter>(InPawn))
	{
		Prepare(*Fighter);
		// Third person view a few meters behind the shoulder instead of the close camera of the combat template.
		Fighter->GetCameraBoom()->TargetArmLength = 430.f;
		Fighter->GetCameraBoom()->SocketOffset = FVector(0.f, 55.f, 75.f);
		Fighter->bUseControllerRotationYaw = false;
		Fighter->GetCharacterMovement()->bOrientRotationToMovement = false;
		Fighter->GetCharacterMovement()->bUseControllerDesiredRotation = false;
		SetControlRotation(FRotator(-12.0, 180.0, 0.0));
	}
}

bool ADuelPlayerController::CanAct(ACombatCharacter& Fighter) const
{
	if (Fighter.GetHealthForShowcase() <= 0.f || Fighter.bGroggy) return false;
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	return !Active || Fighter.IsGuardMontage(Active);
}

bool ADuelPlayerController::CanCancel(ACombatCharacter& Fighter) const
{
	// Between the first and the last hit window of a multi-hit attack, like the boss's combo decision points.
	ADuelGameMode* Gm = Mode();
	if (!Gm || Fighter.GetHealthForShowcase() <= 0.f || Fighter.bGroggy) return false;
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	const FFighterLog& Log = Gm->PlayerLog;
	if (!Active || Active != Log.Attack.Get() || Log.ChainEnds.Num() < 2) return false;
	const float Position = Instance->Montage_GetPosition(Active);
	return Position >= Log.ChainEnds[0] && Position < Log.ChainEnds.Last();
}

void ADuelPlayerController::FaceBoss(ACombatCharacter& Fighter)
{
	ADuelGameMode* Gm = Mode();
	if (!Gm || !Gm->Boss) return;
	const FVector Direction = (Gm->Boss->GetActorLocation() - Fighter.GetActorLocation()).GetSafeNormal2D();
	if (!Direction.IsNearlyZero()) Fighter.SetActorRotation(Direction.Rotation());
}

void ADuelPlayerController::Attack(ACombatCharacter& Fighter, int32 Action)
{
	ADuelGameMode* Gm = Mode();
	if (!Gm) return;
	const bool bCancel = CanCancel(Fighter);
	if (!CanAct(Fighter) && !bCancel) return;
	if (bCancel) Anim(Fighter)->Montage_Stop(0.2f, Gm->PlayerLog.Attack.Get());
	Fighter.ReleaseDefense();
	bGuardHeld = false;
	FaceBoss(Fighter);
	if (PlayAttack(Fighter, Action, Gm->PlayerLog))
	{
		LastActionText = OpeningAttacks[Action];
		UE_LOG(LogTemp, Display, TEXT("DuelPlayer attack %d %s"), Action, OpeningAttacks[Action]);
	}
}

void ADuelPlayerController::Guard(ACombatCharacter& Fighter)
{
	ADuelGameMode* Gm = Mode();
	const bool bCancel = CanCancel(Fighter);
	if (!CanAct(Fighter) && !bCancel) return;
	if (bCancel && Gm) Anim(Fighter)->Montage_Stop(0.2f, Gm->PlayerLog.Attack.Get());
	FaceBoss(Fighter);
	if (Fighter.PressDefense())
	{
		LastGuardAt = GetWorld()->GetTimeSeconds();
		LastActionText = TEXT("Guard / parry");
	}
}

void ADuelPlayerController::Dodge(ACombatCharacter& Fighter)
{
	ADuelGameMode* Gm = Mode();
	const bool bCancel = CanCancel(Fighter);
	if (!CanAct(Fighter) && !bCancel) return;
	if (bCancel && Gm) Anim(Fighter)->Montage_Stop(0.2f, Gm->PlayerLog.Attack.Get());
	Fighter.ReleaseDefense();
	bGuardHeld = false;
	FaceBoss(Fighter);
	const int32 Direction = IsInputKeyDown(EKeys::A) ? 1 : IsInputKeyDown(EKeys::D) ? 2 : 0;
	if (PlayDodge(Fighter, Direction))
	{
		LastDodgeAt = GetWorld()->GetTimeSeconds();
		LastActionText = Direction == 1 ? TEXT("Dodge left") : Direction == 2 ? TEXT("Dodge right") : TEXT("Dodge back");
		if (Gm && Gm->Boss) PunishDodge(*Gm->Boss);
	}
}

void ADuelPlayerController::PlayerTick(float DeltaSeconds)
{
	Super::PlayerTick(DeltaSeconds);
	ACombatCharacter* Fighter = Cast<ACombatCharacter>(GetPawn());
	ADuelGameMode* Gm = Mode();
	if (!Fighter || !Gm) return;
	if (WasInputKeyJustPressed(EKeys::Enter)) { Gm->Restart(); return; }
	// BeginPlay of the combat character resets the boom to a close 100 cm camera after possession, so keep the over-the-shoulder view every frame.
	if (USpringArmComponent* Boom = Fighter->GetCameraBoom())
	{
		Boom->TargetArmLength = FMath::FInterpTo(Boom->TargetArmLength, 430.f, DeltaSeconds, 6.f);
		Boom->SocketOffset = FVector(0.f, 55.f, 75.f);
		Boom->bDoCollisionTest = false;
		Boom->bEnableCameraRotationLag = false;
	}
	if (Fighter->GetHealthForShowcase() <= 0.f) return;

	// Camera: locked on the boss, or free mouse look.
	if (WasInputKeyJustPressed(EKeys::Tab) || WasInputKeyJustPressed(EKeys::MiddleMouseButton)) bLockOn = !bLockOn;
	if (bLockOn && Gm->Boss)
	{
		const FVector Direction = (Gm->Boss->GetActorLocation() - Fighter->GetActorLocation()).GetSafeNormal2D();
		FRotator Target = Direction.Rotation();
		Target.Pitch = -14.f;
		SetControlRotation(FMath::RInterpTo(GetControlRotation(), Target, DeltaSeconds, 7.f));
	}
	else
	{
		float DeltaX = 0.f, DeltaY = 0.f;
		GetInputMouseDelta(DeltaX, DeltaY);
		AddYawInput(DeltaX * 0.12f);
		AddPitchInput(-DeltaY * 0.12f);
	}

	// Movement (idle only; attacks and dodges move the fighter with root motion).
	if (CanAct(*Fighter) && !Fighter->IsDefending())
	{
		const float Forward = (IsInputKeyDown(EKeys::W) ? 1.f : 0.f) - (IsInputKeyDown(EKeys::S) ? 1.f : 0.f);
		const float Right = (IsInputKeyDown(EKeys::D) ? 1.f : 0.f) - (IsInputKeyDown(EKeys::A) ? 1.f : 0.f);
		if (Forward != 0.f || Right != 0.f) Fighter->DoMove(Right, Forward);
		if (bLockOn) FaceBoss(*Fighter);
	}

	// Guard: hold the right mouse button; pressing it again after a hit or an attack re-enters the guard.
	if (WasInputKeyJustPressed(EKeys::RightMouseButton)) { bGuardHeld = true; Guard(*Fighter); }
	else if (bGuardHeld && IsInputKeyDown(EKeys::RightMouseButton) && !Fighter->IsDefending() && CanAct(*Fighter)) Guard(*Fighter);
	if (!IsInputKeyDown(EKeys::RightMouseButton) && bGuardHeld)
	{
		bGuardHeld = false;
		Fighter->ReleaseDefense();
	}

	if (WasInputKeyJustPressed(EKeys::SpaceBar)) Dodge(*Fighter);

	// Attacks: the same 18 openers the boss picks from.
	if (WasInputKeyJustPressed(EKeys::LeftMouseButton)) { Attack(*Fighter, 8 + (LightIndex++ % 4)); }
	if (WasInputKeyJustPressed(EKeys::E)) { Attack(*Fighter, 12 + (HeavyIndex++ % 6)); }
	if (WasInputKeyJustPressed(EKeys::Q)) { Attack(*Fighter, 20 + (ComboIndex++ % 3)); }
	if (WasInputKeyJustPressed(EKeys::One)) Attack(*Fighter, 5);
	if (WasInputKeyJustPressed(EKeys::Two)) Attack(*Fighter, 6);
	if (WasInputKeyJustPressed(EKeys::Three)) Attack(*Fighter, 7);
	if (WasInputKeyJustPressed(EKeys::R)) Attack(*Fighter, 18);
	if (WasInputKeyJustPressed(EKeys::F)) Attack(*Fighter, 19);
}
