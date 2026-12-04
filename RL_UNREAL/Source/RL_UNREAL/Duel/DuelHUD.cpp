#include "Duel/DuelHUD.h"

#include "CombatCharacter.h"
#include "Duel/DuelBossController.h"
#include "Duel/DuelGameMode.h"
#include "Duel/DuelPlayerController.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"

void ADuelHUD::Bar(float X, float Y, float Width, float Fraction, const FLinearColor& Fill)
{
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), X - 2.f, Y - 2.f, Width + 4.f, 16.f);
	DrawRect(Fill, X, Y, Width * FMath::Clamp(Fraction, 0.f, 1.f), 12.f);
}

void ADuelHUD::DrawHUD()
{
	Super::DrawHUD();
	const ADuelGameMode* Gm = GetWorld() ? Cast<ADuelGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
	if (!Gm || !Canvas) return;
	const ACombatCharacter* Player = Gm->PlayerCharacter();
	const ACombatCharacter* Boss = Gm->Boss;
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float BarWidth = FMath::Min(420.f, W * 0.38f);

	if (Boss)
	{
		DrawText(TEXT("BOSS  (tk23 Q-table, Behavior Tree)"), FLinearColor::White, W * 0.5f - BarWidth * 0.5f, 18.f, nullptr, 1.1f);
		Bar(W * 0.5f - BarWidth * 0.5f, 44.f, BarWidth, Boss->GetHealthForShowcase() / FMath::Max(1.f, 5.f), FLinearColor(0.8f, 0.1f, 0.1f));
		Bar(W * 0.5f - BarWidth * 0.5f, 62.f, BarWidth, Boss->Posture / FMath::Max(1.f, Boss->MaxPosture), FLinearColor(0.95f, 0.7f, 0.1f));
		if (Gm->BossBrain)
			DrawText(Gm->BossBrain->LastDecision, FLinearColor(1.f, 0.9f, 0.4f), W * 0.5f - BarWidth * 0.5f, 82.f, nullptr, 1.0f);
	}
	if (Player)
	{
		DrawText(TEXT("PLAYER"), FLinearColor::White, 30.f, H - 90.f, nullptr, 1.1f);
		Bar(30.f, H - 62.f, BarWidth, Player->GetHealthForShowcase() / 5.f, FLinearColor(0.15f, 0.75f, 0.2f));
		Bar(30.f, H - 44.f, BarWidth, Player->Posture / FMath::Max(1.f, Player->MaxPosture), FLinearColor(0.95f, 0.7f, 0.1f));
	}
	const ADuelPlayerController* Controller = Cast<ADuelPlayerController>(PlayerOwner);
	DrawText(TEXT("WASD move | LMB light | E heavy | Q full combo | 1 2 3 starters | R F counter | RMB guard/parry | Space dodge | Tab lock-on | Enter restart"),
		FLinearColor(1.f, 1.f, 1.f, 0.75f), 30.f, H - 20.f, nullptr, 0.85f);
	if (Controller && !Controller->LastActionText.IsEmpty())
		DrawText(FString(TEXT("You: ")) + Controller->LastActionText, FLinearColor(0.6f, 1.f, 0.6f), 30.f, H - 112.f, nullptr, 1.0f);
	if (!Gm->Banner.IsEmpty())
		DrawText(Gm->Banner, Gm->Banner == TEXT("VICTORY") ? FLinearColor(1.f, 0.85f, 0.2f) : FLinearColor(0.9f, 0.1f, 0.1f),
			W * 0.5f - 130.f, H * 0.4f, nullptr, 4.f);
}
