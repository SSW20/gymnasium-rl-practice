#include "Duel/DuelHUD.h"

#include "CombatCharacter.h"
#include "Duel/DuelBossController.h"
#include "Duel/DuelGameMode.h"
#include "Duel/DuelPlayerController.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

void ADuelHUD::Bar(float X, float Y, float Width, float Fraction, const FLinearColor& Fill, float Height)
{
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), X - 2.f, Y - 2.f, Width + 4.f, Height + 4.f);
	DrawRect(Fill, X, Y, Width * FMath::Clamp(Fraction, 0.f, 1.f), Height);
}

void ADuelHUD::StaminaBar(float X, float Y, float Width, const DuelRules::FFighterLog& Log)
{
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bFlash = Now - Log.StaminaDeniedAt < 0.5 && FMath::Frac(Now * 6.0) < 0.5;
	const bool bResting = Now < Log.StaminaRestUntil;
	const FLinearColor Fill = bFlash ? FLinearColor(0.95f, 0.15f, 0.1f) : bResting ? FLinearColor(0.2f, 0.5f, 0.45f) : FLinearColor(0.3f, 0.85f, 0.7f);
	Bar(X, Y, Width * 0.75f, Log.Stamina / DuelRules::MaxStamina(Log), Fill, 7.f);
}

void ADuelHUD::DrawHUD()
{
	Super::DrawHUD();
	const ADuelGameMode* Gm = GetWorld() ? Cast<ADuelGameMode>(GetWorld()->GetAuthGameMode()) : nullptr;
	if (!Gm || !Canvas) return;
	const ACombatCharacter* Player = Gm->PlayerCharacter();
	const ACombatCharacter* Boss = Gm->Boss;
	const ADuelPlayerController* Controller_ = Cast<ADuelPlayerController>(PlayerOwner);
	const ADuelPlayerController* Controller = Controller_;
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float BarWidth = FMath::Min(420.f, W * 0.38f);

	static IConsoleVariable* MinGap = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.MinGap"));
	if (MinGap) const_cast<ADuelGameMode*>(Gm)->DrawnCloseLimit = MinGap->GetFloat() + 5.f; // "pressed together"
	if (Boss && Player) const_cast<ADuelGameMode*>(Gm)->NoteDrawnGap(FVector::Dist2D(Boss->GetActorLocation(), Player->GetActorLocation()));
	if (Boss)
	{
		DrawText(TEXT("BOSS  (tk23 Q-table, Behavior Tree)"), FLinearColor::White, W * 0.5f - BarWidth * 0.5f, 18.f, nullptr, 1.1f);
		Bar(W * 0.5f - BarWidth * 0.5f, 44.f, BarWidth, Boss->GetHealthForShowcase() / FMath::Max(1.f, Boss->GetDuelMaxHP()), FLinearColor(0.8f, 0.1f, 0.1f));
		Bar(W * 0.5f - BarWidth * 0.5f, 62.f, BarWidth, Boss->Posture / FMath::Max(1.f, Boss->MaxPosture), FLinearColor(0.95f, 0.7f, 0.1f));
		if (DuelRules::StaminaOn(true)) StaminaBar(W * 0.5f - BarWidth * 0.5f, 80.f, BarWidth, Gm->BossLog);
		if (Gm->BossBrain)
			DrawText(Gm->BossBrain->LastDecision, FLinearColor(1.f, 0.9f, 0.4f), W * 0.5f - BarWidth * 0.5f, 94.f, nullptr, 1.0f);
	}
	if (Controller_ && Boss)
	{
		// Lock-on indicator: a label under the boss bars, and a diamond over the boss while the lock is on.
		const bool bOn = Controller_->bLockOn;
		DrawText(bOn ? TEXT("LOCK-ON  [Tab]") : TEXT("FREE CAMERA  [Tab]"), bOn ? FLinearColor(1.f, 0.3f, 0.3f) : FLinearColor(0.8f, 0.8f, 0.8f),
			W * 0.5f - BarWidth * 0.5f, 114.f, nullptr, 1.0f);
		if (bOn)
		{
			const FVector2D At(Project(Boss->GetActorLocation() + FVector(0.f, 0.f, 110.f)));
			const FLinearColor Red(1.f, 0.25f, 0.25f);
			const float R = 16.f;
			DrawLine(At.X, At.Y - R, At.X + R, At.Y, Red, 3.f);
			DrawLine(At.X + R, At.Y, At.X, At.Y + R, Red, 3.f);
			DrawLine(At.X, At.Y + R, At.X - R, At.Y, Red, 3.f);
			DrawLine(At.X - R, At.Y, At.X, At.Y - R, Red, 3.f);
		}
	}
	if (DuelRules::StanceOn() && Player && Boss)
	{
		// Stance: the player's guard side, the boss's, and the side of the boss's next blow while it winds up (green when
		// the player's guard is already on that side, red when not; a blow down the middle is stopped by either side).
		const TCHAR* Names[2] = {TEXT("RIGHT"), TEXT("LEFT")};
		DrawText(FString::Printf(TEXT("GUARD  %s   [Z left / X right / flick]"), Names[Player->StanceSide]),
			Player->StanceSide == 1 ? FLinearColor(0.3f, 0.6f, 1.f) : FLinearColor(1.f, 0.3f, 0.25f), 30.f, H - 172.f, nullptr, 1.1f);
		DrawText(FString::Printf(TEXT("Boss guard: %s"), Names[Boss->StanceSide]), FLinearColor(0.85f, 0.85f, 0.85f),
			W * 0.5f + BarWidth * 0.5f - 150.f, 114.f, nullptr, 1.0f);
		float ToHit = 0.f;
		const int32 Need = DuelRules::IncomingSide(*Boss, &ToHit);
		static IConsoleVariable* ShowLead = IConsoleManager::Get().RegisterConsoleVariable(TEXT("duel.StanceShowLead"), 3.f,
			TEXT("duel.Stance: seconds before the boss's next hit its side appears over its head (3: from the start of the wind-up)."));
		if (Need > -2 && ToHit < ShowLead->GetFloat())
		{
			// Left blue, right red, middle white (per the user); a dim cue when the guard is already on that side.
			const bool bCovered = Need < 0 || Need == Player->StanceSide;
			FLinearColor Color = Need < 0 ? FLinearColor(0.95f, 0.95f, 0.95f) : Need == 1 ? FLinearColor(0.2f, 0.55f, 1.f) : FLinearColor(1.f, 0.2f, 0.15f);
			if (bCovered && Need >= 0) Color.A = 0.55f;
			const FString Label = Need < 0 ? FString(TEXT("| MIDDLE |")) : Need == 1 ? FString(TEXT("<<<  LEFT")) : FString(TEXT("RIGHT  >>>"));
			const FVector2D At(Project(Boss->GetActorLocation() + FVector(0.f, 0.f, 150.f)));
			const float Offset = Need < 0 ? -45.f : Need == 1 ? -150.f : 40.f;
			DrawText(Label, Color, At.X + Offset, At.Y - 40.f, nullptr, 1.8f);
		}
	}
	if (Player)
	{
		DrawText(TEXT("PLAYER"), FLinearColor::White, 30.f, H - 104.f, nullptr, 1.1f);
		Bar(30.f, H - 76.f, BarWidth, Player->GetHealthForShowcase() / FMath::Max(1.f, Player->GetDuelMaxHP()), FLinearColor(0.15f, 0.75f, 0.2f));
		Bar(30.f, H - 58.f, BarWidth, Player->Posture / FMath::Max(1.f, Player->MaxPosture), FLinearColor(0.95f, 0.7f, 0.1f));
		if (DuelRules::StaminaOn(false)) StaminaBar(30.f, H - 40.f, BarWidth, Gm->PlayerLog);
		// Special attacks (E cycles them): slots with a cooldown show a draining dark bar and the seconds left.
		float X = 130.f;
		DrawText(TEXT("E"), FLinearColor(1.f, 1.f, 1.f, 0.8f), X, H - 102.f, nullptr, 0.9f);
		X += 18.f;
		for (int32 Action = 12; Action <= 17; ++Action, X += 46.f)
		{
			const float Cool = DuelRules::Cooldown(Action);
			const float Left = DuelRules::CooldownLeft(GetWorld(), Gm->PlayerLog, Action);
			DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X, H - 102.f, 42.f, 16.f);
			if (Left > 0.f && Cool > 0.f) DrawRect(FLinearColor(0.55f, 0.2f, 0.2f, 0.9f), X, H - 102.f, 42.f * Left / Cool, 16.f);
			const FString Label = Left > 0.f ? FString::Printf(TEXT("%.1f"), Left) : FString::Printf(TEXT("SP%d%s"), Action - 11, Cool > 0.f ? TEXT("*") : TEXT(""));
			DrawText(Label, Left > 0.f ? FLinearColor(1.f, 0.6f, 0.6f) : FLinearColor(0.9f, 0.95f, 1.f), X + 4.f, H - 102.f, nullptr, 0.85f);
		}
	}
	DrawText(TEXT("WASD move (Shift run, Ctrl crouch) | LMB combo (click on to continue) | G light | E special (SP) | Q full combo | 1 2 3 starters | R F counter | RMB guard/parry | Space dodge | Tab lock-on | V 1st/3rd person | Enter restart"),
		FLinearColor(1.f, 1.f, 1.f, 0.75f), 30.f, H - 20.f, nullptr, 0.85f);
	if (Controller && !Controller->LastActionText.IsEmpty())
		DrawText(FString(TEXT("You: ")) + Controller->LastActionText, FLinearColor(0.6f, 1.f, 0.6f), 30.f, H - 126.f, nullptr, 1.0f);
	if (Controller && !Controller->StateText.IsEmpty())
		DrawText(Controller->StateText, FLinearColor(0.7f, 0.85f, 1.f), 30.f, H - 148.f, nullptr, 1.0f);
	if (!Gm->Banner.IsEmpty())
		DrawText(Gm->Banner, Gm->Banner == TEXT("VICTORY") ? FLinearColor(1.f, 0.85f, 0.2f) : FLinearColor(0.9f, 0.1f, 0.1f),
			// VICTORY under the boss HUD (at 40% it covered the fallen boss); YOU DIED in the empty band between the killer
			// (top) and the player's body (bottom) of the death camera.
			W * 0.5f - 130.f, Gm->Banner == TEXT("VICTORY") ? FMath::Max(H * 0.18f, 128.f) : H * 0.42f, nullptr, 4.f);
}
