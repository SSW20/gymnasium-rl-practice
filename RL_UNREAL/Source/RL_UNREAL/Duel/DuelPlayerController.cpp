#include "Duel/DuelPlayerController.h"

#include "Duel/DuelSound.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Duel/DuelAnimInstance.h"
#include "Duel/DuelMotion.h"
#include "Camera/PlayerCameraManager.h"
#include "Duel/DuelCameraManager.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimSequenceBase.h"
#include "Camera/CameraComponent.h"
#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Duel/DuelGameMode.h"
#include "Duel/DuelBossController.h"
#include "Duel/DuelRules.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputCoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"
#include "Misc/Paths.h"
#include "GameFramework/WorldSettings.h"
#include "Animation/AnimMontage.h"
#include "AnimNotifyState_AttackTrace.h"

using namespace DuelRules;

static TAutoConsoleVariable<int32> CVarDuelAutoPlayer(TEXT("duel.AutoPlayer"), 0, TEXT("1: a scripted test player drives the player's fighter in the playable duel."));
static TAutoConsoleVariable<float> CVarDuelAutoReaderLead(TEXT("duel.AutoReaderLead"), 0.13f,
	TEXT("Parry reader (duel.AutoStyle 2): presses this many seconds before the hit it reads from the wind-up (+-0.03 s). The blade meets ~0.07 s before the montage's hit time, and the player's parry window is duel.PlayerParryWindow (0.16 s)."));
static TAutoConsoleVariable<int32> CVarDuelAutoStyle(TEXT("duel.AutoStyle"), 0,
	TEXT("How the autopilot player (duel.AutoPlayer 1) fights: 0 reactive (guards 55% / dodges 30% of the boss's blows, attacks now and then); 1 counter-puncher (guards 90% of the blows and strikes 0.02-0.1 s after the boss's attack ends in range, attacks on its own only after 2 s without a boss attack - the training's turtle / punisher); 2 parry reader (no guard or dodge: once per blow it reads the wind-up and presses a parry timed to the clip's normal tempo, counters a parry at once; a delay or feint makes it parry air and leaves it open 0.4 s; attacks only to counter or after 1.5 s without a boss attack - the training's parry reader)."));
static TAutoConsoleVariable<int32> CVarDuelScenario(TEXT("duel.Scenario"), 0, TEXT("Test scenario for the playable duel (see ADuelPlayerController::RunScenario)."));
static TAutoConsoleVariable<float> CVarDuelScenarioSlomo(TEXT("duel.ScenarioSlomo"), 0.25f, TEXT("Time dilation while a test scenario runs (slow motion for frame-by-frame screenshots)."));
static TAutoConsoleVariable<float> CVarDuelCamArm(TEXT("duel.CamArm"), 340.f, TEXT("Camera boom length (was 480; closer per the user)."));
static TAutoConsoleVariable<float> CVarDuelCamHeight(TEXT("duel.CamHeight"), 35.f, TEXT("Camera socket height offset."));
static TAutoConsoleVariable<float> CVarDuelCamSide(TEXT("duel.CamSide"), 60.f, TEXT("Camera socket shoulder offset."));
static TAutoConsoleVariable<float> CVarDuelCamPitch(TEXT("duel.CamPitch"), -24.f, TEXT("Lock-on camera pitch (was -34, from higher up)."));
static TAutoConsoleVariable<float> CVarDuelCamLead(TEXT("duel.CamLead"), 0.f, TEXT("0..1: lock-on camera aims this fraction of the way from the player to the boss in pitch (frames both)."));
static TAutoConsoleVariable<float> CVarDuelCamFrameWidth(TEXT("duel.CamFrameWidth"), 30.f,
	TEXT("Lock-on framing: half-width (cm, with a margin) each fighter takes on screen. Close in, the camera looked along the line from the player to the boss, so the boss stood right behind the player's back; the view turns (up to duel.CamFrameMax deg, the boss to the right) until the two are this far apart. 0 = off."));
static TAutoConsoleVariable<float> CVarDuelCamFrameMax(TEXT("duel.CamFrameMax"), 30.f, TEXT("Most the lock-on framing turns the view off the line to the boss (deg)."));
static TAutoConsoleVariable<float> CVarDuelCamCloseFollow(TEXT("duel.CamCloseFollow"), 1.5f, TEXT("Lock-on camera follow speed when the fighters are within 80 cm (7 beyond 160 cm)."));
static TAutoConsoleVariable<float> CVarDuelCamDeathArm(TEXT("duel.CamDeathArm"), 760.f, TEXT("Camera arm length after the player dies."));
static TAutoConsoleVariable<int32> CVarDuelPlayerTurnInPlace(TEXT("duel.PlayerTurnInPlace"), 1,
	TEXT("1: locked on and standing, the player turns with the turn-in-place clips (feet step round) when the boss is duel.PlayerTurnMin off the facing, instead of pivoting on the spot."));
static TAutoConsoleVariable<float> CVarDuelPlayerTurnMin(TEXT("duel.PlayerTurnMin"), 30.f, TEXT("Facing error (degrees) from which a standing, locked-on player steps round with a turn clip."));
static TAutoConsoleVariable<float> CVarDuelPlayerTurnClipRate(TEXT("duel.PlayerTurnClipRate"), 1.4f, TEXT("Play rate of the player's turn-in-place clips."));
static TAutoConsoleVariable<float> CVarDuelPlayerRecoveryCancel(TEXT("duel.PlayerRecoveryCancel"), 0.35f,
	TEXT("Montage seconds after an attack's last hit window from which the player can cut the rest (attack, dodge, guard, move); -1 = never (training)."));
static TAutoConsoleVariable<float> CVarDuelPlayerDodgeCancel(TEXT("duel.PlayerDodgeCancel"), 0.6f,
	TEXT("Share of a dodge clip (L/R 1.0 s, back 1.67 s; invulnerable 0.15-0.4 s) after which the player can cut its sliding tail (attack, dodge, guard, move); -1 = never."));
static TAutoConsoleVariable<float> CVarDuelClickComboGrace(TEXT("duel.ClickComboGrace"), 0.1f,
	TEXT("Left-click combo: montage seconds after a blow's hit window during which a click still carries on to the next blow; then the combo stops."));
static TAutoConsoleVariable<float> CVarDuelClickComboBlend(TEXT("duel.ClickComboBlend"), 0.35f, TEXT("Left-click combo: blend out when it stops after a blow (s)."));
static TAutoConsoleVariable<float> CVarDuelInputBuffer(TEXT("duel.InputBuffer"), 0.35f,
	TEXT("An attack or dodge pressed while the player is still busy is played as soon as the player is free, if that is within this many seconds (0 = presses while busy are dropped)."));
static TAutoConsoleVariable<float> CVarDuelParryMotionLock(TEXT("duel.ParryMotionLock"), 0.35f,
	TEXT("Montage seconds of the player's parry motion before an attack or dodge may cut it (a guard / re-parry may at any time)."));
static TAutoConsoleVariable<int32> CVarDuelSnapEvery(TEXT("duel.SnapEvery"), 3, TEXT("Frames between queued screenshots (scenarios, duel.SnapTransitions)."));
static TAutoConsoleVariable<int32> CVarDuelScenarioSnaps(TEXT("duel.ScenarioSnaps"), 1,
	TEXT("0: test scenarios queue no screenshots (each is a ~110 ms hitch, and the metrics skip frames that long, so a one-frame pose flip inside one went unseen)."));
static TAutoConsoleVariable<int32> CVarDuelSnapTransitions(TEXT("duel.SnapTransitions"), 0,
	TEXT("Inspection: screenshots taken from the start of every motion transition (0 = off; pair with duel.FixedStep and duel.SnapEvery 1-2)."));
static TAutoConsoleVariable<float> CVarDuelCamDeflectArm(TEXT("duel.CamDeflectArm"), 250.f, TEXT("Camera arm length during a deflect (normal duel.CamArm)."));
static TAutoConsoleVariable<float> CVarDuelCamDeflectYaw(TEXT("duel.CamDeflectYaw"), 70.f, TEXT("Degrees the deflect camera swings around the clash (side-on view of both fighters)."));
static TAutoConsoleVariable<float> CVarDuelCamDeflectPitch(TEXT("duel.CamDeflectPitch"), -6.f, TEXT("Camera pitch during a deflect."));
static TAutoConsoleVariable<int32> CVarDuelCamDeflectCentre(TEXT("duel.CamDeflectCentre"), 1,
	TEXT("The deflect shot turns about the clash itself; it turned about the boom's own mount, 70 cm above it, so the camera looked over the fighters' heads and they sat at the bottom edge, feet out of the frame (0 = old)."));
static TAutoConsoleVariable<int32> CVarDuelCamMountFollowsView(TEXT("duel.CamMountFollowsView"), 1,
	TEXT("The camera boom is mounted 40 cm right of the body, so every turn of the body (a turn in place, a dodge, a hit) swung the whole view around it, up to 80 cm; the mount stays on the view's right instead (0 = on the body)."));
static TAutoConsoleVariable<float> CVarDuelCamLagMax(TEXT("duel.CamLagMax"), 30.f,
	TEXT("Most the camera trails the player (cm). Unlimited, a dodge toward the camera (about 9 m/s) brought it 90 cm closer and dropped the player to the bottom edge of the screen (0 = unlimited)."));
static TAutoConsoleVariable<float> CVarDuelHitEscape(TEXT("duel.HitEscape"), 0.25f,
	TEXT("Montage seconds of the player's hit reaction (about 1 s) after which a dodge or a guard cuts it, so a combo's next hit can be evaded (-1 = never)."));
static TAutoConsoleVariable<float> CVarDuelDeflectMotionLock(TEXT("duel.DeflectMotionLock"), 0.7f,
	TEXT("Montage seconds of the player's deflect sidestep (pair clip, 1.2 s) before anything may cut it; no re-parry inside it."));
static TAutoConsoleVariable<float> CVarDuelCamDeathPitch(TEXT("duel.CamDeathPitch"), -74.f, TEXT("Camera pitch after the player dies (looks down at the body)."));
static TAutoConsoleVariable<float> CVarDuelScenarioLead(TEXT("duel.ScenarioLead"), 0.10f, TEXT("Scenario 5: seconds before the boss's hit the player presses the guard (0.10 = parry; 0.6 = plain block)."));
static TAutoConsoleVariable<int32> CVarDuelScenarioStance(TEXT("duel.ScenarioStance"), -1, TEXT("Scenario 5 with duel.Stance: the guard side the player takes before each block (0 right, 1 left, 2 the blow's side; -1 untouched)."));
static TAutoConsoleVariable<int32> CVarDuelDeathWho(TEXT("duel.DeathWho"), 0, TEXT("Scenario 6: 0 the boss dies, 1 the player dies, 2 the player dies from a blow from behind."));
static TAutoConsoleVariable<float> CVarDuelScenarioDodgeBreak(TEXT("duel.ScenarioDodgeBreak"), -1.f,
	TEXT("Scenario 7 with duel.DeathWho 1: the player dodges (back, left, right in turn) and loses all posture this many seconds into the dodge clip; -1 = standing."));
static TAutoConsoleVariable<int32> CVarDuelScenarioDodgeBlow(TEXT("duel.ScenarioDodgeBlow"), 0,
	TEXT("With duel.ScenarioDodgeBreak: 1 the dodging player takes a light blow from the boss (a hit reaction) instead of losing all posture."));
static TAutoConsoleVariable<float> CVarDuelScenarioDodgeFromHit(TEXT("duel.ScenarioDodgeFromHit"), -1.f,
	TEXT("With duel.ScenarioDodgeBreak: the player first takes a light blow and dodges out of its hit reaction this many seconds later (a hit escape); -1 = dodges from the stance."));
static TAutoConsoleVariable<float> CVarDuelPlayerSnapSmooth(TEXT("duel.PlayerSnapSmooth"), 0.18f, TEXT("Seconds the player's mesh takes to catch up with the instant turn toward the boss when an action starts (0 = the mesh snaps too)."));
static TAutoConsoleVariable<int32> CVarDuelPlayerReachAssist(TEXT("duel.PlayerReachAssist"), 1,
	TEXT("1: the player's attacks home in during the wind-up before each hit window: an eased slide toward the boss down to duel.PlayerReach and a turn onto it (only within duel.PlayerAssistRange)."));
static TAutoConsoleVariable<float> CVarDuelPlayerReach(TEXT("duel.PlayerReach"), 150.f, TEXT("Distance (cm) the player's attack homing closes in to."));
static TAutoConsoleVariable<float> CVarDuelPlayerAssistSpeed(TEXT("duel.PlayerAssistSpeed"), 300.f, TEXT("Top speed of the player's attack homing slide (cm per montage second)."));
static TAutoConsoleVariable<float> CVarDuelPlayerAssistMax(TEXT("duel.PlayerAssistMax"), 90.f, TEXT("Most the player's attack homing slides per hit window (cm)."));
static TAutoConsoleVariable<float> CVarDuelPlayerAssistLead(TEXT("duel.PlayerAssistLead"), 0.3f, TEXT("Montage seconds before a hit window where the player's attack homing starts."));
static TAutoConsoleVariable<float> CVarDuelPlayerAssistRange(TEXT("duel.PlayerAssistRange"), 380.f, TEXT("Beyond this distance (cm) the player's attacks do not home in."));
static TAutoConsoleVariable<float> CVarDuelAutoPotion(TEXT("duel.AutoPotion"), 0.f, TEXT("The test player drinks a potion below this share of its health (0 = never)."));
static TAutoConsoleVariable<int32> CVarDuelFirstPerson(TEXT("duel.FirstPerson"), 0, TEXT("1: first-person view from the player's eyes (V toggles it); 0: third person."));
static TAutoConsoleVariable<float> CVarDuelFPHeadFollow(TEXT("duel.FPHeadFollow"), 1.0f,
	TEXT("First person (full body): 0..1, how far the eye follows the head bone through the clips (0 = a steady point above the capsule at head height). Below 1 the eye ended inside the body in dodges."));
static TAutoConsoleVariable<float> CVarDuelFPArmsHeadFollow(TEXT("duel.FPArmsHeadFollow"), 0.3f,
	TEXT("First person with the arms (duel.FPArms): the same, used while the body is hidden from the owner (the eye inside it shows nothing). Lower keeps the view steadier through dodges and hits."));
static TAutoConsoleVariable<float> CVarDuelFPSmooth(TEXT("duel.FPSmooth"), 14.f, TEXT("First person: eye follow speed (interp, 1/s; 0 = no smoothing)."));
static TAutoConsoleVariable<float> CVarDuelFPForward(TEXT("duel.FPForward"), 12.f, TEXT("First person: eye this far (cm) in front of the head bone, along the view's yaw."));
static TAutoConsoleVariable<float> CVarDuelFPUp(TEXT("duel.FPUp"), 4.f, TEXT("First person: eye this far (cm) above the head bone."));
static TAutoConsoleVariable<float> CVarDuelFPFov(TEXT("duel.FPFov"), 105.f, TEXT("First person field of view (degrees; 105 shows more of both blades than 95: parry 18 -> 24%, guard 23 -> 33% of frames)."));
static TAutoConsoleVariable<float> CVarDuelFPBackoff(TEXT("duel.FPBackoff"), 25.f,
	TEXT("First person with the arms (duel.FPArms): most (cm) the eye pulls back along the view when the boss closes in under duel.FPBackoffRange (its body otherwise fills the view at 75-80 cm; the arms are anchored to the eye and go back with it). Not used for the full-body view (it brought the body's own arms to the eye); 0 = off."));
static TAutoConsoleVariable<float> CVarDuelFPSnapHeadFollow(TEXT("duel.FPSnapHeadFollow"), 1.0f,
	TEXT("First person with the arms: while the visible katana is on the judged one (duel.FPSnap), the eye's place follows the head this much instead of duel.FPArmsHeadFollow (a thrust leans the body in 30-50 cm: an eye left behind shows the boss farther than it is and the arms could not reach the real blade). Place only; the view's turn stays the control rotation."));
static TAutoConsoleVariable<float> CVarDuelFPSnapBackoff(TEXT("duel.FPSnapBackoff"), 0.2f, TEXT("First person with the arms: duel.FPBackoff is scaled toward this factor while snapped (25 -> 5 cm)."));
static TAutoConsoleVariable<float> CVarDuelFPSnapEyeSpeed(TEXT("duel.FPSnapEyeSpeed"), 350.f, TEXT("First person with the arms: most speed (cm/s) of the eye's move relative to the capsule while snapped (a dash and a lean together)."));
static TAutoConsoleVariable<float> CVarDuelFPBackoffRange(TEXT("duel.FPBackoffRange"), 130.f, TEXT("First person: boss distance (cm) below which the eye starts to pull back."));
static TAutoConsoleVariable<float> CVarDuelFPAimHeight(TEXT("duel.FPAimHeight"), 30.f, TEXT("First person lock-on: aim this far (cm) above the boss's capsule centre."));
static TAutoConsoleVariable<float> CVarDuelStaminaRun(TEXT("duel.StaminaRun"), 12.f, TEXT("Stamina per second running costs (out of it the player walks until it is back to 30)."));
static TAutoConsoleVariable<float> CVarDuelStanceFlick(TEXT("duel.StanceFlick"), 12.f, TEXT("duel.Stance, locked on: a sideways mouse move this large in one frame turns the guard to that side (0 = keys only)."));
static TAutoConsoleVariable<float> CVarDuelPlayerTurnRate(TEXT("duel.PlayerTurnRate"), 720.f, TEXT("Degrees per second the player turns toward the boss while locked on (0 = snap)."));

ADuelPlayerController::ADuelPlayerController()
{
	PlayerCameraManagerClass = ADuelCameraManager::StaticClass();
}

ADuelGameMode* ADuelPlayerController::Mode() const
{
	return GetWorld() ? Cast<ADuelGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
}

void ADuelPlayerController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	// The level reloads after each round behind a fade to black; fade back in.
	if (PlayerCameraManager) PlayerCameraManager->StartCameraFade(1.f, 0.f, 0.6f, FLinearColor::Black, false, false);
	bMeshBaseSet = false;
	MeshYawOffset = 0.f;
	if (ACombatCharacter* Fighter = Cast<ACombatCharacter>(InPawn))
	{
		Prepare(*Fighter);
		// Third person view a few meters behind the shoulder instead of the close camera of the combat template.
		Fighter->GetCameraBoom()->TargetArmLength = 430.f;
		Fighter->GetCameraBoom()->SocketOffset = FVector(0.f, 60.f, 90.f);
		Fighter->bUseControllerRotationYaw = false;
		Fighter->GetCharacterMovement()->bOrientRotationToMovement = false;
		Fighter->GetCharacterMovement()->bUseControllerDesiredRotation = false;
		SetControlRotation(FRotator(-12.0, 180.0, 0.0));
		// Lenient parry and a slower guard raise / lower for the human player.
		static IConsoleVariable* ParryWindow = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.PlayerParryWindow"), 0.16f,
			TEXT("Seconds after pressing guard in which a blow is parried (was 0.30: too easy; the boss and training use 0.10). Read at spawn."));
		Fighter->SetParryWindow(ParryWindow ? ParryWindow->GetFloat() : PlayerParryWindow);
		Fighter->GuardBlendIn = 0.22f;
		Fighter->GuardBlendOut = 0.30f;
		// Raise / lower the sword with the bundle's transition clips instead of a plain crossfade.
		const FString DefenseRoot = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Defense/");
		Fighter->GuardEnter = LoadObject<UAnimSequenceBase>(nullptr, *(DefenseRoot + TEXT("GhostSamurai_APose2DefenseR_Root.GhostSamurai_APose2DefenseR_Root")));
		Fighter->GuardExit = LoadObject<UAnimSequenceBase>(nullptr, *(DefenseRoot + TEXT("GhostSamurai_DefenseR2APose_Root.GhostSamurai_DefenseR2APose_Root")));
		GuardLoop = Fighter->GuardPose;
	}
}

namespace
{
// The hit reaction is about 1 s while a combo's next hit comes 0.5-1 s later: past duel.HitEscape it may be cut by a
// dodge or a guard (stopped here), so a combo can always be escaped. Attacks still wait for the reaction to end.
bool EscapeHit(ACombatCharacter& Fighter)
{
	const float Escape = CVarDuelHitEscape.GetValueOnGameThread();
	UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Instance ? Fighter.ActionMontage(Instance) : nullptr;
	if (Escape < 0.f || Fighter.bGroggy || Fighter.GetHealthForShowcase() <= 0.f || !Fighter.IsHitReaction(Active)
		|| Instance->Montage_GetPosition(Active) < Escape) return false;
	UE_LOG(LogTemp, Display, TEXT("DuelMetric hitescape at=%.2f"), Instance->Montage_GetPosition(Active));
	DuelMotion::Stop(Fighter, const_cast<UAnimMontage*>(Active), 0.12f);
	return true;
}
}

bool ADuelPlayerController::CanAct(ACombatCharacter& Fighter) const
{
	if (Fighter.GetHealthForShowcase() <= 0.f || Fighter.bGroggy) return false;
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Fighter.ActionMontage(Instance);
	return !Active || Fighter.IsGuardMontage(Active);
}

bool ADuelPlayerController::CanCancel(ACombatCharacter& Fighter) const
{
	// Between the first and the last hit window of a multi-hit attack, like the boss's combo decision points.
	ADuelGameMode* Gm = Mode();
	if (!Gm || Fighter.GetHealthForShowcase() <= 0.f || Fighter.bGroggy) return false;
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	if (InDodgeTail(Fighter)) return true;
	// The parry motion (duel.ParryMode 1) shows its sword beat, then any action may cut its follow-through.
	if (Fighter.IsParryReaction(Active))
		return Instance->Montage_GetPosition(Active) >= (Fighter.bLastParryDeflected
			? CVarDuelDeflectMotionLock.GetValueOnGameThread() : CVarDuelParryMotionLock.GetValueOnGameThread());
	const FFighterLog& Log = Gm->PlayerLog;
	if (!Active || Active != Log.Attack.Get() || Log.ChainEnds.IsEmpty()) return false;
	const float Position = Instance->Montage_GetPosition(Active);
	if (Log.ChainEnds.Num() >= 2 && Position >= Log.ChainEnds[0] && Position < Log.ChainEnds.Last()) return true;
	return InRecovery(Fighter);
}

bool ADuelPlayerController::InRecovery(ACombatCharacter& Fighter) const
{
	// The attacks' tails (held follow-through, then the blade returning to stance) run 1–2 s past the last hit window and
	// used to swallow every input. From duel.PlayerRecoveryCancel (montage seconds) after the last window, the player may
	// cut the tail with any action or with movement.
	ADuelGameMode* Gm = Mode();
	const float Cancel = CVarDuelPlayerRecoveryCancel.GetValueOnGameThread();
	if (!Gm || Cancel < 0.f || Fighter.bGroggy || Fighter.GetHealthForShowcase() <= 0.f) return false;
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	const FFighterLog& Log = Gm->PlayerLog;
	if (!Active || Active != Log.Attack.Get() || Log.ChainEnds.IsEmpty()) return false;
	return Instance->Montage_GetPosition(Active) >= Log.ChainEnds.Last() + Cancel;
}

bool ADuelPlayerController::InDodgeTail(ACombatCharacter& Fighter) const
{
	// A dodge slides on 0.6 s (sideways) to 1.3 s (back) past its invulnerability and used to swallow every input to its
	// end; from duel.PlayerDodgeCancel of the clip (84-91% of its distance covered) any action or movement cuts the rest.
	const float Cut = CVarDuelPlayerDodgeCancel.GetValueOnGameThread();
	if (Cut < 0.f || Fighter.bGroggy || Fighter.GetHealthForShowcase() <= 0.f) return false;
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Instance ? Fighter.ActionMontage(Instance) : nullptr;
	return Fighter.IsDodgeMontage(Active) && Instance->Montage_GetPosition(Active) >= Cut * Active->GetPlayLength();
}

void ADuelPlayerController::StopCancelled(ACombatCharacter& Fighter, float BlendOut)
{
	// What a cancel cuts: the attack, or the dodge's tail (a guard does not start over a playing action).
	if (ADuelGameMode* Gm = Mode()) DuelMotion::Stop(Fighter, Gm->PlayerLog.Attack.Get(), BlendOut);
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Active = Instance ? Fighter.ActionMontage(Instance) : nullptr;
	if (Fighter.IsDodgeMontage(Active))
	{
		UE_LOG(LogTemp, Display, TEXT("DuelMetric dodgecut at=%.2f of=%.2f"), Instance->Montage_GetPosition(Active), Active->GetPlayLength());
		DuelMotion::Stop(Fighter, const_cast<UAnimMontage*>(Active), BlendOut, true);
	}
}

void ADuelPlayerController::FaceBoss(ACombatCharacter& Fighter, float DeltaSeconds)
{
	// Snap when an action starts (DeltaSeconds < 0); otherwise turn at a limited rate so the body never pops around.
	ADuelGameMode* Gm = Mode();
	if (!Gm || !Gm->Boss) return;
	const FVector Direction = (Gm->Boss->GetActorLocation() - Fighter.GetActorLocation()).GetSafeNormal2D();
	if (Direction.IsNearlyZero()) return;
	const float Rate = CVarDuelPlayerTurnRate.GetValueOnGameThread();
	if (DeltaSeconds < 0.f || Rate <= 0.f)
	{
		// The capsule snaps (the attack trace and the guard use the actor's facing); the mesh keeps its world yaw and
		// turns over duel.PlayerSnapSmooth seconds, so the body does not pop. Hit windows open later than that.
		const float Before = Fighter.GetActorRotation().Yaw;
		const float TurnSpeed = FacingSpring.Velocity;
		Fighter.SetActorRotation(Direction.Rotation());
		FacingSpring.Reset(Direction.Rotation().Yaw);
		const float Turn = FRotator::NormalizeAxis(Before - Direction.Rotation().Yaw);
		if (FMath::Abs(Turn) > 12.f) UE_LOG(LogTemp, Display, TEXT("DuelMetric snapturn who=player deg=%.1f"), Turn);
		const float Smooth = CVarDuelPlayerSnapSmooth.GetValueOnGameThread();
		if (Smooth > 0.f && Fighter.GetMesh())
		{
			if (!bMeshBaseSet) { MeshBaseRotation = Fighter.GetMesh()->GetRelativeRotation(); bMeshBaseSet = true; }
			MeshYawOffset = FMath::Clamp(FRotator::NormalizeAxis(MeshYawOffset + Before - Direction.Rotation().Yaw), -180.f, 180.f);
			// The mesh keeps turning at the speed the body had (no stop at the snap), then eases onto the new facing.
			MeshYawSpeed = TurnSpeed;
			SmoothMeshYaw(Fighter, 0.f);
		}
	}
	else Fighter.SetActorRotation(FRotator(0.f, FacingSpring.Step(Fighter.GetActorRotation().Yaw, Direction.Rotation().Yaw, DeltaSeconds, Rate), 0.f));
}

void ADuelPlayerController::UpdateTurnInPlace(ACombatCharacter& Fighter, bool bMoving)
{
	// The facing spring alone pivots the standing body on its feet (60-80 deg in 0.3-0.6 s while the boss circles or
	// dodges); like the boss (duel.BossTurnInPlace) a turn clip steps the feet round while the spring keeps the aim.
	UAnimInstance* Instance = Anim(Fighter);
	ADuelGameMode* Gm = Mode();
	if (!Instance || !Gm || !Gm->Boss) return;
	const FVector ToBoss = (Gm->Boss->GetActorLocation() - Fighter.GetActorLocation()).GetSafeNormal2D();
	const float Error = ToBoss.IsNearlyZero() ? 0.f : FRotator::NormalizeAxis(ToBoss.Rotation().Yaw - Fighter.GetActorRotation().Yaw);
	const bool bCrouch = KeyDown(EKeys::LeftControl) || KeyDown(EKeys::C);
	UAnimMontage* Turning = Fighter.TurnInPlaceMontage.Get();
	if (Turning && !Instance->Montage_IsActive(Turning)) { Fighter.TurnInPlaceMontage.Reset(); Turning = nullptr; }
	if (Turning)
	{
		const FAnimMontageInstance* Playing = Instance->GetActiveInstanceForMontage(Turning);
		if (Playing && !Playing->IsStopped() && (bMoving || bCrouch || !bLockOn || Fighter.IsDefending() || FMath::Abs(Error) < 10.f || FMath::Sign(Error) != TurnSign))
		{
			DuelMotion::Stop(Fighter, Turning, bMoving ? 0.2f : 0.3f);
			UE_LOG(LogTemp, Display, TEXT("DuelMetric turninplace who=player end=%.0f moving=%d"), Error, bMoving ? 1 : 0);
		}
		return;
	}
	if (CVarDuelPlayerTurnInPlace.GetValueOnGameThread() == 0 || !bLockOn || bMoving || bCrouch || Fighter.IsDefending() || Fighter.bGroggy
		|| FMath::Abs(Error) < CVarDuelPlayerTurnMin.GetValueOnGameThread() || Instance->GetCurrentActiveMontage()) return;
	const TCHAR* Clip = Error > 0.f ? (Error > 135.f ? TEXT("TurnR180") : TEXT("TurnR90")) : (Error < -135.f ? TEXT("TurnL180") : TEXT("TurnL90"));
	const FString Name = FString::Printf(TEXT("GhostSamurai_APose_%s_Root"), Clip);
	UAnimSequenceBase* Sequence = LoadObject<UAnimSequenceBase>(nullptr,
		*FString::Printf(TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Movement/%s.%s"), *Name, *Name));
	UAnimMontage* Montage = Sequence ? DuelMotion::Play(Fighter, ECombatMotion::Locomotion, Sequence, 0.2f, 0.3f, CVarDuelPlayerTurnClipRate.GetValueOnGameThread()) : nullptr;
	if (!Montage) return;
	Fighter.TurnInPlaceMontage = Montage;
	TurnSign = FMath::Sign(Error);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric turninplace who=player clip=%s error=%.0f"), Clip, Error);
}

void ADuelPlayerController::SmoothMeshYaw(ACombatCharacter& Fighter, float DeltaSeconds)
{
	if (!bMeshBaseSet || !Fighter.GetMesh()) return;
	if (MeshYawOffset == 0.f && Fighter.GetMesh()->GetRelativeRotation().Equals(MeshBaseRotation)) return;
	// Critically damped catch-up: settles in about duel.PlayerSnapSmooth seconds, starting from the speed it had.
	const float Smooth = CVarDuelPlayerSnapSmooth.GetValueOnGameThread();
	if (Smooth <= 0.f) { MeshYawOffset = 0.f; MeshYawSpeed = 0.f; }
	else
	{
		const float Stiffness = 4.5f / Smooth;
		for (float Left = DeltaSeconds; Left > 1e-5f;)
		{
			const float Dt = FMath::Min(Left, 1.f / 120.f);
			MeshYawSpeed += (-Stiffness * Stiffness * MeshYawOffset - 2.f * Stiffness * MeshYawSpeed) * Dt;
			MeshYawOffset += MeshYawSpeed * Dt;
			Left -= Dt;
		}
		if (FMath::Abs(MeshYawOffset) < 0.05f && FMath::Abs(MeshYawSpeed) < 1.f) { MeshYawOffset = 0.f; MeshYawSpeed = 0.f; }
	}
	Fighter.GetMesh()->SetRelativeRotation(MeshBaseRotation + FRotator(0.f, MeshYawOffset, 0.f));
}

bool ADuelPlayerController::KeyDown(const FKey& Key) const
{
	return bAuto ? AutoDown.Contains(Key) : IsInputKeyDown(Key);
}

bool ADuelPlayerController::KeyPressed(const FKey& Key) const
{
	return bAuto ? AutoPressed.Contains(Key) : WasInputKeyJustPressed(Key);
}

void ADuelPlayerController::Snap(const FString& Name)
{
	if (CVarDuelScenario.GetValueOnGameThread() != 0 && CVarDuelScenarioSnaps.GetValueOnGameThread() == 0) return;
	SnapQueue.Add(Name);
}

void ADuelPlayerController::SnapBurst(const FString& Prefix, int32 Count, int32 Every, bool bPreempt, AActor* Subject)
{
	if (CVarDuelScenario.GetValueOnGameThread() != 0 && CVarDuelScenarioSnaps.GetValueOnGameThread() == 0) return;
	if (bPreempt) SnapQueue.Reset();
	if (!SnapQueue.IsEmpty()) return;
	SnapInterval = Every;
	SnapSubject = Subject;
	SnapOrigin = GetWorld()->GetTimeSeconds();
	for (int32 i = 0; i < Count; ++i) SnapQueue.Add(Prefix + (Subject ? TEXT("_{t}_p{p}") : TEXT("_{t}")));
}

void ADuelPlayerController::FlushSnaps()
{
	// One screenshot request per few frames; the file lands in Saved/DuelShots/auto/<name>.png.
	if (SnapQueue.Num() == 0 || GFrameCounter < LastSnapFrame + FMath::Max(1, SnapInterval > 0 ? SnapInterval : CVarDuelSnapEvery.GetValueOnGameThread())) return;
	// "{t}" in a name becomes the game time since SnapOrigin in centiseconds, measured when the shot is actually taken.
	const FString Stamp = FString::Printf(TEXT("%03d"), FMath::Clamp(int32((GetWorld()->GetTimeSeconds() - SnapOrigin) * 100.0), 0, 999));
	SnapQueue[0].ReplaceInline(TEXT("{t}"), *Stamp);
	if (SnapQueue[0].Contains(TEXT("{p}")))
	{
		// Where the subject is on screen, so the inspection tool can crop a close-up of it.
		FVector2D Screen(-1.0, -1.0);
		if (const ACharacter* Subject = Cast<ACharacter>(SnapSubject.Get()))
			ProjectWorldLocationToScreen(Subject->GetMesh()->GetSocketLocation(TEXT("pelvis")), Screen);
		SnapQueue[0].ReplaceInline(TEXT("{p}"), *FString::Printf(TEXT("%d_%d"), int32(Screen.X), int32(Screen.Y)));
	}
	const FString File = FPaths::ProjectSavedDir() / TEXT("DuelShots/auto") / (SnapQueue[0] + TEXT(".png"));
	FScreenshotRequest::RequestScreenshot(File, false, false);
	UE_LOG(LogTemp, Display, TEXT("DuelSnap %s"), *SnapQueue[0]);
	SnapQueue.RemoveAt(0);
	if (SnapQueue.IsEmpty()) SnapInterval = 0;
	LastSnapFrame = GFrameCounter;
}

FString MotionLabelOf(const UAnimMontage* Montage); // DuelGameMode.cpp

void ADuelPlayerController::RunScenario(ACombatCharacter& Fighter, int32 Scenario)
{
	AutoDown.Reset();
	AutoPressed.Reset();
	ADuelGameMode* Gm = Mode();
	const double Now = GetWorld()->GetTimeSeconds();
	if (ScenarioActive != Scenario) { ScenarioActive = Scenario; ScenarioT0 = Now; ScenarioStep = -1; }
	const double T = Now - ScenarioT0 - 6.0; // let the boss's start freeze pass
	if (Scenario == 6 && Now - ScenarioT0 < 0.8 && Now >= StepT0) { Snap(TEXT("fadein_{t}")); StepT0 = Now + 0.15; } // round fade-in
	if (T < 0.0) return;
	if (AWorldSettings* Settings = GetWorld()->GetWorldSettings())
	{
		const float Dilation = FMath::Clamp(CVarDuelScenarioSlomo.GetValueOnGameThread(), 0.05f, 1.f);
		if (!FMath::IsNearlyEqual(Settings->TimeDilation, Dilation)) Settings->SetTimeDilation(Dilation);
	}
	static const TCHAR* Dirs[8] = {TEXT("F"), TEXT("FR"), TEXT("R"), TEXT("BR"), TEXT("B"), TEXT("BL"), TEXT("L"), TEXT("FL")};

	if (Scenario == 1)
	{
		// Guard: hold 1.6 s, release 1.4 s; shots right after the press and the release.
		const int32 Cycle = int32(T / 3.0);
		if (Cycle >= 2) return;
		const double Phase = T - Cycle * 3.0;
		if (Phase < 1.6) { AutoDown.Add(EKeys::RightMouseButton); if (Phase < 0.05) AutoPressed.Add(EKeys::RightMouseButton); }
		const int32 Step = Cycle * 100 + (Phase < 1.6 ? 0 : 1);
		if (Step != ScenarioStep) { ScenarioStep = Step; StepT0 = Now; StepShots = 0; SnapOrigin = Now; }
		// As many shots as the capture rate allows during the first 0.8 s, stamped with their real game time.
		if (Now - StepT0 < 0.8 && SnapQueue.Num() == 0)
			Snap(FString::Printf(TEXT("guard_%s_c%d_{t}"), Phase < 1.6 ? TEXT("up") : TEXT("down"), Cycle));
		return;
	}
	if (Scenario == 2)
	{
		// Locomotion: 8 directions x walk / run / crouch / guard, 1.4 s each.
		const int32 Step = int32(T / 1.4);
		if (Step >= 32) return;
		const int32 ModeIndex = Step / 8, Dir = Step % 8;
		static const TCHAR* Modes[4] = {TEXT("walk"), TEXT("run"), TEXT("crouch"), TEXT("guard")};
		const bool bF = Dir == 0 || Dir == 1 || Dir == 7, bB = Dir >= 3 && Dir <= 5, bR = Dir >= 1 && Dir <= 3, bL = Dir >= 5;
		if (bF) AutoDown.Add(EKeys::W);
		if (bB) AutoDown.Add(EKeys::S);
		if (bR) AutoDown.Add(EKeys::D);
		if (bL) AutoDown.Add(EKeys::A);
		if (ModeIndex == 1) AutoDown.Add(EKeys::LeftShift);
		if (ModeIndex == 2) AutoDown.Add(EKeys::LeftControl);
		if (ModeIndex == 3) { AutoDown.Add(EKeys::RightMouseButton); if (Step != ScenarioStep) AutoPressed.Add(EKeys::RightMouseButton); }
		if (Step != ScenarioStep) { ScenarioStep = Step; StepT0 = Now; StepShots = 0; }
		static const float Marks[] = {0.05f, 0.15f, 0.8f, 1.0f, 1.2f};
		while (StepShots < 5 && Now - StepT0 >= Marks[StepShots])
		{
			Snap(FString::Printf(TEXT("loco_%s_%s_%03d"), Modes[ModeIndex], Dirs[Dir], int32(Marks[StepShots] * 100)));
			++StepShots;
		}
		return;
	}
	if (Scenario == 3 || Scenario == 4)
	{
		// Attacks: the player plays 5..22 in order (3), or the player stands still while the boss cycles its attacks (4).
		ACombatCharacter* Attacker = Scenario == 3 ? &Fighter : (Gm ? Gm->Boss.Get() : nullptr);
		if (!Attacker) return;
		UAnimInstance* Instance = Anim(*Attacker);
		UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
		const FFighterLog& Log = Scenario == 3 ? Gm->PlayerLog : Gm->BossLog;
		if (Active && Active == Log.Attack.Get())
		{
			if (Active != WatchedMontage.Get()) { WatchedMontage = Active; WatchedShots = 0; WatchedEndAt = -1.0; }
			static const float Fractions[] = {0.0f, 0.15f, 0.3f, 0.45f, 0.6f, 0.75f, 0.9f};
			const float Fraction = Instance->Montage_GetPosition(Active) / FMath::Max(0.01f, Active->GetPlayLength());
			while (WatchedShots < 7 && Fraction >= Fractions[WatchedShots])
			{
				Snap(FString::Printf(TEXT("%s_%s_%02d"), Scenario == 3 ? TEXT("patk") : TEXT("batk"), *Active->GetName(), int32(Fractions[WatchedShots] * 100)));
				++WatchedShots;
			}
		}
		else if (WatchedMontage.IsValid())
		{
			if (WatchedEndAt < 0.0) WatchedEndAt = Now;
			if (Now - WatchedEndAt >= 0.12 && WatchedShots < 8)
			{
				Snap(FString::Printf(TEXT("%s_%s_99end"), Scenario == 3 ? TEXT("patk") : TEXT("batk"), *WatchedMontage->GetName()));
				WatchedShots = 8;
			}
		}
		if (Scenario == 3 && CanAct(Fighter) && (!WatchedMontage.IsValid() || (WatchedEndAt > 0.0 && Now - WatchedEndAt > 0.9)))
		{
			const int32 Index = ScenarioStep < 0 ? 0 : ScenarioStep + 1;
			if (Index >= 18) return;
			ScenarioStep = Index;
			FaceBoss(Fighter);
			if (PlayAttack(Fighter, 5 + Index, Gm->PlayerLog)) UE_LOG(LogTemp, Display, TEXT("DuelScenario player attack %d"), 5 + Index);
			WatchedMontage.Reset();
		}
		return;
	}
	if (Scenario == 5)
	{
		// Parry: the boss cycles its attacks; the player taps the defense 0.10 s before each first hit and the shots follow
		// the press for 2.4 s (the parry motion, the boss attack going on, or the deflect and its stagger).
		ACombatCharacter* Boss = Gm ? Gm->Boss.Get() : nullptr;
		UAnimInstance* Instance = Boss ? Anim(*Boss) : nullptr;
		UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
		// Each new play of an attack counts, also the same montage again (duel.BossOnly).
		const FAnimMontageInstance* Playing = Active ? Instance->GetActiveInstanceForMontage(Active) : nullptr;
		const int32 PlayingId = Playing ? Playing->GetInstanceID() : -1;
		if (Active && Active == Gm->BossLog.Attack.Get() && (Active != WatchedMontage.Get() || PlayingId != WatchedInstance))
		{
			const float Position = Instance->Montage_GetPosition(Active);
			const float Rate = FMath::Max(0.05f, Instance->Montage_GetPlayRate(Active) * Active->RateScale);
			const float Hit = UpcomingHit(Active, Position);
			// A negative duel.ScenarioLead films each attack from its start without guarding (timing mix-up checks).
			const bool bWatchOnly = CVarDuelScenarioLead.GetValueOnGameThread() < 0.f;
			if (bWatchOnly || (Hit > 0.f && (Hit - Position) / Rate <= CVarDuelScenarioLead.GetValueOnGameThread()))
			{
				WatchedMontage = Active;
				WatchedInstance = PlayingId;
				++ScenarioStep;
				StepT0 = Now;
				SnapOrigin = Now;
				FaceBoss(Fighter);
				if (!bWatchOnly) AutoPressed.Add(EKeys::RightMouseButton);
				if (!bWatchOnly) AutoDown.Add(EKeys::RightMouseButton);
				// duel.Stance tests: turn the guard to a fixed side (0 right, 1 left) or to the blow's side (2).
				if (const int32 Stance = CVarDuelScenarioStance.GetValueOnGameThread(); Stance >= 0)
				{
					const int32 Need = Stance == 2 ? DuelRules::IncomingSide(*Boss) : Stance;
					if (Need >= 0) AutoPressed.Add(Need == 1 ? EKeys::Z : EKeys::X);
				}
			}
		}
		if (StepT0 > 0.0 && CVarDuelScenarioLead.GetValueOnGameThread() >= 0.f && Now - StepT0 < FMath::Max(0.35f, CVarDuelScenarioLead.GetValueOnGameThread() + 0.4f)) AutoDown.Add(EKeys::RightMouseButton);
		if (StepT0 > 0.0 && Now - StepT0 < 2.4 && SnapQueue.Num() == 0 && WatchedMontage.IsValid())
			Snap(FString::Printf(TEXT("parry_%02d_%s_{t}"), ScenarioStep, *WatchedMontage->GetName().RightChop(8)));
		return;
	}
	if (Scenario == 6)
	{
		// Death: half a second in, the boss (duel.DeathWho 0) or the player (1) takes a lethal blow from the other fighter;
		// shots every 0.2 s of game time for 4 s (the fall, the held pose and the fade before the restart).
		ACombatCharacter* Boss = Gm ? Gm->Boss.Get() : nullptr;
		if (!Boss) return;
		ACombatCharacter* Victim = CVarDuelDeathWho.GetValueOnGameThread() ? &Fighter : Boss;
		ACombatCharacter* Killer = Victim == Boss ? &Fighter : Boss;
		if (ScenarioStep < 0 && T >= 0.5)
		{
			ScenarioStep = 0;
			SnapOrigin = StepT0 = Now;
			if (CVarDuelDeathWho.GetValueOnGameThread() == 2)
				Victim->SetActorRotation((Victim->GetActorLocation() - Killer->GetActorLocation()).GetSafeNormal2D().Rotation());
			Victim->ApplyDamage(10000.f, Killer, Victim->GetActorLocation(), FVector::ZeroVector);
		}
		if (ScenarioStep >= 0 && Now >= StepT0 && Now - SnapOrigin < 4.0)
		{
			Snap(TEXT("death_{t}"));
			StepT0 += 0.2;
		}
	}
	if (Scenario == 8)
	{
		// Dodges: back, left, right in turn every 1.6 s (boss idle); shots every 0.1 s for 1.3 s.
		const int32 Index = int32(T / 1.6);
		if (Index >= 6) return;
		static const FKey* Keys[3] = {nullptr, &EKeys::A, &EKeys::D};
		static const TCHAR* Names[3] = {TEXT("B"), TEXT("L"), TEXT("R")};
		if (Index > ScenarioStep && CanAct(Fighter))
		{
			ScenarioStep = Index;
			SnapOrigin = StepT0 = Now;
			AutoPressed.Add(EKeys::SpaceBar);
		}
		if (ScenarioStep >= 0 && Keys[ScenarioStep % 3] && Now - SnapOrigin < 0.2) AutoDown.Add(*Keys[ScenarioStep % 3]);
		if (ScenarioStep >= 0 && Now >= StepT0 && Now - SnapOrigin < 1.3)
		{
			Snap(FString::Printf(TEXT("dodge_%d%s_{t}"), ScenarioStep, Names[ScenarioStep % 3]));
			StepT0 += 0.1;
		}
	}
	if (Scenario == 7)
	{
		// Posture break: every 4 s the boss (duel.DeathWho 0) or the player (1) loses all posture; shots every 0.15 s for 2.2 s.
		ACombatCharacter* Boss = Gm ? Gm->Boss.Get() : nullptr;
		if (!Boss) return;
		ACombatCharacter* Victim = CVarDuelDeathWho.GetValueOnGameThread() ? &Fighter : Boss;
		const int32 Round = int32(T / 4.0);
		const float DodgeBreak = CVarDuelScenarioDodgeBreak.GetValueOnGameThread();
		const bool bDodgeFirst = DodgeBreak >= 0.f && Victim == &Fighter;
		if (Round > ScenarioStep && FMath::Fmod(T, 4.0) >= 0.5 && !Victim->bGroggy && (!bDodgeFirst || CanAct(Fighter)))
		{
			ScenarioStep = Round;
			SnapOrigin = StepT0 = Now;
			if (bDodgeFirst && CVarDuelScenarioDodgeFromHit.GetValueOnGameThread() >= 0.f)
			{
				static_cast<ICombatDamageable&>(Fighter).ApplyDamage(0.01f, Boss, Fighter.GetActorLocation() + Boss->GetActorForwardVector() * -30.f, FVector::ZeroVector);
				ScenarioPressAt = Now + CVarDuelScenarioDodgeFromHit.GetValueOnGameThread();
			}
			else if (bDodgeFirst) ScenarioPressAt = Now;
			else Victim->ExtraPostureLoss(100000.f);
		}
		static const FKey* DodgeKeys[3] = {nullptr, &EKeys::A, &EKeys::D};
		if (ScenarioPressAt >= 0.0 && Now >= ScenarioPressAt) { AutoPressed.Add(EKeys::SpaceBar); ScenarioBreakAt = Now; ScenarioPressAt = -1.0; }
		if (bDodgeFirst && ScenarioStep >= 0 && DodgeKeys[ScenarioStep % 3] && ScenarioBreakAt >= 0.0 && Now - ScenarioBreakAt < 0.2) AutoDown.Add(*DodgeKeys[ScenarioStep % 3]);
		const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
		const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
		if (ScenarioBreakAt >= 0.0 && (Now >= ScenarioBreakAt + 1.0 || (Fighter.IsDodgeMontage(Active) && Instance->Montage_GetPosition(Active) >= DodgeBreak)))
		{
			ScenarioBreakAt = -1.0;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric scenariobreak montage=%s at=%.2f pelvis=%.0f"), *MotionLabelOf(Active), Active ? Instance->Montage_GetPosition(Active) : -1.f,
				Fighter.GetMesh()->GetSocketLocation(TEXT("pelvis")).Z - Fighter.GetActorLocation().Z + Fighter.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
			if (CVarDuelScenarioDodgeBlow.GetValueOnGameThread() != 0) // the duel's knockback: a 250 cm/s shove away from the attacker
				static_cast<ICombatDamageable&>(Fighter).ApplyDamage(0.01f, Boss, Fighter.GetActorLocation() + Boss->GetActorForwardVector() * -30.f,
					(Fighter.GetActorLocation() - Boss->GetActorLocation()).GetSafeNormal2D() * 250.f);
			else Fighter.ExtraPostureLoss(100000.f);
		}
		if (ScenarioStep >= 0 && Now >= StepT0 && Now - SnapOrigin < 2.2)
		{
			Snap(FString::Printf(TEXT("groggy_%d_{t}"), ScenarioStep));
			StepT0 += 0.15;
		}
	}
}

void ADuelPlayerController::RunAutoPilot(ACombatCharacter& Fighter)
{
	AutoDown.Reset();
	AutoPressed.Reset();
	ADuelGameMode* Gm = Mode();
	ACombatCharacter* Boss = Gm ? Gm->Boss.Get() : nullptr;
	if (!Boss || Boss->GetHealthForShowcase() <= 0.f) return;
	const double Now = GetWorld()->GetTimeSeconds();
	const float Distance = FVector::Dist2D(Boss->GetActorLocation(), Fighter.GetActorLocation());

	const int32 Style = FMath::Clamp(CVarDuelAutoStyle.GetValueOnGameThread(), 0, 2);
	// The boss's next hit, in seconds, like a player reading the wind-up.
	float TimeToHit = 99.f, TimeToHitEnd = 0.f;
	float ReaderTime = -1.f; // the parry reader's estimate: seconds to the next hit at the clip's normal tempo
	int32 HitOrdinal = -1;
	bool bBossAttacking = false;
	if (UAnimInstance* BossAnim = Anim(*Boss))
	{
		const UAnimMontage* Active = BossAnim->GetCurrentActiveMontage();
		if (Active && Active == Gm->BossLog.Attack.Get())
		{
			bBossAttacking = true;
			const float Position = BossAnim->Montage_GetPosition(Active);
			const float PlayRate = BossAnim->Montage_GetPlayRate(Active);
			const float Rate = FMath::Max(0.05f, PlayRate * Active->RateScale);
			float HitEnd = 0.f;
			const float Hit = UpcomingHit(Active, Position, &HitOrdinal, &HitEnd);
			if (Hit > 0.f)
			{
				TimeToHit = FMath::Max(0.f, Hit - Position) / Rate;
				TimeToHitEnd = FMath::Max(0.f, HitEnd - Position) / Rate;
				// A held wind-up (a delay or feint plays at ~0.06) still looks like the normal swing to the reader.
				ReaderTime = FMath::Max(0.f, Hit - Position) / FMath::Max(0.05f, (PlayRate > 0.5f ? PlayRate : 1.f) * Active->RateScale);
			}
		}
	}
	if (bBossAttacking) AutoBossSeenAt = Now;
	if (bBossAttacking && !bAutoBossWasAttacking) AutoDecidedOrdinal = -1;
	// The counter-puncher strikes the moment the boss's attack ends (or is cut) in range.
	if (Style == 1 && bAutoBossWasAttacking && !bBossAttacking && Distance < 230.f && AutoCounterAt < 0.0)
		AutoCounterAt = Now + AutoRandom.FRandRange(0.02f, 0.10f);
	bAutoBossWasAttacking = bBossAttacking;

	if (Style == 2)
	{
		// Parry reader: judge the last press (did it parry?), then commit to this blow's press from the wind-up.
		if (AutoReaderCheckAt >= 0.0 && Now >= AutoReaderCheckAt)
		{
			AutoReaderCheckAt = -1.0;
			if (Fighter.DuelParries == AutoReaderParries && !Fighter.IsDefending())
			{
				// The press never came out (still in a hit reaction or an attack): no parry, no whiff.
				AutoReaderHoldUntil = -1.0;
				UE_LOG(LogTemp, Display, TEXT("DuelAuto reader blocked"));
			}
			else if (Fighter.DuelParries == AutoReaderParries)
			{
				AutoReaderHoldUntil = -1.0;
				AutoReaderOpenUntil = Now + 0.4;
				++AutoReaderWhiffs;
				UE_LOG(LogTemp, Display, TEXT("DuelAuto reader whiff=%d caught=%d"), AutoReaderWhiffs, AutoReaderCatches);
			}
			else
			{
				AutoReaderHoldUntil = -1.0;
				AutoCounterAt = Now + 0.05;
				++AutoReaderCatches;
				UE_LOG(LogTemp, Display, TEXT("DuelAuto reader caught=%d whiff=%d"), AutoReaderCatches, AutoReaderWhiffs);
			}
		}
		if (AutoReaderPressAt >= 0.0 && Now >= AutoReaderPressAt)
		{
			AutoReaderPressAt = -1.0;
			if (Now >= AutoReaderOpenUntil)
			{
				// Pressed and held: the held guard comes out as soon as the fighter can act (or escape a hit reaction).
				if (Fighter.IsDefending()) Fighter.ReleaseDefense();
				AutoPressed.Add(EKeys::RightMouseButton);
				AutoDown.Add(EKeys::RightMouseButton);
				AutoReaderHoldUntil = Now + 0.45;
				AutoReaderCheckAt = Now + 0.15;
				AutoReaderParries = Fighter.DuelParries;
				return;
			}
		}
		if (bBossAttacking && Distance < 300.f && AutoReaderPressAt < 0.0 && AutoReaderCheckAt < 0.0 && Now >= AutoReaderOpenUntil
			&& ReaderTime > 0.f && ReaderTime < 0.30f && HitOrdinal != AutoDecidedOrdinal)
		{
			AutoDecidedOrdinal = HitOrdinal;
			AutoReaderPressAt = Now + FMath::Max(0.0, ReaderTime - CVarDuelAutoReaderLead.GetValueOnGameThread() + AutoRandom.FRandRange(-0.03f, 0.03f));
			UE_LOG(LogTemp, Display, TEXT("DuelAuto reader commit in=%.2f real=%.2f dist=%.0f blow=%d canact=%d"), ReaderTime, TimeToHit, Distance, HitOrdinal, CanAct(Fighter));
		}
		if (Now < AutoReaderHoldUntil) { AutoDown.Add(EKeys::RightMouseButton); return; }
	}

	// A counter (after the boss's attack, or after a parry): mash the attack until it comes out (0.35 s at most).
	if (AutoCounterAt >= 0.0 && Now >= AutoCounterAt)
	{
		AutoCounterAt = -1.0;
		AutoCounterUntil = Now + 0.35;
		AutoGuardUntil = -1.0;
		AutoReaderHoldUntil = -1.0;
		AutoMoveKeys.Reset();
		++AutoCounters;
		UE_LOG(LogTemp, Display, TEXT("DuelAuto counter style=%d n=%d dist=%.0f"), Style, AutoCounters, Distance);
	}
	if (Now < AutoCounterUntil)
	{
		const UAnimInstance* Own = Anim(Fighter);
		if (Own && Own->GetCurrentActiveMontage() && Own->GetCurrentActiveMontage() == Gm->PlayerLog.Attack.Get()) AutoCounterUntil = -1.0;
		else { AutoPressed.Add(EKeys::LeftMouseButton); return; }
	}

	if (Style != 2 && TimeToHit < 0.5f && Distance < 300.f && Now >= AutoGuardUntil)
	{
		if (AutoReactAt < 0.0)
		{
			AutoReactAt = Now + AutoRandom.FRandRange(0.10f, 0.22f);
			const float Roll = AutoRandom.FRand();
			// 1 guard, 2 dodge, 0 eat it (the counter-puncher guards nearly everything and answers when it ends).
			AutoChoice = Style == 1 ? (Roll < 0.9f ? 1 : Roll < 0.95f ? 2 : 0) : (Roll < 0.55f ? 1 : Roll < 0.85f ? 2 : 0);
			UE_LOG(LogTemp, Display, TEXT("DuelAuto threat in %.2fs dist=%.0f choice=%d canact=%d"), TimeToHit, Distance, AutoChoice, CanAct(Fighter));
		}
		if (Now >= AutoReactAt && AutoChoice != 0)
		{
			// A human keeps mashing the defense until it comes out (e.g. after a hit reaction ends).
			if (AutoChoice == 1)
			{
				AutoPressed.Add(EKeys::RightMouseButton);
				AutoDown.Add(EKeys::RightMouseButton);
				if (Fighter.IsDefending()) { AutoGuardUntil = Now + TimeToHitEnd + AutoRandom.FRandRange(0.15f, 0.5f); AutoChoice = 0; }
			}
			else if (AutoChoice == 2)
			{
				AutoPressed.Add(EKeys::SpaceBar);
				const float Side = AutoRandom.FRand();
				if (Side < 0.35f) AutoDown.Add(EKeys::A); else if (Side < 0.7f) AutoDown.Add(EKeys::D);
				if (Now - LastDodgeAt < 0.1) AutoChoice = 0;
			}
		}
		if (AutoChoice != 0) return;
	}
	else if (TimeToHit >= 0.5f) AutoReactAt = -1.0;

	// Left-click combo: usually click on to the next blow (about 70% of blows).
	if (ClickCombo.IsValid() && !bClickComboNext && AutoRandom.FRand() < 0.05f) AutoPressed.Add(EKeys::LeftMouseButton);
	// The parry reader is open (no guard, no attack) for a moment after parrying air.
	if (Style == 2 && Now < AutoReaderOpenUntil) { for (const FKey& Key : AutoMoveKeys) AutoDown.Add(Key); return; }
	if (Now < AutoGuardUntil)
	{
		AutoDown.Add(EKeys::RightMouseButton);
		// Sometimes step while guarding (guard walk).
		for (const FKey& Key : AutoMoveKeys) if (Key == EKeys::A || Key == EKeys::D || Key == EKeys::S) AutoDown.Add(Key);
		return;
	}

	if (Now >= AutoNextThink)
	{
		AutoNextThink = Now + AutoRandom.FRandRange(0.25f, 0.45f);
		if (Now >= AutoMoveUntil) AutoMoveKeys.Reset();
		const float Roll = AutoRandom.FRand();
		if (Distance > 480.f) { AutoMoveKeys = {EKeys::W, EKeys::LeftShift}; AutoMoveUntil = Now + 0.6; }
		else if (Distance > 230.f)
		{
			AutoMoveKeys = {EKeys::W};
			if (Roll < 0.3f) AutoMoveKeys.Add(AutoRandom.FRand() < 0.5f ? EKeys::A : EKeys::D);
			AutoMoveUntil = Now + 0.4;
		}
		else if (Distance < 110.f) { AutoMoveKeys = {EKeys::S}; AutoMoveUntil = Now + 0.4; }
		// Counter-puncher and parry reader wait for the boss: they open only after 2 / 1.5 s without a boss attack.
		else if (Roll < 0.42f && TimeToHit > 1.f && (Style == 0 || Now - AutoBossSeenAt > (Style == 1 ? 2.0 : 1.5)))
		{
			const float Pick = AutoRandom.FRand();
			const FKey Key = Pick < 0.45f ? EKeys::LeftMouseButton : Pick < 0.7f ? EKeys::E : Pick < 0.8f ? EKeys::One
				: Pick < 0.87f ? EKeys::Two : Pick < 0.93f ? EKeys::Q : EKeys::R;
			AutoPressed.Add(Key);
			AutoMoveKeys.Reset();
		}
		else if (Roll < 0.75f)
		{
			AutoMoveKeys = {AutoRandom.FRand() < 0.5f ? EKeys::A : EKeys::D};
			if (AutoRandom.FRand() < 0.3f) AutoMoveKeys.Add(AutoRandom.FRand() < 0.5f ? EKeys::W : EKeys::S);
			if (AutoRandom.FRand() < 0.08f) AutoMoveKeys.Add(EKeys::LeftControl);
			AutoMoveUntil = Now + AutoRandom.FRandRange(0.5f, 1.2f);
		}
		else if (Now >= AutoMoveUntil) AutoMoveKeys.Reset();
	}
	for (const FKey& Key : AutoMoveKeys) AutoDown.Add(Key);
}

void ADuelPlayerController::NoteBusyPress(ACombatCharacter& Fighter, int32 Action, int32 Direction)
{
	// A press while the fighter is still busy: remember it for duel.InputBuffer seconds (played the moment the fighter is
	// free), and log what it was busy with and for how long still.
	const UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	const UAnimMontage* Busy = Instance ? Fighter.ActionMontage(Instance) : nullptr;
	float Left = -1.f;
	if (Busy && Instance)
	{
		const float Rate = FMath::Max(0.05f, Instance->Montage_GetPlayRate(Busy) * Busy->RateScale);
		Left = FMath::Max(0.f, (Busy->GetPlayLength() - Busy->BlendOut.GetBlendTime() - Instance->Montage_GetPosition(Busy)) / Rate);
	}
	UE_LOG(LogTemp, Display, TEXT("DuelMetric busypress kind=%s busy=%s left=%.2f groggy=%d"), Action >= 0 ? TEXT("attack") : TEXT("dodge"),
		Busy ? *Busy->GetName() : TEXT("none"), Left, Fighter.bGroggy ? 1 : 0);
	if (CVarDuelInputBuffer.GetValueOnGameThread() <= 0.f) return;
	BufferedAction = Action;
	BufferedDirection = Direction;
	bBufferedClick = false;
	BufferedAt = GetWorld()->GetTimeSeconds();
}

void ADuelPlayerController::FlushBufferedPress(ACombatCharacter& Fighter)
{
	if (BufferedAt < 0.0) return;
	const double Age = GetWorld()->GetTimeSeconds() - BufferedAt;
	if (Age > CVarDuelInputBuffer.GetValueOnGameThread())
	{
		UE_LOG(LogTemp, Display, TEXT("DuelMetric bufferexpired kind=%s"), BufferedAction >= 0 ? TEXT("attack") : TEXT("dodge"));
		BufferedAt = -1.0;
		return;
	}
	// A buffered attack that would cancel another waits for its transition point (a dodge does not).
	if (!CanAct(Fighter) && !(CanCancel(Fighter) && (BufferedAction < 0 || DuelMotion::Settled(Fighter)))
		&& !(BufferedAction < 0 && EscapeHit(Fighter))) return;
	const int32 Action = BufferedAction, Direction = BufferedDirection;
	BufferedAt = -1.0;
	const bool bDone = Action >= 0 ? Attack(Fighter, Action) : Dodge(Fighter, Direction);
	if (bDone && bBufferedClick)
		if (ADuelGameMode* Gm = Mode())
		{
			ClickCombo = Gm->PlayerLog.Attack.Get();
			ClickComboBlow = 0;
			bClickComboNext = false;
		}
	bBufferedClick = false;
	if (bDone) UE_LOG(LogTemp, Display, TEXT("DuelMetric bufferplayed kind=%s wait=%.2f"), Action >= 0 ? TEXT("attack") : TEXT("dodge"), Age);
}

void ADuelPlayerController::StartClickCombo(ACombatCharacter& Fighter)
{
	ADuelGameMode* Gm = Mode();
	UAnimInstance* Instance = Anim(Fighter);
	if (!Gm) return;
	if (ClickCombo.IsValid() && Instance && Instance->Montage_IsActive(ClickCombo.Get()) && Gm->PlayerLog.Attack.Get() == ClickCombo.Get())
	{
		bClickComboNext = true; // carry on to the next blow
		return;
	}
	const double PressedAt = GetWorld()->GetTimeSeconds();
	if (Attack(Fighter, 20 + FMath::RandRange(0, 2)))
	{
		ClickCombo = Gm->PlayerLog.Attack.Get();
		ClickComboBlow = 0;
		bClickComboNext = false;
	}
	else if (BufferedAt >= PressedAt) bBufferedClick = true; // buffered: adopted when it plays (FlushBufferedPress)
}

void ADuelPlayerController::UpdateClickCombo(ACombatCharacter& Fighter)
{
	UAnimMontage* Combo = ClickCombo.Get();
	if (!Combo) return;
	ADuelGameMode* Gm = Mode();
	UAnimInstance* Instance = Anim(Fighter);
	if (!Gm || !Instance || !Instance->Montage_IsActive(Combo) || Gm->PlayerLog.Attack.Get() != Combo) { ClickCombo.Reset(); return; }
	// End of the current blow's hit window, and whether another blow follows.
	float End = -1.f;
	int32 Ordinal = 0;
	bool bNext = false;
	for (const FAnimNotifyEvent& Event : Combo->Notifies)
	{
		if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
		if (Ordinal == ClickComboBlow) End = Event.GetTriggerTime() + Event.GetDuration();
		else if (Ordinal > ClickComboBlow) bNext = true;
		++Ordinal;
	}
	if (End < 0.f || !bNext) return; // the last blow plays out
	if (Instance->Montage_GetPosition(Combo) < End + CVarDuelClickComboGrace.GetValueOnGameThread()) return;
	if (bClickComboNext)
	{
		bClickComboNext = false;
		++ClickComboBlow;
		return;
	}
	UE_LOG(LogTemp, Display, TEXT("DuelMetric clickcombo stop attack=%s after=%d"), *Combo->GetName(), ClickComboBlow + 1);
	DuelMotion::Stop(Fighter, Combo, CVarDuelClickComboBlend.GetValueOnGameThread());
	ClickCombo.Reset();
}

bool ADuelPlayerController::Attack(ACombatCharacter& Fighter, int32 Action)
{
	ADuelGameMode* Gm = Mode();
	if (!Gm) return false;
	const bool bCancel = CanCancel(Fighter);
	if (!CanAct(Fighter) && !bCancel) { NoteBusyPress(Fighter, Action, 0); return false; }
	// Attack-to-attack cancels start at the swing's transition point (the press is buffered until then).
	if (bCancel && !DuelMotion::Settled(Fighter)) { NoteBusyPress(Fighter, Action, 0); return false; }
	if (const float Left = CooldownLeft(GetWorld(), Gm->PlayerLog, Action); Left > 0.f)
	{
		LastActionText = FString::Printf(TEXT("%s cooling down (%.1f s)"), OpeningAttacks[Action], Left);
		return false;
	}
	if (!HasStamina(Gm->PlayerLog, false))
	{
		DenyStamina(GetWorld(), Gm->PlayerLog, TEXT("player"), TEXT("attack"));
		LastActionText = TEXT("Out of stamina");
		return false;
	}
	if (bCancel) StopCancelled(Fighter, 0.2f);
	Fighter.ReleaseDefense();
	bGuardHeld = false;
	FaceBoss(Fighter);
	if (PlayAttack(Fighter, Action, Gm->PlayerLog))
	{
		if (StaminaOn(false)) { SpendStamina(GetWorld(), Gm->PlayerLog, AttackStaminaCost(Action, 1)); Gm->PlayerLog.StaminaCharged = 0; }
		LastActionText = OpeningAttacks[Action];
		UE_LOG(LogTemp, Display, TEXT("DuelPlayer attack %d %s"), Action, OpeningAttacks[Action]);
		return true;
	}
	return false;
}

void ADuelPlayerController::Guard(ACombatCharacter& Fighter)
{
	ADuelGameMode* Gm = Mode();
	const bool bCancel = CanCancel(Fighter);
	// Mid parry motion the guard can be re-pressed at once to parry the attack's next hit too.
	const bool bReParry = Fighter.IsParryReaction(Fighter.ActionMontage(Anim(Fighter))) && !Fighter.bLastParryDeflected;
	if (!CanAct(Fighter) && !bCancel && !bReParry && !EscapeHit(Fighter)) return;
	if (bCancel) StopCancelled(Fighter, 0.2f);
	FaceBoss(Fighter);
	if (Fighter.PressDefense())
	{
		LastGuardAt = GetWorld()->GetTimeSeconds();
		LastActionText = TEXT("Guard / parry");
	}
}

bool ADuelPlayerController::Dodge(ACombatCharacter& Fighter, int32 Direction)
{
	ADuelGameMode* Gm = Mode();
	const bool bCancel = CanCancel(Fighter);
	if (!CanAct(Fighter) && !bCancel && !EscapeHit(Fighter)) { NoteBusyPress(Fighter, -1, Direction); return false; }
	if (Gm && !HasStamina(Gm->PlayerLog, false))
	{
		DenyStamina(GetWorld(), Gm->PlayerLog, TEXT("player"), TEXT("dodge"));
		LastActionText = TEXT("Out of stamina");
		return false;
	}
	if (bCancel) StopCancelled(Fighter, 0.2f);
	Fighter.ReleaseDefense();
	bGuardHeld = false;
	FaceBoss(Fighter);
	if (PlayDodge(Fighter, Direction))
	{
		LastDodgeAt = GetWorld()->GetTimeSeconds();
		if (Gm && StaminaOn(false)) SpendStamina(GetWorld(), Gm->PlayerLog, DodgeStaminaCost());
		LastActionText = Direction == 1 ? TEXT("Dodge left") : Direction == 2 ? TEXT("Dodge right") : TEXT("Dodge back");
		if (Gm && Gm->Boss) PunishDodge(*Gm->Boss, Fighter, Gm->BossLog);
		return true;
	}
	return false;
}

namespace
{
const TCHAR* DirName[8] = {TEXT("F"), TEXT("FR"), TEXT("R"), TEXT("BR"), TEXT("B"), TEXT("BL"), TEXT("L"), TEXT("FL")};

UAnimSequenceBase* LoadMove(int32 Mode, int32 Dir, int32 Side = 0)
{
	// Mode: 1 walk, 2 run, 3 crouch walk, 4 crouch idle, 5 guard walk.
	const FString Root = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/");
	const FString Loop = Dir == 0 ? FString(TEXT("F_Loop")) : FString(DirName[Dir]);
	FString Folder, Name;
	switch (Mode)
	{
	case 1: Folder = Root + TEXT("Movement/Walk/"); Name = FString(TEXT("GhostSamurai_APose_Strafe_Walk_")) + Loop + TEXT("_Root"); break;
	case 2: Folder = Root + TEXT("Movement/Run/"); Name = FString(TEXT("GhostSamurai_APose_Strafe_Run_")) + Loop + TEXT("_Root"); break;
	case 3: Folder = Root + TEXT("Movement/Crouch/"); Name = FString(TEXT("GhostSamurai_Crouch_Walk_")) + Loop + TEXT("_Root"); break;
	case 4: Folder = Root + TEXT("Movement/Crouch/"); Name = TEXT("GhostSamurai_Crouch_Loop_Root"); break;
	case 5:
	{
		// Guard walk on the stance's side (duel.Stance).
		const TCHAR* S = Side == 1 ? TEXT("L") : TEXT("R");
		Folder = Root + TEXT("Defense/Defense") + S + TEXT("/"); Name = FString(TEXT("GhostSamurai_Defense")) + S + TEXT("_Walk_") + DirName[Dir] + TEXT("_Root");
		break;
	}
	default: return nullptr;
	}
	return LoadObject<UAnimSequenceBase>(nullptr, *(Folder + Name + TEXT(".") + Name));
}
}

bool ADuelPlayerController::UpdateLocomotion(ACombatCharacter& Fighter, float Forward, float Right)
{
	UAnimInstance* Instance = Anim(Fighter);
	if (!Instance) return false;
	const bool bMoving = Forward != 0.f || Right != 0.f;
	const bool bDefending = Fighter.IsDefending();
	const bool bCrouch = KeyDown(EKeys::LeftControl) || KeyDown(EKeys::C);
	// Running costs stamina (duel.StaminaRun); emptied, the fighter walks until it is back to 30.
	FFighterLog* StaminaLog = Mode() && StaminaOn(false) ? &Mode()->PlayerLog : nullptr;
	if (StaminaLog && StaminaLog->Stamina <= 0.f) bRunWinded = true;
	if (!StaminaLog || StaminaLog->Stamina >= 30.f) bRunWinded = false;
	const bool bRun = KeyDown(EKeys::LeftShift) && !bCrouch && !bDefending && !bRunWinded;
	if (StaminaLog && bRun && bMoving) SpendStamina(GetWorld(), *StaminaLog, CVarDuelStaminaRun.GetValueOnGameThread() * GetWorld()->GetDeltaSeconds());

	// Direction of the input relative to the way the fighter faces: 0 F, 1 FR, 2 R, 3 BR, 4 B, 5 BL, 6 L, 7 FL.
	int32 Dir = 0;
	float Relative = 0.f; // continuous direction for the AnimBP locomotion (degrees, + right)
	if (bMoving)
	{
		const float InputYaw = FMath::RadiansToDegrees(FMath::Atan2(Right, Forward));
		// Locked on, or guarding with a free camera (the body keeps facing its way): the clip follows the input relative to
		// the facing (the guard walk used to play forward whatever the direction).
		if (bLockOn || bDefending)
		{
			// Locked on, input is relative to the line to the boss, not the framing turn of the view (duel.CamFrameWidth).
			Relative = FRotator::NormalizeAxis(InputYaw + GetControlRotation().Yaw + (bLockOn ? CamFrameYaw : 0.f) - Fighter.GetActorRotation().Yaw);
			Dir = (FMath::RoundToInt(Relative / 45.f) + 8) % 8;
		}
		else
		{
			// Free camera: turn toward the movement direction and run forward.
			const FRotator Target(0.f, GetControlRotation().Yaw + InputYaw, 0.f);
			Fighter.SetActorRotation(FMath::RInterpTo(Fighter.GetActorRotation(), Target, GetWorld()->GetDeltaSeconds(), 12.f));
		}
	}

	int32 Mode = 0;
	if (bDefending) Mode = bMoving ? 5 : 0;
	else if (bCrouch) Mode = bMoving ? 3 : 4;
	else if (bMoving) Mode = bRun ? 2 : 1;
	StateText = bDefending ? (bMoving ? TEXT("Guard walk") : TEXT("Guard")) : bCrouch ? (bMoving ? TEXT("Crouch walk") : TEXT("Crouch")) : bMoving ? (bRun ? TEXT("Run") : bRunWinded && KeyDown(EKeys::LeftShift) ? TEXT("Walk (out of breath)") : TEXT("Walk")) : TEXT("");
	const int32 Key = Mode * 10 + Dir + Fighter.StanceSide * 100;

	UAnimMontage* Current = Instance->GetCurrentActiveMontage();
	// AnimBP locomotion (duel.AnimLoco): walk / run / crouch live in the base pose, blended by direction; guard walk stays a montage.
	UDuelAnimInstance* Duel = DuelRules::AnimLoco(Fighter);
	if (Duel)
	{
		if (UAnimMontage* Loco = Fighter.LocomotionMontage.Get()) { DuelMotion::Stop(Fighter, Loco, 0.22f); Fighter.LocomotionMontage.Reset(); }
		static const int32 Modes[6] = {UDuelAnimInstance::Idle, UDuelAnimInstance::Walk, UDuelAnimInstance::Run, UDuelAnimInstance::CrouchWalk, UDuelAnimInstance::CrouchIdle, UDuelAnimInstance::Idle};
		Duel->SetLocomotion(Modes[Mode], Relative);
		if (!bDefending) { LocoKey = Key; return Mode >= 1 && Mode <= 3; }
	}
	if (bDefending)
	{
		// The guard pose montage itself changes between the held guard and the 8 guard-walk loops.
		// While the raise clip plays and the fighter stands still, let it finish; it hands over to the loop by itself.
		// Moving off while the raise clip plays: let the sword get up first (its first 0.25 s), then go to the guard walk.
		// The raise clip hands over to whatever GuardPose is when it ends: the held guard, or the guard walk when moving
		// (it used to hand over to the held guard and switch to the walk a frame later).
		const bool bRaising = Fighter.IsGuardEntering();
		UAnimSequenceBase* Pose = Mode == 5 ? LoadMove(5, Dir, Fighter.StanceSide) : GuardLoop.Get();
		if (bRaising)
		{
			if (Pose) Fighter.GuardPose = Pose;
		}
		else if (Key != LocoKey && Fighter.IsGuardPoseMontage(Current) && Pose)
		{
			// A new guard-walk direction picks up on the same step.
			Fighter.GuardPose = Pose;
			Fighter.PlayGuardPose(0.25f, Current, DuelRules::MatchedStart(*Instance, Current, Pose));
		}
		LocoKey = Key;
		return Mode == 5;
	}
	if (Fighter.GuardPose != GuardLoop && GuardLoop) Fighter.GuardPose = GuardLoop;
	if (Mode == 0)
	{
		if (UAnimMontage* Loco = Fighter.LocomotionMontage.Get()) { DuelMotion::Stop(Fighter, Loco, 0.22f); Fighter.LocomotionMontage.Reset(); }
		LocoKey = Key;
		return false;
	}
	const bool bStillPlaying = Fighter.LocomotionMontage.IsValid() && Instance->Montage_IsPlaying(Fighter.LocomotionMontage.Get());
	if (Key != LocoKey || !bStillPlaying)
	{
		if (UAnimSequenceBase* Sequence = LoadMove(Mode, Dir))
		{
			// A new direction picks up on the same step (MatchedStart), not on the loop's first frame.
			const float Start = bStillPlaying ? DuelRules::MatchedStart(*Instance, Fighter.LocomotionMontage.Get(), Sequence) : 0.f;
			Fighter.LocomotionMontage = DuelMotion::Play(Fighter, ECombatMotion::Locomotion, Sequence, 0.2f, 0.22f, 1.f, 100000, Start);
			LocoKey = Key;
		}
	}
	return Mode != 4 && Fighter.LocomotionMontage.IsValid();
}

void ADuelPlayerController::PlayerTick(float DeltaSeconds)
{
	Super::PlayerTick(DeltaSeconds);
	ACombatCharacter* Fighter = Cast<ACombatCharacter>(GetPawn());
	ADuelGameMode* Gm = Mode();
	if (!Fighter || !Gm) return;
	UpdateDrink(*Fighter); // also when a blow kills the drinker
	FacingSpring.Observe(Fighter->GetActorRotation().Yaw, DeltaSeconds);
	if (Gm->AwaitingRating())
	{
		const FKey Keys[5][2] = {{EKeys::One, EKeys::NumPadOne}, {EKeys::Two, EKeys::NumPadTwo}, {EKeys::Three, EKeys::NumPadThree},
			{EKeys::Four, EKeys::NumPadFour}, {EKeys::Five, EKeys::NumPadFive}};
		for (int32 K = 0; K < 5; ++K)
			if (WasInputKeyJustPressed(Keys[K][0]) || WasInputKeyJustPressed(Keys[K][1])) Gm->Rate(K + 1);
		return;
	}
	if (WasInputKeyJustPressed(EKeys::Enter)) { Gm->Restart(); return; }
	// B / Shift+B: the boss's next / previous brain (untrained, then generations of its self-play training), mid-fight.
	if (WasInputKeyJustPressed(EKeys::B) && Gm->BossBrain) Gm->BossBrain->StepBrain(IsInputKeyDown(EKeys::LeftShift) ? -1 : 1);
	// H: the analysis view of the HUD (duel.HudAnalysis).
	if (WasInputKeyJustPressed(EKeys::H))
		if (IConsoleVariable* Analysis = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.HudAnalysis"))) Analysis->Set(Analysis->GetInt() != 0 ? 0 : 1, ECVF_SetByConsole);
	const int32 Scenario = CVarDuelScenario.GetValueOnGameThread();
	bAuto = Scenario != 0 || CVarDuelAutoPlayer.GetValueOnGameThread() != 0;
	if (Scenario != 0) RunScenario(*Fighter, Scenario);
	else if (bAuto)
	{
		RunAutoPilot(*Fighter);
		if (Fighter->GetHealthForShowcase() < CVarDuelAutoPotion.GetValueOnGameThread() * Fighter->GetDuelMaxHP()) AutoPressed.Add(EKeys::T);
	}
	FlushSnaps();
	SmoothMeshYaw(*Fighter, DeltaSeconds);
	// BeginPlay of the combat character resets the boom to a close 100 cm camera after possession, so keep the over-the-shoulder view every frame.
	const bool bDead = Fighter->GetHealthForShowcase() <= 0.f;
	// V: first / third person (duel.FirstPerson). Dead, the camera goes back out to show the body.
	if (KeyPressed(EKeys::V))
	{
		CVarDuelFirstPerson->Set(CVarDuelFirstPerson.GetValueOnGameThread() != 0 ? 0 : 1, ECVF_SetByConsole);
		UE_LOG(LogTemp, Display, TEXT("DuelCamera firstperson=%d"), CVarDuelFirstPerson.GetValueOnGameThread());
	}
	const bool bFirst = !bDead && CVarDuelFirstPerson.GetValueOnGameThread() != 0;
	UpdateFirstPerson(*Fighter, bFirst, DeltaSeconds);
	// Deflect camera: through the slow motion the camera closes in on the clash and swings to the side (weight eased by the
	// game mode in real time, so it is smooth at any world speed).
	const float Cine = bDead || bFirst ? 0.f : Gm->DeflectCamWeight(); // no deflect camera move in first person
	if (Cine <= 0.f) bDeflectCam = false;
	if (USpringArmComponent* Boom = bFirst ? nullptr : Fighter->GetCameraBoom())
	{
		// Dead: the camera rises and backs off so the body, which falls under the shoulder camera, stays in view.
		const float Arm = bDead ? CVarDuelCamDeathArm.GetValueOnGameThread() : CVarDuelCamArm.GetValueOnGameThread();
		if (MountBoom.Get() != Boom) { MountBoom = Boom; BoomMount = Boom->GetRelativeLocation(); BoomSeenAt = GetWorld()->GetTimeSeconds(); }
		// The swing to the side leads and the close-in follows (closing in first put the player's back across the frame).
		// A new fighter's boom starts at the character's own 100 cm: placed at once, not zoomed out through the fade-in.
		if (Cine > 0.f) Boom->TargetArmLength = FMath::Lerp(Arm, CVarDuelCamDeflectArm.GetValueOnGameThread(), Cine * Cine);
		else if (GetWorld()->GetTimeSeconds() - BoomSeenAt < 0.5) Boom->TargetArmLength = Arm;
		else Boom->TargetArmLength = FMath::FInterpTo(Boom->TargetArmLength, Arm, DeltaSeconds, bDead ? 1.5f : 6.f);
		// The shoulder offset is in the camera's frame: looking down at the body it would push the body to the bottom edge
		// (under the HUD), so it eases out when dead and the body is centred.
		const FVector Shoulder(0.f, CVarDuelCamSide.GetValueOnGameThread(), CVarDuelCamHeight.GetValueOnGameThread());
		Boom->SocketOffset = bDead ? FMath::VInterpTo(Boom->SocketOffset, FVector::ZeroVector, DeltaSeconds, 1.5f)
			: FMath::Lerp(Shoulder, FVector(0.f, 0.f, 10.f), Cine);
		if (!bDead) Boom->TargetOffset = (Gm->DeflectFocus() - (CVarDuelCamDeflectCentre.GetValueOnGameThread() != 0 ? Boom->GetComponentLocation() : Fighter->GetActorLocation())) * Cine;
		Boom->CameraLagMaxDistance = FMath::Max(0.f, CVarDuelCamLagMax.GetValueOnGameThread());
		const FRotator BodyYaw(0.f, Fighter->GetActorRotation().Yaw, 0.f), ViewYaw(0.f, GetControlRotation().Yaw, 0.f);
		Boom->SetRelativeLocation(CVarDuelCamMountFollowsView.GetValueOnGameThread() != 0 ? BodyYaw.UnrotateVector(ViewYaw.RotateVector(BoomMount)) : BoomMount);
		// A fast camera move smears the shot with motion blur: hold it down while the deflect camera moves.
		if (UCameraComponent* View = Fighter->GetFollowCamera())
		{
			View->PostProcessSettings.bOverride_MotionBlurAmount = Cine > 0.f;
			View->PostProcessSettings.MotionBlurAmount = 0.1f;
		}
		// The Die clips carry the body up to 2 m from where the capsule stopped: aim at the pelvis instead.
		if (bDead && Fighter->GetMesh()->DoesSocketExist(TEXT("pelvis")))
		{
			const FVector Body = Fighter->GetMesh()->GetSocketLocation(TEXT("pelvis")) - Fighter->GetActorLocation();
			Boom->TargetOffset = FMath::VInterpTo(Boom->TargetOffset, Body, DeltaSeconds, 2.f);
		}
		Boom->bDoCollisionTest = false;
		Boom->bEnableCameraRotationLag = false;
	}
	if (bDead)
	{
		FRotator View = GetControlRotation();
		View.Pitch = FMath::FInterpTo(FRotator::NormalizeAxis(View.Pitch), CVarDuelCamDeathPitch.GetValueOnGameThread(), DeltaSeconds, 1.5f);
		SetControlRotation(View);
		return;
	}

	// Camera: locked on the boss, or free mouse look.
	if (KeyPressed(EKeys::Tab) || KeyPressed(EKeys::MiddleMouseButton)) bLockOn = !bLockOn;
	if (Cine > 0.f)
	{
		// Deflect: from the view held at the clash to a low side-on view of both fighters and back (the lock direction
		// flips as the attacker stumbles past, so it is not followed until the shot has eased out).
		if (!bDeflectCam) { bDeflectCam = true; DeflectCamFrom = GetControlRotation(); }
		const FRotator Shot(CVarDuelCamDeflectPitch.GetValueOnGameThread(), Gm->DeflectYaw + CVarDuelCamDeflectYaw.GetValueOnGameThread(), 0.f);
		SetControlRotation(FQuat::Slerp(DeflectCamFrom.Quaternion(), Shot.Quaternion(), FMath::Sqrt(Cine)).Rotator());
	}
	else if (bLockOn && Gm->Boss)
	{
		const FVector Delta = Gm->Boss->GetActorLocation() - Fighter->GetActorLocation();
		FRotator Target = Delta.GetSafeNormal2D().Rotation();
		Target.Pitch = CVarDuelCamPitch.GetValueOnGameThread();
		// First person: look at the boss's chest from the eye.
		if (bFirst)
			if (PlayerCameraManager)
			{
				const FVector Aim = Gm->Boss->GetActorLocation() + FVector(0.f, 0.f, CVarDuelFPAimHeight.GetValueOnGameThread()) - PlayerCameraManager->GetCameraLocation();
				Target.Pitch = FMath::Clamp(Aim.Rotation().Pitch, -40.f, 30.f);
			}
		// Framing: the shoulder camera put the boss almost straight behind the player (both left of centre, 3 deg apart at
		// 1.4 m). Turn the view left until the boss stands clear to the right: on screen the player is atan(Side / Arm) left
		// of centre whatever the turn; solve the turn Phi that puts the boss Sep further right (a few fixed-point steps).
		float Phi = 0.f;
		const float Width = CVarDuelCamFrameWidth.GetValueOnGameThread();
		if (!bFirst && Width > 0.f)
			if (const USpringArmComponent* Boom = Fighter->GetCameraBoom())
			{
				const float Arm = FMath::Max(50.f, Boom->TargetArmLength), Side = CVarDuelCamSide.GetValueOnGameThread();
				const float D = FMath::Max(1.f, float(Delta.Size2D()));
				const float Sep = FMath::Atan(Width / Arm) + FMath::Atan(Width / (D + Arm));
				const float TanB = FMath::Tan(Sep - FMath::Atan2(Side, Arm));
				const float Max = FMath::DegreesToRadians(CVarDuelCamFrameMax.GetValueOnGameThread());
				for (int32 Step = 0; Step < 4; ++Step)
					Phi = FMath::Asin(FMath::Clamp((TanB * (D * FMath::Cos(Phi) + Arm) + Side) / D, -1.f, FMath::Sin(Max)));
				Phi = FMath::Clamp(FMath::RadiansToDegrees(Phi), 0.f, CVarDuelCamFrameMax.GetValueOnGameThread());
			}
		CamFrameYaw = FMath::FInterpTo(CamFrameYaw, Phi, DeltaSeconds, 3.f);
		Target.Yaw -= CamFrameYaw;
		// When the boss is right on top of the player (dash-through attacks pass through), the lock direction flips by up
		// to 180 degrees in a few frames; follow slowly there so the camera does not whip around.
		const float Follow = FMath::GetMappedRangeValueClamped(FVector2f(80.f, 160.f), FVector2f(CVarDuelCamCloseFollow.GetValueOnGameThread(), 7.f), float(Delta.Size2D()));
		SetControlRotation(FMath::RInterpTo(GetControlRotation(), Target, DeltaSeconds, Follow));
	}
	else
	{
		float DeltaX = 0.f, DeltaY = 0.f;
		GetInputMouseDelta(DeltaX, DeltaY);
		AddYawInput(DeltaX * 0.12f);
		AddPitchInput(-DeltaY * 0.12f);
	}

	// Stance (duel.Stance): Z turns the guard left, X right; locked on, a sideways mouse flick does too.
	if (DuelRules::StanceOn())
	{
		int32 Want = -1;
		if (KeyPressed(EKeys::Z)) Want = 1;
		else if (KeyPressed(EKeys::X)) Want = 0;
		const float Flick = CVarDuelStanceFlick.GetValueOnGameThread();
		if (bLockOn && Cine <= 0.f && Flick > 0.f)
		{
			float FlickX = 0.f, FlickY = 0.f;
			GetInputMouseDelta(FlickX, FlickY);
			if (FMath::Abs(FlickX) >= Flick) Want = FlickX < 0.f ? 1 : 0;
		}
		if (Want >= 0 && Want != Fighter->StanceSide)
		{
			DuelRules::SetStance(*Fighter, Want);
			GuardLoop = DuelRules::StanceLoop(Want);
			UE_LOG(LogTemp, Display, TEXT("DuelMetric stanceswitch who=player side=%d guarding=%d"), Want, int32(Fighter->IsDefending()));
		}
	}
	else if (Fighter->StanceSide != 0)
	{
		DuelRules::SetStance(*Fighter, 0);
		GuardLoop = DuelRules::StanceLoop(0);
	}

	// Movement (idle only; attacks and dodges move the fighter with root motion). Walk / run / crouch / guard-walk
	// montages carry their own root motion, so the capsule is only pushed by input when no animation is available.
	// Movement input in an attack's recovery tail cuts it (duel.PlayerRecoveryCancel).
	const bool bMoveKey = KeyDown(EKeys::W) || KeyDown(EKeys::A) || KeyDown(EKeys::S) || KeyDown(EKeys::D);
	if (bMoveKey && !CanAct(*Fighter) && InRecovery(*Fighter) && DuelMotion::Settled(*Fighter))
		DuelMotion::Stop(*Fighter, Gm->PlayerLog.Attack.Get(), 0.25f);
	else if (bMoveKey && InDodgeTail(*Fighter)) StopCancelled(*Fighter, 0.3f);
	if (CanAct(*Fighter))
	{
		const float Forward = (KeyDown(EKeys::W) ? 1.f : 0.f) - (KeyDown(EKeys::S) ? 1.f : 0.f);
		const float Right = (KeyDown(EKeys::D) ? 1.f : 0.f) - (KeyDown(EKeys::A) ? 1.f : 0.f);
		FacingSpring.StopAssist();
		if (bLockOn) FaceBoss(*Fighter, DeltaSeconds);
		UpdateTurnInPlace(*Fighter, Forward != 0.f || Right != 0.f);
		const bool bAnimated = UpdateLocomotion(*Fighter, Forward, Right);
		if (!bAnimated && !Fighter->IsDefending() && (Forward != 0.f || Right != 0.f)) Fighter->DoMove(Right, Forward);
		FVector Location = Fighter->GetActorLocation();
		Location.X = FMath::Clamp(Location.X, -1050., 1050.);
		Location.Y = FMath::Clamp(Location.Y, -850., 850.);
		if (!Location.Equals(Fighter->GetActorLocation(), 0.1)) Fighter->SetActorLocation(Location);
	}
	else
	{
		StateText.Reset();
		if (UDuelAnimInstance* Duel = DuelRules::AnimLoco(*Fighter)) Duel->SetLocomotion(UDuelAnimInstance::Idle, 0.f);
		// Locked on: through the recovery of an attack, a dodge or a parry the body eases round to the boss on top of the
		// clip, instead of waiting for the clip's end (the next action then snapped the rest).
		const float Freedom = bLockOn && Gm->Boss ? DuelMotion::TurnFreedom(*Fighter) : 0.f;
		const FVector ToBoss = Gm->Boss ? (Gm->Boss->GetActorLocation() - Fighter->GetActorLocation()).GetSafeNormal2D() : FVector::ZeroVector;
		if (Freedom > 0.f && !ToBoss.IsNearlyZero())
			Fighter->SetActorRotation(FRotator(0.f, FacingSpring.Assist(Fighter->GetActorRotation().Yaw, ToBoss.Rotation().Yaw, DeltaSeconds,
				CVarDuelPlayerTurnRate.GetValueOnGameThread() * Freedom), 0.f));
	}

	UpdateAttackHoming(*Fighter, DeltaSeconds);
	UpdateClickCombo(*Fighter);

	// Guard: hold the right mouse button; pressing it again after a hit or an attack re-enters the guard.
	if (KeyPressed(EKeys::RightMouseButton)) { bGuardHeld = true; Guard(*Fighter); }
	else if (bGuardHeld && KeyDown(EKeys::RightMouseButton) && !Fighter->IsDefending() && (CanAct(*Fighter) || EscapeHit(*Fighter))) Guard(*Fighter);
	if (!KeyDown(EKeys::RightMouseButton) && bGuardHeld)
	{
		bGuardHeld = false;
		Fighter->ReleaseDefense();
	}

	if (KeyPressed(EKeys::T)) Drink(*Fighter);
	FlushBufferedPress(*Fighter);
	if (KeyPressed(EKeys::SpaceBar)) Dodge(*Fighter, KeyDown(EKeys::A) ? 1 : KeyDown(EKeys::D) ? 2 : 0);

	// Attacks: the same 18 openers the boss picks from. Left click: a combo, one blow per click (UpdateClickCombo).
	if (KeyPressed(EKeys::LeftMouseButton)) StartClickCombo(*Fighter);
	if (KeyPressed(EKeys::G)) { Attack(*Fighter, 8 + (LightIndex++ % 4)); }
	if (KeyPressed(EKeys::E))
	{
		// Heavy: the next special attack in the cycle that is not cooling down (duel.SPCooldown).
		const int32 Special = NextSpecial();
		if (Attack(*Fighter, Special)) HeavyIndex = Special - 12 + 1;
	}
	if (KeyPressed(EKeys::Q)) { Attack(*Fighter, 20 + (ComboIndex++ % 3)); }
	if (KeyPressed(EKeys::One)) Attack(*Fighter, 5);
	if (KeyPressed(EKeys::Two)) Attack(*Fighter, 6);
	if (KeyPressed(EKeys::Three)) Attack(*Fighter, 7);
	if (KeyPressed(EKeys::R)) Attack(*Fighter, 18);
	if (KeyPressed(EKeys::F)) Attack(*Fighter, 19);
}

namespace
{
constexpr float DrinkMouth = 0.45f, DrinkSwallow = 0.8f; // seconds into AS_Duel_Drink (Tools/make_duel_drink.py)
}

void ADuelPlayerController::Drink(ACombatCharacter& Fighter)
{
	ADuelGameMode* Gm = Mode();
	if (!Gm || Gm->IsOver() || !CanAct(Fighter)) return;
	if (Gm->PlayerLog.Potions <= 0) { LastActionText = TEXT("No potions left"); return; }
	if (Fighter.GetHealthForShowcase() >= Fighter.GetDuelMaxHP() - 0.01f) { LastActionText = TEXT("Health is full"); return; }
	UAnimSequenceBase* Clip = LoadObject<UAnimSequenceBase>(nullptr, TEXT("/Game/DuelPlay/AS_Duel_Drink.AS_Duel_Drink"));
	if (!Clip) return;
	Fighter.ReleaseDefense();
	bGuardHeld = false;
	DrinkMontage = DuelMotion::Play(Fighter, ECombatMotion::Other, Clip, 0.15f, 0.2f);
	if (!DrinkMontage) return;
	bSwallowed = bDrinkSound = false;
	LastActionText = TEXT("Potion");
	if (!Gourd && Fighter.GetMesh())
	{
		// A gourd along the thumb side of the fist: two bulbs, a red cord between them, and the neck toward the mouth.
		USkeletalMeshComponent* Body = Fighter.GetMesh();
		const FReferenceSkeleton& Bones = Body->GetSkeletalMeshAsset()->GetRefSkeleton();
		const auto InHand = [&Bones](const TCHAR* Bone) // reference position of a finger bone in the hand's space
		{
			FTransform At = FTransform::Identity;
			const int32 Hand = Bones.FindBoneIndex(TEXT("hand_l"));
			for (int32 I = Bones.FindBoneIndex(Bone); I != INDEX_NONE && I != Hand; I = Bones.GetParentIndex(I)) At = At * Bones.GetRefBonePose()[I];
			return At.GetLocation();
		};
		const FVector Along = InHand(TEXT("middle_01_l")).GetSafeNormal();
		const FVector Neck = FVector::VectorPlaneProject(InHand(TEXT("index_01_l")) - InHand(TEXT("pinky_01_l")), Along).GetSafeNormal();
		const FVector Palm = -FVector::CrossProduct(Along, Neck);
		Gourd = NewObject<USceneComponent>(&Fighter);
		Gourd->SetupAttachment(Body, TEXT("hand_l"));
		Gourd->RegisterComponent();
		Gourd->SetRelativeLocationAndRotation(Along * 8.5 + Palm * 3.5, FRotationMatrix::MakeFromZX(Neck, Along).Rotator());
		UMaterialInterface* Flat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/DuelPlay/Garden/M_GardenFlat.M_GardenFlat"));
		const auto Part = [&](const TCHAR* Shape, double Z, const FVector& Size, const FLinearColor& Color)
		{
			UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(&Fighter);
			Piece->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Engine/BasicShapes/%s.%s"), Shape, Shape)));
			Piece->SetupAttachment(Gourd);
			Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Piece->SetRelativeLocation(FVector(0, 0, Z));
			Piece->SetRelativeScale3D(Size / 100.0);
			Piece->RegisterComponent();
			if (UMaterialInstanceDynamic* Paint = Flat ? Piece->CreateDynamicMaterialInstance(0, Flat) : nullptr)
			{
				Paint->SetVectorParameterValue(TEXT("Tint"), Color);
				Paint->SetScalarParameterValue(TEXT("Rough"), 0.4f);
			}
		};
		const FLinearColor Skin(0.36f, 0.13f, 0.035f), Cord(0.45f, 0.02f, 0.015f);
		Part(TEXT("Sphere"), -3.5, FVector(10.5, 10.5, 10.5), Skin);
		Part(TEXT("Sphere"), 4.0, FVector(7, 7, 7), Skin);
		Part(TEXT("Cylinder"), 1.4, FVector(5.4, 5.4, 1.2), Cord);
		Part(TEXT("Cylinder"), 8.5, FVector(2.2, 2.2, 5), Skin);
	}
	if (Gourd)
	{
		// First person shows arms of its own (DuelFPArms): the gourd goes into the hand that is seen.
		USceneComponent* Hand = Fighter.GetMesh();
		if (CVarDuelFirstPerson.GetValueOnGameThread() != 0)
			if (USceneComponent* Arms = FindObjectFast<USceneComponent>(&Fighter, TEXT("FPArms"))) Hand = Arms;
		Gourd->AttachToComponent(Hand, FAttachmentTransformRules::KeepRelativeTransform, TEXT("hand_l"));
		Gourd->SetVisibility(true, true);
	}
	UE_LOG(LogTemp, Display, TEXT("DuelMetric potion start hp=%.2f left=%d"), Fighter.GetHealthForShowcase(), Gm->PlayerLog.Potions);
}

void ADuelPlayerController::UpdateDrink(ACombatCharacter& Fighter)
{
	ADuelGameMode* Gm = Mode();
	if (!DrinkMontage || !Gm) return;
	const UAnimInstance* Instance = DuelRules::Anim(Fighter);
	const bool bPlaying = Instance && Instance->Montage_IsPlaying(DrinkMontage) && Fighter.GetHealthForShowcase() > 0.f;
	const float At = bPlaying ? Instance->Montage_GetPosition(DrinkMontage) : 0.f;
	if (!bDrinkSound && At >= DrinkMouth)
	{
		bDrinkSound = true;
		const FVector Head = Fighter.GetMesh()->GetBoneLocation(TEXT("head"));
		if (Gm->Sound) Gm->Sound->Play(TEXT("Drink"), &Head);
	}
	if (!bSwallowed && At >= DrinkSwallow)
	{
		bSwallowed = true;
		--Gm->PlayerLog.Potions;
		static IConsoleVariable* Heal = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.PotionHeal"));
		Gm->PlayerLog.HealLeft = (Heal ? Heal->GetFloat() : 0.4f) * Fighter.GetDuelMaxHP();
		UE_LOG(LogTemp, Display, TEXT("DuelMetric potion drunk hp=%.2f left=%d"), Fighter.GetHealthForShowcase(), Gm->PlayerLog.Potions);
	}
	if (bPlaying) return;
	if (!bSwallowed) UE_LOG(LogTemp, Display, TEXT("DuelMetric potion interrupted left=%d"), Gm->PlayerLog.Potions);
	DrinkMontage = nullptr;
	if (Gourd) Gourd->SetVisibility(false, true);
}

float ADuelPlayerController::DrinkShare() const
{
	const ACombatCharacter* Fighter = Cast<ACombatCharacter>(GetPawn());
	const UAnimInstance* Instance = Fighter && DrinkMontage && !bSwallowed ? Fighter->GetMesh()->GetAnimInstance() : nullptr;
	return Instance && Instance->Montage_IsPlaying(DrinkMontage) ? Instance->Montage_GetPosition(DrinkMontage) / DrinkSwallow : -1.f;
}

int32 ADuelPlayerController::NextSpecial() const
{
	const ADuelGameMode* Duel = GetWorld() ? Cast<ADuelGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
	int32 Skip = 0;
	while (Duel && Skip < 5 && CooldownLeft(GetWorld(), Duel->PlayerLog, 12 + (HeavyIndex + Skip) % 6) > 0.f) ++Skip;
	return 12 + (HeavyIndex + Skip) % 6;
}

void ADuelPlayerController::UpdateFirstPerson(ACombatCharacter& Fighter, bool bFirst, float DeltaSeconds)
{
	// A view layer only: the camera moves, nothing the fight reads (capsule, facing, montages, traces) changes.
	USpringArmComponent* Boom = Fighter.GetCameraBoom();
	UCameraComponent* View = Fighter.GetFollowCamera();
	USkeletalMeshComponent* Mesh = Fighter.GetMesh();
	if (!Boom || !View || !Mesh) return;
	// The neck and head (the neck's children) are hidden: the eye sits at the face and, backing off, behind it.
	static const FName NeckBone(TEXT("neck_01")), HeadBone(TEXT("head"));
	const FName Head = Mesh->GetBoneIndex(NeckBone) != INDEX_NONE ? NeckBone : HeadBone;
	const bool bHasHead = Mesh->GetBoneIndex(Head) != INDEX_NONE;
	if (bFirst != bFirstPersonApplied)
	{
		bFirstPersonApplied = bFirst;
		bEyeSet = false;
		if (bFirst) SavedFov = View->FieldOfView;
		else
		{
			View->SetFieldOfView(SavedFov);
			View->PostProcessSettings.bOverride_MotionBlurAmount = false;
			Boom->TargetOffset = FVector::ZeroVector;
		}
		Boom->bEnableCameraLag = !bFirst;
	}
	// The head would fill the view from inside (and the neck clip through it): hidden while the camera is there in the
	// full-body view (body, arms and sword stay drawn). With the arms (duel.FPArms) the whole body is hidden from the owner
	// only, so the head stays (hiding the bone took it off the shadow too).
	const bool bHideHead = bFirst && !FPArms.IsActive();
	if (bHasHead && bHideHead != bHeadHidden)
	{
		if (bHideHead) Mesh->HideBoneByName(Head, EPhysBodyOp::PBO_None);
		else Mesh->UnHideBoneByName(Head);
	}
	bHeadHidden = bHideHead;
	if (!bFirst) return;
	View->SetFieldOfView(CVarDuelFPFov.GetValueOnGameThread());
	// Seen from the eye every swing of the body is a fast camera move: motion blur smeared the whole view.
	View->PostProcessSettings.bOverride_MotionBlurAmount = true;
	View->PostProcessSettings.MotionBlurAmount = 0.f;
	// The boom only carries the view's rotation (control rotation); the eye is placed by ADuelCameraManager.
	Boom->TargetArmLength = 0.f;
	Boom->SocketOffset = FVector::ZeroVector;
	Boom->TargetOffset = FVector::ZeroVector;
	Boom->bDoCollisionTest = false;
	Boom->bEnableCameraRotationLag = false;
}

void ADuelPlayerController::UpdateFirstPersonArms(const FMinimalViewInfo& View, float DeltaSeconds)
{
	ACombatCharacter* Fighter = Cast<ACombatCharacter>(GetPawn());
	if (!Fighter) return;
	if (bFirstPersonApplied) FPArms.Update(*Fighter, View, DeltaSeconds);
	else FPArms.Disable(*Fighter);
}

bool ADuelPlayerController::FirstPersonEye(float DeltaSeconds, FVector& OutEye)
{
	// Called by ADuelCameraManager while it builds the view (after the root motion and the pose of this frame): set from
	// the controller's tick, the eye was placed before the root motion moved the fighter (30-50 cm behind it in a lunge).
	ACombatCharacter* Fighter = Cast<ACombatCharacter>(GetPawn());
	if (!Fighter || !bFirstPersonApplied) return false;
	UCameraComponent* View = Fighter->GetFollowCamera();
	USkeletalMeshComponent* Mesh = Fighter->GetMesh();
	if (!View || !Mesh) return false;
	static const FName Head(TEXT("head"));
	// The eye: between a steady point above the capsule and the head bone (the clips swing the head up to ~60 cm),
	// eased, kept relative to the capsule so it does not trail when the fighter moves. Its rotation is the control
	// rotation (lock-on / mouse), never the body's or the head's: the body's turns and spins do not turn the view.
	const FVector Actor = Fighter->GetActorLocation();
	const FVector HeadAt = Mesh->GetBoneIndex(Head) != INDEX_NONE ? Mesh->GetSocketLocation(Head) : Actor + FVector(0.f, 0.f, 70.f);
	const FVector Steady(Actor.X, Actor.Y, HeadAt.Z);
	const float Snap = FPArms.GetSnap(); // last frame's (the arms are updated after the eye)
	const float Follow = FPArms.IsActive() ? FMath::Lerp(CVarDuelFPArmsHeadFollow.GetValueOnGameThread(), CVarDuelFPSnapHeadFollow.GetValueOnGameThread(), Snap) : CVarDuelFPHeadFollow.GetValueOnGameThread();
	FVector Eye = FMath::Lerp(Steady, HeadAt, FMath::Clamp(Follow, 0.f, 1.f))
		+ FRotator(0.f, GetControlRotation().Yaw, 0.f).Vector() * CVarDuelFPForward.GetValueOnGameThread()
		+ FVector(0.f, 0.f, CVarDuelFPUp.GetValueOnGameThread());
	// The boss closing in: the eye eases back behind the (hidden) head so its body does not fill the view.
	if (const float Back = CVarDuelFPBackoff.GetValueOnGameThread(); Back > 0.f && FPArms.IsActive())
		if (ADuelGameMode* Gm = Mode(); Gm && Gm->Boss)
		{
			const float Range = FMath::Max(1.f, CVarDuelFPBackoffRange.GetValueOnGameThread());
			const float Gap = FVector::Dist2D(Gm->Boss->GetActorLocation(), Actor);
			Eye -= FRotator(0.f, GetControlRotation().Yaw, 0.f).Vector() * Back * FMath::Lerp(1.f, CVarDuelFPSnapBackoff.GetValueOnGameThread(), Snap) * FMath::SmoothStep(0.f, 1.f, FMath::Clamp((Range - Gap) / (Range - 70.f), 0.f, 1.f));
		}
	const float Smooth = CVarDuelFPSmooth.GetValueOnGameThread();
	const FVector Prev = EyeLocal;
	EyeLocal = bEyeSet && Smooth > 0.f && DeltaSeconds > 0.f ? FMath::VInterpTo(EyeLocal, Eye - Actor, DeltaSeconds, Smooth) : Eye - Actor;
	if (bEyeSet && Snap > 0.f && DeltaSeconds > 0.f)
		EyeLocal = Prev + (EyeLocal - Prev).GetClampedToMaxSize(CVarDuelFPSnapEyeSpeed.GetValueOnGameThread() * DeltaSeconds);
	bEyeSet = true;
	OutEye = Actor + EyeLocal;
	return true;
}

void ADuelPlayerController::UpdateAttackHoming(ACombatCharacter& Fighter, float DeltaSeconds)
{
	ADuelGameMode* Gm = Mode();
	UAnimInstance* Instance = Fighter.GetMesh()->GetAnimInstance();
	UAnimMontage* Attack = Gm ? Gm->PlayerLog.Attack.Get() : nullptr;
	if (!Gm || !Gm->Boss || !Instance || !Attack || Instance->GetCurrentActiveMontage() != Attack || Fighter.bGroggy
		|| CVarDuelPlayerReachAssist.GetValueOnGameThread() == 0) return;
	const FVector Delta = Gm->Boss->GetActorLocation() - Fighter.GetActorLocation();
	const float Distance = Delta.Size2D();
	const FVector Toward = Delta.GetSafeNormal2D();
	if (Toward.IsNearlyZero() || Distance > CVarDuelPlayerAssistRange.GetValueOnGameThread()) return;
	const float Position = Instance->Montage_GetPosition(Attack);
	int32 Ordinal = 0;
	const float Hit = DuelRules::UpcomingHit(Attack, Position, &Ordinal);
	const FAnimMontageInstance* Playing = Instance->GetActiveInstanceForMontage(Attack);
	const int32 InstanceId = Playing ? Playing->GetInstanceID() : -1;
	if (Ordinal != HomingOrdinal || InstanceId != HomingInstance) { HomingOrdinal = Ordinal; HomingInstance = InstanceId; HomingUsed = 0.f; }
	const float Lead = CVarDuelPlayerAssistLead.GetValueOnGameThread();
	if (Hit <= 0.f || Position < Hit - Lead) return;
	const float MontageDelta = DeltaSeconds * Instance->Montage_GetPlayRate(Attack) * Attack->RateScale;
	const float Ease = FMath::SmoothStep(Hit - Lead, Hit - Lead * 0.5f, Position);
	const float Step = FMath::Min3(CVarDuelPlayerAssistSpeed.GetValueOnGameThread() * MontageDelta * Ease,
		(Distance - CVarDuelPlayerReach.GetValueOnGameThread()) * (1.f - FMath::Exp(-12.f * MontageDelta)),
		CVarDuelPlayerAssistMax.GetValueOnGameThread() - HomingUsed);
	if (Step > 0.f) { DuelRules::MoveFighter(Fighter, Toward, Step); HomingUsed += Step; }
	if (Position < Hit)
		Fighter.SetActorRotation(FRotator(0.f, FacingSpring.Assist(Fighter.GetActorRotation().Yaw, Toward.Rotation().Yaw, DeltaSeconds,
			CVarDuelPlayerTurnRate.GetValueOnGameThread() * 0.5f * Ease), 0.f));
}
