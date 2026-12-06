#include "Duel/DuelFPArms.h"

#include "CombatCharacter.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Camera/CameraTypes.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "TwoBoneIK.h"
#include "AnimNotifyState_AttackTrace.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"

static TAutoConsoleVariable<int32> CVarDuelFPArms(TEXT("duel.FPArms"), 1,
	TEXT("First person: 1 draw first-person arms (a copy of the body's pose turned to the view and anchored at the eye, hands pulled into view; the body is hidden from the owner only); 0 the plain full-body view (stage 1)."));
static TAutoConsoleVariable<float> CVarDuelFPAlign(TEXT("duel.FPAlign"), 1.f,
	TEXT("First-person arms: 0..1, how far the copy turns about the head so its chest faces the view (1 = always in front; 0 = the body's own facing)."));
static TAutoConsoleVariable<float> CVarDuelFPHandSide(TEXT("duel.FPHandSide"), 0.8f, TEXT("First-person arms: the hands are kept within this fraction of the half view width."));
static TAutoConsoleVariable<float> CVarDuelFPHandLow(TEXT("duel.FPHandLow"), 0.8f, TEXT("First-person arms: the hands are kept above this fraction of the half view height (below the centre)."));
static TAutoConsoleVariable<float> CVarDuelFPIdleHandLow(TEXT("duel.FPIdleHandLow"), 0.4f,
	TEXT("First-person arms: the hands' lower limit (fraction of the half view height below the centre) while standing or moving with no montage (the katana hangs at the hip, its blade under the view)."));
static TAutoConsoleVariable<float> CVarDuelFPHandHigh(TEXT("duel.FPHandHigh"), 0.9f, TEXT("First-person arms: the hands are kept below this fraction of the half view height (above the centre)."));
static TAutoConsoleVariable<float> CVarDuelFPHandDepth(TEXT("duel.FPHandDepth"), 30.f, TEXT("First-person arms: the hands stay at least this far (cm) in front of the eye."));
static TAutoConsoleVariable<float> CVarDuelFPHandEase(TEXT("duel.FPHandEase"), 16.f, TEXT("First-person arms: speed (1/s) the hand pull eases in and out."));
static TAutoConsoleVariable<float> CVarDuelFPBladeClear(TEXT("duel.FPBladeClear"), 28.f,
	TEXT("First-person arms: the copy's katana is kept this far (cm) in front of the eye where it crosses the view (a blade sweeping past the eye filled the screen); 0 = off."));
static TAutoConsoleVariable<FString> CVarDuelFPCollapse(TEXT("duel.FPCollapse"), TEXT("head,thigh_l,thigh_r"),
	TEXT("First-person arms: bones (with their children) shrunk to nothing on the copy. Collapsing neck_01 stretched the collar into a sheet that swung into view in dodges."));
static TAutoConsoleVariable<int32> CVarDuelFPTorso(TEXT("duel.FPTorso"), 1,
	TEXT("First-person arms: 1 the copy's torso (pelvis, spine, neck, head, legs) shrinks to nothing and only the arms from the shoulders out stay (a twisting dodge brought the copy's shoulder and chest up beside the eye); 0 only duel.FPCollapse."));
static TAutoConsoleVariable<int32> CVarDuelFPAnchor(TEXT("duel.FPAnchor"), 1,
	TEXT("First-person arms: 0 the copy's head is held at the eye (duel.FPHeadBack / FPHeadDown); 1 its shoulders (clavicle midpoint) are held below and behind the eye (duel.FPShoulderDown / FPShoulderBack), so a lean or a twist of the clip cannot bring the chest to the eye."));
static TAutoConsoleVariable<int32> CVarDuelFPSlashFx(TEXT("duel.FPSlashFx"), 1,
	TEXT("First-person arms: 1 the sword trails / bursts the attack notifies attach to the (hidden) body are moved to the same socket of the copy, so they follow the sword seen; 0 they stay on the body."));
static TAutoConsoleVariable<float> CVarDuelFPArmClear(TEXT("duel.FPArmClear"), 26.f,
	TEXT("First-person arms: elbows, hands and the blade in front of the eye are kept this far (cm) from it by moving the whole copy forward along the view (a deflect raised the forearm 13-17 cm in front of the eye); 0 = off."));
static TAutoConsoleVariable<float> CVarDuelFPArmPushMax(TEXT("duel.FPArmPushMax"), 20.f, TEXT("First-person arms: most the copy is moved forward (cm) for duel.FPArmClear."));
static TAutoConsoleVariable<float> CVarDuelFPSwingTilt(TEXT("duel.FPSwingTilt"), 24.f,
	TEXT("First-person arms: during a montage, most (degrees) the whole copy tilts about its shoulders to bring a blade swung out of the view (over the shoulder, overhead, low behind) back into it; 0 = off."));
static TAutoConsoleVariable<int32> CVarDuelFPSwingTiltLog(TEXT("duel.FPSwingTiltLog"), 0, TEXT("First-person arms: 1 logs the swing tilt search (DuelMetric fptilt, every 10th search)."));
static TAutoConsoleVariable<float> CVarDuelFPSwingTiltEase(TEXT("duel.FPSwingTiltEase"), 8.f, TEXT("First-person arms: speed (1/s) of the swing tilt in and out."));
static TAutoConsoleVariable<int32> CVarDuelFPAlignMode(TEXT("duel.FPAlignMode"), 0,
	TEXT("First-person arms: 0 the copy's chest is turned to the view's yaw (the clip's torso twist is lost); 1 the capsule's facing is turned to it and the twist kept (the drawn arms follow the real ones)."));
static TAutoConsoleVariable<float> CVarDuelFPChestToView(TEXT("duel.FPChestToView"), 1.f,
	TEXT("First-person arms: 0..1, how much of the clip's torso twist is taken out when the copy is turned to the view (1 the chest faces the view: the blade is in view more but drawn 35-70 deg off the real one; 0 the twist is kept: drawn ~ real, but less in view and the arms come closer to the eye)."));
static TAutoConsoleVariable<int32> CVarDuelFPHandPull(TEXT("duel.FPHandPull"), 1, TEXT("First-person arms: 0 turns the hand box pull off (the blade clearance push still applies); for comparisons."));
static TAutoConsoleVariable<int32> CVarDuelFPHandMode(TEXT("duel.FPHandMode"), 0,
	TEXT("First-person arms: 0 the hands are pulled into the view one by one (two-bone IK; in idle / hits the pull reached 70+ cm and stretched the arms); 1 the whole copy is first turned about its shoulders to bring the hands and blade in (duel.FPArmTilt), the pull only takes up the rest (duel.FPHandShiftMax)."));
static TAutoConsoleVariable<float> CVarDuelFPArmTilt(TEXT("duel.FPArmTilt"), 40.f, TEXT("First-person arms (hand mode 1): most (degrees) the copy turns about its shoulders to bring the hands and blade into the view."));
static TAutoConsoleVariable<float> CVarDuelFPHandShiftMax(TEXT("duel.FPHandShiftMax"), 20.f, TEXT("First-person arms (hand mode 1): most (cm) a hand is pulled by the IK after the turn."));
static TAutoConsoleVariable<float> CVarDuelFPUpright(TEXT("duel.FPUpright"), 1.f,
	TEXT("First-person arms: 0..1, how far the copy's chest is also stood upright (the clip's lean and roll taken out) besides turned to the view's yaw."));
static TAutoConsoleVariable<float> CVarDuelFPShoulderDown(TEXT("duel.FPShoulderDown"), 20.f, TEXT("First-person arms (anchor 1): shoulders this far (cm) below the eye."));
static TAutoConsoleVariable<float> CVarDuelFPShoulderBack(TEXT("duel.FPShoulderBack"), 10.f, TEXT("First-person arms (anchor 1): shoulders this far (cm) behind the eye, along the view's yaw."));
static TAutoConsoleVariable<float> CVarDuelFPHeadBack(TEXT("duel.FPHeadBack"), 12.f, TEXT("First-person arms: the copy's head sits this far (cm) behind the eye, along the view."));
static TAutoConsoleVariable<int32> CVarDuelFPStance(TEXT("duel.FPStance"), 0, TEXT("First-person ready stance (duel.FPIdlePose 2): 0 right guard, 1 left guard, 2 top (for the direction stances)."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceR(TEXT("duel.FPStanceR"), TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Loop_Root@0"), TEXT("First-person stance 0 (right): the clip and time its arms, hands and grip come from."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceL(TEXT("duel.FPStanceL"), TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseL/GhostSamurai_DefenseL_Loop_Root@0"), TEXT("First-person stance 1 (left): the clip and time its arms, hands and grip come from."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceTop(TEXT("duel.FPStanceTop"), TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Parry_Up_Execution_Root@0.65"), TEXT("First-person stance 2 (top): the clip and time its arms, hands and grip come from. Default: the overhead block (blade level above the head, the left hand under the blade's back, as authored; an attack windup frame let go of the hilt)."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceAimR(TEXT("duel.FPStanceAimR"), TEXT("36 21 -15 30 30"), TEXT("First-person stance 0 (right): where the right hand goes (eye-relative cm ahead, right, up; 36 21 -15 is about 0.45 right, 0.55 down on the screen) and the blade's wanted direction (deg up, right of the view), space separated. Each stance keeps its own part of the screen (right low, left low, top band) and the middle, where the boss is, clear."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceAimL(TEXT("duel.FPStanceAimL"), TEXT("36 -21 -15 30 -30"), TEXT("First-person stance 1 (left): as duel.FPStanceAimR."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceAimTop(TEXT("duel.FPStanceAimTop"), TEXT("34 -16 12 0 85"), TEXT("First-person stance 2 (top): as duel.FPStanceAimR; the blade level across the top of the view."));
static TAutoConsoleVariable<float> CVarDuelFPStanceClear(TEXT("duel.FPStanceClear"), 35.f, TEXT("First-person stance search: no upper arm / elbow / clavicle in the view nearer the eye than this (cm)."));
static TAutoConsoleVariable<float> CVarDuelFPStanceSpread(TEXT("duel.FPStanceSpread"), 40.f, TEXT("First-person stance search: the blade may point this far (deg) from the wanted direction to keep the arms out of the view and near the body."));
static TAutoConsoleVariable<float> CVarDuelFPStanceShoulder(TEXT("duel.FPStanceShoulder"), 0.5f, TEXT("First-person stance search: cost of the shoulders moved from the body's, per 30 cm, against 1 per radian of blade off its wanted direction (the arms keep coming from below and the sides of the view)."));
static TAutoConsoleVariable<int32> CVarDuelFPStanceHold(TEXT("duel.FPStanceHold"), 1, TEXT("First-person ready stance (duel.FPIdlePose 2): 1 keeps it through dodges, hit reactions and the posture break (the body's chest sway carried into it, the posture break in its own pose, duel.FPStanceBroken); 0: those montages blend the arms back to the clip's pose (the grip came apart 30-70 cm in the blends)."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceBroken(TEXT("duel.FPStanceBroken"), TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/DefenseR/GhostSamurai_DefenseR_Loop_Root@0"), TEXT("First-person stance 3 (posture broken): the clip and time its arms, hands and grip come from. Default: the right guard's grip with the blade let down (duel.FPStanceAimBroken); the guard-break clip flings the hands a metre apart."));
static TAutoConsoleVariable<FString> CVarDuelFPStanceAimBroken(TEXT("duel.FPStanceAimBroken"), TEXT("34 9 -18 -20 15"), TEXT("First-person stance 3 (posture broken): as duel.FPStanceAimR; default the hands at the bottom edge, the blade let down toward the ground ahead (the sword dropped; -26 cm / -45 deg put hands and blade out of the view)."));
static TAutoConsoleVariable<float> CVarDuelFPStanceCarry(TEXT("duel.FPStanceCarry"), 0.5f, TEXT("First-person held stance: share of the body's chest move (from where it stood in the stance; a dodge's lean, a hit's push) carried into the arms."));
static TAutoConsoleVariable<float> CVarDuelFPStanceCarryMax(TEXT("duel.FPStanceCarryMax"), 10.f, TEXT("First-person held stance: most carried move (cm)."));
static TAutoConsoleVariable<float> CVarDuelFPStanceCarryDeg(TEXT("duel.FPStanceCarryDeg"), 10.f, TEXT("First-person held stance: most carried turn (deg)."));
static TAutoConsoleVariable<float> CVarDuelFPStanceSpring(TEXT("duel.FPStanceSpring"), 150.f, TEXT("First-person held stance: stiffness (1/s^2) of the spring the carried sway follows through."));
static TAutoConsoleVariable<float> CVarDuelFPStanceDamp(TEXT("duel.FPStanceDamp"), 0.45f, TEXT("First-person held stance: damping ratio of that spring (1: no overshoot; below: a hit's push springs back past rest)."));
static TAutoConsoleVariable<int32> CVarDuelFPWristClamp(TEXT("duel.FPWristClamp"), 1, TEXT("First-person arms: 1 limits how far the hand pulls / IK bend each wrist from the clip's own angle (duel.FPWristSwing) and moves twist past duel.FPWristTwist into the forearm; not while the visible katana is snapped to the judged one (duel.FPSnap: hits / parries stay aligned). Two-handed, the left hand is put back on the grip after the right wrist is limited. 0: off."));
static TAutoConsoleVariable<float> CVarDuelFPWristSwing(TEXT("duel.FPWristSwing"), 35.f, TEXT("First-person arms: most bend (deg, flex / side) a wrist may get from the clip's own angle (duel.FPWristClamp)."));
static TAutoConsoleVariable<float> CVarDuelFPWristTwist(TEXT("duel.FPWristTwist"), 20.f, TEXT("First-person arms: wrist twist (deg) about the forearm kept at the wrist; past it the forearm takes the twist (the hand's turn in the world is unchanged)."));
static TAutoConsoleVariable<float> CVarDuelFPStanceSticky(TEXT("duel.FPStanceSticky"), 0.5f, TEXT("First-person stance search: cost per radian of moving away from the last frame's pick (blade direction and roll, in the view's frame); two near-equal picks swapped frame to frame and the blade jittered between them in hit reactions."));
static TAutoConsoleVariable<float> CVarDuelFPStanceBlend(TEXT("duel.FPStanceBlend"), 0.2f, TEXT("First-person stance change: blend time (s), bone by bone in each bone's parent space (the hand turns relative to the forearm)."));
static TAutoConsoleVariable<FString> CVarDuelFPGripAimR(TEXT("duel.FPGripAimR"), TEXT("38 20 -24 64 -30 0"), TEXT("First-person grip stance (duel.FPIdlePose 3), stance 0 (right guard): the hilt's top (by the guard) at eye-relative cm ahead, right, up; the blade pointing deg up, right of the view; its roll (deg, 0: the back of the blade toward the eye, the edge toward the opponent); optional 7-9: this stance's elbow pole (as duel.FPGripPole). Default: the fist at the bottom right edge, the blade standing up, its tip leaning a little left (the user's reference video, one hand). With both hands (duel.FPGripOneHand 0) 42 16 -17 24 -12 aims the blade at the opponent."));
static TAutoConsoleVariable<FString> CVarDuelFPGripAimL(TEXT("duel.FPGripAimL"), TEXT("44 -8 -22 60 -14 0"), TEXT("First-person grip stance, stance 1 (left guard): as duel.FPGripAimR (the hilt low left of the middle, the blade upright)."));
static TAutoConsoleVariable<FString> CVarDuelFPGripAimTop(TEXT("duel.FPGripAimTop"), TEXT("44 22 -6 28 -62 0"), TEXT("First-person grip stance, stance 2 (top): as duel.FPGripAimR (the hilt at the right at chest height, the blade across the upper left; hands raised above the eye brought the forearms across the view)."));
static TAutoConsoleVariable<FString> CVarDuelFPGripAimBroken(TEXT("duel.FPGripAimBroken"), TEXT("42 12 -28 -20 -15 0"), TEXT("First-person grip stance, stance 3 (posture broken): as duel.FPGripAimR (the hands low, the blade let down ahead)."));
static TAutoConsoleVariable<int32> CVarDuelFPGripSwap(TEXT("duel.FPGripSwap"), 1, TEXT("First-person grip stance: 1 the left hand by the guard and the right below it toward the pommel (the user's choice; the attack / guard clips hold it the other way, so the hands slide past each other along the hilt as a montage starts / ends); 0 the guard clip's grip (the right hand by the guard)."));
static TAutoConsoleVariable<float> CVarDuelFPGripRoll(TEXT("duel.FPGripRoll"), 90.f, TEXT("First-person grip stance: each hand may turn this far (deg) about the hilt to keep its wrist straight against the IK's forearm; 0 the clip's turn."));
static TAutoConsoleVariable<int32> CVarDuelFPGripFlip(TEXT("duel.FPGripFlip"), 0, TEXT("First-person grip stance: 1 a hand may also hold the hilt flipped end for end (thumb toward the other end) when that leaves its wrist straighter (the left hand up by the guard: wrist bend 88 -> 27 deg, but the hand went behind the hilt out of sight); 0 (default) the clip's way only."));
static TAutoConsoleVariable<float> CVarDuelFPGripWristL(TEXT("duel.FPGripWristL"), 1.f, TEXT("First-person grip stance: share (0..1) of the left wrist's bend from the clip's angle taken out by turning the hand toward its forearm about the fist's middle (the fist stays on the hilt, the hilt runs a little slanted through it). Seen with the blade aimed at the opponent: 0 left the wrist bent 91 deg and the forearm across the view, 0.6 bent 11, 1 bent 3."));
static TAutoConsoleVariable<int32> CVarDuelFPGripOneHand(TEXT("duel.FPGripOneHand"), 1, TEXT("First-person grip stance: 1 the katana in the right hand alone (by the guard), the left hand down out of view at duel.FPGripRestL (as the user's reference video, a UE5 first-person katana set, holds it at rest); attack / guard montages bring the left hand back to the hilt as they blend in. 0: both hands on the hilt (duel.FPGripSwap / FPGripGap / FPGripWristL)."));
static TAutoConsoleVariable<FString> CVarDuelFPGripRestL(TEXT("duel.FPGripRestL"), TEXT("5 -28 -80"), TEXT("First-person grip stance, one hand (duel.FPGripOneHand 1): where the left hand rests (eye-relative cm ahead, right, up), below the view."));
static TAutoConsoleVariable<float> CVarDuelFPGripRestSpeed(TEXT("duel.FPGripRestSpeed"), 6.f, TEXT("First-person grip stance, one hand: as the stance blends back in (after a montage) the left hand goes to its rest at this rate (share per second, 6: 0.17 s), dropping down first; it comes back to the hilt with the stance's own blend as a montage starts. Blended with the stance, after an attack it rose and crossed the lower left of the view for ~0.1 s on its way down."));
static TAutoConsoleVariable<float> CVarDuelFPGripGuardJoin(TEXT("duel.FPGripGuardJoin"), 8.f, TEXT("First-person grip stance, one hand: while the guard is held (and a blocked hit) the stance stays as it is and the left hand comes onto the hilt below the right one (the guard clip's grip), at this rate (share per second, 8: 0.125 s); 0: the guard plays its own clip pose (it lay the blade flat at the bottom left with the hands out of view)."));
static TAutoConsoleVariable<float> CVarDuelFPGripGap(TEXT("duel.FPGripGap"), 0.f, TEXT("First-person grip stance (duel.FPGripSwap 1): the left fist sits this far (cm, finger joint to finger joint along the hilt) above the right one (negative: the joints overlap along the hilt; -3 is where the fists touch without merging, -5 merged them; the clip left 7-8 cm)."));
static TAutoConsoleVariable<FString> CVarDuelFPGripPole(TEXT("duel.FPGripPole"), TEXT("35 45 0"), TEXT("First-person grip stance: each elbow is bent toward this point from its shoulder (view-relative cm out to its side, down, ahead)."));
static TAutoConsoleVariable<int32> CVarDuelFPIdlePose(TEXT("duel.FPIdlePose"), 3,
	TEXT("First-person arms: standing / moving (no montage) the arms hold the katana in a ready stance in front of the view (first-person games' idle weapon pose; the clip holds it low at the back hip, out of view). 3: the katana put in the view's frame (duel.FPGripAim*: the hilt low right, the blade rising toward the upper left), both hands on the hilt (the left by the guard, duel.FPGripSwap), the arms by two-bone IK with the elbows down and out; 2 (looked broken in play: the hands jammed into the corner, the blade level to the right): the arms, wrists, fingers and grip of a guard clip (duel.FPStance), the whole copy moved rigidly to put the right hand where duel.FPStanceAim* says and the blade near its wanted direction (the wrist keeps its authored angle to the forearm); 1: hands placed by IK and the hand turned to aim the blade (computed wrists); 0: the clip's pose pulled into the view."));
static TAutoConsoleVariable<float> CVarDuelFPIdleFwd(TEXT("duel.FPIdleFwd"), 36.f, TEXT("First-person ready stance: the right hand this far (cm) in front of the eye."));
static TAutoConsoleVariable<float> CVarDuelFPIdleRight(TEXT("duel.FPIdleRight"), 4.f, TEXT("First-person ready stance: the right hand this far (cm) right of the eye."));
static TAutoConsoleVariable<float> CVarDuelFPIdleUp(TEXT("duel.FPIdleUp"), -32.f, TEXT("First-person ready stance: the right hand this far (cm) above the eye (negative: below)."));
static TAutoConsoleVariable<float> CVarDuelFPIdleBladePitch(TEXT("duel.FPIdleBladePitch"), 35.f, TEXT("First-person ready stance: the blade points this far (deg) up from the view direction."));
static TAutoConsoleVariable<float> CVarDuelFPIdleBladeYaw(TEXT("duel.FPIdleBladeYaw"), -12.f, TEXT("First-person ready stance: the blade points this far (deg) right of the view direction (negative: left, toward the centre)."));
static TAutoConsoleVariable<float> CVarDuelFPIdleBladeRoll(TEXT("duel.FPIdleBladeRoll"), 0.f, TEXT("First-person ready stance: turn of the blade about its own length (deg; the edge's facing)."));
static TAutoConsoleVariable<float> CVarDuelFPIdleBlend(TEXT("duel.FPIdleBlend"), 10.f, TEXT("First-person ready stance: blend speed in and out (a montage starting leaves it at this rate)."));
static TAutoConsoleVariable<int32> CVarDuelFPSnap(TEXT("duel.FPSnap"), 1,
	TEXT("First-person arms: 1 while hits are decided (a montage's AttackTrace window) and at contacts (guard, parry, deflect, blade clash) the visible katana is put on the real one (hand IK to the real hands; the copy follows forward only as far as a hand is out of reach), so what is seen is what is judged; 0 off."));
static TAutoConsoleVariable<float> CVarDuelFPSnapLead(TEXT("duel.FPSnapLead"), 0.12f, TEXT("First-person snap: ramp-in before the AttackTrace window starts (montage seconds; smoothstep, done by the window's first frame)."));
static TAutoConsoleVariable<float> CVarDuelFPSnapOut(TEXT("duel.FPSnapOut"), 0.15f, TEXT("First-person snap: ramp-out after the AttackTrace window / contact ends (montage seconds)."));
static TAutoConsoleVariable<float> CVarDuelFPSnapContact(TEXT("duel.FPSnapContact"), 0.35f, TEXT("First-person snap: parry / deflect montages hold the snap this long from their start (montage seconds); guard montages hold it throughout."));
static TAutoConsoleVariable<float> CVarDuelFPSnapReach(TEXT("duel.FPSnapReach"), 53.f, TEXT("First-person snap: the copy's arm reach (cm); a real hand farther than this (times duel.FPSnapStretch) from the copy's shoulder moves the copy toward it by the difference."));
static TAutoConsoleVariable<float> CVarDuelFPSnapStretch(TEXT("duel.FPSnapStretch"), 1.08f, TEXT("First-person snap: the copy's arm may stretch up to this factor to reach the real hand before the copy follows."));
static TAutoConsoleVariable<float> CVarDuelFPHeadDown(TEXT("duel.FPHeadDown"), 4.f, TEXT("First-person arms: the copy's head sits this far (cm) below the eye."));

namespace
{
const FName HeadBone(TEXT("head"));
const FName ClavL(TEXT("clavicle_l")), ClavR(TEXT("clavicle_r"));
const FName Upper[2] = {TEXT("upperarm_r"), TEXT("upperarm_l")}, Lower[2] = {TEXT("lowerarm_r"), TEXT("lowerarm_l")}, Hand[2] = {TEXT("hand_r"), TEXT("hand_l")};

UStaticMeshComponent* SwordOf(ACombatCharacter& Fighter)
{
	for (USceneComponent* Child : Fighter.GetMesh()->GetAttachChildren())
		if (UStaticMeshComponent* Sword = Cast<UStaticMeshComponent>(Child); Sword && Sword->GetStaticMesh() && Sword->GetAttachSocketName() == TEXT("weapon_r"))
			return Sword;
	return nullptr;
}

void Collapse(UPoseableMeshComponent& Mesh, FName Bone)
{
	if (Mesh.GetBoneIndex(Bone) == INDEX_NONE) return;
	FTransform Local = Mesh.GetBoneTransformByName(Bone, EBoneSpaces::ComponentSpace);
	Local.SetScale3D(FVector(0.001f));
	Mesh.SetBoneTransformByName(Bone, Local, EBoneSpaces::ComponentSpace);
}
}

const FDuelFPArms::FStancePose* FDuelFPArms::LoadStance(const UPoseableMeshComponent& Mesh, int32 Index)
{
	if (Index < 0 || Index > 3 || !Mesh.GetSkinnedAsset()) return nullptr;
	FStancePose& P = Stances[Index];
	const FString Spec = Index == 1 ? CVarDuelFPStanceL.GetValueOnGameThread() : Index == 2 ? CVarDuelFPStanceTop.GetValueOnGameThread()
		: Index == 3 ? CVarDuelFPStanceBroken.GetValueOnGameThread() : CVarDuelFPStanceR.GetValueOnGameThread();
	if (P.Spec == Spec) return &P;
	P.Spec = Spec; P.Bones.Reset(); P.Local.Reset();
	FString Path = Spec, TimeText;
	Spec.Split(TEXT("@"), &Path, &TimeText);
	if (!Path.Contains(TEXT("."))) Path += TEXT(".") + FPaths::GetBaseFilename(Path);
	const UAnimSequence* Seq = LoadObject<UAnimSequence>(nullptr, *Path);
	USkeleton* Skeleton = Mesh.GetSkinnedAsset()->GetSkeleton();
	if (!Seq || !Skeleton) { UE_LOG(LogTemp, Warning, TEXT("DuelFPArms: stance %d clip %s not found"), Index, *Path); return &P; }
	const FReferenceSkeleton& Ref = Mesh.GetSkinnedAsset()->GetRefSkeleton();
	const int32 ClavIdx[2] = {Ref.FindBoneIndex(ClavL), Ref.FindBoneIndex(ClavR)};
	const FAnimExtractContext Ctx(static_cast<double>(FCString::Atof(*TimeText)));
	for (int32 i = 0; i < Ref.GetNum(); ++i)
	{
		bool bArm = false;
		for (int32 a = i; a != INDEX_NONE && !bArm; a = Ref.GetParentIndex(a)) bArm = a == ClavIdx[0] || a == ClavIdx[1];
		if (!bArm) continue;
		const int32 SkelIdx = Skeleton->GetSkeletonBoneIndexFromMeshBoneIndex(Mesh.GetSkinnedAsset(), i);
		if (SkelIdx == INDEX_NONE) continue;
		FTransform Local;
		Seq->GetBoneTransform(Local, FSkeletonPoseBoneIndex(SkelIdx), Ctx, false);
		P.Bones.Add(i); P.Local.Add(Local);
	}
	UE_LOG(LogTemp, Display, TEXT("DuelMetric fpstance %d loaded %s @%s bones=%d"), Index, *Path, *TimeText, P.Bones.Num());
	return &P;
}

void FDuelFPArms::Create(ACombatCharacter& Fighter)
{
	USkeletalMeshComponent* Body = Fighter.GetMesh();
	UPoseableMeshComponent* Mesh = NewObject<UPoseableMeshComponent>(&Fighter, TEXT("FPArms"));
	Mesh->SetSkinnedAssetAndUpdate(Body->GetSkinnedAsset());
	for (int32 Slot = 0; Slot < Body->GetNumMaterials(); ++Slot) Mesh->SetMaterial(Slot, Body->GetMaterial(Slot));
	Mesh->SetUsingAbsoluteLocation(true);
	Mesh->SetUsingAbsoluteRotation(true);
	Mesh->SetUsingAbsoluteScale(true);
	Mesh->SetOnlyOwnerSee(true);
	Mesh->SetCastShadow(false);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->bUseBoundsFromLeaderPoseComponent = false;
	Mesh->SetBoundsScale(4.f); // the bounds of a moving pose: never culled in front of the eye
	Mesh->SetupAttachment(Fighter.GetRootComponent());
	Mesh->RegisterComponent();
	Arms = Mesh;
	BodyKatana = SwordOf(Fighter);
	if (UStaticMeshComponent* Source = BodyKatana.Get())
	{
		UStaticMeshComponent* Copy = NewObject<UStaticMeshComponent>(&Fighter, TEXT("FPKatana"));
		Copy->SetStaticMesh(Source->GetStaticMesh());
		for (int32 Slot = 0; Slot < Source->GetNumMaterials(); ++Slot) Copy->SetMaterial(Slot, Source->GetMaterial(Slot));
		Copy->SetOnlyOwnerSee(true);
		Copy->SetCastShadow(false);
		Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Copy->SetupAttachment(Mesh, Source->GetAttachSocketName());
		Copy->SetRelativeTransform(Source->GetRelativeTransform());
		Copy->RegisterComponent();
		Katana = Copy;
	}
}

void FDuelFPArms::SetBodyHidden(ACombatCharacter& Fighter, bool bHidden)
{
	// Hidden from the owner only; the shadow stays (bCastHiddenShadow), the opponent and other views see the body.
	if (USkeletalMeshComponent* Body = Fighter.GetMesh()) { Body->SetOwnerNoSee(bHidden); Body->bCastHiddenShadow = bHidden; }
	if (UStaticMeshComponent* Sword = BodyKatana.Get()) { Sword->SetOwnerNoSee(bHidden); Sword->bCastHiddenShadow = bHidden; }
}

void FDuelFPArms::GripStance(UPoseableMeshComponent& Mesh, const FMinimalViewInfo& View, const float A[9], const FQuat& Sway, const FVector& Pivot,
	const FVector& CarryOff, const FTransform& FullR, const FTransform& FullL, const FTransform& RNow, const FTransform& LNow, const FTransform& SwordInHandNow, float W)
{
	const UStaticMeshComponent* Sword = Katana.Get();
	const FName WeaponBone(TEXT("weapon_r"));
	if (!Sword || !Sword->GetStaticMesh() || Sword->GetAttachSocketName() != WeaponBone || Mesh.GetBoneIndex(WeaponBone) == INDEX_NONE) return;
	const FQuat ViewQ = View.Rotation.Quaternion();
	const FVector Forward = ViewQ.GetForwardVector(), Right = ViewQ.GetRightVector(), Up = ViewQ.GetUpVector();
	// The katana's frame: Y along the blade (the hilt toward -Y), +Z its back (the curve's outside), -Z the edge.
	const FTransform SwordRel = Sword->GetRelativeTransform(); // on weapon_r
	const FTransform WeaponInHand = Mesh.GetBoneTransformByName(WeaponBone, EBoneSpaces::WorldSpace).GetRelativeTransform(Mesh.GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace));
	const FTransform SwordInHand = SwordRel * WeaponInHand;
	// The hands in the katana's frame, from the clip's grip (its right hand by the guard, the left 13 cm below toward the pommel).
	const FTransform SNow = SwordInHandNow * RNow; // the montage's katana (its weapon bone may differ from the stance clip's)
	FTransform RinS = SwordInHand.Inverse();
	FTransform LinS = FullL.GetRelativeTransform(FullR) * RinS;
	const bool bOneHand = CVarDuelFPGripOneHand.GetValueOnGameThread() != 0;
	{
		const float Dt = Mesh.GetWorld() ? Mesh.GetWorld()->GetDeltaSeconds() : 1.f / 60.f;
		GuardJoin = FMath::FInterpConstantTo(GuardJoin, GripGuard ? 1.f : 0.f, Dt, FMath::Max(0.01f, CVarDuelFPGripGuardJoin.GetValueOnGameThread()));
	}
	const float Join = bOneHand ? FMath::SmoothStep(0.f, 1.f, GuardJoin) : 1.f; // the left hand's share on the hilt
	const bool bSwap = !bOneHand && CVarDuelFPGripSwap.GetValueOnGameThread() != 0; // one hand: the right one stays by the guard
	if (bSwap)
	{
		// The left hand up by the guard and the right one below it (each keeps its turn; they slide along the hilt). The fists
		// trade places, not the hand bones: the fingers wrap above the right hand's bone and below the left's, and trading the
		// bones put both fists on the same 8 cm of the hilt.
		auto Joints = [&](int32 Side)
		{
			TArray<FVector, TInlineAllocator<8>> Out; // the finger joints in the hand's frame
			static const TCHAR* Fingers[] = {TEXT("index_01"), TEXT("index_03"), TEXT("middle_01"), TEXT("middle_03"), TEXT("ring_01"), TEXT("ring_03"), TEXT("pinky_01"), TEXT("pinky_03")};
			const FTransform HandT = Mesh.GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
			for (const TCHAR* F : Fingers)
			{
				const FName Bone(*FString::Printf(TEXT("%s_%s"), F, Side == 0 ? TEXT("r") : TEXT("l")));
				if (Mesh.GetBoneIndex(Bone) == INDEX_NONE) continue;
				Out.Add(HandT.InverseTransformPosition(Mesh.GetBoneTransformByName(Bone, EBoneSpaces::WorldSpace).GetLocation()));
			}
			return Out;
		};
		const auto JR = Joints(0), JL = Joints(1);
		auto Span = [](const FTransform& InS, const TArray<FVector, TInlineAllocator<8>>& J, float& Lo, float& Hi, float& Mid)
		{
			Lo = TNumericLimits<float>::Max(); Hi = -Lo; Mid = 0.f;
			for (const FVector& P : J) { const float Y = InS.TransformPosition(P).Y; Lo = FMath::Min(Lo, Y); Hi = FMath::Max(Hi, Y); Mid += Y / J.Num(); }
		};
		if (JR.Num() > 0 && JL.Num() > 0)
		{
			float RLo, RHi, RMid, LLo, LHi, LMid;
			Span(RinS, JR, RLo, RHi, RMid); Span(LinS, JL, LLo, LHi, LMid);
			const float D = RMid - LMid;
			RinS.AddToTranslation(FVector(0.f, -D, 0.f));
			LinS.AddToTranslation(FVector(0.f, D, 0.f));
		}
	}
	// The wanted katana in the view's frame, with the carried sway.
	const FQuat AimQ = ViewQ * FRotator(A[3], A[4], 0.f).Quaternion();
	const FVector BladeY = AimQ.GetForwardVector();
	const FVector BackZ = FQuat(BladeY, FMath::DegreesToRadians(A[5])).RotateVector(AimQ.GetUpVector());
	FQuat SRot = FRotationMatrix::MakeFromYZ(BladeY, BackZ).ToQuat();
	FVector SPos = View.Location + Forward * A[0] + Right * A[1] + Up * A[2];
	SPos = Pivot + Sway.RotateVector(SPos - Pivot) + CarryOff;
	SRot = (Sway * SRot).GetNormalized();
	const FTransform STarget(SRot, SPos);
	const float PoleOut = A[6], PoleDown = A[7], PoleAhead = A[8];
	// Each hand may turn about the hilt (a grip can roll around it): the turn that leaves its wrist straightest against the
	// forearm the IK will give it (the clip's own wrist angle is the straight one). Moved up by the guard (duel.FPGripSwap)
	// the left hand kept the clip's turn for the lower place and its wrist bent hard (seen by the user).
	const float RollMax = CVarDuelFPGripRoll.GetValueOnGameThread();
	if (RollMax > 0.f)
		for (int32 Side = 0; Side < (Join > 0.f ? 2 : 1); ++Side)
		{
			const FTransform HandT = Mesh.GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
			const FVector U = Mesh.GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace).GetLocation(), E = Mesh.GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace).GetLocation();
			const FVector Natural = HandT.GetRotation().UnrotateVector((HandT.GetLocation() - E).GetSafeNormal()); // the clip's forearm, in the hand's frame
			NaturalFore[Side] = Natural;
			const float L1 = FVector::Dist(U, E), L2 = FVector::Dist(E, HandT.GetLocation());
			const float S = Side == 0 ? 1.f : -1.f;
			const FVector PoleAt = U + Right * (S * PoleOut) - Up * PoleDown + Forward * PoleAhead;
			FTransform& InS = Side == 0 ? RinS : LinS;
			// The hand flipped end for end on the hilt (half a turn about its palm's normal through the fist's middle: the
			// thumb toward the other end, the fingers still round the hilt). The guard clip's left hand holds the hilt the way
			// its forearm comes in from above; put up by the guard with the forearm from below, no turn about the hilt brought
			// its wrist under 88 deg of bend, flipped it is 27.
			FVector Fist = FVector::ZeroVector; int32 NF = 0;
			{
				static const TCHAR* Fingers[] = {TEXT("index_01"), TEXT("index_03"), TEXT("middle_01"), TEXT("middle_03"), TEXT("ring_01"), TEXT("ring_03"), TEXT("pinky_01"), TEXT("pinky_03")};
				for (const TCHAR* F : Fingers)
				{
					const FName Bone(*FString::Printf(TEXT("%s_%s"), F, Side == 0 ? TEXT("r") : TEXT("l")));
					if (Mesh.GetBoneIndex(Bone) == INDEX_NONE) continue;
					Fist += InS.TransformPosition(HandT.InverseTransformPosition(Mesh.GetBoneTransformByName(Bone, EBoneSpaces::WorldSpace).GetLocation())); ++NF;
				}
			}
			FTransform Flipped = InS;
			const FVector Palm = FVector(InS.GetLocation().X, 0.f, InS.GetLocation().Z).GetSafeNormal();
			if (NF > 0 && !Palm.IsNearlyZero() && CVarDuelFPGripFlip.GetValueOnGameThread() != 0)
			{
				const FVector C(0.f, Fist.Y / NF, 0.f);
				Flipped = InS * FTransform(-C) * FTransform(FQuat(Palm, PI)) * FTransform(C);
			}
			float Best = TNumericLimits<float>::Max(), BestDeg = 0.f;
			bool bBestFlip = false;
			for (int32 Flip = 0; Flip < (Flipped.Equals(InS) ? 1 : 2); ++Flip)
			for (float Deg = -RollMax; Deg <= RollMax + 0.1f; Deg += 7.5f)
			{
				const FTransform Cand = (Flip ? Flipped : InS) * FTransform(FQuat(FVector::YAxisVector, FMath::DegreesToRadians(Deg))) * STarget;
				// The elbow two-bone IK would give (toward the pole), and the forearm from it.
				const FVector To = Cand.GetLocation() - U;
				const float Dd = FMath::Clamp(To.Size(), 1.f, (L1 + L2) * 0.999f);
				const FVector Dir = To.GetSafeNormal();
				const float Along = (L1 * L1 - L2 * L2 + Dd * Dd) / (2.f * Dd);
				const FVector Side3 = FVector::VectorPlaneProject(PoleAt - U, Dir).GetSafeNormal();
				const FVector Elbow = U + Dir * Along + Side3 * FMath::Sqrt(FMath::Max(0.f, L1 * L1 - Along * Along));
				const FVector Fore = Cand.GetRotation().UnrotateVector((Cand.GetLocation() - Elbow).GetSafeNormal());
				const float Bend = FMath::Acos(FMath::Clamp(FVector::DotProduct(Fore, Natural), -1.f, 1.f)) + 0.002f * FMath::Abs(Deg);
				if (Bend < Best) { Best = Bend; BestDeg = Deg; bBestFlip = Flip != 0; }
			}
			InS = (bBestFlip ? Flipped : InS) * FTransform(FQuat(FVector::YAxisVector, FMath::DegreesToRadians(BestDeg)));
			GripFlipLog[Side] = bBestFlip;
			GripRollLog[Side] = BestDeg; GripBendLog[Side] = FMath::RadiansToDegrees(Best);
		}
	// No gap between the fists (the clip's 7-8 cm left the left forearm reaching across the view): the left fist comes down
	// to duel.FPGripGap above the right one (finger joints along the hilt), after the hands' turns (a flip moves the fingers).
	if (bSwap)
	{
		static const TCHAR* Fingers[] = {TEXT("index_01"), TEXT("index_03"), TEXT("middle_01"), TEXT("middle_03"), TEXT("ring_01"), TEXT("ring_03"), TEXT("pinky_01"), TEXT("pinky_03")};
		float RHi = -TNumericLimits<float>::Max(), LLo = TNumericLimits<float>::Max();
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FTransform HandT = Mesh.GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
			for (const TCHAR* F : Fingers)
			{
				const FName Bone(*FString::Printf(TEXT("%s_%s"), F, Side == 0 ? TEXT("r") : TEXT("l")));
				if (Mesh.GetBoneIndex(Bone) == INDEX_NONE) continue;
				const float Y = (Side == 0 ? RinS : LinS).TransformPosition(HandT.InverseTransformPosition(Mesh.GetBoneTransformByName(Bone, EBoneSpaces::WorldSpace).GetLocation())).Y;
				if (Side == 0) RHi = FMath::Max(RHi, Y); else LLo = FMath::Min(LLo, Y);
			}
		}
		if (RHi > -TNumericLimits<float>::Max() && LLo < TNumericLimits<float>::Max())
			LinS.AddToTranslation(FVector(0.f, RHi + CVarDuelFPGripGap.GetValueOnGameThread() - LLo, 0.f));
	}
	// Blending in / out (W < 1) the katana moves as one piece from where the clip has it, and each hand slides from its own
	// place on it to the stance's grip: blended hand by hand, the grip came 40-50 cm apart around attacks.
	{
		FTransform R0 = RNow.GetRelativeTransform(SNow), L0 = LNow.GetRelativeTransform(SNow);
		R0.Blend(R0, RinS, W); L0.Blend(L0, LinS, W);
		RinS = R0; LinS = L0;
	}
	FTransform SWant;
	SWant.Blend(SNow, STarget, W);
	auto Solve = [&](int32 Side, const FTransform& Target)
	{
		FTransform Root = Mesh.GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace);
		FTransform Joint = Mesh.GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace);
		FTransform End = Mesh.GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
		const FVector Goal = Target.GetLocation();
		const FQuat GoalRot = Target.GetRotation();
		const float S = Side == 0 ? 1.f : -1.f;
		// The elbow pole: the stance's (down and out) blended from the clip's own elbow.
		const FVector Pole = FMath::Lerp(Joint.GetLocation() + (Joint.GetLocation() - (Root.GetLocation() + End.GetLocation()) * 0.5f),
			Root.GetLocation() + Right * (S * PoleOut) - Up * PoleDown + Forward * PoleAhead, W);
		AnimationCore::SolveTwoBoneIK(Root, Joint, End, Pole, Goal, false, 1.0, 1.0);
		End.SetRotation(GoalRot);
		Mesh.SetBoneTransformByName(Upper[Side], Root, EBoneSpaces::WorldSpace);
		Mesh.SetBoneTransformByName(Lower[Side], Joint, EBoneSpaces::WorldSpace);
		Mesh.SetBoneTransformByName(Hand[Side], End, EBoneSpaces::WorldSpace);
		return FVector::Dist(Mesh.GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace).GetLocation(), Goal);
	};
	const FTransform RWant = RinS * SWant;
	const float ErrR = Solve(0, RWant);
	// The katana rides the right hand where it got to (an arm out of reach moves the blade with it, never off the hand),
	// slid along the hilt for the swapped grip; the left hand goes to its place on that katana.
	const FTransform RGot = Mesh.GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace);
	const FTransform SGot = RinS.Inverse() * RGot;
	Mesh.SetBoneTransformByName(WeaponBone, SwordRel.Inverse() * SGot, EBoneSpaces::WorldSpace);
	FTransform LTarget = LinS * SGot;
	if (bOneHand)
	{
		// The left hand off the hilt, down below the view; blended from its place on the hilt (the clip's) by W.
		float Rest[3] = {5.f, -28.f, -80.f};
		TArray<FString> Parts;
		CVarDuelFPGripRestL.GetValueOnGameThread().ParseIntoArrayWS(Parts);
		for (int32 i = 0; i < 3 && i < Parts.Num(); ++i) Rest[i] = FCString::Atof(*Parts[i]);
		const FVector RestAt = View.Location + Forward * Rest[0] + Right * Rest[1] + Up * Rest[2];
		// Out of the view first: the hand drops (its share along the view's up) ahead of its move across.
		const float Dt = Mesh.GetWorld() ? Mesh.GetWorld()->GetDeltaSeconds() : 1.f / 60.f;
		if (W >= 0.999f) LeftRest = 1.f;
		else if (W > LeftRestPrevW + 1e-4f) LeftRest = FMath::Min(1.f, FMath::Max(LeftRest, W) + Dt * CVarDuelFPGripRestSpeed.GetValueOnGameThread());
		else LeftRest = FMath::Min(LeftRest, W);
		LeftRestPrevW = W;
		const float WL = LeftRest * (1.f - Join);
		const FVector Move = RestAt - LTarget.GetLocation();
		const FVector Drop = Up * FVector::DotProduct(Move, Up);
		LTarget.SetLocation(LTarget.GetLocation() + Drop * FMath::Sqrt(WL) + (Move - Drop) * WL);
	}
	float ErrL = Solve(1, LTarget);
	// The left wrist turned toward its forearm (duel.FPGripWristL, share of the bend from the clip's own wrist angle), about
	// the fist's middle so the fist stays on the hilt; the arm solved again. No turn about the hilt or flip end for end
	// left it straight from where the shoulder is (bend 88 deg; a flip hid the hand behind the hilt).
	const float WristFix = CVarDuelFPGripWristL.GetValueOnGameThread() * W * Join;
	if (WristFix > 0.f && CVarDuelFPGripRoll.GetValueOnGameThread() > 0.f)
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			const FTransform HandT = Mesh.GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace);
			const FVector Fore = (HandT.GetLocation() - Mesh.GetBoneTransformByName(Lower[1], EBoneSpaces::WorldSpace).GetLocation()).GetSafeNormal();
			const FVector Nat = HandT.GetRotation().RotateVector(NaturalFore[1]);
			const FQuat Turn = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Nat, Fore), WristFix);
			FVector Pf = FVector::ZeroVector; int32 N = 0;
			static const TCHAR* Fingers[] = {TEXT("index_01_l"), TEXT("middle_01_l"), TEXT("ring_01_l"), TEXT("pinky_01_l"), TEXT("index_03_l"), TEXT("middle_03_l"), TEXT("ring_03_l"), TEXT("pinky_03_l")};
			for (const TCHAR* F : Fingers) if (Mesh.GetBoneIndex(F) != INDEX_NONE) { Pf += Mesh.GetBoneTransformByName(F, EBoneSpaces::WorldSpace).GetLocation(); ++N; }
			if (N == 0) break;
			Pf /= N;
			FTransform To = HandT;
			To.SetLocation(Pf + Turn.RotateVector(HandT.GetLocation() - Pf));
			To.SetRotation((Turn * HandT.GetRotation()).GetNormalized());
			ErrL = Solve(1, To);
		}
	static int32 Every = 0;
	if (W > 0.5f && (++Every % 15) == 0)
	{
		const FVector T = SGot.GetLocation() - View.Location;
		float Bent[2]; // the wrists as they ended up: the forearm against the clip's own, in the hand's frame
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FTransform HandT = Mesh.GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
			const FVector Fore = HandT.GetRotation().UnrotateVector((HandT.GetLocation() - Mesh.GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace).GetLocation()).GetSafeNormal());
			Bent[Side] = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Fore, NaturalFore[Side]), -1.f, 1.f)));
		}
		UE_LOG(LogTemp, Display, TEXT("DuelMetric fpgripik errR=%.1f errL=%.1f hilt=%.0f,%.0f,%.0f stance=%d roll=%.0f,%.0f flip=%d,%d wristbend=%.0f,%.0f bent=%.0f,%.0f"), ErrR, ErrL,
			FVector::DotProduct(T, Forward), FVector::DotProduct(T, Right), FVector::DotProduct(T, Up), StanceNow, GripRollLog[0], GripRollLog[1], GripFlipLog[0] ? 1 : 0, GripFlipLog[1] ? 1 : 0, GripBendLog[0], GripBendLog[1], Bent[0], Bent[1]);
	}
}

void FDuelFPArms::MoveSlashFx(USkeletalMeshComponent& Body, bool bToArms)
{
	UPoseableMeshComponent* Mesh = Arms.Get();
	if (!bToArms)
	{
		// Back to the body, where they were (same socket, same offset).
		for (const TWeakObjectPtr<UNiagaraComponent>& Weak : MovedFx)
			if (UNiagaraComponent* Fx = Weak.Get(); Fx && Mesh && Fx->GetAttachParent() == Mesh)
				Fx->AttachToComponent(&Body, FAttachmentTransformRules::KeepRelativeTransform, Fx->GetAttachSocketName());
		MovedFx.Reset();
		return;
	}
	MovedFx.RemoveAll([](const TWeakObjectPtr<UNiagaraComponent>& Weak) { return !Weak.IsValid(); });
	if (!Mesh || CVarDuelFPSlashFx.GetValueOnGameThread() == 0) return;
	TArray<UNiagaraComponent*> Found;
	for (USceneComponent* Child : Body.GetAttachChildren())
		if (UNiagaraComponent* Fx = Cast<UNiagaraComponent>(Child))
			// Ground marks (NS_Slash_Decal_*) stay where the body really stands.
			if (!Fx->GetAsset() || !Fx->GetAsset()->GetName().Contains(TEXT("Decal"))) Found.Add(Fx);
	for (UNiagaraComponent* Fx : Found)
	{
		// The copy shares the skeleton, so the same socket and relative offset put it on the sword the player sees.
		// Restarted: in the frame it was spawned it may already have emitted from the hidden body's sword (a streak).
		Fx->AttachToComponent(Mesh, FAttachmentTransformRules::KeepRelativeTransform, Fx->GetAttachSocketName());
		if (Fx->IsActive()) Fx->ResetSystem();
		MovedFx.Add(Fx);
		UE_LOG(LogTemp, Display, TEXT("DuelMetric fpfx moved system=%s socket=%s"), Fx->GetAsset() ? *Fx->GetAsset()->GetName() : TEXT("-"), *Fx->GetAttachSocketName().ToString());
	}
}

void FDuelFPArms::Disable(ACombatCharacter& Fighter)
{
	if (!bActive) return;
	bActive = false;
	SetBodyHidden(Fighter, false);
	if (USkeletalMeshComponent* Body = Fighter.GetMesh()) MoveSlashFx(*Body, false);
	if (Arms.IsValid()) Arms->SetVisibility(false, true);
	HandShift = HandShiftLeft = FVector::ZeroVector;
	CopyPush = 0.f;
	TiltPitch = TiltYaw = 0.f;
	ArmTiltPitch = ArmTiltYaw = 0.f;
}

void FDuelFPArms::Update(ACombatCharacter& Fighter, const FMinimalViewInfo& View, float DeltaSeconds)
{
	USkeletalMeshComponent* Body = Fighter.GetMesh();
	if (CVarDuelFPArms.GetValueOnGameThread() == 0 || !Body || Body->GetBoneIndex(HeadBone) == INDEX_NONE) { Disable(Fighter); return; }
	// A different pawn (or the old one destroyed): start over on this one (its body is not hidden yet).
	if (Arms.IsValid() && Arms->GetOwner() != &Fighter)
	{
		Arms->DestroyComponent();
		if (Katana.IsValid()) Katana->DestroyComponent();
		Arms = nullptr; Katana = nullptr; BodyKatana = nullptr; MovedFx.Reset();
		bActive = false;
	}
	if (!Arms.IsValid()) { bActive = false; Create(Fighter); }
	UPoseableMeshComponent* Mesh = Arms.Get();
	if (!Mesh) return;
	if (!bActive)
	{
		bActive = true;
		HandShift = HandShiftLeft = FVector::ZeroVector;
		CopyPush = 0.f;
		TiltPitch = TiltYaw = 0.f;
		ArmTiltPitch = ArmTiltYaw = 0.f;
		SetBodyHidden(Fighter, true);
		Mesh->SetVisibility(true, true);
	}

	// The body's pose this frame (local transforms, after its AnimBP: montages, inertialization, clash IK).
	Mesh->CopyPoseFromSkeletalComponent(Body);

	// Placement: the body as drawn, turned about its anchor (shoulders, or the head) so the chest faces the view's yaw,
	// moved so the anchor sits at a fixed place below and behind the eye.
	const bool bShoulders = CVarDuelFPAnchor.GetValueOnGameThread() == 1;
	const FVector HeadAt = bShoulders ? (Body->GetSocketLocation(ClavL) + Body->GetSocketLocation(ClavR)) * 0.5f : Body->GetSocketLocation(HeadBone);
	// The shoulder line from the shoulder joints (upperarm_l -> upperarm_r, ~35 cm apart). The clavicle bones start
	// 5 cm apart near the sternum: their line swung tens of degrees with small offsets and turned / rolled the copy with it.
	const bool bJoints = Body->GetBoneIndex(Upper[0]) != INDEX_NONE && Body->GetBoneIndex(Upper[1]) != INDEX_NONE;
	const FVector Across = bJoints ? Body->GetSocketLocation(Upper[0]) - Body->GetSocketLocation(Upper[1]) : Body->GetSocketLocation(ClavR) - Body->GetSocketLocation(ClavL);
	const FVector ChestForward = FVector::CrossProduct(FVector(Across.X, Across.Y, 0.f).GetSafeNormal(), FVector::UpVector);
	const float ChestYaw = ChestForward.IsNearlyZero() ? Fighter.GetActorRotation().Yaw : ChestForward.Rotation().Yaw;
	// Mode 0 turns the chest to the view (the clip's torso twist is lost: in attacks / parries the drawn arms and blade
	// were 70-90 deg off the real ones); mode 1 turns the capsule's facing to the view and keeps the twist.
	// duel.FPChestToView blends between them (1 = mode 0, 0 = mode 1); the mode wins when set to 1.
	const float ChestToView = CVarDuelFPAlignMode.GetValueOnGameThread() == 1 ? 0.f : FMath::Clamp(CVarDuelFPChestToView.GetValueOnGameThread(), 0.f, 1.f);
	const float ActorYaw = Fighter.GetActorRotation().Yaw;
	const float FromYaw = ChestForward.IsNearlyZero() ? ActorYaw : ActorYaw + FRotator::NormalizeAxis(ChestYaw - ActorYaw) * ChestToView;
	const float Turn = FRotator::NormalizeAxis(View.Rotation.Yaw - FromYaw) * FMath::Clamp(CVarDuelFPAlign.GetValueOnGameThread(), 0.f, 1.f);
	FQuat Spin(FVector::UpVector, FMath::DegreesToRadians(Turn));
	// Upright: also take out the clip's lean and roll (a dodge tipped the copy's chest, bringing a shoulder plate up into the view).
	const float Upright = FMath::Clamp(CVarDuelFPUpright.GetValueOnGameThread(), 0.f, 1.f);
	const FName SpineTop(TEXT("spine_03")), SpineLow(TEXT("spine_01"));
	if (Upright > 0.f && Body->GetBoneIndex(SpineTop) != INDEX_NONE && Body->GetBoneIndex(SpineLow) != INDEX_NONE && !Across.IsNearlyZero())
	{
		const FVector ChestUp = Body->GetSocketLocation(SpineTop) - Body->GetSocketLocation(SpineLow);
		if (!ChestUp.IsNearlyZero() && !FVector::Parallel(Across.GetSafeNormal(), ChestUp.GetSafeNormal()))
		{
			// The spine is stood up (its axis exact, the shoulder line only made square to it): levelling the shoulder line
			// instead rolled the copy 30 deg in the idle stance (one shoulder sits lower) and swung the arms with it.
			const FQuat Chest = FRotationMatrix::MakeFromZY(ChestUp, Across).ToQuat();
			const FQuat Turned = Spin * Chest;
			const FQuat Want = FRotationMatrix::MakeFromZY(FVector::UpVector, Turned.GetAxisY()).ToQuat();
			Spin = (FQuat::Slerp(FQuat::Identity, Want * Turned.Inverse(), Upright) * Spin).GetNormalized();
		}
	}
	const FVector ViewYaw = FRotator(0.f, View.Rotation.Yaw, 0.f).Vector();
	const FVector HeadTarget = bShoulders
		? View.Location - ViewYaw * CVarDuelFPShoulderBack.GetValueOnGameThread() - FVector(0.f, 0.f, CVarDuelFPShoulderDown.GetValueOnGameThread())
		: View.Location - ViewYaw * CVarDuelFPHeadBack.GetValueOnGameThread() - FVector(0.f, 0.f, CVarDuelFPHeadDown.GetValueOnGameThread());
	FTransform Place = Body->GetComponentTransform();
	Place.SetRotation(Spin * Place.GetRotation());
	Place.SetLocation(HeadTarget + Spin.RotateVector(Place.GetLocation() - HeadAt));
	Mesh->SetWorldTransform(Place);

	// Nothing below the chest or above the neck in front of the eye.
	if (CVarDuelFPTorso.GetValueOnGameThread() != 0)
	{
		// Parent to child: each torso bone shrinks where it is, the clavicles are put back where they were (their local
		// transforms take the inverse scale), so the arms keep the body's pose and nothing else is drawn.
		static const FName Torso[] = {TEXT("pelvis"), TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("neck_01"), TEXT("thigh_l"), TEXT("thigh_r")};
		// Every transform is read before any is changed (shrinking a parent moves its children toward it).
		FTransform Saved[2], TorsoAt[UE_ARRAY_COUNT(Torso)];
		const bool bHasClav = Mesh->GetBoneIndex(ClavL) != INDEX_NONE && Mesh->GetBoneIndex(ClavR) != INDEX_NONE;
		if (bHasClav)
		{
			Saved[0] = Mesh->GetBoneTransformByName(ClavL, EBoneSpaces::ComponentSpace);
			Saved[1] = Mesh->GetBoneTransformByName(ClavR, EBoneSpaces::ComponentSpace);
		}
		for (int32 i = 0; i < UE_ARRAY_COUNT(Torso); ++i)
			if (Mesh->GetBoneIndex(Torso[i]) != INDEX_NONE) TorsoAt[i] = Mesh->GetBoneTransformByName(Torso[i], EBoneSpaces::ComponentSpace);
		for (int32 i = 0; i < UE_ARRAY_COUNT(Torso); ++i)
			if (Mesh->GetBoneIndex(Torso[i]) != INDEX_NONE)
			{
				TorsoAt[i].SetScale3D(FVector(0.001f));
				Mesh->SetBoneTransformByName(Torso[i], TorsoAt[i], EBoneSpaces::ComponentSpace);
			}
		if (bHasClav)
		{
			Mesh->SetBoneTransformByName(ClavL, Saved[0], EBoneSpaces::ComponentSpace);
			Mesh->SetBoneTransformByName(ClavR, Saved[1], EBoneSpaces::ComponentSpace);
		}
	}
	else
	{
		TArray<FString> Hide;
		CVarDuelFPCollapse.GetValueOnGameThread().ParseIntoArray(Hide, TEXT(","));
		for (const FString& Bone : Hide) Collapse(*Mesh, FName(*Bone.TrimStartAndEnd()));
	}

	// Hands into view: the right hand (the sword hand) is kept inside a box of the view; both hands get the same shift.
	const FVector Forward = View.Rotation.Vector();
	const FVector Right = FRotationMatrix(View.Rotation).GetScaledAxis(EAxis::Y);
	const FVector Up = FRotationMatrix(View.Rotation).GetScaledAxis(EAxis::Z);
	const float HalfW = FMath::Tan(FMath::DegreesToRadians(View.FOV * 0.5f));
	const float HalfH = HalfW / FMath::Max(1.f, View.AspectRatio > 0.f ? View.AspectRatio : 16.f / 9.f);
	// Standing / moving (no montage) the katana hangs low at the hip and its blade points under the view: the hands sit
	// higher (duel.FPIdleHandLow), eased in and out with the other pulls.
	const UAnimInstance* Anim = Body->GetAnimInstance();
	const bool bIdleRaw = Anim && !Anim->IsAnyMontagePlaying();
	// duel.FPStanceHold: a dodge, a hit reaction or the posture break keeps the ready stance (mode 2) and counts as idle
	// for the arms; blending to those clips' poses and back pulled the grip 30-70 cm apart.
	const UAnimMontage* HeldM = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
	// Walking / running counts too: the player's locomotion plays as a looping montage (DuelMotion, Locomotion), and the arms
	// fell back to the run clip's pose (hands apart at the bottom corners) whenever the player moved. So does a frame with
	// only blending-out montages (none active): the stance came back only after the blend-out.
	// The guard too, in the one-handed grip stance (the user: the stance stays, the left hand joins the hilt).
	const bool bGuardHold = CVarDuelFPIdlePose.GetValueOnGameThread() == 3 && CVarDuelFPGripOneHand.GetValueOnGameThread() != 0 && CVarDuelFPGripGuardJoin.GetValueOnGameThread() > 0.f;
	GripGuard = bGuardHold && (Fighter.IsDefending() || Fighter.ActiveMotion == ECombatMotion::GuardHit);
	const bool bHoldStance = !bIdleRaw && CVarDuelFPStanceHold.GetValueOnGameThread() != 0 && CVarDuelFPIdlePose.GetValueOnGameThread() >= 2
		&& (!HeldM || (Fighter.ActiveMotionMontage.Get() == HeldM
		&& (Fighter.ActiveMotion == ECombatMotion::Locomotion || Fighter.ActiveMotion == ECombatMotion::Dodge || Fighter.ActiveMotion == ECombatMotion::Hit || Fighter.ActiveMotion == ECombatMotion::Groggy
			|| (bGuardHold && (Fighter.ActiveMotion == ECombatMotion::Guard || Fighter.ActiveMotion == ECombatMotion::GuardHit)))));
	const bool bIdle = bIdleRaw || bHoldStance;
	// Snap weight (duel.FPSnap): 1 inside a montage's AttackTrace window (ramped in before it, out after), and at contacts
	// (guard held, the start of parry / deflect montages). Montage time, so the ramps scale with the play rate.
	{
		float Goal = 0.f;
		const UAnimMontage* M = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
		if (CVarDuelFPSnap.GetValueOnGameThread() != 0 && M)
		{
			const float Pos = Anim->Montage_GetPosition(M);
			const float Lead = FMath::Max(0.01f, CVarDuelFPSnapLead.GetValueOnGameThread()), Out = FMath::Max(0.01f, CVarDuelFPSnapOut.GetValueOnGameThread());
			float PrevEnd = 0.f;
			TArray<FVector2f, TInlineAllocator<4>> Windows;
			for (const FAnimNotifyEvent& E : M->Notifies)
				if (E.NotifyStateClass && E.NotifyStateClass->IsA<UAnimNotifyState_AttackTrace>()) Windows.Add(FVector2f(E.GetTriggerTime(), E.GetEndTriggerTime()));
			Windows.Sort([](const FVector2f& A, const FVector2f& B) { return A.X < B.X; });
			for (const FVector2f& Wd : Windows)
			{
				// The ramp starts no earlier than the previous window's end (fast follow-ups) or the montage start.
				const float From = FMath::Max(Wd.X - Lead, PrevEnd);
				if (Pos >= Wd.X && Pos <= Wd.Y) Goal = 1.f;
				else if (Pos >= From && Pos < Wd.X) Goal = FMath::Max(Goal, FMath::SmoothStep(From, Wd.X, Pos));
				else if (Pos > Wd.Y && Pos < Wd.Y + Out) Goal = FMath::Max(Goal, 1.f - FMath::SmoothStep(Wd.Y, Wd.Y + Out, Pos));
				PrevEnd = Wd.Y;
			}
			const FString Name = M->GetName();
			// The guard held in the one-handed grip stance keeps the stance (the user's choice), not the body's guard pose.
			if (Fighter.IsGuardMontage(M)) { if (!bGuardHold) Goal = FMath::Max(Goal, FMath::SmoothStep(0.f, Lead, Pos)); }
			else if (Fighter.IsParryReaction(M) || Name.Contains(TEXT("Parry")) || Name.Contains(TEXT("Deflect")))
			{
				const float Hold = CVarDuelFPSnapContact.GetValueOnGameThread();
				Goal = FMath::Max(Goal, Pos <= Hold ? FMath::SmoothStep(0.f, 0.05f, Pos) : 1.f - FMath::SmoothStep(Hold, Hold + Out, Pos));
			}
		}
		SnapW = Goal;
	}
	const float HandLow = bIdle ? FMath::Min(CVarDuelFPHandLow.GetValueOnGameThread(), CVarDuelFPIdleHandLow.GetValueOnGameThread()) : CVarDuelFPHandLow.GetValueOnGameThread();
	// View-space shift that brings a point inside the hand box (x: forward, y: right, z: up).
	auto InBox = [&](const FVector& World)
	{
		const FVector H = World - View.Location;
		const float X = FVector::DotProduct(H, Forward), Y = FVector::DotProduct(H, Right), Z = FVector::DotProduct(H, Up);
		const float Depth = FMath::Max(X, CVarDuelFPHandDepth.GetValueOnGameThread());
		const float Side = HalfW * CVarDuelFPHandSide.GetValueOnGameThread() * Depth;
		const float CY = FMath::Clamp(Y, -Side, Side);
		const float CZ = FMath::Clamp(Z, -HalfH * HandLow * Depth, HalfH * CVarDuelFPHandHigh.GetValueOnGameThread() * Depth);
		return FVector(Depth - X, CY - Y, CZ - Z);
	};
	const UStaticMeshComponent* Sword = Katana.Get();
	// The copy's katana in the world from fresh bone transforms (the component's own cache, and so the katana's, is
	// refreshed only at the end of the frame). It rides weapon_r, a bone, not a socket: looking it up as a socket failed
	// and every blade step below was skipped until this was fixed.
	auto SwordTransform = [&](FTransform& Out) -> bool
	{
		if (!Sword || !Sword->GetStaticMesh()) return false;
		const FName At = Sword->GetAttachSocketName();
		if (const USkeletalMeshSocket* S = Mesh->GetSocketByName(At))
		{
			if (Mesh->GetBoneIndex(S->BoneName) == INDEX_NONE) return false;
			Out = Sword->GetRelativeTransform() * S->GetSocketLocalTransform() * Mesh->GetBoneTransformByName(S->BoneName, EBoneSpaces::WorldSpace);
			return true;
		}
		if (Mesh->GetBoneIndex(At) == INDEX_NONE) return false;
		Out = Sword->GetRelativeTransform() * Mesh->GetBoneTransformByName(At, EBoneSpaces::WorldSpace);
		return true;
	};
	const bool bHands = Mesh->GetBoneIndex(Hand[0]) != INDEX_NONE && Mesh->GetBoneIndex(Hand[1]) != INDEX_NONE;
	// duel.FPHandMode 1: the hands and blade are brought into the view first by turning the whole copy about its
	// shoulders (the arm keeps its shape), the per-hand pull below only takes up what is left, at most duel.FPHandShiftMax.
	// Mode 0 (the pull alone) moved the hands 70+ cm from the pose in idle / hits / posture break: arms stretched straight
	// up from the bottom of the view like tubes.
	const bool bRigid = CVarDuelFPHandMode.GetValueOnGameThread() == 1;
	if (bRigid && bHands)
	{
		const float Max = CVarDuelFPArmTilt.GetValueOnGameThread();
		const float Clr = CVarDuelFPArmClear.GetValueOnGameThread();
		TArray<FVector, TInlineAllocator<8>> HandP, BladeP, LimbP;
		for (int32 Side = 0; Side < 2; ++Side) HandP.Add(Mesh->GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace).GetLocation());
		FTransform B;
		if (SwordTransform(B))
		{
			const float Len = Sword->GetStaticMesh()->GetBoundingBox().Max.Y;
			for (int32 i = 0; i < 5; ++i) BladeP.Add(B.TransformPosition(FVector(0.f, FMath::Lerp(Len * 0.2f, Len, i / 4.f), 0.f)));
		}
		for (int32 Side = 0; Side < 2; ++Side)
			if (Mesh->GetBoneIndex(Lower[Side]) != INDEX_NONE && Mesh->GetBoneIndex(Upper[Side]) != INDEX_NONE)
			{
				const FVector Elbow = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace).GetLocation();
				LimbP.Add(Elbow);
				LimbP.Add((Elbow + Mesh->GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace).GetLocation()) * 0.5f);
			}
		auto Seen = [&](const FVector& W, float Margin)
		{
			const FVector P = W - View.Location;
			const float X = FVector::DotProduct(P, Forward);
			return X > 10.f && FMath::Abs(FVector::DotProduct(P, Right)) < X * HalfW * Margin && FMath::Abs(FVector::DotProduct(P, Up)) < X * HalfH * Margin;
		};
		auto Near = [&](const FVector& W) { const FVector P = W - View.Location; return Clr > 0.f && FVector::DotProduct(P, Forward) > 0.f && P.Size() < Clr * 0.9f; };
		auto Value = [&](float Pi, float Ya, bool& bNear)
		{
			const FQuat Q = FQuat(Up, FMath::DegreesToRadians(Ya)) * FQuat(Right, FMath::DegreesToRadians(Pi));
			int32 H = 0, Bl = 0; bNear = false;
			for (const FVector& P : HandP) { const FVector W = HeadTarget + Q.RotateVector(P - HeadTarget); H += Seen(W, 0.85f); bNear |= Near(W); }
			for (const FVector& P : BladeP) { const FVector W = HeadTarget + Q.RotateVector(P - HeadTarget); Bl += Seen(W, 0.95f); bNear |= Near(W); }
			for (const FVector& P : LimbP) bNear |= Near(HeadTarget + Q.RotateVector(P - HeadTarget));
			return H * 10 + FMath::Min(Bl, 3) * 3;
		};
		float WantP = 0.f, WantY = 0.f;
		bool bNear0;
		const int32 Base = Value(0.f, 0.f, bNear0);
		if (Max > 0.f && Base < 2 * 10 + 2 * 3)
		{
			int32 Best = Base; float BestCost = 0.f;
			const int32 Steps = 5;
			for (int32 a = -Steps; a <= Steps; ++a)
				for (int32 b = -Steps; b <= Steps; ++b)
				{
					const float Pi = Max * a / Steps, Ya = Max * b / Steps;
					bool bNear;
					const int32 V = Value(Pi, Ya, bNear);
					if (bNear) continue;
					const float Cost = Pi * Pi + Ya * Ya;
					if (V > Best || (V == Best && V > Base && Cost < BestCost)) { Best = V; BestCost = Cost; WantP = Pi; WantY = Ya; }
				}
		}
		const float TE = CVarDuelFPSwingTiltEase.GetValueOnGameThread();
		ArmTiltPitch = TE > 0.f && DeltaSeconds > 0.f ? FMath::FInterpTo(ArmTiltPitch, WantP, DeltaSeconds, TE) : WantP;
		ArmTiltYaw = TE > 0.f && DeltaSeconds > 0.f ? FMath::FInterpTo(ArmTiltYaw, WantY, DeltaSeconds, TE) : WantY;
		if (FMath::Abs(ArmTiltPitch) > 0.05f || FMath::Abs(ArmTiltYaw) > 0.05f)
		{
			const FQuat Q = FQuat(Up, FMath::DegreesToRadians(ArmTiltYaw)) * FQuat(Right, FMath::DegreesToRadians(ArmTiltPitch));
			FTransform T = Mesh->GetComponentTransform();
			T.SetLocation(HeadTarget + Q.RotateVector(T.GetLocation() - HeadTarget));
			T.SetRotation(Q * T.GetRotation());
			Mesh->SetWorldTransform(T);
		}
	}
	else ArmTiltPitch = ArmTiltYaw = 0.f;
	// First-person ready stance (duel.FPIdlePose): with no montage the clip holds the katana low at the back hip, out of
	// view, and pulling those hands into the box folded the elbows up in front of the eye ("tube arms"). Instead the arms
	// take a stance set in the view's frame, like the idle weapon pose of first-person games: the right hand in front and
	// below the eye, the blade forward and up, the left hand on the hilt, elbows down and out. Blended in / out.
	{
		const float Rate = CVarDuelFPIdleBlend.GetValueOnGameThread();
		const float Goal = (CVarDuelFPIdlePose.GetValueOnGameThread() != 0 && bIdle) ? 1.f : 0.f;
		IdlePoseW = Rate > 0.f && DeltaSeconds > 0.f ? FMath::FInterpConstantTo(IdlePoseW, Goal, DeltaSeconds, Rate * 0.25f) : Goal;
		// The left hand's grip on the hilt, relative to the right hand, taken only while a guard montage is held (both hands
		// really on the hilt there). Taken from any frame with the hands close it caught hands passing each other in a dodge,
		// and the stance after it held the left hand open beside the hilt.
		const UAnimMontage* GuardM = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
		if (bHands && GuardM && Fighter.IsGuardPoseMontage(GuardM))
		{
			const FTransform BR = Body->GetBoneTransform(Body->GetBoneIndex(Hand[0])), BL = Body->GetBoneTransform(Body->GetBoneIndex(Hand[1]));
			if (FVector::Dist(BR.GetLocation(), BL.GetLocation()) < 15.f)
			{
				IdleGripL = BL.GetRelativeTransform(BR);
				UE_LOG(LogTemp, Verbose, TEXT("DuelMetric fpgrip %s"), *IdleGripL.ToString());
				bIdleGripL = true;
			}
		}
		FTransform Blade;
		const bool bArms = bHands && Mesh->GetBoneIndex(Lower[0]) != INDEX_NONE && Mesh->GetBoneIndex(Upper[0]) != INDEX_NONE
			&& Mesh->GetBoneIndex(Lower[1]) != INDEX_NONE && Mesh->GetBoneIndex(Upper[1]) != INDEX_NONE;
		const float W = FMath::SmoothStep(0.f, 1.f, IdlePoseW);
		if (W > 0.001f && bArms && CVarDuelFPIdlePose.GetValueOnGameThread() == 1 && SwordTransform(Blade))
		{
			auto Solve = [&](int32 Side, const FVector& Target, const FQuat& HandRot, float Weight)
			{
				FTransform Root = Mesh->GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace);
				FTransform Joint = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace);
				FTransform End = Mesh->GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
				const FVector Goal3 = FMath::Lerp(End.GetLocation(), Target, Weight);
				const FQuat GoalRot = FQuat::Slerp(End.GetRotation(), HandRot, Weight);
				const float S = Side == 0 ? 1.f : -1.f;
				// Elbows down and out, a little forward.
				const FVector Pole = Root.GetLocation() + Right * (S * 30.f) - Up * 45.f + Forward * 10.f;
				AnimationCore::SolveTwoBoneIK(Root, Joint, End, Pole, Goal3, false, 1.0, 1.0);
				End.SetRotation(GoalRot);
				Mesh->SetBoneTransformByName(Upper[Side], Root, EBoneSpaces::WorldSpace);
				Mesh->SetBoneTransformByName(Lower[Side], Joint, EBoneSpaces::WorldSpace);
				Mesh->SetBoneTransformByName(Hand[Side], End, EBoneSpaces::WorldSpace);
			};
			// The blade's wanted direction in the view's frame, and the turn of the right hand that gives it.
			const FQuat ViewQ = View.Rotation.Quaternion();
			const FQuat Aim = ViewQ * FRotator(CVarDuelFPIdleBladePitch.GetValueOnGameThread(), CVarDuelFPIdleBladeYaw.GetValueOnGameThread(), 0.f).Quaternion();
			const FVector Want = Aim.GetForwardVector();
			const FTransform HandR = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace);
			const FVector Now = Blade.GetUnitAxis(EAxis::Y);
			FQuat BladeTurn = FQuat::FindBetweenNormals(Now, Want);
			// The edge (the katana's X axis) faces down / forward of the blade: turn about the blade to the side of Aim's -Z.
			{
				const FVector Edge = (BladeTurn * Blade.GetUnitAxis(EAxis::X)).GetSafeNormal();
				const FVector WantEdge = FQuat(Want, FMath::DegreesToRadians(CVarDuelFPIdleBladeRoll.GetValueOnGameThread())).RotateVector(-Aim.GetUpVector());
				const FVector E0 = FVector::VectorPlaneProject(Edge, Want).GetSafeNormal(), E1 = FVector::VectorPlaneProject(WantEdge, Want).GetSafeNormal();
				if (!E0.IsNearlyZero() && !E1.IsNearlyZero()) BladeTurn = FQuat::FindBetweenNormals(E0, E1) * BladeTurn;
			}
			const FQuat RotR = (BladeTurn * HandR.GetRotation()).GetNormalized();
			const FVector TargetR = View.Location + Forward * CVarDuelFPIdleFwd.GetValueOnGameThread() + Right * CVarDuelFPIdleRight.GetValueOnGameThread() + Up * CVarDuelFPIdleUp.GetValueOnGameThread();
			Solve(0, TargetR, RotR, W);
			// Left hand on the hilt: the grip the clips use two-handed (left hand relative to the right), else below the right
			// hand along the hilt with its own turn.
			{
				const FTransform R = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace);
				if (bIdleGripL)
				{
					const FTransform L = IdleGripL * R;
					Solve(1, L.GetLocation(), L.GetRotation(), W);
					// The grip check: the left hand's place against the guard clip's grip, in the right hand's frame (cm).
					static int32 GripEvery = 0;
					if (W > 0.5f && (++GripEvery % 15) == 0)
					{
						const FTransform RNow = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace), LNow = Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace);
						UE_LOG(LogTemp, Display, TEXT("DuelMetric fpgrip err=%.1f w=%.2f montage=%s"), FVector::Dist(LNow.GetRelativeTransform(RNow).GetLocation(), IdleGripL.GetLocation()), W,
							Anim && Anim->GetCurrentActiveMontage() ? *Anim->GetCurrentActiveMontage()->GetName() : TEXT("-"));
					}
				}
				else if (SwordTransform(Blade))
				{
					const float Low = Sword->GetStaticMesh()->GetBoundingBox().Min.Y;
					Solve(1, Blade.TransformPosition(FVector(0.f, Low < -5.f ? Low * 0.55f : -12.f, 0.f)), Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace).GetRotation(), W);
				}
			}
		}
	}
	float StanceHold = 0.f; // the stance's weight: the hand box pull below gives way to it (it held the hands 0.4 down)
	// duel.FPIdlePose 2: the ready stance taken from a clip (a guard): every bone from the clavicles out gets the clip's
	// local transform (so wrists, fingers and the two-handed grip are as authored), then the whole copy moves rigidly so
	// the right hand is where duel.FPStanceAim* says and the blade points near the wanted way. Moving rigidly keeps each
	// wrist's angle to its forearm; IK to a place would not.
	const bool bGrip = CVarDuelFPIdlePose.GetValueOnGameThread() == 3;
	if (CVarDuelFPIdlePose.GetValueOnGameThread() >= 2 && IdlePoseW > 0.001f && bHands && Mesh->GetBoneIndex(Upper[0]) != INDEX_NONE && Mesh->GetBoneIndex(Upper[1]) != INDEX_NONE)
	{
		const float W = FMath::SmoothStep(0.f, 1.f, IdlePoseW);
		const int32 WantStance = Fighter.bGroggy && CVarDuelFPStanceHold.GetValueOnGameThread() != 0 ? 3 : FMath::Clamp(CVarDuelFPStance.GetValueOnGameThread(), 0, 2);
		if (WantStance != StanceNow) { StancePrev = StanceNow; StanceNow = WantStance; StanceBlend = 0.f; }
		const float SBTime = CVarDuelFPStanceBlend.GetValueOnGameThread();
		StanceBlend = SBTime > 0.f && DeltaSeconds > 0.f ? FMath::Min(1.f, StanceBlend + DeltaSeconds / SBTime) : 1.f;
		const FStancePose* Now = LoadStance(*Mesh, bGrip ? 0 : StanceNow);
		const FStancePose* Prev = StanceBlend < 1.f && !bGrip ? LoadStance(*Mesh, StancePrev) : nullptr;
		if (Now && Now->Bones.Num() > 0 && Mesh->GetSkinnedAsset())
		{
			const float SB = FMath::SmoothStep(0.f, 1.f, StanceBlend);
			// The hands and katana as the clip / montage has them, before the stance clip's pose goes on (grip mode blends from these).
			const FTransform PreR = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace), PreL = Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace);
			FTransform PreSword;
			const bool bPreSword = SwordTransform(PreSword);
			const FReferenceSkeleton& Ref = Mesh->GetSkinnedAsset()->GetRefSkeleton();
			TMap<int32, FTransform> Done;
			FTransform FullR, FullL;
			TMap<int32, FTransform> Full;
			for (int32 k = 0; k < Now->Bones.Num(); ++k)
			{
				const int32 i = Now->Bones[k];
				FTransform Local = Now->Local[k];
				if (Prev && Prev->Bones.Num() == Now->Bones.Num()) Local.Blend(Prev->Local[k], Now->Local[k], SB);
				const int32 Parent = Ref.GetParentIndex(i);
				const FName Name = Ref.GetBoneName(i);
				// Above the clavicles the body's own (uncollapsed) component-space pose is the parent.
				FTransform ParentCS, ParentFull;
				if (const FTransform* P = Done.Find(Parent)) { ParentCS = *P; ParentFull = Full.FindChecked(Parent); }
				else
				{
					const int32 BI = Parent != INDEX_NONE ? Body->GetBoneIndex(Ref.GetBoneName(Parent)) : INDEX_NONE;
					ParentCS = ParentFull = BI != INDEX_NONE ? Body->GetBoneTransform(BI, FTransform::Identity) : FTransform::Identity;
				}
				const FTransform Target = Local * ParentCS;
				Full.Add(i, Local * ParentFull);
				FTransform Out;
				Out.Blend(Mesh->GetBoneTransformByName(Name, EBoneSpaces::ComponentSpace), Target, W);
				Done.Add(i, Out);
				Mesh->SetBoneTransformByName(Name, Out, EBoneSpaces::ComponentSpace);
				if (Name == Hand[0]) FullR = Full[i];
				if (Name == Hand[1]) FullL = Full[i];
			}
			// The aim: per stance "ahead right up pitch yaw", blended with the stance (the hand jumped to the new spot in one
			// frame when the posture break switched stances).
			auto AimOf = [bGrip](int32 Index, float Out[9])
			{
				const FString AimSpec = bGrip
					? (Index == 1 ? CVarDuelFPGripAimL.GetValueOnGameThread() : Index == 2 ? CVarDuelFPGripAimTop.GetValueOnGameThread()
						: Index == 3 ? CVarDuelFPGripAimBroken.GetValueOnGameThread() : CVarDuelFPGripAimR.GetValueOnGameThread())
					: (Index == 1 ? CVarDuelFPStanceAimL.GetValueOnGameThread() : Index == 2 ? CVarDuelFPStanceAimTop.GetValueOnGameThread()
						: Index == 3 ? CVarDuelFPStanceAimBroken.GetValueOnGameThread() : CVarDuelFPStanceAimR.GetValueOnGameThread());
				TArray<FString> Parts;
				AimSpec.ParseIntoArrayWS(Parts);
				// Grip mode: numbers 7-9 (optional) are the stance's own elbow pole (as duel.FPGripPole).
				TArray<FString> PoleParts;
				CVarDuelFPGripPole.GetValueOnGameThread().ParseIntoArrayWS(PoleParts);
				const float Def[9] = {36.f, 21.f, -15.f, 30.f, 30.f, 0.f, PoleParts.Num() > 0 ? FCString::Atof(*PoleParts[0]) : 35.f,
					PoleParts.Num() > 1 ? FCString::Atof(*PoleParts[1]) : 45.f, PoleParts.Num() > 2 ? FCString::Atof(*PoleParts[2]) : 0.f};
				for (int32 n = 0; n < 9; ++n) Out[n] = n < Parts.Num() ? FCString::Atof(*Parts[n]) : Def[n];
			};
			float A[9], APrev[9];
			AimOf(StanceNow, A);
			if (StanceBlend < 1.f)
			{
				AimOf(StancePrev, APrev);
				for (int32 n = 0; n < 9; ++n) A[n] = FMath::Lerp(APrev[n], A[n], SB);
			}
			// The body's sway carried into the held stance (duel.FPStanceCarry): the chest's move and turn (component space, so
			// root motion's travel is left out) from where it stood in the stance - a dodge's lean, a hit's push - through a
			// spring, applied about a point below the eye (the chest). Rigid: the grip holds.
			FQuat Sway = FQuat::Identity;
			const FVector Pivot = View.Location - Up * 25.f;
			{
				const int32 ChestI = Body->GetBoneIndex(TEXT("spine_03"));
				FVector PosWant = FVector::ZeroVector, RotWant = FVector::ZeroVector;
				if (ChestI != INDEX_NONE)
				{
					const FTransform Chest = Body->GetBoneTransform(ChestI, FTransform::Identity);
					if (bIdleRaw) { ChestRefLoc = Chest.GetLocation(); ChestRefRot = Chest.GetRotation(); bChestRef = true; }
					else if (bHoldStance && bChestRef)
					{
						const float Gain = CVarDuelFPStanceCarry.GetValueOnGameThread();
						const FQuat CQ = Body->GetComponentQuat();
						PosWant = (CQ.RotateVector(Chest.GetLocation() - ChestRefLoc) * Gain).GetClampedToMaxSize(CVarDuelFPStanceCarryMax.GetValueOnGameThread());
						RotWant = ((CQ * (Chest.GetRotation() * ChestRefRot.Inverse()) * CQ.Inverse()).GetNormalized().ToRotationVector() * Gain)
							.GetClampedToMaxSize(FMath::DegreesToRadians(CVarDuelFPStanceCarryDeg.GetValueOnGameThread()));
					}
				}
				const float K = FMath::Max(1.f, CVarDuelFPStanceSpring.GetValueOnGameThread()), C = 2.f * CVarDuelFPStanceDamp.GetValueOnGameThread() * FMath::Sqrt(K);
				const int32 Steps = FMath::Clamp(FMath::CeilToInt(DeltaSeconds / 0.008f), 1, 8);
				const float Dt = DeltaSeconds / Steps;
				for (int32 n = 0; n < Steps; ++n)
				{
					CarryVel += (K * (PosWant - CarryPos) - C * CarryVel) * Dt; CarryPos += CarryVel * Dt;
					CarryRotVel += (K * (RotWant - CarryRot) - C * CarryRotVel) * Dt; CarryRot += CarryRotVel * Dt;
				}
				Sway = FQuat::MakeFromRotationVector(CarryRot * W);
				static int32 CarryEvery = 0;
				if (bHoldStance && (++CarryEvery % 6) == 0)
					UE_LOG(LogTemp, Display, TEXT("DuelMetric fpcarry pos=%.1f deg=%.1f want=%.1f motion=%d montage=%s"), CarryPos.Size(), FMath::RadiansToDegrees(CarryRot.Size()), PosWant.Size(), int32(Fighter.ActiveMotion), *GetNameSafe(HeldM));
			}
			if (bGrip)
				GripStance(*Mesh, View, A, Sway, Pivot, CarryPos * W, FullR, FullL, PreR, PreL, bPreSword ? PreSword.GetRelativeTransform(PreR) : FTransform::Identity, W);
			else
			{
			// The copy moves rigidly (every joint keeps its angle, so wrists stay as authored): the right hand goes to the aimed
			// spot and the blade to the wanted direction; what is left free is the roll about the blade. Turned about the eye
			// instead (the earlier way), the hand's spot used up the turn and the blade's direction came from the clip: the
			// right stance's blade crossed the screen's middle (the boss) toward the upper left.
			const FVector H = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace).GetLocation();
			const FVector Goal = View.Location + Forward * A[0] + Right * A[1] + Up * A[2];
			FQuat Q = FQuat::Identity;
			FTransform B;
			if (SwordTransform(B))
			{
				// Search: the blade within duel.FPStanceSpread of the wanted direction, and the roll about it; costs: an upper arm
				// (joint, middle), elbow or clavicle within duel.FPStanceClear of the eye inside the view (the collapsed torso's
				// open shoulder edges showed there; 1 per 2 cm), a shoulder, upper arm middle or clavicle in the view at all (2 each:
				// an arm came down from the top of the view), an elbow above the right hand's line of sight, in the view or not (1.5: a forearm came down from the top), the blade off the
				// wanted direction (1 per radian), the shoulders moved from the body's (duel.FPStanceShoulder per 30 cm).
				const FVector WantDir = (View.Rotation.Quaternion() * FRotator(A[3], A[4], 0.f).Quaternion()).GetForwardVector();
				const FVector Blade0 = B.GetUnitAxis(EAxis::Y);
				TArray<FVector, TInlineAllocator<10>> Limb;
				FVector Shoulder[2];
				for (int32 Side = 0; Side < 2; ++Side)
				{
					const FVector U = Mesh->GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace).GetLocation();
					const FVector E = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace).GetLocation();
					Limb.Add(U); Limb.Add(E); Limb.Add((U + E) * 0.5f); // index 1 and 4 are elbows
					Shoulder[Side] = U;
				}
				if (Mesh->GetBoneIndex(ClavL) != INDEX_NONE) Limb.Add(Mesh->GetBoneTransformByName(ClavL, EBoneSpaces::WorldSpace).GetLocation());
				if (Mesh->GetBoneIndex(ClavR) != INDEX_NONE) Limb.Add(Mesh->GetBoneTransformByName(ClavR, EBoneSpaces::WorldSpace).GetLocation());
				const float Clear = CVarDuelFPStanceClear.GetValueOnGameThread(), Spread = CVarDuelFPStanceSpread.GetValueOnGameThread();
				const float ShoulderW = CVarDuelFPStanceShoulder.GetValueOnGameThread(), Sticky = CVarDuelFPStanceSticky.GetValueOnGameThread();
				const FVector Side0 = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace).GetRotation().GetAxisZ();
				auto ToView = [&](const FVector& V) { return FVector(FVector::DotProduct(V, Forward), FVector::DotProduct(V, Right), FVector::DotProduct(V, Up)); };
				const bool bLast = !StanceLastBlade.IsNearlyZero() && W > 0.5f;
				FVector PickBlade = FVector::ZeroVector, PickSide = FVector::ZeroVector;
				float Best = TNumericLimits<float>::Max();
				for (int32 a = -2; a <= 2; ++a)
					for (int32 b = -2; b <= 2; ++b)
					{
						const FVector Dir = (FQuat(Up, FMath::DegreesToRadians(Spread * a / 2.f)) * FQuat(Right, FMath::DegreesToRadians(Spread * b / 2.f))).RotateVector(WantDir);
						const FQuat BladeTurn = FQuat::FindBetweenNormals(Blade0, Dir);
						const float BladeErr = FMath::Acos(FMath::Clamp(FVector::DotProduct(Dir, WantDir), -1.f, 1.f));
						for (int32 c = 0; c < 24; ++c)
						{
							const FQuat Cand = FQuat(Dir, FMath::DegreesToRadians(15.f * c)) * BladeTurn;
							float Intrude = 0.f, Seen = 0.f;
							const float HandY = FVector::DotProduct(Goal - View.Location, Up) / FMath::Max(1.f, FVector::DotProduct(Goal - View.Location, Forward));
							for (int32 k = 0; k < Limb.Num(); ++k)
							{
								const FVector P = Goal + Cand.RotateVector(Limb[k] - H) - View.Location;
								const float X = FVector::DotProduct(P, Forward);
								const bool bIn = X > 1.f && FMath::Abs(FVector::DotProduct(P, Right)) < X * HalfW * 1.05f && FMath::Abs(FVector::DotProduct(P, Up)) < X * HalfH * 1.05f;
								const bool bElbow = k == 1 || k == 4;
								// An elbow above the hand's line of sight (in the view or above it): the forearm came down from the top.
								if (bElbow && (X > 1.f ? FVector::DotProduct(P, Up) / X > HandY : FVector::DotProduct(P, Up) > 0.f)) Seen += 1.5f;
								if (!bIn) continue;
								if (P.Size() < Clear) Intrude += Clear - P.Size();
								if (!bElbow) Seen += 2.f;
							}
							const float Moved = (FVector::Dist(Goal + Cand.RotateVector(Shoulder[0] - H), Shoulder[0]) + FVector::Dist(Goal + Cand.RotateVector(Shoulder[1] - H), Shoulder[1])) * 0.5f;
							const FVector BladeV = ToView(Dir), SideV = ToView(Cand.RotateVector(Side0));
							const float Stick = bLast ? Sticky * (FMath::Acos(FMath::Clamp(FVector::DotProduct(BladeV, StanceLastBlade), -1.f, 1.f)) + FMath::Acos(FMath::Clamp(FVector::DotProduct(SideV, StanceLastSide), -1.f, 1.f))) : 0.f;
							const float Cost = Intrude * 0.5f + Seen + BladeErr + ShoulderW * Moved / 30.f + Stick;
							if (Cost < Best) { Best = Cost; Q = Cand; PickBlade = BladeV; PickSide = SideV; }
						}
					}
				if (!PickBlade.IsNearlyZero()) { StanceLastBlade = PickBlade; StanceLastSide = PickSide; }
			}
			Q = FQuat::Slerp(FQuat::Identity, Q, W).GetNormalized();
			StanceHold = W;
			const FVector HandTo = FMath::Lerp(H, Goal, W);
			FTransform T = Mesh->GetComponentTransform();
			T.SetLocation(HandTo + Q.RotateVector(T.GetLocation() - H));
			T.SetRotation(Q * T.GetRotation());
			T.SetLocation(Pivot + Sway.RotateVector(T.GetLocation() - Pivot) + CarryPos * W);
			T.SetRotation(Sway * T.GetRotation());
			Mesh->SetWorldTransform(T);
			// The grip check against the stance clip's own grip (left hand in the right hand's frame, cm).
			static int32 GripEvery2 = 0;
			if (W > 0.5f && (++GripEvery2 % 15) == 0)
			{
				const FTransform RNow = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace), LNow = Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace);
				UE_LOG(LogTemp, Display, TEXT("DuelMetric fpgrip err=%.1f w=%.2f stance=%d montage=%s"), FVector::Dist(LNow.GetRelativeTransform(RNow).GetLocation(), FullL.GetRelativeTransform(FullR).GetLocation()), W, StanceNow,
					Anim && Anim->GetCurrentActiveMontage() ? *Anim->GetCurrentActiveMontage()->GetName() : TEXT("-"));
			}
			}
			StanceHold = W;
		}
	}
	// duel.FPWristClamp: each wrist's angle to its forearm as the pose has it now (the clip's, or the stance's), before the
	// pulls / IK below bend it (two-bone IK keeps the hand's turn in the world while the forearm swings).
	FQuat WristRef[2];
	const bool bWristRef = bHands && Mesh->GetBoneIndex(Lower[0]) != INDEX_NONE && Mesh->GetBoneIndex(Lower[1]) != INDEX_NONE;
	if (bWristRef)
		for (int32 Side = 0; Side < 2; ++Side)
			WristRef[Side] = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace).GetRotation().Inverse() * Mesh->GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace).GetRotation();
	const FVector HandAt[2] = {bHands ? Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace).GetLocation() : FVector::ZeroVector,
		bHands ? Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace).GetLocation() : FVector::ZeroVector};
	const bool bPull = CVarDuelFPHandPull.GetValueOnGameThread() != 0;
	FVector Wanted = bHands && bPull ? InBox(HandAt[0]) * (1.f - StanceHold) : FVector::ZeroVector;
	const float ShiftMax = CVarDuelFPHandShiftMax.GetValueOnGameThread();
	if (bRigid) Wanted = Wanted.GetClampedToMaxSize(ShiftMax);
	// Hands apart (a one-handed moment): the free hand is kept in the box on its own, else it moves with the sword hand.
	const bool bTwoHanded = !bHands || FVector::Dist(HandAt[0], HandAt[1]) < 25.f;
	const FVector WantedLeft = bTwoHanded || !bPull ? FVector::ZeroVector : (bRigid ? InBox(HandAt[1]).GetClampedToMaxSize(ShiftMax) : InBox(HandAt[1])) * (1.f - StanceHold);
	// The copy's katana sweeping past the eye: the hands go forward until the blade is duel.FPBladeClear in front of it.
	const float Clear = CVarDuelFPBladeClear.GetValueOnGameThread();
	FTransform Blade0T;
	if (Clear > 0.f && SwordTransform(Blade0T))
	{
		const FTransform& Blade = Blade0T;
		const float Length = Sword->GetStaticMesh()->GetBoundingBox().Max.Y;
		float Push = 0.f;
		for (int32 i = 0; i <= 6; ++i)
		{
			const FVector P = Blade.TransformPosition(FVector(0.f, FMath::Lerp(0.f, Length, i / 6.f), 0.f)) - View.Location;
			const float X = FVector::DotProduct(P, Forward);
			const float Lateral = FVector(0.f, FVector::DotProduct(P, Right), FVector::DotProduct(P, Up)).Size();
			if (Lateral < Clear && X > -Clear) Push = FMath::Max(Push, FMath::Sqrt(FMath::Max(0.f, Clear * Clear - Lateral * Lateral)) - X);
		}
		Wanted.X = FMath::Max(Wanted.X, Push);
	}
	const float Ease = CVarDuelFPHandEase.GetValueOnGameThread();
	HandShift = Ease > 0.f && DeltaSeconds > 0.f ? FMath::VInterpTo(HandShift, Wanted, DeltaSeconds, Ease) : Wanted;
	// Pushing forward (a blade or hand closing on the eye) follows at once; easing back out stays gradual.
	if (Wanted.X > HandShift.X) HandShift.X = Wanted.X;
	HandShiftLeft = Ease > 0.f && DeltaSeconds > 0.f ? FMath::VInterpTo(HandShiftLeft, bTwoHanded ? HandShift : WantedLeft, DeltaSeconds, Ease) : (bTwoHanded ? HandShift : WantedLeft);
	if (bTwoHanded) HandShiftLeft = HandShift; // a grip holds
	// One-handed grip stance: the left hand on its way to rest drops the pull into the box at its own (fast) pace. Eased out
	// with the stance, the pull held it at the lower left of the view for a while after each attack.
	const float LeftOff = StanceHold > 0.f && CVarDuelFPIdlePose.GetValueOnGameThread() == 3 && CVarDuelFPGripOneHand.GetValueOnGameThread() != 0 ? LeftRest * (1.f - FMath::SmoothStep(0.f, 1.f, GuardJoin)) : 0.f;
	const FVector Shifts[2] = {Forward * HandShift.X + Right * HandShift.Y + Up * HandShift.Z,
		(Forward * HandShiftLeft.X + Right * HandShiftLeft.Y + Up * HandShiftLeft.Z) * (1.f - LeftOff)};
	for (int32 Side = 0; Side < 2; ++Side)
		{
			const FVector& Shift = Shifts[Side];
			if (Shift.SizeSquared() <= 0.25f) continue;
			if (Mesh->GetBoneIndex(Hand[Side]) == INDEX_NONE || Mesh->GetBoneIndex(Lower[Side]) == INDEX_NONE || Mesh->GetBoneIndex(Upper[Side]) == INDEX_NONE) continue;
			FTransform Root = Mesh->GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace);
			FTransform Joint = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace);
			FTransform End = Mesh->GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
			const FVector Pole = Joint.GetLocation() + (Joint.GetLocation() - (Root.GetLocation() + End.GetLocation()) * 0.5f);
			AnimationCore::SolveTwoBoneIK(Root, Joint, End, Pole, End.GetLocation() + Shift, false, 1.0, 1.0);
			Mesh->SetBoneTransformByName(Upper[Side], Root, EBoneSpaces::WorldSpace);
			Mesh->SetBoneTransformByName(Lower[Side], Joint, EBoneSpaces::WorldSpace);
			Mesh->SetBoneTransformByName(Hand[Side], End, EBoneSpaces::WorldSpace);
		}
	// Elbows and the hilt raised across the face (a deflect, a high guard) can come within a hand of the eye even with the
	// hands pulled in (the arm is at full stretch, the IK cannot take them further): the whole copy then moves forward
	// along the view until every elbow / hand / blade point in view is duel.FPArmClear in front of the eye.
	const float ArmClear = CVarDuelFPArmClear.GetValueOnGameThread();
	float Need = 0.f;
	if (ArmClear > 0.f)
	{
		TArray<FVector, TInlineAllocator<12>> Points;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			if (Mesh->GetBoneIndex(Lower[Side]) != INDEX_NONE)
			{
				const FVector Elbow = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace).GetLocation();
				Points.Add(Elbow);
				// The upper arm's middle (its shoulder plate filled a corner of the view in 30-56% of parry / deflect frames).
				if (Mesh->GetBoneIndex(Upper[Side]) != INDEX_NONE)
					Points.Add((Elbow + Mesh->GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace).GetLocation()) * 0.5f);
			}
			if (Mesh->GetBoneIndex(Hand[Side]) != INDEX_NONE) Points.Add(Mesh->GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace).GetLocation());
		}
		FTransform Blade;
		if (SwordTransform(Blade))
		{
			const float Length = Sword->GetStaticMesh()->GetBoundingBox().Max.Y;
			for (int32 i = 0; i <= 6; ++i) Points.Add(Blade.TransformPosition(FVector(0.f, FMath::Lerp(0.f, Length, i / 6.f), 0.f)));
		}
		for (const FVector& World : Points)
		{
			const FVector P = World - View.Location;
			const float X = FVector::DotProduct(P, Forward);
			if (X <= 0.f) continue; // beside or behind the eye: moving it forward would bring it into the view
			const float Lateral = FVector(0.f, FVector::DotProduct(P, Right), FVector::DotProduct(P, Up)).Size();
			if (Lateral < ArmClear) Need = FMath::Max(Need, FMath::Sqrt(ArmClear * ArmClear - Lateral * Lateral) - X);
		}
		Need = FMath::Min(Need, CVarDuelFPArmPushMax.GetValueOnGameThread());
		Need *= 1.f - SnapW; // the push moves the blade too: while snapped what is seen must be what is judged
	}
	CopyPush = Need >= CopyPush || Ease <= 0.f || DeltaSeconds <= 0.f ? Need : FMath::FInterpTo(CopyPush, Need, DeltaSeconds, Ease);
	if (CopyPush > 0.1f) Mesh->SetWorldLocation(Mesh->GetComponentLocation() + Forward * CopyPush);

	// Swings carrying the blade out of the view (over the shoulder, overhead, low behind): during a montage the whole copy
	// tilts about its shoulders (pitch about the view's right axis, yaw about its up axis, up to duel.FPSwingTilt degrees)
	// by the smallest turn that brings the blade's middle into the view without losing a hand that was in it or bringing
	// anything within duel.FPArmClear of the eye. The arm's own pose (wrists, grip) is untouched.
	const float TiltMax = CVarDuelFPSwingTilt.GetValueOnGameThread();
	float WantPitch = 0.f, WantYaw = 0.f;
	if (CVarDuelFPSwingTiltLog.GetValueOnGameThread())
	{
		static int32 Every = 0;
		if ((++Every % 30) == 0)
			UE_LOG(LogTemp, Display, TEXT("DuelMetric fptiltgate idle=%d sword=%d socket=%d hands=%d montage=%s"), bIdle ? 1 : 0, Sword ? 1 : 0, Sword && (Mesh->GetSocketByName(Sword->GetAttachSocketName()) || Mesh->GetBoneIndex(Sword->GetAttachSocketName()) != INDEX_NONE) ? 1 : 0, bHands ? 1 : 0,
				Anim && Anim->GetCurrentActiveMontage() ? *Anim->GetCurrentActiveMontage()->GetName() : TEXT("-"));
	}
	FTransform Blade;
	if (TiltMax > 0.f && !bRigid && !bIdle && bHands && SwordTransform(Blade))
	{
		// Bone transforms are read through the component, which already carries the push.
		const FVector Pushed = Forward * CopyPush;
		const float Length = Sword->GetStaticMesh()->GetBoundingBox().Max.Y;
		FVector BladePts[5];
		for (int32 i = 0; i < 5; ++i) BladePts[i] = Blade.TransformPosition(FVector(0.f, FMath::Lerp(Length * 0.2f, Length, i / 4.f), 0.f));
		const FVector HandPts[2] = {Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace).GetLocation(),
			Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace).GetLocation()};
		// Elbows and upper arms are only checked for nearness (a tilt brought the left elbow to the eye in 9% of attack frames).
		TArray<FVector, TInlineAllocator<4>> LimbPts;
		for (int32 Side = 0; Side < 2; ++Side)
			if (Mesh->GetBoneIndex(Lower[Side]) != INDEX_NONE && Mesh->GetBoneIndex(Upper[Side]) != INDEX_NONE)
			{
				const FVector Elbow = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace).GetLocation();
				LimbPts.Add(Elbow);
				LimbPts.Add((Elbow + Mesh->GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace).GetLocation()) * 0.5f);
			}
		const FVector Pivot = HeadTarget + Pushed;
		auto InView = [&](const FVector& W)
		{
			const FVector P = W - View.Location;
			const float X = FVector::DotProduct(P, Forward);
			return X > 10.f && FMath::Abs(FVector::DotProduct(P, Right)) < X * HalfW * 0.95f && FMath::Abs(FVector::DotProduct(P, Up)) < X * HalfH * 0.95f;
		};
		auto TooNear = [&](const FVector& W)
		{
			const FVector P = W - View.Location;
			return ArmClear > 0.f && FVector::DotProduct(P, Forward) > 0.f && P.Size() < ArmClear * 0.9f;
		};
		auto Score = [&](float PitchDeg, float YawDeg, int32& BladeIn, int32& HandsIn, bool& bNear)
		{
			const FQuat Q = FQuat(Up, FMath::DegreesToRadians(YawDeg)) * FQuat(Right, FMath::DegreesToRadians(PitchDeg));
			BladeIn = HandsIn = 0; bNear = false;
			for (const FVector& B : BladePts) { const FVector W = Pivot + Q.RotateVector(B - Pivot); BladeIn += InView(W); bNear |= TooNear(W); }
			for (const FVector& H : HandPts) { const FVector W = Pivot + Q.RotateVector(H - Pivot); HandsIn += InView(W); bNear |= TooNear(W); }
			for (const FVector& L : LimbPts) bNear |= TooNear(Pivot + Q.RotateVector(L - Pivot));
		};
		int32 Blade0, Hands0; bool bNear0;
		Score(0.f, 0.f, Blade0, Hands0, bNear0);
		if (Blade0 < 2)
		{
			float Best = TNumericLimits<float>::Max();
			int32 BestBlade = Blade0;
			const int32 Steps = 4;
			for (int32 a = -Steps; a <= Steps; ++a)
				for (int32 b = -Steps; b <= Steps; ++b)
				{
					const float Pi = TiltMax * a / Steps, Ya = TiltMax * b / Steps;
					int32 BladeIn, HandsIn; bool bNear;
					Score(Pi, Ya, BladeIn, HandsIn, bNear);
					if (bNear || HandsIn < Hands0) continue;
					const float Cost = FMath::Square(Pi) + FMath::Square(Ya);
					const int32 Got = FMath::Min(BladeIn, 3);
					if (Got > BestBlade || (Got == BestBlade && Got > Blade0 && Cost < Best)) { BestBlade = Got; Best = Cost; WantPitch = Pi; WantYaw = Ya; }
				}
			static int32 LogEvery = 0;
			if (CVarDuelFPSwingTiltLog.GetValueOnGameThread() && (++LogEvery % 10) == 0)
				UE_LOG(LogTemp, Display, TEXT("DuelMetric fptilt blade0=%d hands0=%d near0=%d best=%d pitch=%.0f yaw=%.0f push=%.1f"), Blade0, Hands0, bNear0 ? 1 : 0, BestBlade, WantPitch, WantYaw, CopyPush);
		}
	}
	const float TiltEase = CVarDuelFPSwingTiltEase.GetValueOnGameThread();
	TiltPitch = TiltEase > 0.f && DeltaSeconds > 0.f ? FMath::FInterpTo(TiltPitch, WantPitch, DeltaSeconds, TiltEase) : WantPitch;
	TiltYaw = TiltEase > 0.f && DeltaSeconds > 0.f ? FMath::FInterpTo(TiltYaw, WantYaw, DeltaSeconds, TiltEase) : WantYaw;
	if (FMath::Abs(TiltPitch) > 0.05f || FMath::Abs(TiltYaw) > 0.05f)
	{
		const FQuat Q = FQuat(Up, FMath::DegreesToRadians(TiltYaw * (1.f - SnapW))) * FQuat(Right, FMath::DegreesToRadians(TiltPitch * (1.f - SnapW)));
		const FVector Pivot = HeadTarget + Forward * CopyPush;
		FTransform T = Mesh->GetComponentTransform();
		T.SetLocation(Pivot + Q.RotateVector(T.GetLocation() - Pivot));
		T.SetRotation(Q * T.GetRotation());
		Mesh->SetWorldTransform(T);
	}
	// The visible katana on the real one (duel.FPSnap): the copy's hands go to the real hands by two-bone IK (poles at the
	// real elbows); a real hand out of the copy's reach moves the whole copy toward it by the difference (in at once, out
	// eased), so the blade's place and turn match the judged blade while the arms keep the copy's shoulders.
	FVector WantFollow = FVector::ZeroVector;
	const bool bArmBones = bHands && Mesh->GetBoneIndex(Lower[0]) != INDEX_NONE && Mesh->GetBoneIndex(Upper[0]) != INDEX_NONE
		&& Mesh->GetBoneIndex(Lower[1]) != INDEX_NONE && Mesh->GetBoneIndex(Upper[1]) != INDEX_NONE
		&& Body->GetBoneIndex(Hand[0]) != INDEX_NONE && Body->GetBoneIndex(Lower[0]) != INDEX_NONE && Body->GetBoneIndex(Lower[1]) != INDEX_NONE;
	if (SnapW > 0.001f && bArmBones)
	{
		const FTransform BR = Body->GetBoneTransform(Body->GetBoneIndex(Hand[0])), BL = Body->GetBoneTransform(Body->GetBoneIndex(Hand[1]));
		const FVector PoleR = Body->GetBoneTransform(Body->GetBoneIndex(Lower[0])).GetLocation(), PoleL = Body->GetBoneTransform(Body->GetBoneIndex(Lower[1])).GetLocation();
		const FVector TargetR = FMath::Lerp(Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace).GetLocation(), BR.GetLocation(), SnapW);
		const FVector Shoulder = Mesh->GetBoneTransformByName(Upper[0], EBoneSpaces::WorldSpace).GetLocation();
		const float Over = FVector::Dist(Shoulder, TargetR) - CVarDuelFPSnapReach.GetValueOnGameThread() * FMath::Max(1.f, CVarDuelFPSnapStretch.GetValueOnGameThread());
		if (Over > 0.f) WantFollow = (TargetR - Shoulder).GetSafeNormal() * Over;
	}
	SnapFollow = WantFollow.SizeSquared() >= SnapFollow.SizeSquared() || DeltaSeconds <= 0.f ? WantFollow : FMath::VInterpTo(SnapFollow, WantFollow, DeltaSeconds, 12.f);
	if (!SnapFollow.IsNearlyZero(0.1f)) Mesh->SetWorldLocation(Mesh->GetComponentLocation() + SnapFollow);
	if (SnapW > 0.001f && bArmBones)
	{
		auto SolveTo = [&](int32 Side, const FVector& Goal, const FQuat& GoalRot, const FVector& PoleAt, float Weight)
		{
			FTransform Root = Mesh->GetBoneTransformByName(Upper[Side], EBoneSpaces::WorldSpace);
			FTransform Joint = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace);
			FTransform End = Mesh->GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
			const FVector To = FMath::Lerp(End.GetLocation(), Goal, Weight);
			const FQuat Rot = FQuat::Slerp(End.GetRotation(), GoalRot, Weight);
			// The real elbow is the pole: the arm bends the way the judged arm does.
			const float Stretch = FMath::Max(1.f, CVarDuelFPSnapStretch.GetValueOnGameThread());
			AnimationCore::SolveTwoBoneIK(Root, Joint, End, PoleAt, To, Stretch > 1.f, 1.0, Stretch);
			End.SetRotation(Rot);
			Mesh->SetBoneTransformByName(Upper[Side], Root, EBoneSpaces::WorldSpace);
			Mesh->SetBoneTransformByName(Lower[Side], Joint, EBoneSpaces::WorldSpace);
			Mesh->SetBoneTransformByName(Hand[Side], End, EBoneSpaces::WorldSpace);
		};
		const FTransform BR = Body->GetBoneTransform(Body->GetBoneIndex(Hand[0])), BL = Body->GetBoneTransform(Body->GetBoneIndex(Hand[1]));
		SolveTo(0, BR.GetLocation(), BR.GetRotation(), Body->GetBoneTransform(Body->GetBoneIndex(Lower[0])).GetLocation(), SnapW);
		// Two-handed: the left hand keeps the grip on the copy's hilt (off the right hand), so it cannot slip off the hilt
		// when the right hand's IK falls a little short; one-handed: it goes to the real left hand.
		if (FVector::Dist(BR.GetLocation(), BL.GetLocation()) < 15.f)
		{
			const FTransform L = BL.GetRelativeTransform(BR) * Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace);
			SolveTo(1, L.GetLocation(), L.GetRotation(), Body->GetBoneTransform(Body->GetBoneIndex(Lower[1])).GetLocation(), 1.f);
		}
		else SolveTo(1, BL.GetLocation(), BL.GetRotation(), Body->GetBoneTransform(Body->GetBoneIndex(Lower[1])).GetLocation(), SnapW);
		static int32 Every = 0;
		if ((++Every % 15) == 0)
		{
			FTransform Vis;
			const UStaticMeshComponent* RealSword = BodyKatana.Get();
			const float Err = SwordTransform(Vis) && RealSword ? FVector::Dist(Vis.GetLocation(), RealSword->GetComponentLocation()) : -1.f;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric fpsnap w=%.2f follow=%.1f err=%.1f montage=%s"), SnapW, SnapFollow.Size(), Err, Anim && Anim->GetCurrentActiveMontage() ? *Anim->GetCurrentActiveMontage()->GetName() : TEXT("-"));
		}
	}
	// duel.FPWristClamp: the wrists' bend from the clip's / stance's own angle limited (duel.FPWristSwing), twist past
	// duel.FPWristTwist moved into the forearm (the hand keeps its turn), weighted by 1 - snap: while the visible katana is
	// on the judged one nothing moves (hits / parries stay where they are judged). Two-handed, only the right (sword) wrist
	// is limited and the left hand is put back on the grip (its own twist still goes to the forearm).
	if (bWristRef && bHands && CVarDuelFPWristClamp.GetValueOnGameThread() != 0 && SnapW < 0.999f)
	{
		const float ClampW = 1.f - SnapW;
		const float SwingMax = FMath::DegreesToRadians(CVarDuelFPWristSwing.GetValueOnGameThread()), TwistMax = FMath::DegreesToRadians(CVarDuelFPWristTwist.GetValueOnGameThread());
		const FTransform R0 = Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace), L0 = Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace);
		const bool bTwo = FVector::Dist(R0.GetLocation(), L0.GetLocation()) < 25.f;
		const FTransform GripL = L0.GetRelativeTransform(R0);
		float Raw[2][2] = {{0.f, 0.f}, {0.f, 0.f}};
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FTransform LowerT = Mesh->GetBoneTransformByName(Lower[Side], EBoneSpaces::WorldSpace), HandT = Mesh->GetBoneTransformByName(Hand[Side], EBoneSpaces::WorldSpace);
			const FQuat LR = LowerT.GetRotation();
			FQuat Dev = ((LR.Inverse() * HandT.GetRotation()) * WristRef[Side].Inverse()).GetNormalized();
			if (Dev.W < 0.f) Dev = -Dev;
			const FVector AxisL = LR.Inverse().RotateVector((HandT.GetLocation() - LowerT.GetLocation()).GetSafeNormal());
			if (AxisL.IsNearlyZero()) continue;
			FQuat Swing, Twist;
			Dev.ToSwingTwist(AxisL, Swing, Twist);
			if (Swing.W < 0.f) Swing = -Swing;
			if (Twist.W < 0.f) Twist = -Twist;
			const float SwingA = Swing.GetAngle();
			const float TwistA = Twist.GetTwistAngle(AxisL);
			Raw[Side][0] = FMath::RadiansToDegrees(SwingA); Raw[Side][1] = FMath::RadiansToDegrees(TwistA);
			const bool bLimitSwing = Side == 0 || !bTwo;
			const FQuat SwingC = bLimitSwing && SwingA > SwingMax ? FQuat(Swing.GetRotationAxis(), SwingMax) : Swing;
			const FQuat NewDev = FQuat::Slerp(Dev, SwingC * Twist, ClampW).GetNormalized();
			const float Excess = FMath::Sign(TwistA) * FMath::Max(0.f, FMath::Abs(TwistA) - TwistMax) * ClampW;
			const FQuat ToForearm(AxisL, Excess);
			FTransform NewLower = LowerT;
			NewLower.SetRotation((LR * ToForearm).GetNormalized());
			FTransform NewHand = HandT;
			NewHand.SetRotation((LR * NewDev * WristRef[Side]).GetNormalized());
			Mesh->SetBoneTransformByName(Lower[Side], NewLower, EBoneSpaces::WorldSpace);
			Mesh->SetBoneTransformByName(Hand[Side], NewHand, EBoneSpaces::WorldSpace);
		}
		if (bTwo)
		{
			// The left hand back on the grip, off the (limited) right hand: two-bone IK, pole the current elbow.
			const FTransform L = GripL * Mesh->GetBoneTransformByName(Hand[0], EBoneSpaces::WorldSpace);
			FTransform Root = Mesh->GetBoneTransformByName(Upper[1], EBoneSpaces::WorldSpace);
			FTransform Joint = Mesh->GetBoneTransformByName(Lower[1], EBoneSpaces::WorldSpace);
			FTransform End = Mesh->GetBoneTransformByName(Hand[1], EBoneSpaces::WorldSpace);
			if (!End.GetLocation().Equals(L.GetLocation(), 0.05f) || !End.GetRotation().Equals(L.GetRotation(), 1e-4f))
			{
				AnimationCore::SolveTwoBoneIK(Root, Joint, End, Joint.GetLocation(), L.GetLocation(), false, 1.0, 1.0);
				End.SetRotation(L.GetRotation());
				Mesh->SetBoneTransformByName(Upper[1], Root, EBoneSpaces::WorldSpace);
				Mesh->SetBoneTransformByName(Lower[1], Joint, EBoneSpaces::WorldSpace);
				Mesh->SetBoneTransformByName(Hand[1], End, EBoneSpaces::WorldSpace);
			}
		}
		static int32 WristEvery = 0;
		if ((++WristEvery % 10) == 0)
			UE_LOG(LogTemp, Display, TEXT("DuelMetric fpwrist r_swing=%.0f r_twist=%.0f l_swing=%.0f l_twist=%.0f two=%d snap=%.2f idle=%d montage=%s"), Raw[0][0], Raw[0][1], Raw[1][0], Raw[1][1], bTwo ? 1 : 0, SnapW, bIdle ? 1 : 0,
				Anim && Anim->GetCurrentActiveMontage() ? *Anim->GetCurrentActiveMontage()->GetName() : TEXT("-"));
	}
	MoveSlashFx(*Body, true);
}
