#include "Duel/DuelGameMode.h"

#include "Misc/PackageName.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Duel/DuelAnimInstance.h"
#include "Duel/DuelMotion.h"
#include "CombatCharacter.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Duel/DuelBossController.h"
#include "Duel/DuelHUD.h"
#include "Duel/DuelPlayerController.h"
#include "Duel/DuelSound.h"
#include "Components/CapsuleComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "NiagaraParameterCollection.h"
#include "Engine/PostProcessVolume.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "AnimNotifyState_AttackTrace.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

FString MotionLabelOf(const UAnimMontage* Montage);

static TAutoConsoleVariable<int32> CVarDuelBlindAutoRate(TEXT("duel.BlindAutoRate"), 0, TEXT("Tests of the blind comparison: rate every round with this score (1-5) by itself; 0 = the player rates."));
static TAutoConsoleVariable<int32> CVarDuelMetricPostTick(TEXT("duel.MetricPostTick"), 1,
	TEXT("1: the transition / steady body metrics read the bones after every actor has ticked (the animation of the frame is done); 0: in the game mode's own tick, which ran before the fighters' animation and paired each pose with the next frame's time step (a 110 ms screenshot frame read as 10000-20000 m/s^2)."));
static TAutoConsoleVariable<FString> CVarDuelBossStats(TEXT("duel.BossStats"), TEXT("7.5,15,150"), TEXT("Boss health, posture and stamina at spawn (\"HP,posture,stamina\"; the trained tables saw 5,10,100)."));
static TAutoConsoleVariable<int32> CVarDuelPotions(TEXT("duel.Potions"), 5, TEXT("Potions the player has each round (T drinks one). Read when the boss spawns."));
static TAutoConsoleVariable<FString> CVarDuelPlayerStats(TEXT("duel.PlayerStats"), TEXT("4,8,80"), TEXT("Player health, posture and stamina at spawn (\"HP,posture,stamina\")."));
static TAutoConsoleVariable<int32> CVarDuelGarden(TEXT("duel.Garden"), 1, TEXT("1: the duel takes place in a temple yard at sunset (/Game/DuelPlay/Lvl_DuelGarden; Poly Haven materials, CC0); 0: the bare floor. Read when the level starts."));
static TAutoConsoleVariable<float> CVarDuelGardenSun(TEXT("duel.GardenSun"), 6.f, TEXT("Strength of the garden's low sun. Read when the level starts."));
static TAutoConsoleVariable<float> CVarDuelGardenSky(TEXT("duel.GardenSky"), 2.4f, TEXT("Strength of the garden's light from the sky (how bright the shadows are). Read when the level starts."));
static TAutoConsoleVariable<float> CVarDuelGardenExposure(TEXT("duel.GardenExposure"), 0.3f, TEXT("Brightness of the garden's picture in stops (0 = the camera's own). Read when the level starts."));
static TAutoConsoleVariable<float> CVarDuelFxHue(TEXT("duel.FxHue"), 0.575f, TEXT("Hue shift of every slash, spark and flash: 0 = the bundle's blue, 0.5 yellow, 0.575 orange, 0.65 red. Read when the level starts."));
static TAutoConsoleVariable<int32> CVarDuelGod(TEXT("duel.God"), 0, TEXT("1: both fighters keep full health and posture (animation tests)."));
static TAutoConsoleVariable<int32> CVarDuelGodPosture(TEXT("duel.GodPosture"), 1, TEXT("With duel.God: 1 refill posture too; 0 health only (posture breaks and deflects still happen)."));
static TAutoConsoleVariable<float> CVarDuelFixedStep(TEXT("duel.FixedStep"), 0.f,
	TEXT("Inspection: advance the game a fixed 1/x s per frame (e.g. 60), whatever the real frame time; 0 = real time."));
// Transition numbers run on across rounds (the game mode is recreated with the level), so screenshot names stay unique.
static int32 GTransitionCount = 0;
static TAutoConsoleVariable<float> CVarDuelHitStop(TEXT("duel.HitStop"), 0.06f, TEXT("Real seconds the world nearly freezes when a hit lands (0 = off)."));
static TAutoConsoleVariable<int32> CVarDuelScenarioHitStop(TEXT("duel.ScenarioHitStop"), 0, TEXT("1: hit stops also during test scenarios (duel.Scenario; off so their screenshots keep their timing)."));
static TAutoConsoleVariable<int32> CVarDuelVictorySheath(TEXT("duel.VictorySheath"), 1, TEXT("1: the winner sheathes the katana (Unarm_1) a second after the kill."));
static TAutoConsoleVariable<int32> CVarDuelPreload(TEXT("duel.Preload"), 1, TEXT("1: stream all duel animations asynchronously when the level starts (no blocking loads mid-fight)."));
static TAutoConsoleVariable<float> CVarDuelBodyGap(TEXT("duel.BodyGap"), 60.f,
	TEXT("Minimum distance kept between the two bodies (cm, 2D, closest of pelvis / spine_03 / head of each): lunges and hit recoils lean the torso past the capsule, so at duel.MinGap the bodies still went through each other. 0 = off."));
static TAutoConsoleVariable<float> CVarDuelMinGap(TEXT("duel.MinGap"), 115.f, TEXT("Minimum distance kept between the two fighters (cm, capsule centres, 0 = off; was 75, then 100: the leaning bodies still overlapped, closest torso bones 23-37 cm; at 115 / spacing 135: 42 cm)."));
static TAutoConsoleVariable<FString> CVarDuelPostureLossScale(TEXT("duel.PostureLossScale"), TEXT("0.5,1"),
	TEXT("Posture loss multiplier \"boss,player\": every posture loss (hit, guarded blow, parried attack) of that fighter is multiplied by it. Read when the boss spawns."));
#include "Animation/AnimMontage.h"
#include "Animation/AnimInstance.h"

// duel.DumpAttacks: length, blends, rate and hit windows of every /Game/DuelPlay attack montage (Python cannot read notifies).
static FAutoConsoleCommand CmdDuelDumpAttacks(TEXT("duel.DumpAttacks"), TEXT("Log timing of the DuelPlay attack montages."),
	FConsoleCommandDelegate::CreateLambda([]
	{
		static const TCHAR* Names[] = {TEXT("Attack01_1_ALL"), TEXT("Attack02_1_ALL"), TEXT("Attack03_1_ALL"), TEXT("Attack04"), TEXT("Attack05"),
			TEXT("Attack06"), TEXT("Attack07"), TEXT("SPAttack01"), TEXT("SPAttack02"), TEXT("SPAttack03"), TEXT("SPAttack04"), TEXT("SPAttack05"),
			TEXT("SPAttack06"), TEXT("Dodge_Attack_B"), TEXT("Dodge_Attack_F"), TEXT("Attack01_4_ALL"), TEXT("Attack02_6_ALL"), TEXT("Attack03_5_ALL")};
		for (const TCHAR* Name : Names)
		{
			const UAnimMontage* Montage = LoadObject<UAnimMontage>(nullptr, *FString::Printf(TEXT("/Game/DuelPlay/AM_Boss_%s"), Name));
			if (!Montage) continue;
			FString Hits;
			for (const FAnimNotifyEvent& Event : Montage->Notifies)
				if (Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass))
					Hits += FString::Printf(TEXT(" %.2f-%.2f"), Event.GetTriggerTime(), Event.GetTriggerTime() + Event.GetDuration());
			UE_LOG(LogTemp, Display, TEXT("DuelAttack %s len=%.2f rate=%.2f in=%.2f out=%.2f trig=%.2f hits:%s"), Name, Montage->GetPlayLength(),
				Montage->RateScale, Montage->BlendIn.GetBlendTime(), Montage->BlendOut.GetBlendTime(), Montage->BlendOutTriggerTime, *Hits);
		}
	}));

namespace
{
// Fighters start 260 cm apart on the X axis of the arena, facing each other.
const FVector PlayerSpot(130.0, 0.0, 100.0);
const FVector BossSpot(-130.0, 0.0, 100.0);
}

ADuelGameMode::ADuelGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	static ConstructorHelpers::FClassFinder<APawn> Fighter(TEXT("/Game/Variant_Combat/Blueprints/BP_CombatCharacter"));
	if (Fighter.Succeeded()) DefaultPawnClass = Fighter.Class;
	PlayerControllerClass = ADuelPlayerController::StaticClass();
	HUDClass = ADuelHUD::StaticClass();
	Sound = CreateDefaultSubobject<UDuelSound>(TEXT("DuelSound"));
}

void ADuelGameMode::StartPlay()
{
	Super::StartPlay();
	ClashTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &ADuelGameMode::UpdateClash);
	int32 Port = 0;
	bHarness = FParse::Value(FCommandLine::Get(), TEXT("BossLockstepPort="), Port) || FParse::Param(FCommandLine::Get(), TEXT("RuleBoss"));
	if (bHarness) return;
	Sound->Prepare();
	// Stream every animation the fight uses in the background now (during the fade-in), so attacks, dodges and
	// locomotion never block the game thread with a synchronous load the first time they play.
	if (CVarDuelPreload.GetValueOnGameThread() != 0)
	{
		PreloadStart = FPlatformTime::Seconds();
		const TArray<FSoftObjectPath> Paths = DuelRules::PreloadPaths();
		PreloadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, FStreamableDelegate::CreateWeakLambda(this, [this, Count = Paths.Num()]
		{
			int32 Loaded = 0;
			if (PreloadHandle) { TArray<UObject*> Assets; PreloadHandle->GetLoadedAssets(Assets); Loaded = Assets.Num(); }
			UE_LOG(LogTemp, Display, TEXT("DuelMetric preload assets=%d/%d sec=%.2f"), Loaded, Count, FPlatformTime::Seconds() - PreloadStart);
		}), FStreamableManager::AsyncLoadHighPriority, true);
	}
	SpawnScenery();
	// One hue turns every slash, spark and flash of the bundle (its shared colour collection); the asset itself is not changed.
	if (UNiagaraParameterCollection* Colors = LoadObject<UNiagaraParameterCollection>(nullptr, TEXT("/Game/GhostSamurai_Bundle/VFX/NPC/NPC_GlobalColor.NPC_GlobalColor")))
		if (UNiagaraParameterCollectionInstance* Set = UNiagaraFunctionLibrary::GetNiagaraParameterCollection(this, Colors))
			Set->SetFloatParameter(TEXT("GlobalHue"), CVarDuelFxHue.GetValueOnGameThread());
	// The template's floating life bars and the motion blur only get in the way of this duel (the HUD has its own bars).
	GetWorld()->Exec(GetWorld(), TEXT("r.MotionBlurQuality 0"));
}

AActor* ADuelGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	FActorSpawnParameters Parameters;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	return GetWorld()->SpawnActor<APlayerStart>(PlayerSpot, FRotator(0.0, 180.0, 0.0), Parameters);
}

ACombatCharacter* ADuelGameMode::PlayerCharacter() const
{
	return Cast<ACombatCharacter>(UGameplayStatics::GetPlayerPawn(this, 0));
}

void ADuelGameMode::SpawnScenery()
{
	UWorld* World = GetWorld();
	FActorSpawnParameters Parameters;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	bool bHasSun = false;
	for (TActorIterator<ADirectionalLight> It(World); It; ++It) { bHasSun = true; break; }
	if (ADirectionalLight* Sun = bHasSun ? nullptr : World->SpawnActor<ADirectionalLight>(FVector(0, 0, 500), FRotator(-48.0, 35.0, 0.0), Parameters))
	{
		UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(Sun->GetLightComponent());
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensity(8.f);
		Light->SetAtmosphereSunLight(true);
	}
	if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 600), FRotator::ZeroRotator, Parameters))
	{
		USkyLightComponent* Light = Sky->GetLightComponent();
		Light->SetMobility(EComponentMobility::Movable);
		Light->bRealTimeCapture = true;
		Light->SetIntensity(1.f);
		Light->RecaptureSky();
	}
	if (SpawnGarden()) return;
	World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator, Parameters);
	World->SpawnActor<AExponentialHeightFog>(FVector(0, 0, 0), FRotator::ZeroRotator, Parameters);
}

bool ADuelGameMode::SpawnGarden()
{
	// Looks only: /Game/DuelPlay/Lvl_DuelGarden (Tools/import_duel_garden.py) around the same floor; only its unseen edge, which
	// keeps the fighters on the floor, collides. The sun takes the place of the sky picture's own.
	const FString Level = TEXT("/Game/DuelPlay/Lvl_DuelGarden");
	if (CVarDuelGarden.GetValueOnGameThread() == 0 || !FPackageName::DoesPackageExist(Level)) return false;
	UWorld* World = GetWorld();
	bool bLoaded = false;
	ULevelStreamingDynamic* Garden = ULevelStreamingDynamic::LoadLevelInstance(World, Level, FVector::ZeroVector, FRotator::ZeroRotator, bLoaded);
	if (!bLoaded || !Garden) return false;
	Garden->bShouldBlockOnLoad = true;
	World->FlushLevelStreaming();
	for (TActorIterator<ADirectionalLight> It(World); It; ++It)
	{
		UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(It->GetLightComponent());
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetWorldRotation(FRotator(-17.0, -70.0, 0.0));
		Light->SetIntensity(CVarDuelGardenSun.GetValueOnGameThread());
		Light->SetLightColor(FLinearColor(1.f, 0.78f, 0.58f));
		Light->SetAtmosphereSunLight(false);
	}
	FActorSpawnParameters Parameters;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	for (TActorIterator<ASkyLight> It(World); It; ++It) It->GetLightComponent()->SetIntensity(CVarDuelGardenSky.GetValueOnGameThread());
	if (AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(FVector(0, 0, -200), FRotator::ZeroRotator, Parameters))
	{
		UExponentialHeightFogComponent* Haze = Fog->GetComponent();
		Haze->SetFogDensity(0.012f);
		Haze->SetFogHeightFalloff(0.06f);
		Haze->SetStartDistance(2500.f);
		Haze->SetFogMaxOpacity(0.85f);
		Haze->SetFogInscatteringColor(FLinearColor(0.42f, 0.36f, 0.42f));
		Haze->SetFogCutoffDistance(90000.f); // the sky picture stays clear
	}
	if (APostProcessVolume* Mood = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator, Parameters))
	{
		Mood->bUnbound = true;
		FPostProcessSettings& Look = Mood->Settings;
		Look.bOverride_AutoExposureBias = true;
		Look.AutoExposureBias = CVarDuelGardenExposure.GetValueOnGameThread(); // the camera's own exposure turns dusk into noon
		Look.bOverride_VignetteIntensity = true;
		Look.VignetteIntensity = 0.5f;
	}
	return true;
}

void ADuelGameMode::SpawnBoss()
{
	UClass* Fighter = LoadClass<ACombatCharacter>(nullptr, TEXT("/Game/Variant_Combat/Blueprints/BP_CombatCharacter.BP_CombatCharacter_C"));
	if (!Fighter) return;
	FActorSpawnParameters Parameters;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Boss = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, BossSpot, FRotator::ZeroRotator, Parameters);
	if (!Boss) return;
	DuelRules::Prepare(*Boss, true);
	Boss->bUseControllerRotationYaw = false;
	BossBrain = GetWorld()->SpawnActor<ADuelBossController>(Parameters);
	if (BossBrain) BossBrain->Possess(Boss);
	Sound->Play(TEXT("Round_Start"));
	RoundStartAt = GetWorld()->GetTimeSeconds();
	if (ACombatCharacter* Player = PlayerCharacter()) DuelRules::Prepare(*Player);
	// Per-side health, posture and stamina (duel.BossStats / duel.PlayerStats: "HP,posture,stamina").
	const auto Apply = [](ACombatCharacter* Fighter, DuelRules::FFighterLog& Log, const FString& Stats)
	{
		TArray<FString> Parts;
		Stats.ParseIntoArray(Parts, TEXT(","));
		const auto Value = [&Parts](int32 I, float Default) { return Parts.IsValidIndex(I) ? FMath::Max(0.5f, FCString::Atof(*Parts[I])) : Default; };
		if (Fighter)
		{
			Fighter->SetDuelHP(Value(0, 5.f));
			Fighter->MaxPosture = Value(1, 10.f);
			Fighter->Posture = Fighter->MaxPosture;
		}
		Log.StaminaMax = Log.Stamina = Value(2, 100.f);
	};
	Apply(Boss, BossLog, CVarDuelBossStats.GetValueOnGameThread());
	Apply(PlayerCharacter(), PlayerLog, CVarDuelPlayerStats.GetValueOnGameThread());
	PlayerLog.Potions = FMath::Max(0, CVarDuelPotions.GetValueOnGameThread());
	TArray<FString> Scales;
	CVarDuelPostureLossScale.GetValueOnGameThread().ParseIntoArray(Scales, TEXT(","));
	if (Boss) Boss->PostureLossScale = Scales.IsValidIndex(0) ? FMath::Max(0.f, FCString::Atof(*Scales[0])) : 1.f;
	if (ACombatCharacter* P = PlayerCharacter()) P->PostureLossScale = Scales.IsValidIndex(1) ? FMath::Max(0.f, FCString::Atof(*Scales[1])) : 1.f;
	UE_LOG(LogTemp, Display, TEXT("DuelMetric stats boss=%s player=%s"), *CVarDuelBossStats.GetValueOnGameThread(), *CVarDuelPlayerStats.GetValueOnGameThread());
}

void ADuelGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bHarness) return;
	{
		// Frame hitches: a real frame over 50 ms (synchronous asset loads mid-fight show up here).
		const double Now = FPlatformTime::Seconds();
		if (LastFrameReal > 0.0 && Now - LastFrameReal > 0.05 && Boss && !bOver)
		{
			++Hitches;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric hitch ms=%.0f"), (Now - LastFrameReal) * 1000.0);
		}
		LastFrameReal = Now;
	}
	ACombatCharacter* Player = PlayerCharacter();
	for (ACombatCharacter* Fighter : {Player, Boss.Get()})
		if (Fighter)
			if (UWidgetComponent* Bar = Fighter->FindComponentByClass<UWidgetComponent>()) Bar->SetVisibility(false);
	if (!Boss)
	{
		// The fight starts once the animations are in memory (a cold editor takes ~6 s); until then the screen stays black.
		const bool bLoading = PreloadHandle && !PreloadHandle->HasLoadCompleted() && FPlatformTime::Seconds() - PreloadStart < 20.0;
		APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
		if (bLoading)
		{
			if (Camera) Camera->SetManualCameraFade(1.f, FLinearColor::Black, false);
			bHeldBlack = true;
			return;
		}
		// Warm the Niagara systems once, far below the arena: the first activation of each compiles it (50-150 ms per
		// system in the editor), which used to stall the first hits of a match. Behind the black screen when it costs.
		if (PreloadHandle && !bEffectsWarmed)
		{
			bEffectsWarmed = true;
			const double WarmStart = FPlatformTime::Seconds();
			TArray<UObject*> Assets;
			PreloadHandle->GetLoadedAssets(Assets);
			int32 Warmed = 0;
			for (UObject* Asset : Assets)
				if (UNiagaraSystem* Effect = Cast<UNiagaraSystem>(Asset))
				{
					WarmingEffects.Add(Effect);
					if (UNiagaraComponent* Spawned = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, Effect, FVector(0.0, 0.0, -50000.0)))
					{
						Spawned->DeactivateImmediate();
						Spawned->DestroyComponent();
						++Warmed;
					}
				}
			UE_LOG(LogTemp, Display, TEXT("DuelMetric warmfx systems=%d sec=%.2f"), Warmed, FPlatformTime::Seconds() - WarmStart);
			return;
		}
		// The compiles finish asynchronously: keep the screen black until every system can run (at most 20 s).
		WarmingEffects.RemoveAll([](const TWeakObjectPtr<UNiagaraSystem>& Effect) { return !Effect.IsValid() || Effect->IsReadyToRun(); });
		if (!WarmingEffects.IsEmpty() && FPlatformTime::Seconds() - PreloadStart < 20.0)
		{
			if (Camera) Camera->SetManualCameraFade(1.f, FLinearColor::Black, false);
			bHeldBlack = true;
			return;
		}
		WarmingEffects.Reset();
		if (bHeldBlack && Camera) Camera->StartCameraFade(1.f, 0.f, 0.6f, FLinearColor::Black, false, false);
		bHeldBlack = false;
		LastFrameReal = 0.0;
		if (Player) SpawnBoss();
		return;
	}
	// Inspection: a fixed game step, so the screenshots of duel.SnapTransitions (slow frames) do not change what they show.
	if (const float Fixed = CVarDuelFixedStep.GetValueOnGameThread(); Fixed > 0.f) { FApp::SetUseFixedTimeStep(true); FApp::SetFixedDeltaTime(1.0 / Fixed); bFixedStepSet = true; }
	else if (bFixedStepSet) { FApp::SetUseFixedTimeStep(false); bFixedStepSet = false; }
	UpdateHitStop(Player);
	UpdateDeflect(DeltaSeconds);
	if (bOver)
	{
		// Fade to black over the last 0.6 s before the level reloads (the controller fades back in on possess).
		const double Since = GetWorld()->GetTimeSeconds() - OverAt;
		// The round's last sound falls with the body: some falls are over at once, others have the head down 1.2 s after the blow.
		const ACombatCharacter* Loser = Player && Player->GetHealthForShowcase() > 0.f ? Boss.Get() : Player;
		const double Low = Loser ? Loser->GetMesh()->GetBoneLocation(TEXT("head")).Z - Loser->GetActorLocation().Z + Loser->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 0.0;
		const bool bDown = Low < 45.0 && LoserLow - Low < 150.0 * DeltaSeconds;
		LoserLow = Low;
		if (!bEndSound && ((bDown && Since > 0.6) || Since > 1.5))
		{
			bEndSound = true;
			Sound->Play(Player && Player->GetHealthForShowcase() > 0.f ? TEXT("Round_Win") : TEXT("Round_Lose"));
		}
		// Blind comparison: the level waits on the rating (the prompt comes after the banner), then fades and reloads.
		if (AwaitingRating())
		{
			if (const int32 Auto = CVarDuelBlindAutoRate.GetValueOnGameThread(); Auto >= 1 && Auto <= 5 && Since > 2.5) Rate(Auto);
			else if (Since > 3.0) { OverAt = GetWorld()->GetTimeSeconds() - 3.0; return; }
		}
		if (Since > 3.4 && !bFadingOut)
		{
			bFadingOut = true;
			if (APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0))
				Camera->StartCameraFade(0.f, 1.f, 0.55f, FLinearColor::Black, false, true);
		}
		// 1.2 s after the kill the winner sheathes the katana (a combo still running is blended out: the opponent is down) and holds the end pose.
		if (!bSheathed && Since > 1.2 && Since < 2.6 && CVarDuelVictorySheath.GetValueOnGameThread() != 0)
		{
			ACombatCharacter* Winner = Player && Player->GetHealthForShowcase() > 0.f ? Player : Boss->GetHealthForShowcase() > 0.f ? Boss.Get() : nullptr;
			UAnimInstance* Instance = Winner ? Winner->GetMesh()->GetAnimInstance() : nullptr;
			if (Instance && !Winner->bGroggy)
			{
				bSheathed = true;
				if (UAnimMontage* Loco = Winner->LocomotionMontage.Get()) DuelMotion::Stop(*Winner, Loco, 0.3f);
				Winner->ReleaseDefense();
				static const TCHAR* Path = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Common/EquipAndUnarm/GhostSamurai_APose_Unarm_1_Root.GhostSamurai_APose_Unarm_1_Root");
				UAnimSequenceBase* Clip = LoadObject<UAnimSequenceBase>(nullptr, Path);
				if (UAnimMontage* Sheath = Clip ? DuelMotion::Play(*Winner, ECombatMotion::Other, Clip, 0.3f, 0.f) : nullptr)
				{
					if (FAnimMontageInstance* Playing = Instance->GetActiveInstanceForMontage(Sheath)) Playing->bEnableAutoBlendOut = false;
					SheathSoundAt = GetWorld()->GetTimeSeconds() + 0.97; // the file clicks 0.5 s in; the blade is home 1.5 s into the clip
					UE_LOG(LogTemp, Display, TEXT("DuelVictory sheath %s"), *Winner->GetName());
				}
			}
		}
		if (SheathSoundAt > 0.0 && GetWorld()->GetTimeSeconds() >= SheathSoundAt)
		{
			SheathSoundAt = 0.0;
			if (const ACombatCharacter* Winner = Player && Player->GetHealthForShowcase() > 0.f ? Player : Boss.Get())
			{
				const FVector At = Winner->GetMesh()->GetBoneLocation(TEXT("hand_r"));
				Sound->Play(TEXT("Sheath"), &At);
			}
		}
		if (Since > 4.0) Restart();
		return;
	}
	if (!Player) return;
	if (CVarDuelGod.GetValueOnGameThread() != 0)
		for (ACombatCharacter* Fighter : {Player, Boss.Get()})
		{
			if (Fighter->GetHealthForShowcase() < Fighter->GetDuelMaxHP()) Fighter->SetDuelHP(Fighter->GetDuelMaxHP());
			if (!Fighter->bGroggy && CVarDuelGodPosture.GetValueOnGameThread() != 0) Fighter->Posture = Fighter->MaxPosture;
		}
	// Stamina: regeneration, and the guard break of a block that emptied it (applied here, after the guard contact is done).
	for (int32 Who = 0; Who < 2; ++Who)
	{
		ACombatCharacter* Fighter = Who ? Boss.Get() : Player;
		DuelRules::FFighterLog& Log = Who ? BossLog : PlayerLog;
		UAnimInstance* Instance = DuelRules::Anim(*Fighter);
		const bool bAttacking = Instance && Log.Attack.IsValid() && Instance->Montage_IsPlaying(Log.Attack.Get());
		if (bAttacking && DuelRules::StaminaOn(Who == 1)) DuelRules::ChargeHitStamina(GetWorld(), Log, Instance->Montage_GetPosition(Log.Attack.Get()));
		DuelRules::RegenStamina(GetWorld(), Log, DeltaSeconds, Fighter->IsDefending(), bAttacking);
		DuelRules::RegenPosture(*Fighter, Log, DeltaSeconds);
		DuelRules::RegenPotion(*Fighter, Log, DeltaSeconds);
		if (Log.bStaminaBreak)
		{
			Log.bStaminaBreak = false;
			if (!Fighter->bGroggy && Fighter->GetHealthForShowcase() > 0.f)
			{
				UE_LOG(LogTemp, Display, TEXT("DuelMetric staminabreak who=%s"), Who ? TEXT("boss") : TEXT("player"));
				Fighter->ExtraPostureLoss(Fighter->Posture + 1.f);
			}
		}
	}
	// Keep both fighters on the training arena (root-motion attacks, dodges and retreats can carry them off the floor).
	for (ACombatCharacter* Fighter : {Player, Boss.Get()})
	{
		FVector Location = Fighter->GetActorLocation();
		const FVector Clamped(FMath::Clamp(Location.X, -1050., 1050.), FMath::Clamp(Location.Y, -850., 850.), Location.Z);
		if (!Clamped.Equals(Location, 0.1)) Fighter->SetActorLocation(Clamped);
	}
	// The fighters' capsules do not block each other (as in training); keep them from walking through each other.
	{
		const float MinGap = CVarDuelMinGap.GetValueOnGameThread();
		FVector Delta = Player->GetActorLocation() - Boss->GetActorLocation();
		Delta.Z = 0.0;
		const float Gap = Delta.Size();
		if (MinGap > 0.f && Gap < MinGap)
		{
			const FVector Push = (Gap > 1.f ? Delta / Gap : FVector(1, 0, 0)) * (MinGap - Gap) * 0.5f;
			Player->SetActorLocation(Player->GetActorLocation() + Push, true);
			Boss->SetActorLocation(Boss->GetActorLocation() - Push, true);
		}
		// The bodies, not only the capsules: the closest pair of torso bones of the two fighters (posed last frame).
		const float BodyGap = CVarDuelBodyGap.GetValueOnGameThread();
		if (BodyGap > 0.f && Player->GetHealthForShowcase() > 0.f && Boss->GetHealthForShowcase() > 0.f && Player->GetMesh() && Boss->GetMesh())
		{
			static const FName Bones[3] = {TEXT("pelvis"), TEXT("spine_03"), TEXT("head")};
			float Closest = FLT_MAX;
			int32 PairA = 0, PairB = 0;
			for (int32 A = 0; A < 3; ++A)
				for (int32 B = 0; B < 3; ++B)
					if (const float D = float(FVector::Dist2D(Player->GetMesh()->GetBoneLocation(Bones[A]), Boss->GetMesh()->GetBoneLocation(Bones[B]))); D < Closest)
					{ Closest = D; PairA = A; PairB = B; }
			BodyMin = FMath::Min(BodyMin, Closest);
			const double BodyNow = GetWorld()->GetTimeSeconds();
			if (Closest < 45.f && BodyNow - BodyCloseLogged > 0.5)
			{
				BodyCloseLogged = BodyNow;
				const auto Motion = [](ACombatCharacter& F)
				{
					const UAnimInstance* I = F.GetMesh()->GetAnimInstance();
					const UAnimMontage* M = I ? I->GetCurrentActiveMontage() : nullptr;
					return FString::Printf(TEXT("%s:%s"), DuelMotion::Name(DuelMotion::Current(F)), *MotionLabelOf(M));
				};
				UE_LOG(LogTemp, Display, TEXT("DuelMetric bodyclose gap=%.0f capsules=%.0f player=%s/%s boss=%s/%s"), Closest,
					FVector::Dist2D(Player->GetActorLocation(), Boss->GetActorLocation()), *Bones[PairA].ToString(), *Motion(*Player), *Bones[PairB].ToString(), *Motion(*Boss.Get()));
			}
			FVector Apart = Player->GetActorLocation() - Boss->GetActorLocation();
			Apart.Z = 0.0;
			if (Closest < BodyGap && Apart.Normalize())
			{
				++BodyPushes;
				// Eased: a third of the shortfall per frame (each side half of it), so a deep lean slides apart instead of jumping.
				const FVector Push = Apart * FMath::Min(BodyGap - Closest, 30.f) * (1.f / 3.f) * 0.5f;
				Player->SetActorLocation(Player->GetActorLocation() + Push, true);
				Boss->SetActorLocation(Boss->GetActorLocation() - Push, true);
			}
		}
	}
	TrackWindows(*Boss, *Player, BossLog, BossWindow, 0);
	TrackWindows(*Player, *Boss, PlayerLog, PlayerWindow, 1);
	TrackTurn(*Boss, BossTurn, DeltaSeconds);
	TrackTurn(*Player, PlayerTurn, DeltaSeconds);
	DuelMotion::Tick(*Boss, DeltaSeconds);
	DuelMotion::Tick(*Player, DeltaSeconds);
	if (CVarDuelMetricPostTick.GetValueOnGameThread() == 0)
	{
		TrackSmooth(*Boss, BossTurn, DeltaSeconds);
		TrackSmooth(*Player, PlayerTurn, DeltaSeconds);
	}
	if (GetWorld()->GetTimeSeconds() >= NextSummary)
	{
		if (NextSummary > 0.0) LogSummary();
		NextSummary = GetWorld()->GetTimeSeconds() + 15.0;
	}
	const bool bBossDown = Boss->GetHealthForShowcase() <= 0.f;
	const bool bPlayerDown = Player->GetHealthForShowcase() <= 0.f;
	if (bBossDown || bPlayerDown)
	{
		bOver = true;
		OverAt = GetWorld()->GetTimeSeconds();
		FDuelBrainStats& Brain = ADuelBossController::CurrentBrainStats();
		++Brain.Rounds;
		Brain.BossWins += bPlayerDown && !bBossDown;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric brainstats brain=%s rounds=%d bosswins=%d bossblows=%d bosshits=%d bosswhiffs=%d bossstopped=%d playerblows=%d playerhits=%d playerstopped=%d"),
			*ADuelBossController::CurrentModel(), Brain.Rounds, Brain.BossWins, Brain.BossBlows, Brain.BossHits, Brain.BossWhiffs, Brain.BossStopped, Brain.PlayerBlows, Brain.PlayerHits, Brain.PlayerStopped);
		Banner = bBossDown && !bPlayerDown ? TEXT("VICTORY") : bPlayerDown && !bBossDown ? TEXT("YOU DIED") : TEXT("DRAW");
		UE_LOG(LogTemp, Display, TEXT("DuelResult %s boss=%.2f player=%.2f"), *Banner, Boss->GetHealthForShowcase(), Player->GetHealthForShowcase());
	}
}

static TAutoConsoleVariable<float> CVarDuelHitWaitMax(TEXT("duel.HitWaitMax"), 0.15f,
	TEXT("Most game seconds a landed blow's sound and hit stop wait for its blade to get to the body (the rules take the hit earlier). 0 = at once."));

void ADuelGameMode::UpdateHitStop(ACombatCharacter* Player)
{
	// A landed hit (health drop on either fighter) slows the whole world to 8% for a few hundredths of a real second, so
	// blows read as impacts. Both fighters freeze together, so their relative timing is unchanged. Off during test scenarios.
	AWorldSettings* Settings = GetWorld()->GetWorldSettings();
	const double RealNow = GetWorld()->GetRealTimeSeconds();
	if (!Settings || !Player) return;
	const float Hp[2] = {Boss->GetHealthForShowcase(), Player->GetHealthForShowcase()};
	for (int32 Who = 0; Who < 2; ++Who)
	{
		if (LastHp[Who] >= 0.f && Hp[Who] < LastHp[Who] - 1e-3f)
		{
			if (BlowSize[Who] > 0.f) BlowLands(Who); // the one before is still on its way: now instead of never
			BlowSize[Who] = Hp[Who] <= 0.f ? 100.f : LastHp[Who] - Hp[Who];
			BlowLeft[Who] = CVarDuelHitWaitMax.GetValueOnGameThread();
			BlowLast[Who] = 1e6f;
			if (BlowLeft[Who] <= 0.f) BlowLands(Who);
		}
		LastHp[Who] = Hp[Who];
	}
	if (bHitStopping && RealNow >= HitStopUntil)
	{
		Settings->SetTimeDilation(SavedDilation);
		bHitStopping = false;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric hitstop real=%.3f"), RealNow - HitStopStart);
	}
}

void ADuelGameMode::TriggerHitStop(float Seconds)
{
	AWorldSettings* Settings = GetWorld()->GetWorldSettings();
	static IConsoleVariable* ScenarioVar = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.Scenario"));
	if (!Settings || Seconds <= 0.f || (ScenarioVar && ScenarioVar->GetInt() != 0 && CVarDuelScenarioHitStop.GetValueOnGameThread() == 0)) return;
	const double RealNow = GetWorld()->GetRealTimeSeconds();
	if (!bHitStopping)
	{
		SavedDilation = Settings->TimeDilation;
		Settings->SetTimeDilation(SavedDilation * 0.08f);
		bHitStopping = true;
		HitStopStart = RealNow;
	}
	HitStopUntil = FMath::Max(HitStopUntil, RealNow + Seconds);
}

static TAutoConsoleVariable<float> CVarDuelDeflectSlowmo(TEXT("duel.DeflectSlowmo"), 0.25f,
	TEXT("World speed while a deflect plays (the sword knocked away, the sidestep); 0 or 1 = off (the parry hit stop instead)."));
static TAutoConsoleVariable<float> CVarDuelDeflectSlowHold(TEXT("duel.DeflectSlowHold"), 0.7f, TEXT("Real seconds the deflect slow motion holds before easing back."));
static TAutoConsoleVariable<float> CVarDuelDeflectLeadSpeed(TEXT("duel.DeflectLeadSpeed"), 0.6f,
	TEXT("World speed of a deflect until its blades meet (then duel.DeflectSlowmo): at the slow motion's own speed the clash came half a second after the parry."));
static TAutoConsoleVariable<float> CVarDuelDeflectSlowRamp(TEXT("duel.DeflectSlowRamp"), 0.6f, TEXT("Real seconds the deflect slow motion eases back to full speed."));
static TAutoConsoleVariable<int32> CVarDuelDeflectAlign(TEXT("duel.DeflectAlign"), 1,
	TEXT("1: at a deflect both fighters ease (each half way, over duel.DeflectAlignTime game seconds) into the bundle pair's spacing, so the clash and the sidestep line up."));
static TAutoConsoleVariable<float> CVarDuelDeflectAlignTime(TEXT("duel.DeflectAlignTime"), 0.12f, TEXT("Game seconds of the deflect alignment."));

bool ADuelGameMode::StartDeflect(ACombatCharacter& Defender, ACombatCharacter& Attacker)
{
	AWorldSettings* Settings = GetWorld()->GetWorldSettings();
	static IConsoleVariable* ScenarioVar = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.Scenario"));
	const bool bScenario = ScenarioVar && ScenarioVar->GetInt() != 0;
	// Where the defender stands from the attacker, and which way it faces, when the pair starts (DeflectLead before the blade
	// contact at frame 10.5 / 7): both clips played together from CombatShowcase's placement (220 / 100 cm ahead, 40 / 85 cm
	// right, facing back) and moved by their own root motion, measured from the clips. At the contact itself the spacing
	// is 120 / 46 ahead, 3 / 96 right, facing 169 / 180.
	const int32 Side = Defender.LastDeflectSide;
	DeflectShift[0] = DeflectShift[1] = FVector::ZeroVector;
	DeflectAlignLeft = 0.f;
	DeflectTurn = 0.f;
	if (CVarDuelDeflectAlign.GetValueOnGameThread() != 0 && (Side == 0 || Side == 1))
	{
		static const float Ahead[2] = {164.4f, 92.2f}, Lateral[2] = {26.2f, 86.7f}, Facing[2] = {180.f, 180.f};
		DeflectTurn = FRotator::NormalizeAxis(Attacker.GetActorRotation().Yaw + Facing[Side] - Defender.GetActorRotation().Yaw);
		const FVector Want = Attacker.GetActorLocation() + Attacker.GetActorForwardVector() * Ahead[Side] + Attacker.GetActorRightVector() * Lateral[Side];
		FVector Shift = Want - Defender.GetActorLocation();
		Shift.Z = 0.f;
		if (Shift.Size2D() < 160.f)
		{
			DeflectShift[0] = Shift * 0.5f;
			DeflectShift[1] = -Shift * 0.5f;
			DeflectAlignLeft = FMath::Max(0.01f, CVarDuelDeflectAlignTime.GetValueOnGameThread());
			DeflectFighters[0] = &Defender;
			DeflectFighters[1] = &Attacker;
		}
		else DeflectTurn = 0.f;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric deflectalign side=%d shift=%.0f turn=%.0f"), Side, Shift.Size2D(), DeflectTurn);
	}
	const float Dilation = CVarDuelDeflectSlowmo.GetValueOnGameThread();
	if (!Settings || bScenario || Dilation <= 0.f || Dilation >= 1.f) return false;
	SlowSaved = bHitStopping ? SavedDilation : (bSlowing ? SlowSaved : Settings->TimeDilation);
	SlowDilation = Dilation;
	SlowStart = GetWorld()->GetRealTimeSeconds();
	bSlowing = true;
	Settings->SetTimeDilation(SlowSaved * FMath::Clamp(CVarDuelDeflectLeadSpeed.GetValueOnGameThread(), Dilation, 1.f));
	DeflectFighters[0] = &Defender;
	DeflectFighters[1] = &Attacker;
	if (ACombatCharacter* Player = PlayerCharacter(); Player && Boss)
		DeflectYaw = (Boss->GetActorLocation() - Player->GetActorLocation()).GetSafeNormal2D().Rotation().Yaw;
	// Inspection: the whole deflect shot, every 4 frames (it takes priority over transition bursts).
	static IConsoleVariable* SnapVar = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.SnapTransitions"));
	if (SnapVar && SnapVar->GetInt() > 0)
		if (ADuelPlayerController* Pc = Cast<ADuelPlayerController>(GetWorld()->GetFirstPlayerController()))
			Pc->SnapBurst(FString::Printf(TEXT("deflect%04d"), ++GTransitionCount), 26, 4, true);
	return true;
}

void ADuelGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
	// The fixed step is engine-wide: never leave the editor running on it after Play stops.
	if (bFixedStepSet) { FApp::SetUseFixedTimeStep(false); bFixedStepSet = false; }
	FWorldDelegates::OnWorldPostActorTick.Remove(ClashTickHandle);
	Super::EndPlay(Reason);
}

float ADuelGameMode::DeflectCamWeight() const
{
	if (!bSlowing) return 0.f;
	const float T = float(GetWorld()->GetRealTimeSeconds() - SlowStart);
	const float Hold = CVarDuelDeflectSlowHold.GetValueOnGameThread(), Ramp = FMath::Max(0.01f, CVarDuelDeflectSlowRamp.GetValueOnGameThread());
	constexpr float In = 0.25f;
	if (T < In) return FMath::SmoothStep(0.f, 1.f, T / In);
	if (T < Hold) return 1.f;
	return 1.f - FMath::SmoothStep(0.f, 1.f, (T - Hold) / Ramp);
}

FVector ADuelGameMode::DeflectFocus() const
{
	const ACombatCharacter* A = DeflectFighters[0].Get();
	const ACombatCharacter* B = DeflectFighters[1].Get();
	if (!A || !B) return PlayerCharacter() ? PlayerCharacter()->GetActorLocation() : FVector::ZeroVector;
	return (A->GetActorLocation() + B->GetActorLocation()) * 0.5 + FVector(0.0, 0.0, 30.0);
}

void ADuelGameMode::UpdateDeflect(float DeltaSeconds)
{
	if (DeflectAlignLeft > 0.f)
	{
		const float Fraction = FMath::Clamp(DeltaSeconds / DeflectAlignLeft, 0.f, 1.f);
		for (int32 Who = 0; Who < 2; ++Who)
		{
			ACombatCharacter* Fighter = DeflectFighters[Who].Get();
			const FVector Step = DeflectShift[Who] * Fraction;
			DeflectShift[Who] -= Step;
			if (Fighter && Fighter->GetHealthForShowcase() > 0.f) Fighter->SetActorLocation(Fighter->GetActorLocation() + Step, true);
		}
		if (ACombatCharacter* Defender = DeflectFighters[0].Get(); Defender && DeflectTurn != 0.f)
		{
			const float Turn = DeflectTurn * Fraction;
			DeflectTurn -= Turn;
			Defender->SetActorRotation(Defender->GetActorRotation() + FRotator(0.f, Turn, 0.f));
		}
		DeflectAlignLeft -= DeltaSeconds;
	}
	AWorldSettings* Settings = GetWorld()->GetWorldSettings();
	if (!bSlowing || !Settings || bHitStopping) return;
	const float Hold = CVarDuelDeflectSlowHold.GetValueOnGameThread(), Ramp = CVarDuelDeflectSlowRamp.GetValueOnGameThread();
	const float T = float(GetWorld()->GetRealTimeSeconds() - SlowStart);
	if (T >= Hold + Ramp || bOver)
	{
		Settings->SetTimeDilation(SlowSaved);
		bSlowing = false;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric deflectslowmo real=%.2f"), T);
		return;
	}
	const float Alpha = T <= Hold || Ramp <= 0.f ? 0.f : FMath::SmoothStep(0.f, 1.f, (T - Hold) / Ramp);
	const bool bLead = bClashDeflect && ClashStart >= 0.0 && ClashDelay > 0.f; // the blades have yet to meet
	const float Slow = bLead ? FMath::Clamp(CVarDuelDeflectLeadSpeed.GetValueOnGameThread(), SlowDilation, 1.f) : SlowDilation;
	Settings->SetTimeDilation(SlowSaved * FMath::Lerp(Slow, 1.f, Alpha));
}

bool ADuelGameMode::AwaitingRating() const
{
	return bOver && Rating == 0 && !bHarness && ADuelBossController::IsBlindMap(GetWorld());
}

float ADuelGameMode::OverFor() const { return bOver ? float(GetWorld()->GetTimeSeconds() - OverAt) : 0.f; }

void ADuelGameMode::Rate(int32 Score)
{
	if (!AwaitingRating() || Score < 1 || Score > 5 || OverFor() < 1.0f) return;
	Rating = Score;
	OverAt = GetWorld()->GetTimeSeconds() - 2.8; // fade out 0.6 s from now, reload 0.6 s later
	// One row per rated round: Saved/DuelBlind/ratings.csv (Tools/duel_blind_report.py sums it up).
	static const FString Session = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	static int32 RoundNumber = 0;
	const FString File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("DuelBlind"), TEXT("ratings.csv"));
	const ACombatCharacter* Player = PlayerCharacter();
	static IConsoleVariable* Auto = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.AutoPlayer"));
	FString Row;
	if (!FPaths::FileExists(File)) Row = TEXT("utc,session,round,brain,rating,result,boss_hp,player_hp,seconds,auto\n");
	Row += FString::Printf(TEXT("%s,%s,%d,%s,%d,%s,%.2f,%.2f,%.1f,%d\n"), *FDateTime::UtcNow().ToIso8601(), *Session, ++RoundNumber,
		*ADuelBossController::CurrentModel(), Score, *Banner.Replace(TEXT(" "), TEXT("_")), Boss ? Boss->GetHealthForShowcase() : 0.f,
		Player ? Player->GetHealthForShowcase() : 0.f, float(OverAt + 2.8 - RoundStartAt), Auto ? Auto->GetInt() : 0);
	FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*FPaths::GetPath(File));
	FFileHelper::SaveStringToFile(Row, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
	UE_LOG(LogTemp, Display, TEXT("DuelBlind rated round=%d score=%d"), RoundNumber, Score);
}

void ADuelGameMode::Restart()
{
	if (AwaitingRating()) return; // the rating first
	UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this, true)));
}

void ADuelGameMode::TrackWindows(ACombatCharacter& Attacker, ACombatCharacter& Target, const DuelRules::FFighterLog& Log, FWindowTrack& Track, int32 Who)
{
	// Which hit window (attack trace notify) of the attacker's current attack montage is open right now.
	UAnimInstance* Instance = Attacker.GetMesh()->GetAnimInstance();
	UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
	int32 Window = -1;
	float WindowEnd = 0.f;
	float Position = 0.f;
	if (Active && Active == Log.Attack.Get())
	{
		Position = Instance->Montage_GetPosition(Active);
		int32 Ordinal = 0;
		for (const FAnimNotifyEvent& Event : Active->Notifies)
		{
			if (!Cast<UAnimNotifyState_AttackTrace>(Event.NotifyStateClass)) continue;
			if (Position >= Event.GetTriggerTime() && Position <= Event.GetTriggerTime() + Event.GetDuration())
			{
				Window = Ordinal;
				WindowEnd = Event.GetTriggerTime() + Event.GetDuration();
				break;
			}
			++Ordinal;
		}
	}
	const float Distance = FVector::Dist2D(Attacker.GetActorLocation(), Target.GetActorLocation());
	const bool bSame = Track.Window >= 0 && Window == Track.Window && Active == Track.Montage.Get();
	if (Track.Window >= 0 && !bSame)
	{
		// The window closed: what did it do to the target?
		const bool bHit = Target.GetHealthForShowcase() < Track.TargetHp - 1e-3f;
		const bool bParried = !bHit && Target.DuelParries > Track.TargetParries;
		const bool bGuard = !bHit && !bParried && Target.Posture < Track.TargetPosture - 1e-3f;
		// "cut": the montage stopped (parried, staggered, combo cut) before the window ran to its end.
		const bool bRanOut = Active == Track.Montage.Get() && Position >= Track.WindowEnd - 0.01f;
		const bool bCut = !bHit && !bParried && !bGuard && !Track.bTargetDodging && !bRanOut && Track.LastPosition < Track.WindowEnd - 0.01f;
		const TCHAR* Outcome = bHit ? TEXT("hit") : bParried ? TEXT("parried") : bGuard ? TEXT("guarded") : Track.bTargetDodging ? TEXT("dodged") : bCut ? TEXT("cut") : TEXT("whiff");
		++Windows[Who];
		(bHit ? Hits[Who] : bParried ? Parried[Who] : bGuard ? Guarded[Who] : Track.bTargetDodging ? Dodged[Who] : bCut ? Cut[Who] : Whiffs[Who])++;
		// Before / after learning (key B): the same counts per brain, for the HUD's comparison.
		FDuelBrainStats& Brain = ADuelBossController::CurrentBrainStats();
		const bool bStopped = !bHit && (bParried || bGuard || Track.bTargetDodging);
		if (Who == 0) { ++Brain.BossBlows; Brain.BossHits += bHit; Brain.BossStopped += bStopped; Brain.BossWhiffs += !bHit && !bStopped && !bCut; }
		else { ++Brain.PlayerBlows; Brain.PlayerHits += bHit; Brain.PlayerStopped += bStopped; }
		UE_LOG(LogTemp, Display, TEXT("DuelMetric window who=%s attack=%s idx=%d outcome=%s mindist=%.0f"),
			Who == 0 ? TEXT("boss") : TEXT("player"), *GetNameSafe(Track.Montage.Get()), Track.Window, Outcome, Track.MinDistance);
		Track.Window = -1;
	}
	if (Window >= 0 && !bSame)
	{
		Track.Montage = Active;
		Track.Window = Window;
		Track.TargetHp = Target.GetHealthForShowcase();
		Track.TargetPosture = Target.Posture;
		Track.TargetParries = Target.DuelParries;
		Track.MinDistance = Distance;
		Track.WindowEnd = WindowEnd;
		Track.bTargetDodging = false;
	}
	if (Track.Window >= 0)
	{
		if (bSame || Window >= 0) Track.LastPosition = Position;
		Track.MinDistance = FMath::Min(Track.MinDistance, Distance);
		if (UAnimInstance* TargetAnim = Target.GetMesh()->GetAnimInstance())
		{
			// Dodges play as dynamic montages (AnimMontage_N): the motion kind tells them apart.
			const UAnimMontage* TargetActive = TargetAnim->GetCurrentActiveMontage();
			if (TargetActive && ((Target.ActiveMotion == ECombatMotion::Dodge && TargetActive == Target.ActiveMotionMontage.Get()) || TargetActive->GetName().Contains(TEXT("Dodge")))) Track.bTargetDodging = true;
		}
	}
}

void ADuelGameMode::TrackTurn(ACombatCharacter& Fighter, FTurnTrack& Track, float DeltaSeconds)
{
	// A turn faster than 900 deg/s in a single frame reads as a pop. Measured on the mesh: what is seen.
	const float Yaw = Fighter.GetMesh() ? Fighter.GetMesh()->GetComponentRotation().Yaw : Fighter.GetActorRotation().Yaw;
	if (Track.bHasYaw && DeltaSeconds > 0.f)
	{
		const float Step = FMath::Abs(FRotator::NormalizeAxis(Yaw - Track.LastYaw));
		Track.MaxStep = FMath::Max(Track.MaxStep, Step);
		if (Step / DeltaSeconds > 900.f && Step > 12.f)
		{
			++Track.Pops;
			const UAnimInstance* PopAnim = Fighter.GetMesh() ? Fighter.GetMesh()->GetAnimInstance() : nullptr;
			const UAnimMontage* PopMontage = PopAnim ? PopAnim->GetCurrentActiveMontage() : nullptr;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric turnpop who=%s step=%.1f montage=%s at=%.2f motion=%d"), &Fighter == Boss.Get() ? TEXT("boss") : TEXT("player"), Step,
				PopMontage ? *PopMontage->GetName() : TEXT("none"), PopMontage ? PopAnim->Montage_GetPosition(PopMontage) : 0.f, int32(Fighter.ActiveMotion));
		}
		// In-place turns: rotation while no montage plays (the idle pose's feet do not step).
		const UAnimInstance* Instance = Fighter.GetMesh() ? Fighter.GetMesh()->GetAnimInstance() : nullptr;
		const bool bIdle = Instance && !Instance->GetCurrentActiveMontage() && Fighter.GetVelocity().Size2D() < 20.f;
		if (bIdle && Step > 0.5f) { Track.IdleTurn += Step; Track.IdleTurnTime += DeltaSeconds; }
		else if (Track.IdleTurn > 0.f)
		{
			if (Track.IdleTurn >= 30.f)
				UE_LOG(LogTemp, Display, TEXT("DuelMetric idleturn who=%s deg=%.0f time=%.2f"), &Track == &BossTurn ? TEXT("boss") : TEXT("player"), Track.IdleTurn, Track.IdleTurnTime);
			Track.IdleTurn = Track.IdleTurnTime = 0.f;
		}
	}
	Track.LastYaw = Yaw;
	Track.bHasYaw = true;

	// Lifts above the (flat) arena floor: the lowest capsule height seen while walking.
	const UCharacterMovementComponent* Move = Fighter.GetCharacterMovement();
	const float Z = Fighter.GetActorLocation().Z;
	const bool bFalling = Move && Move->IsFalling();
	const UPrimitiveComponent* Base = Fighter.GetMovementBase();
	const bool bOnPawn = Base && Base->GetOwner() && Base->GetOwner()->IsA<APawn>();
	if (!bFalling && !bOnPawn && (!Track.bHasFloor || Z < Track.FloorZ)) { Track.FloorZ = Z; Track.bHasFloor = true; }
	const float Rise = Track.bHasFloor ? Z - Track.FloorZ : 0.f;
	if (bFalling || bOnPawn || Rise > 3.f)
	{
		if (Track.AirTime == 0.f)
		{
			// What started it: the montage playing, the opponent's distance and the vertical speed.
			const UAnimInstance* Instance = Fighter.GetMesh() ? Fighter.GetMesh()->GetAnimInstance() : nullptr;
			const UAnimMontage* Active = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
			Track.LiftStart = Active ? Active->GetName() : TEXT("none");
			const ACombatCharacter* Other = &Track == &BossTurn ? PlayerCharacter() : Boss.Get();
			Track.LiftGap = Other ? FVector::Dist2D(Other->GetActorLocation(), Fighter.GetActorLocation()) : -1.f;
			Track.LiftVz = Fighter.GetVelocity().Z;
		}
		Track.Rise = FMath::Max(Track.Rise, Rise);
		Track.AirTime += DeltaSeconds;
		Track.bOnPawn |= bOnPawn;
	}
	else if (Track.AirTime > 0.f)
	{
		if (Track.Rise > 8.f || Track.bOnPawn)
		{
			++Track.Lifts;
			Track.MaxRise = FMath::Max(Track.MaxRise, Track.Rise);
			UE_LOG(LogTemp, Display, TEXT("DuelMetric lift who=%s rise=%.0f air=%.2f onpawn=%d start=%s gap=%.0f vz=%.0f"), &Track == &BossTurn ? TEXT("boss") : TEXT("player"),
				Track.Rise, Track.AirTime, Track.bOnPawn ? 1 : 0, *Track.LiftStart, Track.LiftGap, Track.LiftVz);
		}
		Track.Rise = Track.AirTime = 0.f;
		Track.bOnPawn = false;
	}
}

namespace
{
FString MotionLabel(const UAnimMontage* Montage)
{
	if (!Montage) return TEXT("base");
	if (!Montage->SlotAnimTracks.IsEmpty() && !Montage->SlotAnimTracks[0].AnimTrack.AnimSegments.IsEmpty())
		if (const UAnimSequenceBase* Clip = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference())
			if (Montage->GetOutermost() == GetTransientPackage()) return Clip->GetName().Replace(TEXT("GhostSamurai_"), TEXT("")).Replace(TEXT("_Root"), TEXT(""));
	return Montage->GetName().Replace(TEXT("AM_Boss_"), TEXT(""));
}

}
FString MotionLabelOf(const UAnimMontage* Montage) { return MotionLabel(Montage); }
namespace
{
float Percentile(TArray<float> Values, float P)
{
	if (Values.IsEmpty()) return 0.f;
	Values.Sort();
	return Values[FMath::Clamp(int32(P * (Values.Num() - 1)), 0, Values.Num() - 1)];
}
}

void ADuelGameMode::FlushTransition(FTurnTrack& Track, const TCHAR* Who)
{
	if (Track.TransAt < 0.0) return;
	Track.TransBodyPeaks.Add(Track.TransBody);
	Track.TransHandPeaks.Add(Track.TransHand);
	UE_LOG(LogTemp, Display, TEXT("DuelMetric transition who=%s from=%s to=%s body=%.0f hand=%.0f seq=%d peak=%.3f"), Who, *Track.TransFrom, *Track.TransTo, Track.TransBody, Track.TransHand, Track.TransSeq, Track.TransPeakAt);
	Track.TransAt = -1.0;
}

void ADuelGameMode::TrackSmooth(ACombatCharacter& Fighter, FTurnTrack& Track, float DeltaSeconds)
{
	// Accelerations in m/s^2 from the second difference of bone positions in component space (what the eye sees on the body,
	// independent of the capsule moving). Frames during hit stop are skipped (tiny delta time).
	USkeletalMeshComponent* Mesh = Fighter.GetMesh();
	const UAnimInstance* Instance = Mesh ? Mesh->GetAnimInstance() : nullptr;
	if (!Instance || DeltaSeconds < 0.004f || bHitStopping || Fighter.GetHealthForShowcase() <= 0.f) { Track.BoneFrames = 0; return; }
	const TCHAR* Who = &Track == &BossTurn ? TEXT("boss") : TEXT("player");
	static const FName Names[3] = {TEXT("head"), TEXT("pelvis"), TEXT("hand_r")};
	float Accel[3] = {};
	for (int32 i = 0; i < 3; ++i)
	{
		const FVector P = Mesh->GetBoneLocation(Names[i], EBoneSpaces::ComponentSpace);
		// Uneven frame times: (P - 2 P1 + P2) / dt^2 read a body moving at 4 m/s through a 8 -> 16 ms frame as 500 m/s^2.
		if (Track.BoneFrames >= 2 && Track.BoneDelta > 0.f)
			Accel[i] = float(((P - Track.Bones[i][0]) / DeltaSeconds - (Track.Bones[i][0] - Track.Bones[i][1]) / Track.BoneDelta).Size()
				/ (0.5 * (DeltaSeconds + Track.BoneDelta)) / 100.0);
		Track.Bones[i][1] = Track.Bones[i][0];
		Track.Bones[i][0] = P;
	}
	Track.BoneFrames = FMath::Min(Track.BoneFrames + 1, 2);
	Track.BoneDelta = DeltaSeconds;
	const float Body = FMath::Max(Accel[0], Accel[1]), Hand = Accel[2];
	const double Now = GetWorld()->GetTimeSeconds();
	UAnimMontage* Active = Instance->GetCurrentActiveMontage();
	const UDuelAnimInstance* Duel = Cast<UDuelAnimInstance>(Instance);
	const int32 Loco = Duel && !Active ? Duel->LocoMode : 0;
	static const TCHAR* LocoNames[5] = {TEXT("base"), TEXT("bswalk"), TEXT("bsrun"), TEXT("bscrouchwalk"), TEXT("bscrouch")};
	auto Label = [](const UAnimMontage* Montage, int32 Mode) { return Montage || Mode <= 0 || Mode > 4 ? MotionLabel(Montage) : FString(LocoNames[Mode]); };
	if (Track.bHadActive && (Active != Track.LastActive.Get() || Loco != Track.LastLoco))
	{
		FlushTransition(Track, Who);
		Track.TransFrom = Label(Track.LastActive.Get(), Track.LastLoco);
		Track.TransTo = Label(Active, Loco);
		Track.TransAt = Now;
		Track.TransBody = Track.TransHand = 0.f;
		Track.TransPeakAt = 0.f;
		Track.TransSeq = ++GTransitionCount;
		// Inspection: a burst of screenshots from the start of the transition (use with duel.FixedStep so capturing does not
		// change the animation's timing). Skipped while the previous burst is still being taken.
		static IConsoleVariable* SnapVar = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.SnapTransitions"));
		const int32 Shots = SnapVar ? SnapVar->GetInt() : 0;
		if (Shots > 0)
			if (ADuelPlayerController* Pc = Cast<ADuelPlayerController>(GetWorld()->GetFirstPlayerController()))
				Pc->SnapBurst(FString::Printf(TEXT("tr%04d_%s_%s_to_%s"), Track.TransSeq, Who, *Track.TransFrom, *Track.TransTo), Shots, 0, false, &Fighter);
	}
	Track.LastActive = Active;
	Track.LastLoco = Loco;
	Track.bHadActive = true;
	if (Track.BoneFrames < 2) return;
	if (Track.TransAt >= 0.0 && Now - Track.TransAt <= 0.3)
	{
		if (Body > Track.TransBody) Track.TransPeakAt = float(Now - Track.TransAt); // seconds into the transition
		Track.TransBody = FMath::Max(Track.TransBody, Body);
		Track.TransHand = FMath::Max(Track.TransHand, Hand);
	}
	else
	{
		FlushTransition(Track, Who);
		Track.SteadyBody.Add(Body);
		Track.SteadyHand.Add(Hand);
	}
}

void ADuelGameMode::LogSummary()
{
	UE_LOG(LogTemp, Display, TEXT("DuelMetric drawngap frames=%d close=%d min=%.0f body_min=%.0f body_pushes=%d"), DrawnFrames, DrawnClose,
		DrawnMin < 1e8f ? DrawnMin : -1.f, BodyMin < 1e8f ? BodyMin : -1.f, BodyPushes);
	for (int32 Who = 0; Who < 2; ++Who)
	{
		const FTurnTrack& T = Who == 0 ? BossTurn : PlayerTurn;
		// A transition is "rough" when its body peak exceeds the 99th percentile of the body's own motion outside transitions.
		const float Limit = Percentile(T.SteadyBody, 0.99f);
		int32 Rough = 0;
		for (float Peak : T.TransBodyPeaks) Rough += Peak > Limit;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric smooth who=%s transitions=%d rough=%d body_p50=%.0f body_p90=%.0f hand_p90=%.0f steady_body_p99=%.0f steady_hand_p99=%.0f"),
			Who == 0 ? TEXT("boss") : TEXT("player"), T.TransBodyPeaks.Num(), Rough, Percentile(T.TransBodyPeaks, 0.5f), Percentile(T.TransBodyPeaks, 0.9f),
			Percentile(T.TransHandPeaks, 0.9f), Limit, Percentile(T.SteadyHand, 0.99f));
	}
	for (int32 Who = 0; Who < 2; ++Who)
	{
		const FTurnTrack& Turn = Who == 0 ? BossTurn : PlayerTurn;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric summary who=%s windows=%d hit=%d parried=%d guarded=%d dodged=%d cut=%d whiff=%d turnpops=%d maxturnstep=%.1f lifts=%d maxrise=%.0f"),
			Who == 0 ? TEXT("boss") : TEXT("player"), Windows[Who], Hits[Who], Parried[Who], Guarded[Who], Dodged[Who], Cut[Who], Whiffs[Who], Turn.Pops, Turn.MaxStep, Turn.Lifts, Turn.MaxRise);
	}
}

static TAutoConsoleVariable<int32> CVarDuelClash(TEXT("duel.Clash"), 1,
	TEXT("1: a parried or guarded blow makes the blades meet: both sword arms reach (two-bone IK, duel AnimBP) to where the blades pass closest, hold through the impact and let go; the sparks fly at the contact."));
static TAutoConsoleVariable<float> CVarDuelClashIn(TEXT("duel.ClashIn"), 0.05f, TEXT("Real seconds the sword arms take to reach the clash."));
static TAutoConsoleVariable<float> CVarDuelClashHold(TEXT("duel.ClashHold"), 0.12f, TEXT("Real seconds the blades stay together on a guard or parry."));
static TAutoConsoleVariable<float> CVarDuelClashHoldDeflect(TEXT("duel.ClashHoldDeflect"), 0.25f, TEXT("Real seconds the blades stay together on a deflect (slow motion), before the knock-up parts them."));
static TAutoConsoleVariable<float> CVarDuelClashOut(TEXT("duel.ClashOut"), 0.3f, TEXT("Real seconds the sword arms take to let go."));
static TAutoConsoleVariable<float> CVarDuelClashCutFade(TEXT("duel.ClashCutFade"), 0.08f,
	TEXT("Real seconds the clash reach lets go once either fighter switches to another motion after the arms reached (a combo cut into a strafe, a cancel; 0 = the normal hold and duel.ClashOut): the reach, an offset in the hand's own space, rode on a hand swinging fast to a new pose and shook it 30-75 cm frame to frame."));
static TAutoConsoleVariable<float> CVarDuelClashReach(TEXT("duel.ClashReach"), 45.f, TEXT("Most a sword hand is moved (cm) to make the blades meet."));
static TAutoConsoleVariable<float> CVarDuelClashTrack(TEXT("duel.ClashTrack"), 30.f,
	TEXT("While the blades are held together, how fast (1/game s) the reach follows the blades as the reaction clips move them; 0 = aimed once."));
static TAutoConsoleVariable<float> CVarDuelClashBounce(TEXT("duel.ClashBounce"), 18.f,
	TEXT("Parry / guard impact: as the blades part, the attacker's sword hand is knocked back (and up) this far (cm), the defender's 40% of it, then both settle; not on deflects (their clips knock the sword away)."));
static TAutoConsoleVariable<float> CVarDuelParryHitStop(TEXT("duel.ParryHitStop"), 0.05f, TEXT("Real seconds the world nearly freezes when blades meet on a parry (0 = off)."));
static TAutoConsoleVariable<float> CVarDuelGuardHitStop(TEXT("duel.GuardHitStop"), 0.03f, TEXT("Real seconds the world nearly freezes when a blow is guarded (0 = off)."));
static TAutoConsoleVariable<float> CVarDuelClashWaitMax(TEXT("duel.ClashWaitMax"), 0.15f,
	TEXT("Parry / guard: game seconds the blade clash (arm reach, hold, hit stop) may wait after the contact for the blades as animated to cross (the contact fires when the blade touches the body, ~0.1 s before). 0 = at the contact."));
static TAutoConsoleVariable<float> CVarDuelClashShare(TEXT("duel.ClashShare"), 0.6f, TEXT("Part of the way the defender's blade travels to the clash (the attacker's blade the rest)."));

namespace
{
/** The katana's blade as a segment (guard to tip, world). */
bool BladeOf(const ACombatCharacter& Fighter, FVector& Base, FVector& Tip)
{
	if (!Fighter.GetMesh()) return false;
	for (const USceneComponent* Child : Fighter.GetMesh()->GetAttachChildren())
		if (const UStaticMeshComponent* Sword = Cast<UStaticMeshComponent>(Child); Sword && Sword->GetStaticMesh() && Sword->GetAttachSocketName() == TEXT("weapon_r"))
		{
			const FTransform Transform = Sword->GetComponentTransform();
			Base = Transform.TransformPosition(FVector(0.f, 10.f, 0.f));
			Tip = Transform.TransformPosition(FVector(0.f, Sword->GetStaticMesh()->GetBoundingBox().Max.Y, 0.f));
			return true;
		}
	return false;
}

void ApplyClash(ACombatCharacter* Fighter, const FVector& WorldOffset, float Weight)
{
	USkeletalMeshComponent* Mesh = Fighter ? Fighter->GetMesh() : nullptr;
	if (UDuelAnimInstance* Instance = Mesh ? Cast<UDuelAnimInstance>(Mesh->GetAnimInstance()) : nullptr)
		Instance->SetClash(Mesh->GetComponentTransform().InverseTransformVectorNoScale(WorldOffset), Weight);
}
}

bool ADuelGameMode::Blade(const ACombatCharacter& Fighter, FVector& Base, FVector& Tip) { return BladeOf(Fighter, Base, Tip); }

static TAutoConsoleVariable<int32> CVarDuelHitBySwing(TEXT("duel.HitBySwing"), 1,
	TEXT("1: the hit reaction's side follows the attacker's swing (blade crossing toward the defender's left -> hit from the right, and the reverse; thrusts and vertical cuts -> front). 0: by where the attacker stands (they face each other, so nearly always one side)."));
static TAutoConsoleVariable<float> CVarDuelHitSwingSide(TEXT("duel.HitSwingSide"), 0.55f,
	TEXT("Share of the blade tip's speed that must run sideways across the defender for a side hit reaction (else front)."));

int32 ADuelGameMode::HitSector(const ACombatCharacter& Defender, const AActor* Attacker) const
{
	if (CVarDuelHitBySwing.GetValueOnGameThread() == 0 || !Attacker) return -1;
	const int32 Who = Attacker == Boss.Get() ? 0 : Attacker == PlayerCharacter() ? 1 : -1;
	if (Who < 0 || !bSwingTip[Who]) return -1;
	const FVector Local = Defender.GetActorTransform().InverseTransformPositionNoScale(Attacker->GetActorLocation());
	if (Local.X < 0.f && FMath::Abs(Local.Y) < -Local.X) return 2; // from behind
	const FVector Swing = Defender.GetActorTransform().InverseTransformVectorNoScale(SwingVel[Who]);
	const float Speed = Swing.Size();
	int32 Sector = 0;
	if (Speed > 150.f && FMath::Abs(Swing.Y) >= CVarDuelHitSwingSide.GetValueOnGameThread() * Speed) Sector = Swing.Y < 0.f ? 1 : 3;
	UE_LOG(LogTemp, Display, TEXT("DuelMetric hitdir who=%s sector=%d side=%.0f speed=%.0f"), &Defender == Boss.Get() ? TEXT("boss") : TEXT("player"), Sector, Swing.Y, Speed);
	return Sector;
}

static TAutoConsoleVariable<float> CVarDuelMinSpacing(TEXT("duel.MinSpacing"), 135.f,
	TEXT("The boss's attack travel (clip root motion, lunges) stops this close (cm, capsule centres) to its opponent: the clips' lunges carried the attacker into the defender (window min distance 75 cm), the blades crossed inside the bodies. 0 = off."));

static TAutoConsoleVariable<float> CVarDuelPlayerMinSpacing(TEXT("duel.PlayerMinSpacing"), 135.f, TEXT("duel.MinSpacing for the player's attacks (0 = off; was off while the boss could not escape hit reactions, see duel.BossHitEscape)."));

void ADuelGameMode::KeepSpacing()
{
	ACombatCharacter* Fighters[2] = {Boss.Get(), PlayerCharacter()};
	for (int32 i = 0; i < 2; ++i)
	{
		// The player's attacks have their own homing to duel.PlayerReach; holding them off too let the autopilot's chains land
		// from farther and stun-lock the boss (it never got to decide: 0 boss attacks in 40 s).
		const float Min = i == 0 ? CVarDuelMinSpacing.GetValueOnGameThread() : CVarDuelPlayerMinSpacing.GetValueOnGameThread();
		ACombatCharacter* Self = Fighters[i];
		ACombatCharacter* Other = Fighters[1 - i];
		if (!Self) { bSpacingLast[i] = false; continue; }
		const FVector Now = Self->GetActorLocation();
		if (Min > 0.f && Other && bSpacingLast[i] && DuelMotion::Current(*Self) == ECombatMotion::Attack && !Self->bGroggy)
		{
			const FVector There = Other->GetActorLocation();
			const float Dist = FVector::Dist2D(Now, There);
			const float Approach = FVector::Dist2D(SpacingLast[i], There) - Dist; // how much of the closing this fighter did now
			if (Dist < Min && Approach > 0.f)
			{
				const float Back = FMath::Min(Approach, Min - Dist);
				const FVector Away = (Now - There).GetSafeNormal2D();
				if (!Away.IsNearlyZero()) Self->SetActorLocation(Now + Away * Back, true);
			}
		}
		SpacingLast[i] = Self->GetActorLocation();
		bSpacingLast[i] = true;
	}
}

void ADuelGameMode::BlowLands(int32 Who)
{
	const ACombatCharacter* Victim = Who == 0 ? Boss.Get() : PlayerCharacter();
	if (Victim && !bHarness) Sound->Blow(*Victim, BlowSize[Who] >= 1.2f);
	BlowSize[Who] = 0.f;
	TriggerHitStop(CVarDuelHitStop.GetValueOnGameThread());
}

void ADuelGameMode::UpdateBlows(float DeltaSeconds)
{
	const ACombatCharacter* Fighters[2] = {Boss.Get(), PlayerCharacter()};
	for (int32 Who = 0; Who < 2; ++Who)
	{
		if (BlowSize[Who] <= 0.f) continue;
		FVector Base, Tip, OnBlade, OnBody;
		const ACombatCharacter* Victim = Fighters[Who];
		const ACombatCharacter* Attacker = Fighters[1 - Who];
		BlowLeft[Who] -= DeltaSeconds;
		float Gap = 0.f;
		if (Victim && Attacker && BladeOf(*Attacker, Base, Tip))
		{
			FMath::SegmentDistToSegmentSafe(Base, Tip, Victim->GetMesh()->GetBoneLocation(TEXT("pelvis")), Victim->GetMesh()->GetBoneLocation(TEXT("head")), OnBlade, OnBody);
			Gap = FVector::Dist(OnBlade, OnBody);
		}
		// In the body, or as near as it gets.
		const bool bTouch = Gap < 25.f || (BlowLast[Who] < 100.f && Gap > BlowLast[Who] + 3.f) || BlowLeft[Who] <= 0.f;
		BlowLast[Who] = FMath::Min(BlowLast[Who], Gap);
		if (!bTouch) continue;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric blow who=%s waited=%.0fms gap=%.0f"), Who == 0 ? TEXT("boss") : TEXT("player"),
			(CVarDuelHitWaitMax.GetValueOnGameThread() - BlowLeft[Who]) * 1000.f, Gap);
		BlowLands(Who);
	}
}

void ADuelGameMode::ClashSound()
{
	bClashSoundDue = false;
	if (ClashFighters[0].IsValid()) Sound->Contact(*ClashFighters[0], ClashAt, bClashParry, bClashDeflect);
}

void ADuelGameMode::ClashImpact()
{
	bClashSoundDue = true; // when the arms have brought the blades together (duel.ClashIn)
	// The blade-on-blade moment holds for a beat (deflects have their slow motion instead).
	static IConsoleVariable* ScenarioVar = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.Scenario"));
	if (bClashDeflect || (ScenarioVar && ScenarioVar->GetInt() != 0)) return;
	if (const float Stop = bClashParry ? CVarDuelParryHitStop.GetValueOnGameThread() : CVarDuelGuardHitStop.GetValueOnGameThread(); Stop > 0.f)
		TriggerHitStop(Stop);
}

bool ADuelGameMode::ClashOffsets(FVector Offset[2], FVector* Contact, float* Gap, float* Natural) const
{
	ACombatCharacter* Defender = ClashFighters[0].Get();
	ACombatCharacter* Attacker = ClashFighters[1].Get();
	FVector Base[2], Tip[2];
	if (!Defender || !Attacker || !BladeOf(*Defender, Base[0], Tip[0]) || !BladeOf(*Attacker, Base[1], Tip[1])) return false;
	if (Gap)
	{
		FVector A, B;
		FMath::SegmentDistToSegmentSafe(Base[0], Tip[0], Base[1], Tip[1], A, B);
		*Gap = FVector::Dist(A, B);
	}
	// The blades as the clips put them (what the bones show now minus the offset they were given).
	for (int32 i = 0; i < 2; ++i) { Base[i] -= ClashApplied[i]; Tip[i] -= ClashApplied[i]; }
	FVector OnDefender, OnAttacker;
	FMath::SegmentDistToSegmentSafe(Base[0], Tip[0], Base[1], Tip[1], OnDefender, OnAttacker);
	FVector Between = OnAttacker - OnDefender;
	const float Length = Between.Size();
	if (Natural) *Natural = Length;
	const float Thickness = 1.5f; // the blades touch, they do not pass through each other
	Between = Length > Thickness ? Between * (1.f - Thickness / Length) : FVector::ZeroVector;
	const float Share = FMath::Clamp(CVarDuelClashShare.GetValueOnGameThread(), 0.f, 1.f);
	const float Reach = FMath::Max(0.f, CVarDuelClashReach.GetValueOnGameThread());
	Offset[0] = (Between * Share).GetClampedToMaxSize(Reach);
	Offset[1] = (-Between * (1.f - Share)).GetClampedToMaxSize(Reach);
	if (Contact) *Contact = OnDefender + Offset[0];
	return true;
}

static TAutoConsoleVariable<float> CVarDuelStaminaGuard(TEXT("duel.StaminaGuard"), 10.f,
	TEXT("Stamina a blocked blow costs the defender (x the attack's guard-break scale: specials 3x); a parry costs none. Without enough the guard breaks."));

void ADuelGameMode::NoteDefend(ACombatCharacter& Defender, ACombatCharacter& Attacker, bool bParry)
{
	const bool bBoss = &Defender == Boss.Get();
	if (bParry || !DuelRules::StaminaOn(bBoss)) return;
	DuelRules::FFighterLog& Log = bBoss ? BossLog : PlayerLog;
	const float Cost = CVarDuelStaminaGuard.GetValueOnGameThread() * FMath::Max(1.f, Attacker.GuardBreakScale);
	const bool bBreak = Log.Stamina < Cost;
	DuelRules::SpendStamina(GetWorld(), Log, Cost);
	if (bBreak) Log.bStaminaBreak = true;
	UE_LOG(LogTemp, Display, TEXT("DuelMetric staminaguard who=%s cost=%.0f left=%.0f break=%d"), bBoss ? TEXT("boss") : TEXT("player"), Cost, Log.Stamina, int32(bBreak));
}

void ADuelGameMode::StartClash(ACombatCharacter& Defender, ACombatCharacter& Attacker, bool bParry, FVector& EffectAt)
{
	const bool bDeflect = bParry && Defender.bLastParryDeflected;
	if (bDeflect) Sound->NoteDeflect();
	// The blow before this one was still on its way to the blades' touch: it sounds now instead of never.
	if (bClashSoundDue || (ClashStart >= 0.0 && (bClashWaitCross || (bClashDeflect && ClashDelay > 0.f)))) ClashSound();
	if (CVarDuelClash.GetValueOnGameThread() == 0) { Sound->Contact(Defender, EffectAt, bParry, bDeflect); return; }
	if (ClashFighters[0].Get() != &Defender || ClashFighters[1].Get() != &Attacker)
	{
		// Another pair (or roles swapped): let the old one go at once.
		ApplyClash(ClashFighters[0].Get(), FVector::ZeroVector, 0.f);
		ApplyClash(ClashFighters[1].Get(), FVector::ZeroVector, 0.f);
		ClashApplied[0] = ClashApplied[1] = FVector::ZeroVector;
	}
	ClashFighters[0] = &Defender;
	ClashFighters[1] = &Attacker;
	FVector Offset[2], Contact;
	float Gap = 0.f;
	if (!ClashOffsets(Offset, &Contact, &Gap)) { ClashStart = -1.0; Sound->Contact(Defender, EffectAt, bParry, bDeflect); return; }
	EffectAt = ClashAt = Contact;
	bClashParry = bParry;
	bClashSolved = false; // the reach is worked out after this frame's poses (the reaction clips start now)
	ClashCutAt = -1.f;
	bClashReleaseSeen = false;
	bClashDeflect = bDeflect;
	ClashHoldFor = bDeflect ? CVarDuelClashHoldDeflect.GetValueOnGameThread() : CVarDuelClashHold.GetValueOnGameThread();
	ClashStart = GetWorld()->GetRealTimeSeconds();
	// A deflect pair starts DeflectLead before its blade contact: the arms reach when the clips get there.
	ClashDelay = bDeflect ? DuelRules::DeflectLead / FMath::Max(0.1f, Attacker.BreakDeflectRate) : 0.f;
	ClashStartGap = Gap;
	ClashMinGap = Gap;
	ClashGameSince = 0.f;
	ClashNaturalMin = Gap;
	ClashNaturalAt = 0.f;
	bClashWaitCross = !bDeflect && CVarDuelClashWaitMax.GetValueOnGameThread() > 0.f;
	ClashWaitLeft = CVarDuelClashWaitMax.GetValueOnGameThread();
	ClashWaitLast = Gap;
	ClashWaited = 0.f;
	if (!bDeflect && !bClashWaitCross) ClashImpact();
	UE_LOG(LogTemp, Display, TEXT("DuelMetric clash who=%s parry=%d deflect=%d gap=%.0f"),
		Defender.IsPlayerControlled() ? TEXT("player") : TEXT("boss"), bParry, bDeflect, Gap);
}

void ADuelGameMode::UpdateClash(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	if (World != GetWorld()) return;
	if (CVarDuelMetricPostTick.GetValueOnGameThread() != 0 && !bHarness && !bOver && Boss)
		if (ACombatCharacter* Player = PlayerCharacter())
		{
			TrackSmooth(*Boss, BossTurn, DeltaSeconds);
			TrackSmooth(*Player, PlayerTurn, DeltaSeconds);
		}
	if (DeltaSeconds > 1e-4f)
	{
		const ACombatCharacter* Swingers[2] = {Boss.Get(), PlayerCharacter()};
		for (int32 i = 0; i < 2; ++i)
		{
			FVector Base, Tip;
			if (!Swingers[i] || !BladeOf(*Swingers[i], Base, Tip)) { bSwingTip[i] = false; continue; }
			const FVector Rel = Tip - Swingers[i]->GetActorLocation();
			SwingVel[i] = bSwingTip[i] ? (Rel - SwingTip[i]) / DeltaSeconds : FVector::ZeroVector;
			SwingTip[i] = Rel;
			bSwingTip[i] = true;
		}
	}
	KeepSpacing();
	if (!bHarness) Sound->Update(Boss, PlayerCharacter());
	UpdateBlows(DeltaSeconds);
	if (ClashStart < 0.0) return;
	if (ClashDelay > 0.f)
	{
		ClashDelay -= DeltaSeconds;
		ClashStart = World->GetRealTimeSeconds();
		if (ClashDelay <= 0.f) ClashImpact();
		return;
	}
	if (bClashWaitCross)
	{
		// Wait for the blades as animated to cross (closest approach), then reach, hold and hit-stop there.
		FVector Unused[2];
		float Natural = 0.f;
		const bool bKnown = ClashOffsets(Unused, nullptr, nullptr, &Natural);
		ClashWaitLeft -= DeltaSeconds;
		ClashWaited += DeltaSeconds;
		const bool bCross = !bKnown || Natural < 12.f || (ClashWaitLast < 100.f && Natural > ClashWaitLast + 3.f) || ClashWaitLeft <= 0.f;
		ClashWaitLast = bKnown ? FMath::Min(ClashWaitLast, Natural) : ClashWaitLast;
		ClashStart = World->GetRealTimeSeconds();
		if (!bCross) return;
		bClashWaitCross = false;
		UE_LOG(LogTemp, Display, TEXT("DuelMetric clashcross waited=%.0fms natural=%.0f"), ClashWaited * 1000.f, Natural);
		ClashImpact();
	}
	ACombatCharacter* Fighters[2] = {ClashFighters[0].Get(), ClashFighters[1].Get()};
	ClashGameSince += DeltaSeconds;
	{
		FVector Unused[2];
		float Natural = 0.f;
		if (ClashOffsets(Unused, nullptr, nullptr, &Natural) && Natural < ClashNaturalMin) { ClashNaturalMin = Natural; ClashNaturalAt = ClashGameSince; }
	}
	const float In = FMath::Max(0.01f, CVarDuelClashIn.GetValueOnGameThread());
	const float Out = FMath::Max(0.01f, CVarDuelClashOut.GetValueOnGameThread());
	const float Since = float(World->GetRealTimeSeconds() - ClashStart);
	bool bDone = !Fighters[0] || !Fighters[1] || Since >= In + ClashHoldFor + Out;
	if (bClashSoundDue && (bDone || bClashDeflect || Since >= 0.8f * In)) ClashSound(); // a deflect pair meets by itself, before the arms reach
	const float Track = CVarDuelClashTrack.GetValueOnGameThread();
	if (!bDone && bClashSolved && Track > 0.f && Since < In + ClashHoldFor)
	{
		// Follow the blades (smoothed: the bones show what the IK added, and the arm cannot always reach all of it).
		FVector Offset[2];
		if (ClashOffsets(Offset))
			for (int32 i = 0; i < 2; ++i)
				ClashLocal[i] = FMath::Lerp(ClashLocal[i], Fighters[i]->GetMesh()->GetComponentTransform().InverseTransformVectorNoScale(Offset[i]),
					1.f - FMath::Exp(-Track * DeltaSeconds));
	}
	if (!bDone && !bClashSolved)
	{
		// Once, from the poses as animated (minus what the IK added): where each hand goes, kept in its own mesh space so
		// it travels with the fighter. Re-aiming every frame chased bones a frame old and shook.
		FVector Offset[2];
		float Gap = 0.f;
		if (!ClashOffsets(Offset, nullptr, &Gap)) bDone = true;
		else
		{
			for (int32 i = 0; i < 2; ++i) ClashLocal[i] = Fighters[i]->GetMesh()->GetComponentTransform().InverseTransformVectorNoScale(Offset[i]);
			bClashSolved = true;
			UE_LOG(LogTemp, Display, TEXT("DuelMetric clashsolve gap=%.0f move_def=%.0f move_att=%.0f"), Gap, Offset[0].Size(), Offset[1].Size());
		}
	}
	// Either fighter leaving the motion it had once the arms had reached (a combo cut into a strafe, a cancel) lets go
	// quickly (duel.ClashCutFade). The reaction clips start around the impact, so the watch starts after the reach.
	const float CutFade = CVarDuelClashCutFade.GetValueOnGameThread();
	if (!bDone && bClashSolved && CutFade > 0.f && ClashCutAt < 0.f && Since >= In)
		for (int32 i = 0; i < 2; ++i)
		{
			const UAnimInstance* Anim = Fighters[i]->GetMesh()->GetAnimInstance();
			UAnimMontage* Now = Anim ? Anim->GetCurrentActiveMontage() : nullptr;
			if (!bClashReleaseSeen) ClashMontages[i] = Now;
			else if (Now != ClashMontages[i].Get())
			{
				ClashCutAt = Since;
				UE_LOG(LogTemp, Display, TEXT("DuelMetric clashcut who=%s at=%.2f out=%.2f game=%.2f"), i == 0 ? TEXT("defender") : TEXT("attacker"), Since,
					Since - In - ClashHoldFor, World->GetTimeSeconds());
				break;
			}
			if (i == 1) bClashReleaseSeen = true;
		}
	if (!bDone && ClashCutAt >= 0.f && Since - ClashCutAt >= CutFade) bDone = true;
	float Weight = 0.f;
	if (Since < In) Weight = FMath::SmoothStep(0.f, 1.f, Since / In);
	else if (Since < In + ClashHoldFor) Weight = 1.f;
	else Weight = 1.f - FMath::SmoothStep(0.f, 1.f, (Since - In - ClashHoldFor) / Out);
	if (!bDone && ClashCutAt >= 0.f) Weight *= 1.f - FMath::SmoothStep(0.f, 1.f, (Since - ClashCutAt) / CutFade);
	if (bDone) Weight = 0.f;
	else if (Since >= In && Since < In + ClashHoldFor)
	{
		FVector Base[2], Tip[2], A, B;
		if (BladeOf(*Fighters[0], Base[0], Tip[0]) && BladeOf(*Fighters[1], Base[1], Tip[1]))
		{
			FMath::SegmentDistToSegmentSafe(Base[0], Tip[0], Base[1], Tip[1], A, B);
			ClashMinGap = FMath::Min(ClashMinGap, float(FVector::Dist(A, B)));
		}
	}
	// Impact bounce while letting go: the swords spring apart (quick out over the first quarter, eased back).
	float Bounce = 0.f;
	if (!bDone && !bClashDeflect && Since >= In + ClashHoldFor)
	{
		const float Part = (Since - In - ClashHoldFor) / Out;
		Bounce = Part < 0.25f ? FMath::SmoothStep(0.f, 1.f, Part / 0.25f) : 1.f - FMath::SmoothStep(0.f, 1.f, (Part - 0.25f) / 0.75f);
	}
	if (ClashCutAt >= 0.f) Bounce *= 1.f - FMath::SmoothStep(0.f, 1.f, (Since - ClashCutAt) / FMath::Max(CutFade, 0.01f));
	FVector Away[2] = {FVector::ZeroVector, FVector::ZeroVector};
	if (Bounce > 0.f)
	{
		const FVector Apart = (Fighters[1]->GetActorLocation() - Fighters[0]->GetActorLocation()).GetSafeNormal2D();
		const float Size = CVarDuelClashBounce.GetValueOnGameThread();
		Away[1] = (Apart + FVector(0.f, 0.f, 0.6f)).GetSafeNormal() * Size * Bounce;
		Away[0] = (-Apart + FVector(0.f, 0.f, 0.3f)).GetSafeNormal() * Size * 0.4f * Bounce;
	}
	for (int32 i = 0; i < 2; ++i)
	{
		USkeletalMeshComponent* Mesh = Fighters[i] ? Fighters[i]->GetMesh() : nullptr;
		if (UDuelAnimInstance* Instance = Mesh ? Cast<UDuelAnimInstance>(Mesh->GetAnimInstance()) : nullptr)
		{
			const FVector World = Mesh->GetComponentTransform().TransformVectorNoScale(ClashLocal[i]) * Weight + Away[i];
			if (Bounce > 0.f) Instance->SetClash(Mesh->GetComponentTransform().InverseTransformVectorNoScale(World), 1.f);
			else Instance->SetClash(ClashLocal[i], Weight);
			ClashApplied[i] = World;
		}
		else ClashApplied[i] = FVector::ZeroVector;
	}
	if (bDone)
	{
		UE_LOG(LogTemp, Display, TEXT("DuelMetric clashend parry=%d gap=%.0f held_gap=%.0f natural_min=%.0f natural_at=%.0fms"), bClashParry, ClashStartGap, ClashMinGap,
			ClashNaturalMin, ClashNaturalAt * 1000.f);
		ClashStart = -1.0;
		ClashApplied[0] = ClashApplied[1] = FVector::ZeroVector;
	}
}
