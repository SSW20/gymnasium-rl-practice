// Copyright Epic Games, Inc. All Rights Reserved.


#include "CombatCharacter.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Animation/AnimMontage.h"
#include "AnimNotifyState_AttackTrace.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Components/CapsuleComponent.h"
#include "Components/WidgetComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedInputComponent.h"
#include "CombatLifeBar.h"
#include "Engine/DamageEvents.h"
#include "TimerManager.h"
#include "Engine/LocalPlayer.h"
#include "CombatPlayerController.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY(LogCombatCharacter);

ACombatCharacter::ACombatCharacter()
{
	static ConstructorHelpers::FObjectFinderOptional<UAnimSequenceBase> FrontHit(
		TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Hit/"
			"GhostSamurai_APose_Hit_F_Root.GhostSamurai_APose_Hit_F_Root"));
	HitReaction = FrontHit.Get();
	for (const TCHAR* Direction : {TEXT("R"), TEXT("B"), TEXT("L")})
	{
		const FString Name = FString::Printf(TEXT("GhostSamurai_APose_Hit_%s_Root"), Direction);
		const FString Path = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Hit/") + Name + TEXT(".") + Name;
		DirectionalHits.Add(LoadObject<UAnimSequenceBase>(nullptr, *Path));
	}
	static ConstructorHelpers::FObjectFinderOptional<UAnimSequenceBase> Parry(
		TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Parry01_Root.GhostSamurai_DefenseR_Parry01_Root"));
	ParrySuccessSequence = Parry.Get();
	static ConstructorHelpers::FObjectFinderOptional<UAnimSequenceBase> Guard(
		TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Loop_Root.GhostSamurai_DefenseR_Loop_Root"));
	GuardPose = Guard.Get();
	for (const TCHAR* Side : {TEXT("R"), TEXT("L")})
	{
		for (int32 Number = 1; Number <= 3; ++Number)
		{
			const FString Folder = FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/Defense%s/"), Side);
			const FString ParryName = FString::Printf(TEXT("GhostSamurai_Defense%s_Parry0%d_Root"), Side, Number);
			BasicParries.Add(LoadObject<UAnimSequenceBase>(nullptr, *(Folder + ParryName + TEXT(".") + ParryName)));
			if (Number <= 2)
			{
				const FString HitName = FString::Printf(TEXT("GhostSamurai_Defense%s_Hit0%d_Root"), Side, Number);
				GuardHits.Add(LoadObject<UAnimSequenceBase>(nullptr, *(Folder + HitName + TEXT(".") + HitName)));
			}
		}
	}
	static ConstructorHelpers::FObjectFinderOptional<UNiagaraSystem> ContactEffect(
		TEXT("/Game/Variant_Combat/VFX/NS_Damage.NS_Damage"));
	DefenseContactEffect = ContactEffect.Get();
	PrimaryActorTick.bCanEverTick = true;

	// bind the attack montage ended delegate
	OnAttackMontageEnded.BindUObject(this, &ACombatCharacter::AttackMontageEnded);

	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(35.0f, 90.0f);

	// Configure character movement
	GetCharacterMovement()->MaxWalkSpeed = 400.0f;

	// create the camera boom
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);

	CameraBoom->TargetArmLength = DefaultCameraDistance;
	CameraBoom->bUsePawnControlRotation = true;
	CameraBoom->bEnableCameraLag = true;
	CameraBoom->bEnableCameraRotationLag = true;

	// create the orbiting camera
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	FollowCamera->bUsePawnControlRotation = false;

	// create the life bar widget component
	LifeBar = CreateDefaultSubobject<UWidgetComponent>(TEXT("LifeBar"));
	LifeBar->SetupAttachment(RootComponent);

	// set the player tag
	Tags.Add(FName("Player"));
}

void ACombatCharacter::Move(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D MovementVector = Value.Get<FVector2D>();

	// route the input
	DoMove(MovementVector.X, MovementVector.Y);
}

void ACombatCharacter::Look(const FInputActionValue& Value)
{
	FVector2D LookAxisVector = Value.Get<FVector2D>();

	// route the input
	DoLook(LookAxisVector.X, LookAxisVector.Y);
}

void ACombatCharacter::ComboAttackPressed()
{
	// route the input
	DoComboAttackStart();
}

void ACombatCharacter::ChargedAttackPressed()
{
	// route the input
	DoChargedAttackStart();
}

void ACombatCharacter::ChargedAttackReleased()
{
	// route the input
	DoChargedAttackEnd();
}

void ACombatCharacter::ToggleCamera()
{
	// call the BP hook
	BP_ToggleCamera();
}

void ACombatCharacter::DoMove(float Right, float Forward)
{
	if (bGroggy || CurrentHP <= 0) return;
	if (GetController() != nullptr)
	{
		// find out which way is forward
		const FRotator Rotation = GetController()->GetControlRotation();
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// get forward vector
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);

		// get right vector 
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

		// add movement 
		AddMovementInput(ForwardDirection, Forward);
		AddMovementInput(RightDirection, Right);
	}
}

void ACombatCharacter::DoLook(float Yaw, float Pitch)
{
	if (GetController() != nullptr)
	{
		// add yaw and pitch input to controller
		AddControllerYawInput(Yaw);
		AddControllerPitchInput(Pitch);
	}
}

void ACombatCharacter::DoComboAttackStart()
{
	if (bGroggy || CurrentHP <= 0) return;
	// are we already playing an attack animation?
	if (bIsAttacking)
	{
		// cache the input time so we can check it later
		CachedAttackInputTime = GetWorld()->GetTimeSeconds();

		return;
	}

	// perform a combo attack
	ComboAttack();
}

void ACombatCharacter::DoComboAttackEnd()
{
	// stub
}

void ACombatCharacter::DoChargedAttackStart()
{
	if (bGroggy || CurrentHP <= 0) return;
	// raise the charging attack flag
	bIsChargingAttack = true;

	if (bIsAttacking)
	{
		// cache the input time so we can check it later
		CachedAttackInputTime = GetWorld()->GetTimeSeconds();

		return;
	}

	ChargedAttack();
}

void ACombatCharacter::DoChargedAttackEnd()
{
	// lower the charging attack flag
	bIsChargingAttack = false;

	// if we've done the charge loop at least once, release the charged attack right away
	if (bHasLoopedChargedAttack)
	{
		CheckChargedAttack();
	}
}

void ACombatCharacter::ResetHP()
{
	// reset the current HP total
	CurrentHP = MaxHP;
	RecoverPosture();
	ReleaseDefense();

	// update the life bar
	LifeBarWidget->SetLifePercentage(1.0f);
}

void ACombatCharacter::ComboAttack()
{
	if (bGroggy || CurrentHP <= 0) return;
	// raise the attacking flag
	bIsAttacking = true;

	// reset the combo count
	ComboCount = 0;

	// notify enemies they are about to be attacked
	NotifyEnemiesOfIncomingAttack();

	// play the attack montage
	if (UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance())
	{
		const float MontageLength = AnimInstance->Montage_Play(ComboAttackMontage, 1.0f, EMontagePlayReturnType::MontageLength, 0.0f, true);

		// subscribe to montage completed and interrupted events
		if (MontageLength > 0.0f)
		{
			// set the end delegate for the montage
			AnimInstance->Montage_SetEndDelegate(OnAttackMontageEnded, ComboAttackMontage);
		}
	}

}

void ACombatCharacter::ChargedAttack()
{
	if (bGroggy || CurrentHP <= 0) return;
	// raise the attacking flag
	bIsAttacking = true;

	// reset the charge loop flag
	bHasLoopedChargedAttack = false;

	// notify enemies they are about to be attacked
	NotifyEnemiesOfIncomingAttack();

	// play the charged attack montage
	if (UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance())
	{
		const float MontageLength = AnimInstance->Montage_Play(ChargedAttackMontage, 1.0f, EMontagePlayReturnType::MontageLength, 0.0f, true);

		// subscribe to montage completed and interrupted events
		if (MontageLength > 0.0f)
		{
			// set the end delegate for the montage
			AnimInstance->Montage_SetEndDelegate(OnAttackMontageEnded, ChargedAttackMontage);
		}
	}
}

void ACombatCharacter::AttackMontageEnded(UAnimMontage* Montage, bool bInterrupted)
{
	// reset the attacking flag
	bIsAttacking = false;

	// check if we have a non-stale cached input
	if (GetWorld()->GetTimeSeconds() - CachedAttackInputTime <= AttackInputCacheTimeTolerance)
	{
		// are we holding the charged attack button?
		if (bIsChargingAttack)
		{
			// do a charged attack
			ChargedAttack();
		}
		else
		{
			// do a regular attack
			ComboAttack();
		}
	}
}

void ACombatCharacter::BeginAttackTraceWindow(const UAnimNotifyState* Window, FName SourceBone)
{
	ActiveAttackTraceWindow = Window;
	ResolvedInAttackWindow.Reset();
	TickAttackTraceWindow(Window, SourceBone);
}

void ACombatCharacter::TickAttackTraceWindow(const UAnimNotifyState* Window, FName SourceBone)
{
	if (CurrentHP > 0.0f && ActiveAttackTraceWindow.Get() == Window && GetMesh()->DoesSocketExist(SourceBone))
	{
		DoAttackTrace(SourceBone);
	}
}

void ACombatCharacter::EndAttackTraceWindow(const UAnimNotifyState* Window)
{
	if (ActiveAttackTraceWindow.Get() == Window)
	{
		ActiveAttackTraceWindow.Reset();
		ResolvedInAttackWindow.Reset();
	}
}

float ACombatCharacter::ComboRampScale() const
{
	// Ordinal of the current hit window of a multi-hit montage: windows that already ended before the playhead.
	UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	const UAnimMontage* Montage = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	if (!Montage) return 1.f;
	const float Position = Anim->Montage_GetPosition(Montage);
	int32 Total = 0, Before = 0;
	for (const FAnimNotifyEvent& Event : Montage->Notifies)
	{
		if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
		++Total;
		if (Event.GetTriggerTime() + Event.GetDuration() < Position) ++Before;
	}
	return Total < 2 ? 1.f : 0.6f + 0.1f * FMath::Min(Before, 4);
}

void ACombatCharacter::DoAttackTrace(FName DamageSourceBone)
{
	if (bGroggy || CurrentHP <= 0) return;
	const UAnimNotifyState* TraceWindow = ActiveAttackTraceWindow.Get();
	// sweep for objects in front of the character to be hit by the attack
	TArray<FHitResult> OutHits;
	TArray<FHitResult> AreaHits;

	// start at the provided socket location, sweep forward
	const FVector TraceStart = GetMesh()->GetSocketLocation(DamageSourceBone);
	const FVector TraceEnd = TraceStart + (GetActorForwardVector() * MeleeTraceDistance);

	// check for pawn and world dynamic collision object types
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_Pawn);
	ObjectParams.AddObjectTypesToQuery(ECC_WorldDynamic);

	// use a sphere shape for the sweep
	FCollisionShape CollisionShape;
	CollisionShape.SetSphere(MeleeTraceRadius);

	// ignore self
	FCollisionQueryParams QueryParams;
	QueryParams.AddIgnoredActor(this);

	GetWorld()->SweepMultiByObjectType(OutHits, TraceStart, TraceEnd, FQuat::Identity, ObjectParams, CollisionShape, QueryParams);
	// Duel special attacks: the slash wave reaches past the blade (a sphere swept forward from the body).
	const UAnimInstance* AreaAnim = GetMesh()->GetAnimInstance();
	if (AreaReach > 0.f && AreaMontage.IsValid() && AreaAnim && AreaAnim->GetCurrentActiveMontage() == AreaMontage.Get())
	{
		const FVector From = GetActorLocation();
		if (GetWorld()->SweepMultiByObjectType(AreaHits, From, From + GetActorForwardVector() * AreaReach, FQuat::Identity, ObjectParams,
			FCollisionShape::MakeSphere(AreaRadius), QueryParams))
			for (const FHitResult& Area : AreaHits)
				if (!OutHits.ContainsByPredicate([&Area](const FHitResult& H) { return H.GetActor() == Area.GetActor(); })) OutHits.Add(Area);
	}
	if (OutHits.Num())
	{
		TSet<AActor*> ParriedInSweep;
		// iterate over each object hit
		for (const FHitResult& CurrentHit : OutHits)
		{
			// check if we've hit a damageable actor
			ICombatDamageable* Damageable = Cast<ICombatDamageable>(CurrentHit.GetActor());

			if (Damageable)
			{
				const TWeakObjectPtr<AActor> TargetActor(CurrentHit.GetActor());
				if ((ActiveAttackTraceWindow.IsValid() && ResolvedInAttackWindow.Contains(TargetActor))
					|| ParriedInSweep.Contains(TargetActor.Get()))
				{
					continue;
				}
				ACombatCharacter* Target = Cast<ACombatCharacter>(CurrentHit.GetActor());
				if (Target && Target->IsDodgeInvulnerable())
				{
					UE_LOG(LogCombatCharacter, Verbose, TEXT("Dodge evaded contact: %s"), *Target->GetName());
					continue;
				}
				if (ActiveAttackTraceWindow.IsValid())
				{
					ResolvedInAttackWindow.Add(TargetActor);
				}
				if (Target && Target->TryDefendContact(this, CurrentHit))
				{
					ParriedInSweep.Add(Target);
					if (bGroggy || (TraceWindow && ActiveAttackTraceWindow.Get() != TraceWindow)) return;
					continue;
				}

				// knock upwards and away from the impact normal
				const FVector Impulse = (CurrentHit.ImpactNormal * -MeleeKnockbackImpulse) + (FVector::UpVector * MeleeLaunchImpulse);

				// pass the damage event to the actor
				LastHitScale = AttackDamageScale * ComboCapScale * (bComboRamp ? ComboRampScale() : 1.f);
				UE_LOG(LogTemp, Display, TEXT("HitScale %.2f"), LastHitScale);
				Damageable->ApplyDamage(MeleeDamage * LastHitScale, this, CurrentHit.ImpactPoint, Impulse);

				// call the BP handler to play effects, etc.
				DealtDamage(MeleeDamage * LastHitScale, CurrentHit.ImpactPoint);
			}
		}
	}
}

void ACombatCharacter::CheckCombo()
{
	// are we playing a non-charge attack animation?
	if (bIsAttacking && !bIsChargingAttack)
	{
		// is the last attack input not stale?
		if (GetWorld()->GetTimeSeconds() - CachedAttackInputTime <= ComboInputCacheTimeTolerance)
		{
			// consume the attack input so we don't accidentally trigger it twice
			CachedAttackInputTime = 0.0f;

			// increase the combo counter
			++ComboCount;

			// do we still have a combo section to play?
			if (ComboCount < ComboSectionNames.Num())
			{
				// notify enemies they are about to be attacked
				NotifyEnemiesOfIncomingAttack();

				// jump to the next combo section
				if (UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance())
				{
					AnimInstance->Montage_JumpToSection(ComboSectionNames[ComboCount], ComboAttackMontage);
				}
			}
		}
	}
}

void ACombatCharacter::CheckChargedAttack()
{
	// raise the looped charged attack flag
	bHasLoopedChargedAttack = true;

	// jump to either the loop or the attack section depending on whether we're still holding the charge button
	if (UAnimInstance* AnimInstance = GetMesh()->GetAnimInstance())
	{
		AnimInstance->Montage_JumpToSection(bIsChargingAttack ? ChargeLoopSection : ChargeAttackSection, ChargedAttackMontage);
	}
}

void ACombatCharacter::NotifyEnemiesOfIncomingAttack()
{
	// sweep for objects in front of the character to be hit by the attack
	TArray<FHitResult> OutHits;

	// start at the actor location, sweep forward
	const FVector TraceStart = GetActorLocation();
	const FVector TraceEnd = TraceStart + (GetActorForwardVector() * DangerTraceDistance);

	// check for pawn object types only
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_Pawn);

	// use a sphere shape for the sweep
	FCollisionShape CollisionShape;
	CollisionShape.SetSphere(DangerTraceRadius);

	// ignore self
	FCollisionQueryParams QueryParams;
	QueryParams.AddIgnoredActor(this);

	if (GetWorld()->SweepMultiByObjectType(OutHits, TraceStart, TraceEnd, FQuat::Identity, ObjectParams, CollisionShape, QueryParams))
	{
		// iterate over each object hit
		for (const FHitResult& CurrentHit : OutHits)
		{
			// check if we've hit a damageable actor
			ICombatDamageable* Damageable = Cast<ICombatDamageable>(CurrentHit.GetActor());

			if (Damageable)
			{
				// notify the enemy
				Damageable->NotifyDanger(GetActorLocation(), this);
			}
		}
	}
}

void ACombatCharacter::ApplyDamage(float Damage, AActor* DamageCauser, const FVector& DamageLocation, const FVector& DamageImpulse)
{
	// pass the damage event to the actor
	FDamageEvent DamageEvent;
	const float ActualDamage = TakeDamage(Damage, DamageEvent, nullptr, DamageCauser);

	// only process knockback and effects if we received nonzero damage
	if (ActualDamage > 0.0f)
	{
		ReleaseDefense();
		if (CurrentHP > 0.f)
		{
			const ACombatCharacter* Attacker = Cast<ACombatCharacter>(DamageCauser);
			LosePosture(HitPostureLoss * (Attacker ? Attacker->LastHitScale : 1.f));
		}
		// apply the knockback impulse
		GetCharacterMovement()->AddImpulse(bFlatKnockback ? FVector(DamageImpulse.X, DamageImpulse.Y, 0.0) : DamageImpulse, true);

		// is the character ragdolling?
		if (GetMesh()->IsSimulatingPhysics())
		{
			// apply an impulse to the ragdoll
			GetMesh()->AddImpulseAtLocation(DamageImpulse * GetMesh()->GetMass(), DamageLocation);
		}

		if (HitContactEffect)
		{
			// Duel: a landed blow is marked at the impact: a short arc cut across the victim's body, tilted like a diagonal
			// slash (alternating sides), its plane square to the attacker's line.
			const FVector At = DamageLocation.IsNearlyZero() ? GetActorLocation() : DamageLocation;
			const FRotator Facing = DamageCauser ? (DamageCauser->GetActorLocation() - GetActorLocation()).Rotation() : GetActorRotation();
			static bool bFlip = false;
			bFlip = !bFlip;
			UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, HitContactEffect, At, FRotator(0.f, Facing.Yaw + 90.f, bFlip ? 35.f : -35.f), FVector(HitEffectScale));
		}
		// pass control to BP to play effects, etc.
		ReceivedDamage(ActualDamage, DamageLocation, DamageImpulse.GetSafeNormal());
		PlayHitReaction(DamageCauser);
	}

}

bool ACombatCharacter::PlayDeathClip()
{
	UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	const AActor* Source = LastDamageSource.Get();
	const bool bBehind = Source && FVector::DotProduct(GetActorForwardVector(), (Source->GetActorLocation() - GetActorLocation()).GetSafeNormal2D()) < -0.3;
	const TArray<TObjectPtr<UAnimSequenceBase>>& Pool = bBehind && DeathFromBehind.Num() ? DeathFromBehind : DeathFromFront;
	if (!Anim || Pool.IsEmpty()) return false;
	UAnimSequenceBase* Clip = Pool[DeathClipOverride >= 0 ? DeathClipOverride % Pool.Num() : FMath::RandRange(0, Pool.Num() - 1)];
	UAnimMontage* Montage = Clip ? PlayMotion(ECombatMotion::Death, Clip, 0.12f, 0.f) : nullptr;
	if (!Montage) return false;
	SetAnimRootMotionTranslationScale(1.f);
	// Hold the last (lying) pose instead of blending back to idle.
	if (FAnimMontageInstance* Instance = Anim->GetActiveInstanceForMontage(Montage)) Instance->bEnableAutoBlendOut = false;
	LocomotionMontage.Reset();
	// Movement stays on while the fall's root motion carries the body; then the capsule is parked.
	GetWorldTimerManager().SetTimer(DeathSettleTimer, FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		GetCharacterMovement()->StopMovementImmediately();
		GetCharacterMovement()->DisableMovement();
	}), DeathSettleSeconds, false);
	UE_LOG(LogCombatCharacter, Display, TEXT("Death clip: %s %s (killer %s)"), *GetName(), *Clip->GetName(), bBehind ? TEXT("behind") : TEXT("front"));
	return true;
}

void ACombatCharacter::HandleDeath()
{
	if (PlayDeathClip())
	{
		LifeBar->SetHiddenInGame(true);
		// Keep the body on the floor well past the fall (the duel restarts the level 4 s after a death).
		GetWorld()->GetTimerManager().SetTimer(RespawnTimer, this, &ACombatCharacter::RespawnCharacter, FMath::Max(RespawnTime, DeathSettleSeconds + 10.f), false);
		return;
	}
	// disable movement while we're dead
	GetCharacterMovement()->DisableMovement();

	// enable full ragdoll physics
	GetMesh()->SetSimulatePhysics(true);

	// hide the life bar
	LifeBar->SetHiddenInGame(true);

	// pull back the camera
	GetCameraBoom()->TargetArmLength = DeathCameraDistance;

	// schedule respawning
	GetWorld()->GetTimerManager().SetTimer(RespawnTimer, this, &ACombatCharacter::RespawnCharacter, RespawnTime, false);
}

void ACombatCharacter::ApplyHealing(float Healing, AActor* Healer)
{
	// stub
}

void ACombatCharacter::NotifyDanger(const FVector& DangerLocation, AActor* DangerSource)
{
	// stub
}

void ACombatCharacter::RespawnCharacter()
{
	// destroy the character and let it be respawned by the Player Controller
	Destroy();
}

void ACombatCharacter::ExtraPostureLoss(float Amount)
{
	LosePosture(Amount);
}

UAnimMontage* ACombatCharacter::PlayDodge(UAnimSequenceBase* Sequence)
{
	UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	if (bGroggy || CurrentHP <= 0.0f || !Anim || !Sequence)
	{
		return nullptr;
	}
	UAnimMontage* Montage = PlayMotion(ECombatMotion::Dodge, Sequence, 0.25f, 0.25f);
	if (Montage)
	{
		ActiveDodge = Montage;
	}
	return Montage;
}

UAnimMontage* ACombatCharacter::PlayMotion(ECombatMotion Kind, UAnimSequenceBase* Clip, float BlendIn, float BlendOut, float Rate, int32 Loops, float Start)
{
	UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	if (!Anim || !Clip) return nullptr;
	if (MotionRouter) return MotionRouter(*this, Kind, Clip, BlendIn, BlendOut, Rate, Loops, Start);
	return Anim->PlaySlotAnimationAsDynamicMontage(Clip, TEXT("DefaultSlot"), BlendIn, BlendOut, Rate, Loops, -1.f, Start);
}

void ACombatCharacter::PlayHitReaction(AActor* Source)
{
	UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	if (CurrentHP <= 0.0f || !Anim || !HitReaction)
	{
		return;
	}
	const UAnimMontage* Active = Anim->GetCurrentActiveMontage();
	// Let the boss complete an ongoing attack. A landed hit can interrupt a dodge.
	if (!bGroggy && !IsPlayerControlled() && !bInterruptOnHitInDuel && Active && Active != ActiveDodge.Get())
	{
		return;
	}
	UAnimSequenceBase* Reaction = HitReaction;
	if (Source && DirectionalHits.Num() == 3)
	{
		const FVector Local = GetActorTransform().InverseTransformPositionNoScale(Source->GetActorLocation());
		int32 Sector = (FMath::RoundToInt(FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X)) / 90.) + 4) % 4;
		if (HitSectorHook) if (const int32 Hooked = HitSectorHook(*this, Source); Hooked >= 0 && Hooked < 4) Sector = Hooked;
		if (Sector && DirectionalHits[Sector - 1]) Reaction = DirectionalHits[Sector - 1];
	}
	if (PlayMotion(ECombatMotion::Hit, Reaction, 0.04f, 0.10f))
	{
		UE_LOG(LogCombatCharacter, Display, TEXT("Hit reaction: %s sequence=%s"),
			*GetName(), *Reaction->GetName());
	}
}

bool ACombatCharacter::IsDodgeInvulnerable() const
{
	const UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	const UAnimMontage* Montage = ActiveDodge.Get();
	if (!Anim || !Montage || !Anim->Montage_IsActive(Montage))
	{
		return false;
	}
	const float Position = Anim->Montage_GetPosition(Montage);
	return Position >= DodgeInvulnerabilityStart && Position < DodgeInvulnerabilityEnd;
}

bool ACombatCharacter::TryStartParry()
{
	const double Now = GetWorld()->GetTimeSeconds();
	const UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	if (bGroggy || DefensePressedAt >= 0 || CurrentHP <= 0.0f || ParryWindowSeconds <= 0.0f || Now < ParryDeadline
		|| bIsAttacking || !Anim || (ActionMontage(Anim) && ActionMontage(Anim) != GuardPoseMontage.Get() && !IsParryReaction(ActionMontage(Anim))))
	{
		return false;
	}
	ParryDeadline = Now + ParryWindowSeconds;
	bParryArmed = true;
	return true;
}

bool ACombatCharacter::PressDefense()
{
	if (!TryStartParry()) return false;
	DefensePressedAt = GetWorld()->GetTimeSeconds();
	PlayGuardPose();
	return true;
}

bool ACombatCharacter::PressAttackParry()
{
	if (!ParryReactionOverride || !PressDefense()) return false;
	auto* Anim = GetMesh()->GetAnimInstance();
	AttackParryAttempt = Anim->PlaySlotAnimationAsDynamicMontage(ParryReactionOverride,
		TEXT("DefaultSlot"), 0.045f, 0.12f, 1.f, 1, -1.f, ParryReactionStart);
	if (!AttackParryAttempt.IsValid())
	{
		ReleaseDefense();
		return false;
	}
	GetWorldTimerManager().SetTimer(AttackParryTimeout, FTimerDelegate::CreateWeakLambda(this, [this]
	{
		if (AttackParryAttempt.IsValid()) ReleaseDefense();
	}), ParryWindowSeconds, false);
	UE_LOG(LogCombatCharacter, Display, TEXT("Attack parry swing started on input: %s offset=%.3f"),
		*ParryReactionOverride->GetName(), ParryReactionStart);
	return true;
}

void ACombatCharacter::ReleaseDefense()
{
	DefensePressedAt = -1.;
	bParryArmed = false;
	GetWorldTimerManager().ClearTimer(AttackParryTimeout);
	if (auto* Attempt = AttackParryAttempt.Get())
	{
		AttackParryAttempt.Reset();
		if (auto* Anim = GetMesh()->GetAnimInstance()) Anim->Montage_Stop(0.08f, Attempt);
	}
	if (auto* Montage = GuardPoseMontage.Get())
	{
		auto* Anim = GetMesh()->GetAnimInstance();
		// Lower the sword with the transition clip when one is set; it never blocks actions (see ActionMontage).
		if (Anim && GuardExit && !bGroggy && CurrentHP > 0.f && !UsesLeftGuard() && Anim->Montage_IsActive(Montage))
			GuardExitMontage = PlayMotion(ECombatMotion::Guard, GuardExit, GuardExitBlendIn, 0.2f);
		else if (Anim) Anim->Montage_Stop(GuardBlendOut, Montage);
		GuardPoseMontage.Reset();
		GuardEnterMontage.Reset();
	}
}

void ACombatCharacter::PressGuardOnly()
{
	if (!PressDefense()) return;
	bParryArmed = false;
}

void ACombatCharacter::PlayGuardPose(float BlendInSeconds, const UAnimMontage* Outgoing, float Start)
{
	if (auto* Anim = GetMesh()->GetAnimInstance(); Anim && GuardPose &&
		(!ActionMontage(Anim) || ActionMontage(Anim) == Outgoing))
	{
		// A fresh raise (no crossfade requested) plays the raise clip once, then crossfades into the loop.
		// Pressed again while the lower clip has barely started: the sword is still up, so go straight back to the loop.
		const UAnimMontage* Exit = GuardExitMontage.Get();
		if (Exit && Anim->Montage_IsActive(Exit) && Anim->Montage_GetPosition(Exit) < 0.25f && BlendInSeconds <= 0.f)
			BlendInSeconds = 0.15f;
		if (GuardEnter && BlendInSeconds <= 0.f && !UsesLeftGuard())
		{
			// The raise clip's blend-out and the loop's blend-in must be equally long, or the base pose shows through mid-crossfade.
			const float Handover = FMath::Max(GuardBlendIn, 0.12f);
			GuardPoseMontage = GuardEnterMontage = PlayMotion(ECombatMotion::Guard, GuardEnter, GuardEnterBlendIn, Handover);
			if (UAnimMontage* Enter = GuardEnterMontage.Get())
			{
				FOnMontageBlendingOutStarted BlendingOut;
				BlendingOut.BindWeakLambda(this, [this, Handover](UAnimMontage* Outgoing, bool bInterrupted)
				{
					if (!bInterrupted && Outgoing == GuardPoseMontage.Get() && DefensePressedAt >= 0. && !bGroggy && CurrentHP > 0.f)
						PlayGuardPose(Handover, Outgoing);
				});
				Anim->Montage_SetBlendingOutDelegate(BlendingOut, Enter);
				UE_LOG(LogCombatCharacter, Display, TEXT("Guard raise started: %s"), *GuardEnter->GetName());
				return;
			}
		}
		GuardEnterMontage.Reset();
		GuardPoseMontage = PlayMotion(ECombatMotion::Guard, GuardPose, FMath::Max(BlendInSeconds, GuardBlendIn), GuardBlendOut, 1.f, 100, Start);
		UE_LOG(LogCombatCharacter, Display, TEXT("Guard pose started: %s"), *GuardPose->GetName());
	}
}

bool ACombatCharacter::TryDefendContact(AActor* Attacker, const FHitResult& Hit)
{
	// Duel stance: a guard on the wrong side neither parries nor blocks.
	if (DefendSideHook && DefensePressedAt >= 0. && !DefendSideHook(*this, Attacker)) return false;
	const bool bParry = TryParryMeleeContact(Attacker);
	if (!bParry && !TryGuardContact(Attacker)) return false;
	FVector EffectAt = Hit.ImpactPoint;
	if (DefendContactHook) DefendContactHook(*this, Attacker, bParry, EffectAt);
	if (bParry && ParryContactEffect)
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, ParryContactEffect, EffectAt, GetActorRotation(), FVector(ParryEffectScale));
	if (DefenseContactEffect)
	{
		const bool bSpawned = UNiagaraFunctionLibrary::SpawnSystemAtLocation(
			this, DefenseContactEffect, EffectAt, Hit.ImpactNormal.Rotation(), FVector(bParry ? 1.f : GuardEffectScale)) != nullptr;
		UE_LOG(LogCombatCharacter, Verbose, TEXT("Defense contact effect: %s spawned=%d"),
			*DefenseContactEffect->GetName(), bSpawned);
	}
	return true;
}

bool ACombatCharacter::TryGuardContact(AActor* Attacker)
{
	auto* Anim = GetMesh()->GetAnimInstance();
	const auto* Active = ActionMontage(Anim);
	if (!Attacker || bGroggy || CurrentHP <= 0 || DefensePressedAt < 0 || bIsAttacking ||
		(Active && Active != GuardPoseMontage.Get() && Active != GuardHitMontage.Get() && !IsParryReaction(Active)) ||
		GetWorld()->GetTimeSeconds() - DefensePressedAt < FMath::Max(GuardStartupSeconds, ParryWindowSeconds) ||
		FVector::DotProduct(GetActorForwardVector(), Attacker->GetActorLocation() - GetActorLocation()) <= 0)
		return false;
	const ACombatCharacter* AttackerCharacter = Cast<ACombatCharacter>(Attacker);
	LosePosture(GuardPostureLoss * (AttackerCharacter ? AttackerCharacter->GuardBreakScale : 1.f));
	if (bGroggy) PlayHitReaction(Attacker);
	else if (Anim && (!Active || Active != GuardHitMontage.Get()))
	{
		auto* Reaction = GuardHitOverride.Get();
		if (!Reaction) Reaction = GuardHits[(UsesLeftGuard() ? 2 : 0) + FMath::RandRange(0, 1)].Get();
		if (Reaction)
		{
			GuardHitMontage = PlayMotion(ECombatMotion::GuardHit, Reaction, 0.04f, 0.08f);
			ReturnToGuardAfter(*Anim, GuardHitMontage.Get());
			UE_LOG(LogCombatCharacter, Display, TEXT("Guard hit reaction: %s"), *Reaction->GetName());
		}
	}
	UE_LOG(LogCombatCharacter, Display, TEXT("Guard contact: %s pose=%s holding=%d posture=%.1f hp=%.2f"),
		*GetName(), *GetNameSafe(GuardPose.Get()), Anim && GuardPoseMontage.IsValid() && Anim->Montage_IsPlaying(GuardPoseMontage.Get()), Posture, CurrentHP);
	return true;
}

const UAnimMontage* ACombatCharacter::ActionMontage(const UAnimInstance* Instance) const
{
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	return Active && (Active == LocomotionMontage.Get() || Active == GuardExitMontage.Get() || Active == TurnInPlaceMontage.Get()) ? nullptr : Active;
}

bool ACombatCharacter::UsesLeftGuard() const
{
	return StanceSide == 1 || (GuardPose && GuardPose->GetFName() == FName(TEXT("GhostSamurai_DefenseL_Loop_Root")));
}

void ACombatCharacter::ReturnToGuardAfter(UAnimInstance& Anim, UAnimMontage* Montage)
{
	if (!Montage) return;
	FOnMontageBlendingOutStarted BlendingOut;
	BlendingOut.BindWeakLambda(this, [this](UAnimMontage* Outgoing, bool bInterrupted)
	{
		if (!bInterrupted && DefensePressedAt >= 0. && !bGroggy && CurrentHP > 0.f)
		{
			const float Crossfade = FMath::Max(0.05f, Outgoing->BlendOut.GetBlendTime());
			PlayGuardPose(Crossfade, Outgoing);
			UE_LOG(LogCombatCharacter, Display, TEXT("Guard return started during blend-out: %.3fs"), Crossfade);
		}
	});
	Anim.Montage_SetBlendingOutDelegate(BlendingOut, Montage);
}

void ACombatCharacter::LosePosture(float Amount, UAnimSequenceBase* BreakClip, float BreakStart, float BreakRate)
{
	Amount *= PostureLossScale;
	if (bGroggy || Amount <= 0 || CurrentHP <= 0) return;
	DuelPostureTaken += FMath::Min(Amount, Posture);
	Posture = FMath::Max(0.f, Posture - Amount);
	if (Posture > 0) return;
	bGroggy = true;
	ReleaseDefense();
	ActiveDodge.Reset();
	ActiveAttackTraceWindow.Reset();
	UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	// The stagger replaces whatever plays (same slot); only without one (or without the duel router) stop everything here.
	if (Anim && (!MotionRouter || !(BreakClip || GroggyClip))) Anim->Montage_Stop(0.05f);
	GetCharacterMovement()->StopMovementImmediately();
	// Playable duel: a guard-break stagger instead of standing idle. Its root motion is scaled down so the fighter stays
	// about where it broke (training had no knockback here); the scale is restored as soon as the stagger ends or is cut.
	UAnimSequenceBase* Clip = BreakClip ? BreakClip : GroggyClip.Get();
	BreakRate = FMath::Max(BreakRate, 0.1f);
	float Hold = GroggySeconds;
	// Unless it comes out of a walk or the guard (poses close to its own guard pose), the stagger blends in over
	// duel.GroggyBlend: 0.12-0.2 s from an attack, a hit reaction or the idle pose read as a snap (head 740-1150 m/s^2
	// against 230 from a guard walk).
	const UAnimMontage* Playing = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	const bool bFromAction = !(Playing && Playing == ActiveMotionMontage.Get()
		&& (ActiveMotion == ECombatMotion::Locomotion || ActiveMotion == ECombatMotion::Guard));
	if (UAnimMontage* Stagger = Anim && Clip ? PlayMotion(ECombatMotion::Groggy, Clip,
		BreakClip ? BreakDeflectBlend : bFromAction ? GroggyActionBlend : 0.08f, 0.25f, BreakClip ? BreakRate : 1.f, 1, BreakClip ? BreakStart : 0.f) : nullptr)
	{
		// The stagger's 3.6 m slide is scaled down; a deflect clip's stumble is the other half of a pair and plays out.
		SetAnimRootMotionTranslationScale(BreakClip ? DeflectRootScale : GroggyRootScale);
		// The stagger ending on its own also ends the posture break (duel.GroggyEndsWithClip): the fixed groggy time outlasted
		// the clip by 0.25-0.42 s, the fighter stood up again and then ignored every input.
		FOnMontageBlendingOutStarted Restore;
		Restore.BindWeakLambda(this, [this](UAnimMontage*, bool bInterrupted)
		{
			SetAnimRootMotionTranslationScale(1.f);
			if (!bInterrupted && bGroggy && bGroggyEndsWithClip && CurrentHP > 0)
			{
				UE_LOG(LogCombatCharacter, Display, TEXT("Groggy ended with its clip: %s left=%.2f"), *GetName(), GetWorldTimerManager().GetTimerRemaining(GroggyTimer));
				RecoverPosture();
			}
		});
		Anim->Montage_SetBlendingOutDelegate(Restore, Stagger);
		// A deflect clip stays helpless to its end: groggy lasts at least that long.
		if (BreakClip) Hold = FMath::Max(Hold, (BreakClip->GetPlayLength() - BreakStart) / BreakRate);
	}
	GetWorldTimerManager().SetTimer(GroggyTimer, this, &ACombatCharacter::RecoverPosture, Hold);
	UE_LOG(LogCombatCharacter, Display, TEXT("Groggy entered: %s clip=%s hold=%.2f"), *GetName(), *GetNameSafe(Clip), Hold);
}

void ACombatCharacter::IgnoreForDeflect(ACombatCharacter& Other, bool bIgnore)
{
	GetCapsuleComponent()->IgnoreActorWhenMoving(&Other, bIgnore);
	Other.GetCapsuleComponent()->IgnoreActorWhenMoving(this, bIgnore);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric deflectpass ignore=%d gap=%.0f"), int32(bIgnore),
		FVector::Dist2D(GetActorLocation(), Other.GetActorLocation()));
}

void ACombatCharacter::RecoverPosture()
{
	GetWorldTimerManager().ClearTimer(GroggyTimer);
	if (CurrentHP <= 0) return;
	Posture = MaxPosture;
	bGroggy = false;
}

bool ACombatCharacter::TryParryMeleeContact(AActor* Attacker)
{
	UAnimInstance* Anim = GetMesh()->GetAnimInstance();
	if (!bParryArmed || GetWorld()->GetTimeSeconds() >= ParryDeadline || CurrentHP <= 0.0f
		|| bIsAttacking || !Anim || !Attacker
		|| (ActionMontage(Anim) && ActionMontage(Anim) != GuardPoseMontage.Get()
			&& ActionMontage(Anim) != AttackParryAttempt.Get() && !IsParryReaction(ActionMontage(Anim))))
	{
		return false;
	}
	const FVector ToAttacker = (Attacker->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
	const double Facing = FVector::DotProduct(GetActorForwardVector(), ToAttacker);
	if (Facing <= 0.0)
	{
		UE_LOG(LogCombatCharacter, Verbose, TEXT("Parry contact outside front arc: %s (dot=%.3f)"),
			*GetName(), Facing);
		return false;
	}
	bParryArmed = false;
	bLastParryDeflected = false;
	auto* CombatSource = Cast<ACombatCharacter>(Attacker);
	int32 Side = -1;
	if (CombatSource)
	{
		// Duel: the parry that empties the attacker's posture is a deflect (its deflect-fail clip instead of the stagger).
		if (bParryKeepsAttack && !CombatSource->bGroggy && CombatSource->Posture <= CombatSource->ParriedPostureLoss * CombatSource->PostureLossScale
			&& CombatSource->BreakDeflectClips.Num() == 2)
		{
			const FVector Blade = CombatSource->GetActorTransform().InverseTransformPositionNoScale(
				CombatSource->GetMesh()->GetSocketLocation(TEXT("weapon_r")));
			Side = Blade.Y >= 0.0 ? 1 : 0;
			CombatSource->LosePosture(CombatSource->ParriedPostureLoss, CombatSource->BreakDeflectClips[Side].Get(),
				CombatSource->BreakDeflectStarts[Side], CombatSource->BreakDeflectRate);
			bLastParryDeflected = CombatSource->bGroggy;
			LastDeflectSide = bLastParryDeflected ? Side : -1;
		}
		else CombatSource->LosePosture(CombatSource->ParriedPostureLoss);
	}
	const bool bDeflect = DeflectOverride.Get(false) && CombatSource &&
		CombatSource->DeflectedAttackerReaction && CombatSource->DeflectDefenderReaction;
	UAnimMontage* ReactionMontage = nullptr;
	if (auto* Attempt = AttackParryAttempt.Get(); Attempt && Anim->Montage_IsPlaying(Attempt))
	{
		ReactionMontage = Attempt;
		AttackParryAttempt.Reset();
		GetWorldTimerManager().ClearTimer(AttackParryTimeout);
		UE_LOG(LogCombatCharacter, Display, TEXT("Attack parry continued at contact: position=%.3f"),
			Anim->Montage_GetPosition(ReactionMontage));
	}
	if (bDeflect)
	{
		auto* SourceAnim = CombatSource->GetMesh()->GetAnimInstance();
		const float Start = CombatSource->DeflectedAttackerStart;
		if (SourceAnim)
		{
			ReactionMontage = Anim->PlaySlotAnimationAsDynamicMontage(
				CombatSource->DeflectDefenderReaction, TEXT("DefaultSlot"), 0.08f, 0.15f);
			if (ReactionMontage && SourceAnim->PlaySlotAnimationAsDynamicMontage(
				CombatSource->DeflectedAttackerReaction, TEXT("DefaultSlot"), 0.10f, 0.15f, 1.f, 1, -1.f, Start))
			{
				CombatSource->ActiveAttackTraceWindow.Reset();
				CombatSource->ResolvedInAttackWindow.Reset();
				UE_LOG(LogCombatCharacter, Display, TEXT("Deflect pair blended: attacker=%s defender=%s start=%.3f"),
					*CombatSource->DeflectedAttackerReaction->GetName(), *CombatSource->DeflectDefenderReaction->GetName(), Start);
			}
		}
	}
	if (!ReactionMontage && bLastParryDeflected && Side >= 0 && DeflectDefenderClips.IsValidIndex(Side) && DeflectDefenderClips[Side])
	{
		// The defender's half of the pair, from the same contact time as the attacker's half: the bundle authored the two
		// clips together from frame 0, so they are in step only at equal times (from frame 0 the blades were 90-125 cm apart).
		ReactionMontage = PlayMotion(ECombatMotion::Parry, DeflectDefenderClips[Side], 0.06f, 0.25f, CombatSource->BreakDeflectRate, 1,
			CombatSource->BreakDeflectStarts[Side]);
		if (ReactionMontage && DeflectPassSeconds > 0.f)
		{
			IgnoreForDeflect(*CombatSource, true);
			TWeakObjectPtr<ACombatCharacter> Other = CombatSource;
			GetWorldTimerManager().SetTimer(DeflectPassTimer, FTimerDelegate::CreateWeakLambda(this, [this, Other]
			{
				if (Other.IsValid()) IgnoreForDeflect(*Other, false);
			}), DeflectPassSeconds, false);
		}
		UE_LOG(LogCombatCharacter, Display, TEXT("Deflect pair: attacker=%s defender=%s rate=%.2f"),
			*GetNameSafe(CombatSource->BreakDeflectClips[Side]), *DeflectDefenderClips[Side]->GetName(), CombatSource->BreakDeflectRate);
	}
	if (!ReactionMontage && bLastParryDeflected && DeflectParryClip)
	{
		ReactionMontage = PlayMotion(ECombatMotion::Parry, DeflectParryClip, 0.06f, 0.25f, 1.f, 1, DeflectParryStart);
		UE_LOG(LogCombatCharacter, Display, TEXT("Deflect reaction: %s"), *DeflectParryClip->GetName());
	}
	if (!ReactionMontage && ParrySuccessSequence)
	{
		auto* Reaction = ParryReactionOverride.Get();
		const int32 Pick = (UsesLeftGuard() ? 3 : 0) + FMath::RandRange(0, 2);
		float Start = ParryReactionOverride ? ParryReactionStart : 0.f;
		if (!Reaction)
		{
			Reaction = BasicParries[Pick].Get();
			if (Reaction && BasicParryStarts.IsValidIndex(Pick)) Start = BasicParryStarts[Pick];
		}
		if (!Reaction) Reaction = ParrySuccessSequence.Get();
		ReactionMontage = PlayMotion(ECombatMotion::Parry, Reaction,
			Start > 0.f ? FMath::Max(0.08f, ParryReactionBlendIn) : ParryReactionBlendIn, 0.25f, ParryReactionRate, 1, Start);
		UE_LOG(LogCombatCharacter, Display, TEXT("Parry reaction: %s"), *Reaction->GetName());
	}
	if (bParryKeepsAttack) ParryReactionMontage = ReactionMontage;
	ReturnToGuardAfter(*Anim, ReactionMontage);
	++DuelParries;
	OnParrySucceeded.Broadcast(Attacker);
	UE_LOG(LogCombatCharacter, Display, TEXT("Parry succeeded: defender=%s montage=%s"),
		*GetName(), *GetNameSafe(Anim->GetCurrentActiveMontage()));
	return true;
}

float ACombatCharacter::TakeDamage(float Damage, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser)
{
	if (CurrentHP <= 0.0f || IsDodgeInvulnerable())
	{
		return 0.0f;
	}

	// reduce the current HP
	Damage = FMath::Clamp(Damage, 0.f, CurrentHP);
	CurrentHP -= Damage;
	DuelDamageTaken += Damage;

	// have we run out of HP?
	if (CurrentHP <= 0.0f)
	{
		LastDamageSource = DamageCauser;
		// die
		HandleDeath();
	}
	else
	{
		// update the life bar
		LifeBarWidget->SetLifePercentage(CurrentHP / MaxHP);
	}

	// return the received damage amount
	return Damage;
}

void ACombatCharacter::Landed(const FHitResult& Hit)
{
	Super::Landed(Hit);

	// is the character still alive?
	if (CurrentHP >= 0.0f)
	{
		// disable ragdoll physics
		GetMesh()->SetPhysicsBlendWeight(0.0f);
	}
}

void ACombatCharacter::BeginPlay()
{
	Super::BeginPlay();

	// get the life bar from the widget component
	LifeBarWidget = Cast<UCombatLifeBar>(LifeBar->GetUserWidgetObject());
	check(LifeBarWidget);

	// initialize the camera
	GetCameraBoom()->TargetArmLength = DefaultCameraDistance;

	// save the relative transform for the mesh so we can reset the ragdoll later
	MeshStartingTransform = GetMesh()->GetRelativeTransform();

	// set the life bar color
	LifeBarWidget->SetBarColor(LifeBarColor);

	// reset HP to maximum
	ResetHP();
}

void ACombatCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	// clear the respawn timer
	GetWorld()->GetTimerManager().ClearTimer(RespawnTimer);
}

void ACombatCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent))
	{
		// Moving
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ACombatCharacter::Move);

		// Looking
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &ACombatCharacter::Look);
		EnhancedInputComponent->BindAction(MouseLookAction, ETriggerEvent::Triggered, this, &ACombatCharacter::Look);

		// Combo Attack
		EnhancedInputComponent->BindAction(ComboAttackAction, ETriggerEvent::Started, this, &ACombatCharacter::ComboAttackPressed);

		// Charged Attack
		EnhancedInputComponent->BindAction(ChargedAttackAction, ETriggerEvent::Started, this, &ACombatCharacter::ChargedAttackPressed);
		EnhancedInputComponent->BindAction(ChargedAttackAction, ETriggerEvent::Completed, this, &ACombatCharacter::ChargedAttackReleased);

		// Camera Side Toggle
		EnhancedInputComponent->BindAction(ToggleCameraAction, ETriggerEvent::Triggered, this, &ACombatCharacter::ToggleCamera);
	}
}

void ACombatCharacter::NotifyControllerChanged()
{
	Super::NotifyControllerChanged();

	// update the respawn transform on the Player Controller
	if (ACombatPlayerController* PC = Cast<ACombatPlayerController>(GetController()))
	{
		PC->SetRespawnTransform(GetActorTransform());
	}
}

