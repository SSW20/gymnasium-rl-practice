#pragma once
#include "Camera/CameraActor.h"
#include "CombatShowcase.generated.h"

class ACombatCharacter;
class UBossLockstepComponent;
UCLASS()
class ACombatShowcase : public ACameraActor
{
	GENERATED_BODY()
protected:
	virtual void BeginPlay() override;
private:
	// 0: combined, 1: dodge, 2: directional hits, 3: guard, 4: parry, 5: paired deflect, 6: attack parry.
	UPROPERTY(EditAnywhere, Category="Showcase", meta=(ClampMin="0", ClampMax="6"))
	int32 ShowcaseMode = 0;
	void Next();
	void Label(const FString& Text);
	void NextTrainingExchange();
	UFUNCTION() void ApplyTrainingAction(int32 DecisionId, int32 Action);
	UFUNCTION() void EndTraining(int32 DecisionId);
	UPROPERTY() TObjectPtr<UBossLockstepComponent> TrainingLink;
	int32 PreviousTrainingId = 0;
	float TrainingHealth = 0.f;
	float TrainingPosture = 0.f;
	int32 Scene = -1;
	TOptional<FVector> DeflectStart;
	FVector AttackerStart;
	FVector TargetStart;
	UPROPERTY() TObjectPtr<ACombatCharacter> Attacker;
	UPROPERTY() TObjectPtr<ACombatCharacter> Target;
	FTimerHandle NextTimer, InputTimer, AttackTimer, SpeedTimer;
	float AttackParryInputTime = 0.f;
	float SourceHealthBeforeParry = 0.f;
	UFUNCTION() void Parried(AActor* Source);
};
