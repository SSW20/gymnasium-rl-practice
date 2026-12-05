#include "Duel/DuelBTNodes.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "Duel/DuelBossController.h"

namespace
{
ADuelBossController* BossOf(UBehaviorTreeComponent& OwnerComp)
{
	return Cast<ADuelBossController>(OwnerComp.GetAIOwner());
}
}

UBTDecorator_DuelCondition::UBTDecorator_DuelCondition()
{
	NodeName = TEXT("Duel condition");
}

bool UBTDecorator_DuelCondition::CalculateRawConditionValue(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory) const
{
	ADuelBossController* Boss = BossOf(OwnerComp);
	if (!Boss) return false;
	switch (Condition)
	{
	case EDuelCondition::ChainPoint: return Boss->IsChainPoint();
	case EDuelCondition::Blocked: return Boss->IsBlocked();
	case EDuelCondition::Cooldown: return Boss->InCooldown();
	case EDuelCondition::Threat: return Boss->IsThreat();
	}
	return false;
}

FString UBTDecorator_DuelCondition::GetStaticDescription() const
{
	return FString::Printf(TEXT("%s"), *UEnum::GetDisplayValueAsText(Condition).ToString());
}

UBTTask_DuelAct::UBTTask_DuelAct()
{
	NodeName = TEXT("Duel action");
	bNotifyTick = true;
}

EBTNodeResult::Type UBTTask_DuelAct::ExecuteTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory)
{
	ADuelBossController* Boss = BossOf(OwnerComp);
	if (!Boss) return EBTNodeResult::Failed;
	switch (Act)
	{
	case EDuelAct::Chain: Boss->DoChain(); return EBTNodeResult::Succeeded;
	case EDuelAct::Defend: Boss->DoDefend(); return EBTNodeResult::Succeeded;
	case EDuelAct::Opening: Boss->DoOpening(); return EBTNodeResult::Succeeded;
	case EDuelAct::Hold: return Boss->DoHold(0.f) ? EBTNodeResult::Succeeded : EBTNodeResult::InProgress;
	}
	return EBTNodeResult::Failed;
}

void UBTTask_DuelAct::TickTask(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
	if (Act != EDuelAct::Hold) return;
	ADuelBossController* Boss = BossOf(OwnerComp);
	if (!Boss || Boss->DoHold(DeltaSeconds)) FinishLatentTask(OwnerComp, EBTNodeResult::Succeeded);
}

FString UBTTask_DuelAct::GetStaticDescription() const
{
	return UEnum::GetDisplayValueAsText(Act).ToString();
}
