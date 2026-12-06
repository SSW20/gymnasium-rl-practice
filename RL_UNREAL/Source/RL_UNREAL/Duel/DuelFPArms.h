#pragma once

#include "CoreMinimal.h"

class ACombatCharacter;
class UPoseableMeshComponent;
class UStaticMeshComponent;
class UNiagaraComponent;
class USkeletalMeshComponent;
struct FMinimalViewInfo;

/**
 * First-person arms (duel.FPArms, stage 2 of the first-person view). A view layer only: the fight still reads the full
 * body (montages, notifies, traces, root motion); the player's own screen draws a copy of it.
 *
 * Every frame, while the camera manager builds the view, the copy takes the body's evaluated pose (so wind-up / hit /
 * recovery timing, notifies and the clash IK are the body's own), is turned about its shoulders so the chest faces where
 * the view looks (spins and turns of the body no longer carry the arms out of view) and is anchored with the shoulders
 * below and behind the eye (duel.FPAnchor; anchored at the head instead, a leaning dodge brought the chest into the eye in
 * 15% of the frames). The torso, legs and head shrink to nothing (duel.FPTorso), the arms stay from the shoulders out; the
 * hands are pulled into the view by a two-bone IK when the clip carries them out of it (the same shift for both while they
 * grip together, each on its own when apart). Its own katana rides its right hand. The body and its
 * katana are hidden from the owner only (other views and the shadows keep them).
 */
struct FDuelFPArms
{
	void Update(ACombatCharacter& Fighter, const FMinimalViewInfo& View, float DeltaSeconds);
	void Disable(ACombatCharacter& Fighter);
	bool IsActive() const { return bActive; }
	/** duel.FPSnap weight of the last update (0..1): the eye follows the body's head more while it is up. */
	float GetSnap() const { return bActive ? SnapW : 0.f; }

private:
	void Create(ACombatCharacter& Fighter);
	void SetBodyHidden(ACombatCharacter& Fighter, bool bHidden);
	/** Sword trails / bursts the montage notifies attach to the body move to the same socket of the copy (and back). */
	void MoveSlashFx(USkeletalMeshComponent& Body, bool bToArms);
	/** A ready-stance pose taken from a clip (duel.FPStanceR / L / Top: "asset path@seconds"): the local transforms of every
	 *  bone from the clavicles out (arms, fingers, weapon bone), in parent-before-child order. */
	struct FStancePose { FString Spec; TArray<int32> Bones; TArray<FTransform> Local; };
	FStancePose Stances[4]; // 0 right, 1 left, 2 top, 3 posture break
	const FStancePose* LoadStance(const UPoseableMeshComponent& Mesh, int32 Index);
	/** duel.FPIdlePose 3: the katana put in the view's frame (A: "ahead right up pitch yaw roll" of the hilt's top and the
	 *  blade, then the elbow pole "out down ahead"), blended by W from the montage's hands / katana (RNow, LNow,
	 *  SwordInHandNow) as one piece, both hands on the hilt by the clip's grip (FullR / FullL; duel.FPGripSwap puts the left hand by the guard),
	 *  the arms by two-bone IK (elbows down and out, duel.FPGripPole), weighted by W. */
	void GripStance(UPoseableMeshComponent& Mesh, const FMinimalViewInfo& View, const float A[9], const FQuat& Sway, const FVector& Pivot,
		const FVector& CarryOff, const FTransform& FullR, const FTransform& FullL, const FTransform& RNow, const FTransform& LNow, const FTransform& SwordInHandNow, float W);
	int32 StanceNow = 0, StancePrev = 0;
	float StanceBlend = 1.f;
	TWeakObjectPtr<UPoseableMeshComponent> Arms;
	TWeakObjectPtr<UStaticMeshComponent> Katana;
	TWeakObjectPtr<UStaticMeshComponent> BodyKatana;
	TArray<TWeakObjectPtr<UNiagaraComponent>> MovedFx;
	bool bActive = false;
	FVector HandShift = FVector::ZeroVector; // view-space shift of the sword hand (eased)
	float ArmTiltPitch = 0.f, ArmTiltYaw = 0.f; // hand mode 1: the copy's turn about its shoulders (eased, degrees)
	float TiltPitch = 0.f, TiltYaw = 0.f; // the copy's swing tilt about its shoulders (eased, degrees)
	float IdlePoseW = 0.f; // duel.FPIdlePose: how far the arms are in the first-person ready stance (eased 0..1)
	// duel.FPStanceHold: the body's chest (component space) where it stood in the stance, and the sway carried from it
	// into the held stance (a spring: position cm, rotation vector rad, and their velocities).
	FVector ChestRefLoc = FVector::ZeroVector;
	FQuat ChestRefRot = FQuat::Identity;
	bool bChestRef = false;
	// The stance search's last pick (view space: the blade's direction and the right hand's turned Z axis), for stickiness.
	FVector StanceLastBlade = FVector::ZeroVector, StanceLastSide = FVector::ZeroVector;
	FVector CarryPos = FVector::ZeroVector, CarryVel = FVector::ZeroVector, CarryRot = FVector::ZeroVector, CarryRotVel = FVector::ZeroVector;
	// The left hand relative to the right hand, from the last two-handed pose of the clips (start: the guard clip's grip, logged as fpgrip).
	FTransform IdleGripL = FTransform(FRotator(-15.148f, -162.589f, 165.102f), FVector(4.745f, 8.613f, -10.562f));
	bool bIdleGripL = true;
	bool GripFlipLog[2] = {false, false};
	bool GripGuard = false; float GuardJoin = 0.f; // grip stance, one hand: the guard held, and the left hand's share of its way onto the hilt
	float LeftRest = 1.f, LeftRestPrevW = 1.f; // grip stance, one hand: the left hand's share of the way to its rest, and the stance weight last frame
	FVector NaturalFore[2] = {FVector::XAxisVector, FVector::XAxisVector}; // grip stance: the clip's forearm direction in each hand's frame
	float GripRollLog[2] = {0.f, 0.f}, GripBendLog[2] = {0.f, 0.f}; // grip stance: each hand's turn about the hilt and its wrist bend (deg, logged)
	float SnapW = 0.f; // duel.FPSnap: how far the visible katana is on the real one (active window / contacts)
	FVector SnapFollow = FVector::ZeroVector; // the copy moved toward a hand it could not reach while snapped
	float CopyPush = 0.f; // the whole copy moved forward along the view (eased out) to keep the arms off the eye
	FVector HandShiftLeft = FVector::ZeroVector; // of the free hand when the hands are apart
};
