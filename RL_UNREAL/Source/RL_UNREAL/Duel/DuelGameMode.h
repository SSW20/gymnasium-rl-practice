#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Duel/DuelRules.h"
#include "DuelGameMode.generated.h"

class ACombatCharacter;
class ADuelBossController;

/**
 * Playable duel: you (third person, same moves as the boss) against the boss driven by the trained Q table through a
 * Behavior Tree. Spawns the sky/sun, the boss and its AI controller, tracks the result and reloads the level after
 * a fight. Inert when the project runs as a training harness (-BossLockstepPort / -RuleBoss / -BossOpeningTable).
 */
UCLASS()
class ADuelGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	ADuelGameMode();

	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;

	DuelRules::FFighterLog PlayerLog;
	DuelRules::FFighterLog BossLog;

	UPROPERTY(Transient) TObjectPtr<ACombatCharacter> Boss;
	UPROPERTY(Transient) TObjectPtr<ADuelBossController> BossBrain;

	/** "" while fighting, otherwise the banner shown by the HUD. */
	FString Banner;
	ACombatCharacter* PlayerCharacter() const;
	void Restart();

private:
	bool bHarness = false;
	bool bOver = false;
	double OverAt = 0.0;
	void SpawnScenery();
	void SpawnBoss();
};
