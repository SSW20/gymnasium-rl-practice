#pragma once

#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "AnimNotifyState_AttackTrace.generated.h"

UCLASS(meta=(DisplayName="Attack Trace Window"))
class UAnimNotifyState_AttackTrace : public UAnimNotifyState
{
	GENERATED_BODY()

public:
	virtual void NotifyBegin(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation,
		float Duration, const FAnimNotifyEventReference& Event) override;
	virtual void NotifyTick(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation,
		float DeltaTime, const FAnimNotifyEventReference& Event) override;
	virtual void NotifyEnd(USkeletalMeshComponent* Mesh, UAnimSequenceBase* Animation,
		const FAnimNotifyEventReference& Event) override;

private:
	UPROPERTY(EditAnywhere, Category="Attack")
	FName SourceBone = TEXT("ik_hand_gun");
};
