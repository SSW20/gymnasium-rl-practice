#pragma once

#include "CoreMinimal.h"
#include "BehaviorTree/BTDecorator.h"
#include "BehaviorTree/BTTaskNode.h"
#include "DuelBTNodes.generated.h"

/** Conditions the boss tree switches on (all answered by ADuelBossController from the live fight). */
UENUM()
enum class EDuelCondition : uint8
{
	ChainPoint UMETA(DisplayName = "Combo decision point"),
	Blocked UMETA(DisplayName = "Groggy or playing a montage"),
	Cooldown UMETA(DisplayName = "Waiting for the next decision"),
	Threat UMETA(DisplayName = "Player hit incoming"),
};

UCLASS()
class UBTDecorator_DuelCondition : public UBTDecorator
{
	GENERATED_BODY()
public:
	UBTDecorator_DuelCondition();

	UPROPERTY(EditAnywhere, Category = "Duel")
	EDuelCondition Condition = EDuelCondition::ChainPoint;

	virtual bool CalculateRawConditionValue(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory) const override;
	virtual FString GetStaticDescription() const override;
};

UENUM()
enum class EDuelAct : uint8
{
	Chain UMETA(DisplayName = "Combo decision (table)"),
	Hold UMETA(DisplayName = "Move until next decision"),
	Defend UMETA(DisplayName = "Defend (defense table)"),
	Opening UMETA(DisplayName = "Choose action (opening table)"),
};

UCLASS()
class UBTTask_DuelAct : public UBTTaskNode
{
	GENERATED_BODY()
public:
	UBTTask_DuelAct();

	UPROPERTY(EditAnywhere, Category = "Duel")
	EDuelAct Act = EDuelAct::Opening;

	virtual EBTNodeResult::Type ExecuteTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory) override;
	virtual void TickTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;
	virtual FString GetStaticDescription() const override;
};
