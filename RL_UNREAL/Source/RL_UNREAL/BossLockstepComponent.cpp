#include "BossLockstepComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Async/Async.h"
#include "CombatCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "TimerManager.h"

namespace
{
// The worker owns its socket. The game thread can shut down the component independently.
int32 ReadAction(const FString& Request, int32 DecisionId)
{
	ISocketSubsystem* Network = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Network)
	{
		return INDEX_NONE;
	}
	TUniquePtr<FSocket, FSocketDeleter> Socket(Network->CreateSocket(NAME_Stream, TEXT("BossLockstep"), FName(TEXT("IPv4"))),
		FSocketDeleter(Network));
	if (!Socket || !Socket->SetNonBlocking(true))
	{
		return INDEX_NONE;
	}
	const TSharedRef<FInternetAddr> Address = Network->CreateInternetAddr(FName(TEXT("IPv4")));
	Address->SetLoopbackAddress();
	int32 Port = 8765;
	FParse::Value(FCommandLine::Get(), TEXT("BossLockstepPort="), Port);
	Address->SetPort(Port);
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	const auto WaitFor = [&Socket, Deadline](ESocketWaitConditions::Type Condition)
	{
		const double Remaining = Deadline - FPlatformTime::Seconds();
		return Remaining > 0 && Socket->Wait(Condition, FTimespan::FromSeconds(Remaining));
	};
	Socket->Connect(*Address);

	FTCHARToUTF8 Bytes(*Request);
	for (int32 Offset = 0; Offset < Bytes.Length();)
	{
		int32 Sent = 0;
		if (!WaitFor(ESocketWaitConditions::WaitForWrite)
			|| !Socket->Send(reinterpret_cast<const uint8*>(Bytes.Get()) + Offset, Bytes.Length() - Offset, Sent)
			|| Sent <= 0)
		{
			return INDEX_NONE;
		}
		Offset += Sent;
	}

	FString Reply;
	while (Reply.Len() < 64 && WaitFor(ESocketWaitConditions::WaitForRead))
	{
		uint8 Buffer[64];
		int32 Received = 0;
		if (!Socket->Recv(Buffer, sizeof(Buffer), Received) || Received <= 0)
		{
			break;
		}
		for (int32 Index = 0; Index < Received; ++Index)
		{
			if (Buffer[Index] == '\n')
			{
				FString IdText, ActionText;
				int32 Id = 0, Action = INDEX_NONE;
				if (Reply.Split(TEXT(" "), &IdText, &ActionText)
					&& LexTryParseString(Id, *IdText) && Id == DecisionId
					&& LexTryParseString(Action, *ActionText))
				{
					return Action;
				}
				return INDEX_NONE;
			}
			if (Reply.Len() >= 64 || Buffer[Index] > 127)
			{
				return INDEX_NONE;
			}
			Reply.AppendChar(static_cast<TCHAR>(Buffer[Index]));
		}
	}
	return INDEX_NONE;
}
}

bool UBossLockstepComponent::RequestAction(const TArray<int32>& StateRow, const TArray<bool>& AllowedActions)
{
	return SendRequest(StateRow, AllowedActions, FString());
}

bool UBossLockstepComponent::RequestTrainingAction(const TArray<int32>& Row, const FString& PreviousResult)
{
	return SendRequest(Row, {true, true, true, true, true}, TEXT(" ") + PreviousResult);
}

bool UBossLockstepComponent::RequestDuelAction(const TArray<int32>& Row, const TArray<bool>& Mask, const FString& Transition)
{
	return SendRequest(Row, Mask, TEXT(" ") + Transition, Mask.Num() == 23);
}

bool UBossLockstepComponent::SendRequest(const TArray<int32>& StateRow, const TArray<bool>& AllowedActions, const FString& Suffix, bool bOpening)
{
	UWorld* World = GetWorld();
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	// Row limits per table: opening (23 actions), defense (5), mix-up (3, BossDuel -MixDecisions).
	static const int32 Limits[3][4] = {{4, 4, 10, 48}, {4, 9, 3, 9}, {4, 4, 3, 8}};
	const int32 Kind = bOpening ? 0 : AllowedActions.Num() == 3 ? 2 : 1;
	bool bRowOk = StateRow.Num() == 4;
	for (int32 i = 0; bRowOk && i < 4; ++i) bRowOk = StateRow[i] >= 0 && StateRow[i] < Limits[Kind][i];
	if (!World || !Controller || bWaitingForAction || UGameplayStatics::IsGamePaused(World)
		|| !bRowOk || AllowedActions.Num() != (Kind == 0 ? 23 : Kind == 1 ? 5 : 3) || !AllowedActions.Contains(true)
		|| !UGameplayStatics::SetGamePaused(World, true))
	{
		return false;
	}
	bWaitingForAction = true;
	PausedGameTime = World->GetTimeSeconds();
	const int32 DecisionId = ++LastDecisionId;
	FString Mask;
	for (bool bAllowed : AllowedActions)
	{
		Mask.AppendChar(bAllowed ? TEXT('1') : TEXT('0'));
	}
	const FString Request = FString::Printf(TEXT("%d %d %d %d %d %s%s\n"),
		DecisionId, StateRow[0], StateRow[1], StateRow[2], StateRow[3], *Mask, *Suffix);
	auto Result = MakeShared<TFuture<int32>>(Async(EAsyncExecution::ThreadPool,
		[Request, DecisionId] { return ReadAction(Request, DecisionId); }));

	PollHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(
		this, [this, Result, DecisionId, AllowedActions](float)
		{
			if (!Result->IsReady())
			{
				return true;
			}
			PollHandle.Reset();
			Complete(DecisionId, Result->Get(), AllowedActions);
			return false;
		}));
	return true;
}

void UBossLockstepComponent::Complete(int32 DecisionId, int32 Action, const TArray<bool>& AllowedActions)
{
	bWaitingForAction = false;
	UE_LOG(LogTemp, Display, TEXT("BossLockstep id=%d action=%d pausedGameSeconds=%.6f"),
		DecisionId, Action, GetWorld()->GetTimeSeconds() - PausedGameTime);
	UGameplayStatics::SetGamePaused(GetWorld(), false);
	if (AllowedActions.IsValidIndex(Action) && AllowedActions[Action])
	{
		OnAction.Broadcast(DecisionId, Action);
	}
	else
	{
		OnFailure.Broadcast(DecisionId);
	}
}

void UBossLockstepComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bWaitingForAction)
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PollHandle);
		PollHandle.Reset();
		bWaitingForAction = false;
		UGameplayStatics::SetGamePaused(GetWorld(), false);
	}
	Super::EndPlay(EndPlayReason);
}

bool UBossLockstepComponent::RequestBackDodgeTest()
{
	OnAction.AddUniqueDynamic(this, &UBossLockstepComponent::PlayTestBackDodge);
	return RequestAction({1, 0, 0, 0}, {false, false, true, false, false});
}

void UBossLockstepComponent::PlayTestBackDodge(int32 DecisionId, int32 Action)
{
	ACombatCharacter* Boss = Cast<ACombatCharacter>(GetOwner());
	UAnimInstance* Anim = Boss ? Boss->GetMesh()->GetAnimInstance() : nullptr;
	if (Action != 2 || !Anim)
	{
		UE_LOG(LogTemp, Warning, TEXT("BossLockstep dodge test has no playable AnimInstance"));
		return;
	}
	UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr,
		TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Dodge/"
			"GhostSamurai_APose_Dodge_B_Root.GhostSamurai_APose_Dodge_B_Root"));
	if (!Sequence)
	{
		UE_LOG(LogTemp, Warning, TEXT("BossLockstep could not load the back-dodge sequence"));
		return;
	}
	UAnimMontage* Montage = Boss->PlayDodge(Sequence);
	if (!Montage || !Anim->Montage_IsPlaying(Montage))
	{
		UE_LOG(LogTemp, Warning, TEXT("BossLockstep could not start the back-dodge montage"));
		return;
	}
	UE_LOG(LogTemp, Display, TEXT("BossLockstep dodge started: id=%d actor=%s sequence=%s"),
		DecisionId, *Boss->GetName(), *Sequence->GetName());

	const FVector Start = Boss->GetActorLocation();
	const FVector Forward = Boss->GetActorForwardVector();
	FOnMontageEnded Ended;
	Ended.BindWeakLambda(this, [this, DecisionId, Start, Forward](UAnimMontage*, bool bInterrupted)
	{
		const FVector Move = GetOwner()->GetActorLocation() - Start;
		UE_LOG(LogTemp, Display, TEXT("BossLockstep dodge ended: id=%d interrupted=%d backwardCm=%.2f"),
			DecisionId, bInterrupted, -FVector::DotProduct(Move, Forward));
	});
	Anim->Montage_SetEndDelegate(Ended, Montage);

	// Opt-in probes exercise the damage receiver during the same live dodge.
	if (FParse::Param(FCommandLine::Get(), TEXT("BossDodgeDamageProbe")))
	{
		for (const float Delay : {0.25f, 0.60f})
		{
			FTimerHandle Timer;
			GetWorld()->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(Boss,
				[Boss, Dodge = TWeakObjectPtr<UAnimMontage>(Montage), Delay]
				{
					const UAnimInstance* Instance = Boss->GetMesh()->GetAnimInstance();
					const float Position = Instance && Dodge.IsValid() ? Instance->Montage_GetPosition(Dodge.Get()) : 0.0f;
					const bool bImmune = Boss->IsDodgeInvulnerable();
					Boss->ApplyDamage(0.25f, nullptr, Boss->GetActorLocation(), FVector::ZeroVector);
					UE_LOG(LogTemp, Display, TEXT("Boss dodge probe: delay=%.2f montage=%.3f immune=%d activeAfter=%s"),
						Delay, Position, bImmune, *GetNameSafe(Instance ? Instance->GetCurrentActiveMontage() : nullptr));
				}), Delay, false);
		}
	}
}

static FAutoConsoleCommandWithWorldAndArgs LockstepDodgeTest(
	TEXT("Boss.LockstepDodge"), TEXT("Request a back dodge on the test boss. Optional argument: actor object name."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World || !World->IsGameWorld())
		{
			return;
		}
		// The default is the placed actor referenced by the level's Attack04 test.
		const FName BossName(Args.IsEmpty() ? TEXT("BP_CombatCharacter_C_UAID_00E012379334481A03_1741258964") : *Args[0]);
		ACharacter* Boss = nullptr;
		for (TActorIterator<ACharacter> It(World); It; ++It)
		{
			if (It->GetFName() == BossName && !It->IsPlayerControlled())
			{
				Boss = *It;
				break;
			}
		}
		if (!Boss)
		{
			UE_LOG(LogTemp, Warning, TEXT("BossLockstep dodge test could not find actor %s"), *BossName.ToString());
			return;
		}
		const FName TestName(TEXT("LockstepDodgeTest"));
		auto* Component = FindObjectFast<UBossLockstepComponent>(Boss, TestName);
		if (!Component)
		{
			Component = NewObject<UBossLockstepComponent>(Boss, TestName);
			Component->RegisterComponent();
		}
		if (!Component->RequestBackDodgeTest())
		{
			UE_LOG(LogTemp, Warning, TEXT("BossLockstep dodge request could not start"));
		}
	}));

// Run from the in-game console. This keeps the test independent of combat assets.
static FAutoConsoleCommandWithWorld LockstepSmoke(
	TEXT("Boss.LockstepSmoke"), TEXT("Request one defense action from the local Python process."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World && World->IsGameWorld())
		{
			AActor* Owner = World->SpawnActor<AActor>();
			if (Owner)
			{
				auto* Component = NewObject<UBossLockstepComponent>(Owner);
				Component->RegisterComponent();
				if (!Component->RequestAction({1, 0, 0, 0}, {true, true, true, true, true}))
				{
					UE_LOG(LogTemp, Warning, TEXT("BossLockstep could not start"));
				}
			}
		}
	}));
