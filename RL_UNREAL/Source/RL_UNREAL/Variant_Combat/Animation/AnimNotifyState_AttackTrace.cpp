#include "AnimNotifyState_AttackTrace.h"

#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"

void UAnimNotifyState_AttackTrace::NotifyBegin(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation,
	float Duration, const FAnimNotifyEventReference& Event)
{
	if (ACombatCharacter* Character = Cast<ACombatCharacter>(Mesh->GetOwner()))
	{
		UE_LOG(LogCombatCharacter, Verbose, TEXT("Attack trace window: %s socket=%d"),
			*GetNameSafe(Animation), Mesh->DoesSocketExist(SourceBone));
		Character->BeginAttackTraceWindow(this, SourceBone);
	}
}

void UAnimNotifyState_AttackTrace::NotifyTick(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation,
	float DeltaTime, const FAnimNotifyEventReference& Event)
{
	if (ACombatCharacter* Character = Cast<ACombatCharacter>(Mesh->GetOwner()))
	{
		Character->TickAttackTraceWindow(this, SourceBone);
	}
}

void UAnimNotifyState_AttackTrace::NotifyEnd(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation,
	const FAnimNotifyEventReference& Event)
{
	if (ACombatCharacter* Character = Cast<ACombatCharacter>(Mesh->GetOwner()))
	{
		Character->EndAttackTraceWindow(this);
	}
}
