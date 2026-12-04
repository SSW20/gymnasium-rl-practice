#include "Duel/DuelGameMode.h"

#include "CombatCharacter.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Duel/DuelBossController.h"
#include "Duel/DuelHUD.h"
#include "Duel/DuelPlayerController.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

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
}

void ADuelGameMode::StartPlay()
{
	Super::StartPlay();
	int32 Port = 0;
	bHarness = FParse::Value(FCommandLine::Get(), TEXT("BossLockstepPort="), Port) || FParse::Param(FCommandLine::Get(), TEXT("RuleBoss"));
	if (bHarness) return;
	SpawnScenery();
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
	World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator, Parameters);
	World->SpawnActor<AExponentialHeightFog>(FVector(0, 0, 0), FRotator::ZeroRotator, Parameters);
}

void ADuelGameMode::SpawnBoss()
{
	UClass* Fighter = LoadClass<ACombatCharacter>(nullptr, TEXT("/Game/Variant_Combat/Blueprints/BP_CombatCharacter.BP_CombatCharacter_C"));
	if (!Fighter) return;
	FActorSpawnParameters Parameters;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Boss = GetWorld()->SpawnActor<ACombatCharacter>(Fighter, BossSpot, FRotator::ZeroRotator, Parameters);
	if (!Boss) return;
	DuelRules::Prepare(*Boss);
	Boss->bUseControllerRotationYaw = false;
	BossBrain = GetWorld()->SpawnActor<ADuelBossController>(Parameters);
	if (BossBrain) BossBrain->Possess(Boss);
	if (ACombatCharacter* Player = PlayerCharacter()) DuelRules::Prepare(*Player);
}

void ADuelGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bHarness) return;
	ACombatCharacter* Player = PlayerCharacter();
	for (ACombatCharacter* Fighter : {Player, Boss.Get()})
		if (Fighter)
			if (UWidgetComponent* Bar = Fighter->FindComponentByClass<UWidgetComponent>()) Bar->SetVisibility(false);
	if (!Boss)
	{
		if (Player) SpawnBoss();
		return;
	}
	if (bOver)
	{
		if (GetWorld()->GetTimeSeconds() - OverAt > 4.0) Restart();
		return;
	}
	if (!Player) return;
	const bool bBossDown = Boss->GetHealthForShowcase() <= 0.f;
	const bool bPlayerDown = Player->GetHealthForShowcase() <= 0.f;
	if (bBossDown || bPlayerDown)
	{
		bOver = true;
		OverAt = GetWorld()->GetTimeSeconds();
		Banner = bBossDown && !bPlayerDown ? TEXT("VICTORY") : bPlayerDown && !bBossDown ? TEXT("YOU DIED") : TEXT("DRAW");
		UE_LOG(LogTemp, Display, TEXT("DuelResult %s boss=%.2f player=%.2f"), *Banner, Boss->GetHealthForShowcase(), Player->GetHealthForShowcase());
	}
}

void ADuelGameMode::Restart()
{
	UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this, true)));
}
