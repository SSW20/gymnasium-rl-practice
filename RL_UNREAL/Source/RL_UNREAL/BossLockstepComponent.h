#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Ticker.h"
#include "BossLockstepComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBossLockstepAction, int32, DecisionId, int32, Action);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBossLockstepFailure, int32, DecisionId);

UCLASS(ClassGroup=(Combat), meta=(BlueprintSpawnableComponent))
class RL_UNREAL_API UBossLockstepComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	bool RequestBackDodgeTest();

	// true means the request was started. Exactly one reply or failure follows.
	UFUNCTION(BlueprintCallable, Category="Boss Lockstep")
	bool RequestAction(const TArray<int32>& StateRow, const TArray<bool>& AllowedActions);
	bool RequestTrainingAction(const TArray<int32>& Row, const FString& PreviousResult);
	bool RequestDuelAction(const TArray<int32>& Row, const TArray<bool>& Mask, const FString& Transition);

	UPROPERTY(BlueprintAssignable, Category="Boss Lockstep")
	FBossLockstepAction OnAction;

	UPROPERTY(BlueprintAssignable, Category="Boss Lockstep")
	FBossLockstepFailure OnFailure;

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	bool SendRequest(const TArray<int32>& StateRow, const TArray<bool>& AllowedActions, const FString& Suffix, bool bOpening = false);
	UFUNCTION()
	void PlayTestBackDodge(int32 DecisionId, int32 Action);

	void Complete(int32 DecisionId, int32 Action, const TArray<bool>& AllowedActions);
	FTSTicker::FDelegateHandle PollHandle;
	int32 LastDecisionId = 0;
	float PausedGameTime = 0;
	bool bWaitingForAction = false;
};
