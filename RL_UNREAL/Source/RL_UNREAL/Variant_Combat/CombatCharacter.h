// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "CombatAttacker.h"
#include "CombatDamageable.h"
#include "Animation/AnimInstance.h"
#include "CombatCharacter.generated.h"

class USpringArmComponent;
class UCameraComponent;
class UInputAction;
struct FInputActionValue;
class UCombatLifeBar;
class UWidgetComponent;
class UAnimNotifyState;

DECLARE_LOG_CATEGORY_EXTERN(LogCombatCharacter, Log, All);
class UNiagaraSystem;
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FCombatParrySucceeded, AActor*, Attacker);

/** What a played clip is, for the playable duel's motion arbiter (priority order: later = stronger). */
enum class ECombatMotion : uint8 { Other, Locomotion, Guard, Attack, Dodge, Recoil, Parry, GuardHit, Hit, Groggy, Death };

/**
 *  An enhanced Third Person Character with melee combat capabilities:
 *  - Combo attack string
 *  - Press and hold charged attack
 *  - Damage dealing and reaction
 *  - Death
 *  - Respawning
 */
UCLASS(abstract)
class ACombatCharacter : public ACharacter, public ICombatAttacker, public ICombatDamageable
{
	GENERATED_BODY()

	/** Camera boom positioning the camera behind the character */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	USpringArmComponent* CameraBoom;

	/** Follow camera */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	UCameraComponent* FollowCamera;

	/** Life bar widget component */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	UWidgetComponent* LifeBar;
	
protected:

	/** Jump Input Action */
	UPROPERTY(EditAnywhere, Category ="Input")
	UInputAction* JumpAction;

	/** Move Input Action */
	UPROPERTY(EditAnywhere, Category ="Input")
	UInputAction* MoveAction;

	/** Look Input Action */
	UPROPERTY(EditAnywhere, Category ="Input")
	UInputAction* LookAction;

	/** Mouse Look Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MouseLookAction;

	/** Combo Attack Input Action */
	UPROPERTY(EditAnywhere, Category ="Input")
	UInputAction* ComboAttackAction;

	/** Charged Attack Input Action */
	UPROPERTY(EditAnywhere, Category ="Input")
	UInputAction* ChargedAttackAction;

	/** Toggle Camera Side Input Action */
	UPROPERTY(EditAnywhere, Category ="Input")
	UInputAction* ToggleCameraAction;

	/** Max amount of HP the character will have on respawn */
	UPROPERTY(EditAnywhere, Category="Damage", meta = (ClampMin = 0, ClampMax = 100))
	float MaxHP = 5.0f;

	/** Current amount of HP the character has */
	UPROPERTY(VisibleAnywhere, Category="Damage")
	float CurrentHP = 0.0f;

	/** Life bar widget fill color */
	UPROPERTY(EditAnywhere, Category="Damage")
	FLinearColor LifeBarColor;

	/** Name of the pelvis bone, for damage ragdoll physics */
	UPROPERTY(EditAnywhere, Category="Damage")
	FName PelvisBoneName;

	/** Pointer to the life bar widget */
	UPROPERTY(EditAnywhere, Category="Damage")
	TObjectPtr<UCombatLifeBar> LifeBarWidget;

	/** Max amount of time that may elapse for a non-combo attack input to not be considered stale */
	UPROPERTY(EditAnywhere, Category="Melee Attack", meta = (ClampMin = 0, ClampMax = 5, Units = "s"))
	float AttackInputCacheTimeTolerance = 1.0f;

	/** Time at which an attack button was last pressed */
	float CachedAttackInputTime = 0.0f;

	/** If true, the character is currently playing an attack animation */
	bool bIsAttacking = false;

	/** Distance ahead of the character that melee attack sphere collision traces will extend */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Trace", meta = (ClampMin = 0, ClampMax = 500, Units="cm"))
	float MeleeTraceDistance = 75.0f;

	/** Radius of the sphere trace for melee attacks */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Trace", meta = (ClampMin = 0, ClampMax = 200, Units = "cm"))
	float MeleeTraceRadius = 75.0f;

	/** Distance ahead of the character that enemies will be notified of incoming attacks */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Trace", meta = (ClampMin = 0, ClampMax = 500, Units="cm"))
	float DangerTraceDistance = 300.0f;

	/** Radius of the sphere trace to notify enemies of incoming attacks */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Trace", meta = (ClampMin = 0, ClampMax = 200, Units = "cm"))
	float DangerTraceRadius = 100.0f;

	/** Amount of damage a melee attack will deal */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Damage", meta = (ClampMin = 0, ClampMax = 100))
	float MeleeDamage = 1.0f;

	/** Amount of knockback impulse a melee attack will apply */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Damage", meta = (ClampMin = 0, ClampMax = 1000, Units = "cm/s"))
	float MeleeKnockbackImpulse = 250.0f;

	/** Amount of upwards impulse a melee attack will apply */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Damage", meta = (ClampMin = 0, ClampMax = 1000, Units = "cm/s"))
	float MeleeLaunchImpulse = 300.0f;

	/** AnimMontage that will play for combo attacks */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Combo")
	UAnimMontage* ComboAttackMontage;

	/** Names of the AnimMontage sections that correspond to each stage of the combo attack */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Combo")
	TArray<FName> ComboSectionNames;

	/** Max amount of time that may elapse for a combo attack input to not be considered stale */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Combo", meta = (ClampMin = 0, ClampMax = 5, Units = "s"))
	float ComboInputCacheTimeTolerance = 0.45f;

	/** Index of the current stage of the melee attack combo */
	int32 ComboCount = 0;

	/** AnimMontage that will play for charged attacks */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Charged")
	UAnimMontage* ChargedAttackMontage;

	/** Name of the AnimMontage section that corresponds to the charge loop */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Charged")
	FName ChargeLoopSection;

	/** Name of the AnimMontage section that corresponds to the attack */
	UPROPERTY(EditAnywhere, Category="Melee Attack|Charged")
	FName ChargeAttackSection;

	/** Flag that determines if the player is currently holding the charged attack input */
	bool bIsChargingAttack = false;
	
	/** If true, the charged attack hold check has been tested at least once */
	bool bHasLoopedChargedAttack = false;

	/** Camera boom length while the character is dead */
	UPROPERTY(EditAnywhere, Category="Camera", meta = (ClampMin = 0, ClampMax = 1000, Units = "cm"))
	float DeathCameraDistance = 400.0f;

	/** Camera boom length when the character respawns */
	UPROPERTY(EditAnywhere, Category="Camera", meta = (ClampMin = 0, ClampMax = 1000, Units = "cm"))
	float DefaultCameraDistance = 100.0f;

	/** Time to wait before respawning the character */
	UPROPERTY(EditAnywhere, Category="Respawn", meta = (ClampMin = 0, ClampMax = 10, Units = "s"))
	float RespawnTime = 3.0f;

	/** Attack montage ended delegate */
	FOnMontageEnded OnAttackMontageEnded;

	/** Character respawn timer */
	FTimerHandle RespawnTimer;

	/** Copy of the mesh's transform so we can reset it after ragdoll animations */
	FTransform MeshStartingTransform;

public:
	
	/** Constructor */
	ACombatCharacter();

protected:

	/** Called for movement input */
	void Move(const FInputActionValue& Value);

	/** Called for looking input */
	void Look(const FInputActionValue& Value);

	/** Called for combo attack input */
	void ComboAttackPressed();

	/** Called for combo attack input pressed */
	void ChargedAttackPressed();

	/** Called for combo attack input released */
	void ChargedAttackReleased();

	/** Called for toggle camera side input */
	void ToggleCamera();

	/** BP hook to animate the camera side switch */
	UFUNCTION(BlueprintImplementableEvent, Category="Combat")
	void BP_ToggleCamera();

public:

	/** Handles move inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoMove(float Right, float Forward);

	/** Handles look inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoLook(float Yaw, float Pitch);

	/** Handles combo attack pressed from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoComboAttackStart();

	/** Handles combo attack released from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoComboAttackEnd();

	/** Handles charged attack pressed from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoChargedAttackStart();

	/** Handles charged attack released from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoChargedAttackEnd();

protected:

	/** Resets the character's current HP to maximum */
	void ResetHP();

	/** Performs a combo attack */
	void ComboAttack();

	/** Performs a charged attack */
	void ChargedAttack();

	/** Called from a delegate when the attack montage ends */
	void AttackMontageEnded(UAnimMontage* Montage, bool bInterrupted);

	
public:

	// ~begin CombatAttacker interface

	/** Performs the collision check for an attack */
	virtual void DoAttackTrace(FName DamageSourceBone) override;

	/** Performs the combo string check */
	virtual void CheckCombo() override;

	/** Performs the charged attack hold check */
	virtual void CheckChargedAttack() override;

	// ~end CombatAttacker interface

	// ~begin CombatDamageable interface

	/** Notifies nearby enemies that an attack is coming so they can react */
	void NotifyEnemiesOfIncomingAttack();

	/** Handles damage and knockback events */
	virtual void ApplyDamage(float Damage, AActor* DamageCauser, const FVector& DamageLocation, const FVector& DamageImpulse) override;

	/** Handles death events */
	virtual void HandleDeath() override;

	/** Handles healing events */
	virtual void ApplyHealing(float Healing, AActor* Healer) override;

	/** Allows reaction to incoming attacks */
	virtual void NotifyDanger(const FVector& DangerLocation, AActor* DangerSource) override;

	// ~end CombatDamageable interface

	/** Called from the respawn timer to destroy and re-create the character */
	void RespawnCharacter();

public:

	/** Overrides the default TakeDamage functionality */
	virtual float TakeDamage(float Damage, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

	/** Play a dodge on DefaultSlot and use its position for the invulnerability window. */
	UFUNCTION(BlueprintCallable, Category="Combat|Dodge")
	UAnimMontage* PlayDodge(UAnimSequenceBase* Sequence);

	UFUNCTION(BlueprintPure, Category="Combat|Dodge")
	bool IsDodgeInvulnerable() const;

	/** Call once per defense press. Success is decided when a melee trace reaches this actor. */
	UFUNCTION(BlueprintCallable, Category="Combat|Parry")
	bool TryStartParry();

	UFUNCTION(BlueprintCallable, Category="Combat|Defense")
	bool PressDefense();
	UFUNCTION(BlueprintCallable, Category="Combat|Defense")
	void ReleaseDefense();

	UPROPERTY(BlueprintReadOnly, Category="Combat|Posture")
	float Posture = 10.f;
	UPROPERTY(BlueprintReadOnly, Category="Combat|Posture")
	bool bGroggy = false;

	/** Duel experiments: multiplier on damage and posture loss of the attack being played (BossDuel -SingleDamageScale). */
	float AttackDamageScale = 1.0f;
	float ComboCapScale = 1.0f;
	// -GuardBreak: posture lost by a defender per guarded hit of this attacker is multiplied by this.
	float GuardBreakScale = 1.0f;
	void ExtraPostureLoss(float Amount);
	/** Duel (duel.PostureLossScale): every posture loss of this fighter is multiplied by this. */
	float PostureLossScale = 1.0f;
	/** Duel (duel.SPAreaReach): while AreaMontage plays, its hit windows also sweep a sphere of AreaRadius from the body
	 *  AreaReach forward (the slash wave of special attacks reaches past the blade). */
	TWeakObjectPtr<UAnimMontage> AreaMontage;
	float AreaReach = 0.f, AreaRadius = 0.f;
	/** Duel (duel.ContactFx): extra effects for a parry (on top of DefenseContactEffect) and a landed hit. */
	UPROPERTY() TObjectPtr<UNiagaraSystem> ParryContactEffect;
	UPROPERTY() TObjectPtr<UNiagaraSystem> HitContactEffect;
	float ParryEffectScale = 1.f, GuardEffectScale = 1.f, HitEffectScale = 1.f;

	/** Duel experiments (-ComboRamp): hits of a multi-hit montage deal 0.6, 0.7, 0.8, 0.9, 1.0 x damage and posture loss. */
	bool bComboRamp = false;
	float LastHitScale = 1.0f;
	float ComboRampScale() const;
	UPROPERTY(EditDefaultsOnly, Category="Combat|Posture", meta=(ClampMin="1"))
	float MaxPosture = 10.f;
	UPROPERTY(EditDefaultsOnly, Category="Combat|Posture", meta=(ClampMin="0"))
	float GuardPostureLoss = 2.f;
	UPROPERTY(EditDefaultsOnly, Category="Combat|Posture", meta=(ClampMin="0"))
	float HitPostureLoss = 5.f;
	UPROPERTY(EditDefaultsOnly, Category="Combat|Posture", meta=(ClampMin="0"))
	float ParriedPostureLoss = 5.f;
	UPROPERTY(EditDefaultsOnly, Category="Combat|Posture", meta=(ClampMin="0.01"))
	float GroggySeconds = 2.f;
	UPROPERTY(EditDefaultsOnly, Category="Combat|Defense", meta=(ClampMin="0"))
	float GuardStartupSeconds = 0.25f;

	bool TryDefendContact(AActor* Attacker, const FHitResult& Hit);

	UPROPERTY(BlueprintAssignable, Category="Combat|Parry")
	FCombatParrySucceeded OnParrySucceeded;

	// The showcase selects each successful reaction explicitly; gameplay samples both.
	TOptional<bool> DeflectOverride;
	void PressGuardOnly();
	/** Playable duel: is a defense press currently held, and is this montage the guard pose or a guard hit reaction. */
	bool IsDefending() const { return DefensePressedAt >= 0.; }
	bool IsGuardMontage(const UAnimMontage* Montage) const { return Montage && (Montage == GuardPoseMontage.Get() || Montage == GuardHitMontage.Get()); }
	bool IsGuardPoseMontage(const UAnimMontage* Montage) const { return Montage && Montage == GuardPoseMontage.Get(); }
	bool IsDodgeMontage(const UAnimMontage* Montage) const { return Montage && Montage == ActiveDodge.Get(); }
	void PlayGuardPose(float BlendInSeconds = 0.f, const UAnimMontage* Outgoing = nullptr, float Start = 0.f);
	/** Playable duel: looping walk/run/crouch montage. It never counts as an action in progress. */
	TWeakObjectPtr<UAnimMontage> LocomotionMontage;
	/** Duel: a turn-in-place clip playing (never blocks an action, see ActionMontage). */
	TWeakObjectPtr<UAnimMontage> TurnInPlaceMontage;
	const UAnimMontage* ActionMontage(const UAnimInstance* Instance) const;
	/** Playable duel: slower guard raise / lower. */
	void SetParryWindow(float Seconds) { ParryWindowSeconds = Seconds; }
	float GetParryWindow() const { return ParryWindowSeconds; }
	float GuardBlendIn = 0.f;
	float GuardBlendOut = 0.10f;
	/** Playable duel: optional raise / lower transition clips played around the guard loop (purely visual; guard timing is unchanged). */
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> GuardEnter;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> GuardExit;
	float GuardEnterBlendIn = 0.12f;
	float GuardExitBlendIn = 0.12f;
	bool IsGuardEntering() const { return GuardEnterMontage.IsValid() && GuardEnterMontage == GuardPoseMontage; }
	/** Playable duel: death clips picked by where the killing blow came from (front → the body falls backward). The clip's
	 *  root motion carries the fall and the last pose is held. Empty (training, default) = ragdoll as before. */
	UPROPERTY(Transient) TArray<TObjectPtr<UAnimSequenceBase>> DeathFromFront;
	UPROPERTY(Transient) TArray<TObjectPtr<UAnimSequenceBase>> DeathFromBehind;
	int32 DeathClipOverride = -1;
	/** Playable duel: stagger played on a posture break (groggy time unchanged), with its root motion scaled. Null = stand idle (training). */
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> GroggyClip;
	float GroggyRootScale = 0.15f;
	/** Playable duel (duel.ParryMode 1). A parry that leaves the attacker some posture only drains it: the attack keeps
	 *  running, and the defender's parry motion (ParryReactionRate, ParryReactionBlendIn) counts as a guard, so the next hit
	 *  can be guarded or parried again. A parry that empties the attacker's posture is a deflect: the attacker plays its
	 *  deflect-fail clip (BreakDeflectClips by the side its blade is on: [0] left, [1] right; from BreakDeflectStarts, at
	 *  BreakDeflectRate, root motion scaled by DeflectRootScale) instead of the groggy stagger, groggy lasting at least as
	 *  long, and the defender plays the other half of the bundle's deflect pair (DeflectDefenderClips, same side, from its
	 *  first frame = the clash, same rate; DeflectParryClip if missing). For DeflectPassSeconds the two capsules ignore each
	 *  other so the pair's root motion plays out (the attacker stumbles past, the defender sidesteps). Off (training,
	 *  showcase): every parry plays the short reaction as before. */
	bool bParryKeepsAttack = false;
	float ParryReactionRate = 1.f;
	float ParryReactionBlendIn = 0.25f;
	/** Optional clip time each BasicParries clip starts from at the contact (its sweep reaches the block pose at the contact
	 *  instead of whipping out after it); empty = from frame 0. */
	TArray<float> BasicParryStarts;
	UPROPERTY(Transient) TArray<TObjectPtr<UAnimSequenceBase>> BreakDeflectClips;
	float BreakDeflectStarts[2] = {0.f, 0.f};
	float BreakDeflectRate = 1.f;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> DeflectParryClip;
	float DeflectParryStart = 0.f;  // clip time played at the clash (its sweep comes 0.13-0.2 s into the clip)
	float BreakDeflectBlend = 0.06f; // blend from the attack into the deflect-fail clip
	float GroggyActionBlend = 0.3f; // blend into the posture-break stagger out of an attack / dodge / parry / hit (duel.GroggyBlend)
	bool bGroggyEndsWithClip = false; // the posture break ends when its stagger / deflect-fail clip starts blending out (duel.GroggyEndsWithClip)
	UPROPERTY(Transient) TArray<TObjectPtr<UAnimSequenceBase>> DeflectDefenderClips; // [side] as BreakDeflectClips
	float DeflectRootScale = 1.f;
	float DeflectPassSeconds = 1.2f;
	/** Set on the defender by its last successful parry: it emptied the attacker's posture (deflect). */
	bool bLastParryDeflected = false;
	int32 LastDeflectSide = -1; // index into BreakDeflectClips of the last deflect
	/** Playable duel: the hit reaction at whose position (seconds) the player may cut it with a dodge or a guard. */
	bool IsHitReaction(const UAnimMontage* Montage) const { return Montage && ActiveMotion == ECombatMotion::Hit && Montage == ActiveMotionMontage.Get(); }
	bool IsParryReaction(const UAnimMontage* Montage) const { return Montage && Montage == ParryReactionMontage.Get(); }
	/** Every clip this character starts goes through PlayMotion, tagged with what it is. The playable duel installs
	 *  MotionRouter (DuelMotion: priorities and transition blends); unset (training, showcase) the clip plays directly. */
	TFunction<UAnimMontage*(ACombatCharacter&, ECombatMotion, UAnimSequenceBase*, float BlendIn, float BlendOut, float Rate, int32 Loops, float Start)> MotionRouter;
	UAnimMontage* PlayMotion(ECombatMotion Kind, UAnimSequenceBase* Clip, float BlendIn, float BlendOut, float Rate = 1.f, int32 Loops = 1, float Start = 0.f);
	/** Playable duel: told when a blow is parried (bParry) or guarded; may move the contact effect (EffectAt, the blow's
	 *  impact on the body) to where the blades meet. Unset elsewhere. */
	TFunction<void(ACombatCharacter& Defender, AActor* Attacker, bool bParry, FVector& EffectAt)> DefendContactHook;
	/** Optional: which hit reaction a blow from Source plays (0 front, 1 right, 2 back, 3 left; -1 = by where Source stands). */
	TFunction<int32(const ACombatCharacter& Defender, const AActor* Source)> HitSectorHook;
	/** Playable duel (duel.Stance): may refuse a parry or guard of Attacker's blow (the guard covers the other side); the
	 *  blow then lands. Unset elsewhere. */
	TFunction<bool(const ACombatCharacter& Defender, const AActor* Attacker)> DefendSideHook;
	/** Playable duel (duel.Stance): the side the guard covers, 0 right (DefenseR), 1 left (DefenseL). Stays 0 elsewhere. */
	int32 StanceSide = 0;
	/** What the current motion is (kept by the router): ActiveMotion holds while ActiveMotionMontage is the active montage. */
	ECombatMotion ActiveMotion = ECombatMotion::Other;
	TWeakObjectPtr<UAnimMontage> ActiveMotionMontage;
	float DeathSettleSeconds = 2.7f;
	/** Playable duel: knockback a landed hit gives (cm/s; launch is the upward part). Training keeps the defaults. */
	void SetHitKnockback(float Knockback, float Launch) { MeleeKnockbackImpulse = Knockback; MeleeLaunchImpulse = Launch; }
	/** Playable duel: knockback this fighter receives stays on the ground. A blade that meets the bottom of the capsule
	 *  has an impact normal pointing down, so the template's "away from the impact" shove threw the victim upward. */
	bool bFlatKnockback = false;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> GuardPose;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> GuardHitOverride;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> ParryReactionOverride;
	float ParryReactionStart = 0.f;
	bool PressAttackParry();
	float GetHealthForShowcase() const { return CurrentHP; }
	void SetDuelHP(float Value) { MaxHP = Value; CurrentHP = Value; }
	float GetDuelMaxHP() const { return MaxHP; }
	/** Gives health back, up to the maximum (a potion); the dead stay dead. */
	void DuelHeal(float Amount) { if (CurrentHP > 0.f) CurrentHP = FMath::Min(MaxHP, CurrentHP + Amount); }
	/** Running totals of health / posture this fighter lost (the duel boss's live learning reads what each of its moves did). */
	float DuelDamageTaken = 0.f;
	float DuelPostureTaken = 0.f;
	/** Parries this fighter made (duel measurements). */
	int32 DuelParries = 0;
	bool bInterruptOnHitInDuel = false;
	// Set by the current move when its attacker and defender reactions have been paired.
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> DeflectedAttackerReaction;
	UPROPERTY(Transient) TObjectPtr<UAnimSequenceBase> DeflectDefenderReaction;
	float DeflectedAttackerStart = 0.f;

	void BeginAttackTraceWindow(const UAnimNotifyState* Window, FName SourceBone);
	void TickAttackTraceWindow(const UAnimNotifyState* Window, FName SourceBone);
	void EndAttackTraceWindow(const UAnimNotifyState* Window);

private:
	TWeakObjectPtr<AActor> LastDamageSource;
	FTimerHandle DeathSettleTimer;
	bool PlayDeathClip();
	bool TryGuardContact(AActor* Attacker);
	bool TryParryMeleeContact(AActor* Attacker);
	bool UsesLeftGuard() const;
	void ReturnToGuardAfter(UAnimInstance& Anim, UAnimMontage* Montage);
	UPROPERTY() TArray<TObjectPtr<UAnimSequenceBase>> GuardHits;
	UPROPERTY() TArray<TObjectPtr<UAnimSequenceBase>> BasicParries;
	TWeakObjectPtr<UAnimMontage> GuardHitMontage;
	UPROPERTY(EditDefaultsOnly, Category="Combat|Defense")
	TObjectPtr<UNiagaraSystem> DefenseContactEffect;
	void PlayHitReaction(AActor* Source);
	UPROPERTY()
	TArray<TObjectPtr<UAnimSequenceBase>> DirectionalHits;

	UPROPERTY(EditDefaultsOnly, Category="Combat|Hit Reaction")
	TObjectPtr<UAnimSequenceBase> HitReaction;

	UPROPERTY(EditDefaultsOnly, Category="Combat|Parry", meta=(ClampMin="0.0"))
	float ParryWindowSeconds = 0.10f;

	UPROPERTY(EditDefaultsOnly, Category="Combat|Parry")
	TObjectPtr<UAnimSequenceBase> ParrySuccessSequence;

	double ParryDeadline = -1.0;
	double DefensePressedAt = -1.0;
	TWeakObjectPtr<UAnimMontage> GuardPoseMontage;
	TWeakObjectPtr<UAnimMontage> GuardEnterMontage;
	TWeakObjectPtr<UAnimMontage> GuardExitMontage;
	TWeakObjectPtr<UAnimMontage> AttackParryAttempt;
	FTimerHandle AttackParryTimeout;
	FTimerHandle GroggyTimer;
	FTimerHandle DeflectPassTimer;
	/** Deflect pair: the capsules ignore each other until DeflectPassSeconds after the clash. */
	void IgnoreForDeflect(ACombatCharacter& Other, bool bIgnore);
	/** BreakClip (duel deflect): played instead of GroggyClip if this loss breaks the posture. */
	void LosePosture(float Amount, UAnimSequenceBase* BreakClip = nullptr, float BreakStart = 0.f, float BreakRate = 1.f);
	void RecoverPosture();
	TWeakObjectPtr<UAnimMontage> ParryReactionMontage;
	bool bParryArmed = false;

	// Initial tuning values in montage seconds. The start is inclusive and the end is exclusive.
	UPROPERTY(EditAnywhere, Category="Combat|Dodge", meta=(ClampMin="0.0"))
	float DodgeInvulnerabilityStart = 0.15f;

	UPROPERTY(EditAnywhere, Category="Combat|Dodge", meta=(ClampMin="0.0"))
	float DodgeInvulnerabilityEnd = 0.40f;

	TWeakObjectPtr<UAnimMontage> ActiveDodge;
	TWeakObjectPtr<const UAnimNotifyState> ActiveAttackTraceWindow;
	TSet<TWeakObjectPtr<AActor>> ResolvedInAttackWindow;

public:
	/** Overrides landing to reset damage ragdoll physics */
	virtual void Landed(const FHitResult& Hit) override;

protected:

	/** Blueprint handler to play damage dealt effects */
	UFUNCTION(BlueprintImplementableEvent, Category="Combat")
	void DealtDamage(float Damage, const FVector& ImpactPoint);

	/** Blueprint handler to play damage received effects */
	UFUNCTION(BlueprintImplementableEvent, Category="Combat")
	void ReceivedDamage(float Damage, const FVector& ImpactPoint, const FVector& DamageDirection);

protected:

	/** Initialization */
	virtual void BeginPlay() override;

	/** Cleanup */
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Handles input bindings */
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

	/** Handles possessed initialization */
	virtual void NotifyControllerChanged() override;

public:

	/** Returns CameraBoom subobject **/
	FORCEINLINE class USpringArmComponent* GetCameraBoom() const { return CameraBoom; }

	/** Returns FollowCamera subobject **/
	FORCEINLINE class UCameraComponent* GetFollowCamera() const { return FollowCamera; }
};
