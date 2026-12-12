#include "Duel/DuelHUD.h"

#include "CombatCharacter.h"
#include "Duel/DuelBossController.h"
#include "Duel/DuelGameMode.h"
#include "Duel/DuelPlayerController.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

// Registered at load (it was registered on the first HUD draw, so setting it before Play did nothing).
static TAutoConsoleVariable<int32> CVarDuelShowMind(TEXT("duel.ShowMind"), 1,
	TEXT("1: the boss's mind panel (top right): what it weighs for its next move (trained value + what it learned from you), how it reads you, and its latest lessons."));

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

void ADuelHUD::MindPanel(const ADuelBossController& Brain, float W)
{
	// What the boss weighs (trained table value + what it learned from this player), how it reads the player, and the
	// lessons of its latest moves (green: worked, red: answered).
	const float X = W - 470.f;
	float Y = 140.f;
	// The panel fits what it shows (title, state, header, rows, reads, mix, learned, up to 5 lessons).
	const int32 LessonLines = FMath::Min(Brain.Lessons.Num(), 5);
	const float Height = 24.f + 20.f + 18.f + 19.f * Brain.MindTop.Num() + 6.f + 18.f + 20.f + 20.f + 17.f * LessonLines + 6.f;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 10.f, Y - 8.f, 460.f, Height);
	const FLinearColor Title(1.f, 0.85f, 0.4f), Dim(0.75f, 0.75f, 0.75f), Text(0.95f, 0.95f, 0.95f);
	const FLinearColor Good(0.4f, 1.f, 0.45f), Bad(1.f, 0.4f, 0.35f);
	const auto Name = [](int32 Action)
	{
		static const TCHAR* Moves[] = {TEXT("wait"), TEXT("approach"), TEXT("retreat"), TEXT("strafe left"), TEXT("strafe right")};
		FString N = Action < 5 ? Moves[Action] : DuelRules::OpeningAttacks[Action];
		N.ReplaceInline(TEXT("_ALL"), TEXT(""));
		return N;
	};
	DrawText(TEXT("BOSS MIND"), Title, X, Y, nullptr, 1.1f);
	Y += 24.f;
	DrawText(Brain.MindState, Dim, X, Y, nullptr, 0.85f);
	Y += 20.f;
	// Column headers at the value columns below.
	DrawText(TEXT("weighing"), Dim, X, Y, nullptr, 0.85f);
	DrawText(TEXT("trained"), Dim, X + 150.f, Y, nullptr, 0.85f);
	DrawText(TEXT("learned"), Dim, X + 210.f, Y, nullptr, 0.85f);
	DrawText(TEXT("again"), Dim, X + 270.f, Y, nullptr, 0.85f);
	DrawText(TEXT("total"), Dim, X + 330.f, Y, nullptr, 0.85f);
	Y += 18.f;
	const float Best = Brain.MindTop.Num() ? Brain.MindTop[0].Table + Brain.MindTop[0].Learned + Brain.MindTop[0].Again : 0.f;
	for (const ADuelBossController::FMindRow& Row : Brain.MindTop)
	{
		const bool bChosen = Row.Action == Brain.MindChosen;
		const float Total = Row.Table + Row.Learned + Row.Again;
		DrawText(FString::Printf(TEXT("%s %s"), bChosen ? TEXT(">") : TEXT(" "), *Name(Row.Action)), bChosen ? Title : Text, X, Y, nullptr, 0.95f);
		DrawText(FString::Printf(TEXT("%+.2f"), Row.Table), Text, X + 150.f, Y, nullptr, 0.95f);
		DrawText(FString::Printf(TEXT("%+.2f"), Row.Learned), Row.Learned > 0.02f ? Good : Row.Learned < -0.02f ? Bad : Dim, X + 210.f, Y, nullptr, 0.95f);
		// "again": the variety penalty of an attack used lately (duel.BossRepeatPenalty).
		DrawText(Row.Again < -0.02f ? FString::Printf(TEXT("%+.2f"), Row.Again) : FString(TEXT("  -")), Row.Again < -0.02f ? FLinearColor(1.f, 0.7f, 0.3f) : Dim,
			X + 270.f, Y, nullptr, 0.95f);
		DrawText(FString::Printf(TEXT("%+.2f"), Total), Text, X + 330.f, Y, nullptr, 0.95f);
		// Bar: this action's total against the best one's.
		const float Share = Best > 0.f ? FMath::Clamp(Total / Best, 0.f, 1.f) : Total >= Best ? 1.f : 0.3f;
		DrawRect(bChosen ? FLinearColor(1.f, 0.8f, 0.3f, 0.8f) : FLinearColor(0.6f, 0.6f, 0.6f, 0.6f), X + 390.f, Y + 4.f, 50.f * Share, 8.f);
		Y += 19.f;
	}
	Y += 6.f;
	static const TCHAR* Habits[] = {TEXT("still reading you"), TEXT("you lean on guard / parry"), TEXT("you lean on dodging")};
	DrawText(FString::Printf(TEXT("reads you: guard %d  dodge %d  nothing %d  -> %s"), Brain.Reactions(1), Brain.Reactions(2), Brain.Reactions(3),
		Habits[FMath::Clamp(Brain.Habit(), 0, 2)]), Text, X, Y, nullptr, 0.85f);
	Y += 18.f;
	static IConsoleVariable* Target = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.MixTarget"));
	static IConsoleVariable* Feint = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.MixFeintShare"));
	DrawText(FString::Printf(TEXT("mix-ups %d/%d   aim %.0f%% (base %.0f%%)   feints %.0f%% (base %.0f%%)"), Brain.MixShown(), Brain.MixCounted(),
		100.f * Brain.EffectiveMixTarget(), Target ? 100.f * Target->GetFloat() : 0.f, 100.f * Brain.EffectiveFeintShare(), Feint ? 100.f * Feint->GetFloat() : 0.f),
		Text, X, Y, nullptr, 0.85f);
	Y += 20.f;
	// What it has learned most about its attacks.
	const FDuelAdaptMemory& Memory = ADuelBossController::Adapt();
	TArray<int32> Moves;
	for (int32 A = 5; A < 23; ++A) if (FMath::Abs(Memory.Opening[A]) > 0.05f) Moves.Add(A);
	Moves.Sort([&Memory](int32 L, int32 R) { return FMath::Abs(Memory.Opening[L]) > FMath::Abs(Memory.Opening[R]); });
	FString Learned;
	for (int32 I = 0; I < FMath::Min(3, Moves.Num()); ++I)
		Learned += FString::Printf(TEXT("%s %+.2f (%d/%d)   "), *Name(Moves[I]), Memory.Opening[Moves[I]], Memory.Worked[Moves[I]], Memory.Worked[Moves[I]] + Memory.Failed[Moves[I]]);
	DrawText(FString::Printf(TEXT("learned (%d lessons): %s"), Memory.Lessons, Learned.IsEmpty() ? TEXT("nothing yet") : *Learned), Dim, X, Y, nullptr, 0.8f);
	Y += 20.f;
	const double Now = GetWorld()->GetTimeSeconds();
	for (int32 I = Brain.Lessons.Num() - 1, Shown = 0; I >= 0 && Shown < 5; --I, ++Shown, Y += 17.f)
	{
		const ADuelBossController::FLesson& Lesson = Brain.Lessons[I];
		FLinearColor Color = Lesson.Delta > 0.f ? Good : Bad;
		Color.A = FMath::Clamp(1.f - float(Now - Lesson.At) / 12.f, 0.35f, 1.f);
		const float Scale = Now - Lesson.At < 1.5 ? 1.0f : 0.85f; // the newest lesson pops briefly
		DrawText(Lesson.Text, Color, X, Y, nullptr, Scale);
	}
}

static TAutoConsoleVariable<int32> CVarDuelShowBrain(TEXT("duel.ShowBrain"), 1,
	TEXT("1: top-left BOSS BRAIN panel - one row per brain of duel.BossLadder (untrained, then training generations): Q values learned, and this session's share of its blows that hit / went into air, of your blows it stopped, rounds it won (B / Shift+B switch the boss's brain)."));

void ADuelHUD::BrainPanel(const ADuelBossController& Brain, float W, float H)
{
	const bool bUntrained = ADuelBossController::IsUntrained();
	if (CVarDuelShowBrain.GetValueOnGameThread() != 0)
	{
		// One row per brain of the ladder (untrained, then the generations): how much of its Q-table it learned and what it did
		// this session. Narrow: the boss's title starts at about 430 px on a 1280 px screen.
		TArray<FString> Steps = ADuelBossController::Ladder();
		const FString Current = ADuelBossController::CurrentModel();
		if (!Steps.Contains(Current)) Steps.Add(Current);
		const float X = 20.f, Col[6] = {X, X + 82.f, X + 150.f, X + 200.f, X + 250.f, X + 314.f};
		float Y = 14.f;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 8.f, Y - 6.f, 372.f, 62.f + 19.f * Steps.Num());
		DrawText(TEXT("BOSS BRAIN   [B] next  [Shift+B] back"), FLinearColor(1.f, 0.85f, 0.4f), X, Y, nullptr, 1.0f);
		Y += 24.f;
		const FLinearColor Head(0.65f, 0.65f, 0.65f);
		const TCHAR* Heads[6] = {TEXT("brain"), TEXT("Q learned"), TEXT("hit"), TEXT("air"), TEXT("stopped"), TEXT("won")};
		for (int32 K = 0; K < 6; ++K) DrawText(Heads[K], Head, Col[K], Y, nullptr, 0.8f);
		Y += 18.f;
		const auto Share = [](int32 Part, int32 Of) { return Of > 0 ? FString::Printf(TEXT("%.0f%%"), 100.f * Part / Of) : FString(TEXT("-")); };
		for (const FString& Model : Steps)
		{
			const bool bOn = Model == Current;
			const FDuelBrainStats& S = ADuelBossController::BrainStats(Model);
			const int32 Gen = ADuelBossController::Generation(Model);
			const int32 Learned = ADuelBossController::LearnedCount(Model);
			const FLinearColor Color = !bOn ? FLinearColor(0.6f, 0.6f, 0.6f) : Gen < 0 && Model == TEXT("untrained") ? FLinearColor(1.f, 0.5f, 0.45f) : FLinearColor(0.5f, 1.f, 0.55f);
			const FString Name = Model == TEXT("untrained") ? FString(TEXT("untrained")) : Gen >= 0 ? FString::Printf(TEXT("gen %d"), Gen) : Model;
			const FString Cells[6] = {FString(bOn ? TEXT("> ") : TEXT("  ")) + Name,
				Learned >= 1000 ? FString::Printf(TEXT("%.1fk"), Learned / 1000.f) : FString::FromInt(Learned),
				Share(S.BossHits, S.BossBlows), Share(S.BossWhiffs, S.BossBlows), Share(S.PlayerStopped, S.PlayerBlows),
				S.Rounds ? FString::Printf(TEXT("%d/%d"), S.BossWins, S.Rounds) : FString(TEXT("-"))};
			for (int32 K = 0; K < 6; ++K) DrawText(Cells[K], Color, Col[K], Y, nullptr, 0.85f);
			Y += 19.f;
		}
		DrawText(FString::Printf(TEXT("of %d Q-values | hit/air: its blows | stopped: yours"), ADuelBossController::TotalCount()),
			FLinearColor(0.6f, 0.7f, 0.9f), X, Y + 2.f, nullptr, 0.75f);
	}
	// The switch banner: 2.5 s, then fades out over 1 s (real time, so a hit stop does not hold it).
	const double Age = GetWorld()->GetRealTimeSeconds() - Brain.BrainBannerAt;
	if (Age >= 0.0 && Age < 3.5 && !Brain.BrainBanner.IsEmpty())
	{
		const float Alpha = Age < 2.5 ? 1.f : float(3.5 - Age);
		FLinearColor Color = bUntrained ? FLinearColor(1.f, 0.45f, 0.4f, Alpha) : FLinearColor(0.45f, 1.f, 0.5f, Alpha);
		float TW = 0.f, TH = 0.f, SW = 0.f, SH = 0.f;
		GetTextSize(Brain.BrainBanner, TW, TH, nullptr, 2.6f);
		GetTextSize(Brain.BrainBannerSub, SW, SH, nullptr, 1.3f);
		// Centred in the room left of the BOSS MIND panel (it is what people read right after a switch).
		const float CX = CVarDuelShowMind.GetValueOnGameThread() != 0 ? (W - 480.f) * 0.5f : W * 0.5f, Y = H * 0.27f;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f * Alpha), CX - FMath::Max(TW, SW) * 0.5f - 20.f, Y - 10.f, FMath::Max(TW, SW) + 40.f, TH + SH + 26.f);
		DrawText(Brain.BrainBanner, Color, CX - TW * 0.5f, Y, nullptr, 2.6f);
		DrawText(Brain.BrainBannerSub, FLinearColor(1.f, 1.f, 1.f, 0.9f * Alpha), CX - SW * 0.5f, Y + TH + 6.f, nullptr, 1.3f);
	}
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
		static IConsoleVariable* Model = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.BossModel"));
		if (ADuelBossController::IsUntrained())
			DrawText(TEXT("BOSS  (UNTRAINED: empty Q-table, random choices)"), FLinearColor(1.f, 0.6f, 0.55f), W * 0.5f - BarWidth * 0.5f, 18.f, nullptr, 1.1f);
		else
			DrawText(FString::Printf(TEXT("BOSS  (%s Q-table%s, Behavior Tree)"), Model ? *Model->GetString() : TEXT("?"),
				ADuelBossController::AdaptOn() ? TEXT(" + live learning") : TEXT("")), FLinearColor::White, W * 0.5f - BarWidth * 0.5f, 18.f, nullptr, 1.1f);
		Bar(W * 0.5f - BarWidth * 0.5f, 44.f, BarWidth, Boss->GetHealthForShowcase() / FMath::Max(1.f, Boss->GetDuelMaxHP()), FLinearColor(0.8f, 0.1f, 0.1f));
		Bar(W * 0.5f - BarWidth * 0.5f, 62.f, BarWidth, Boss->Posture / FMath::Max(1.f, Boss->MaxPosture), FLinearColor(0.95f, 0.7f, 0.1f));
		if (DuelRules::StaminaOn(true)) StaminaBar(W * 0.5f - BarWidth * 0.5f, 80.f, BarWidth, Gm->BossLog);
		if (Gm->BossBrain)
			// Once the fight is over the last decision is stale ("chain 1: keep combo" over a fallen player).
			DrawText(Gm->IsOver() ? FString(Boss->GetHealthForShowcase() > 0.f ? TEXT("victorious") : TEXT("defeated")) : Gm->BossBrain->LastDecision,
				FLinearColor(1.f, 0.9f, 0.4f), W * 0.5f - BarWidth * 0.5f, 94.f, nullptr, 1.0f);
	}
	if (Boss && Gm->BossBrain && CVarDuelShowMind.GetValueOnGameThread() != 0) MindPanel(*Gm->BossBrain, W);
	if (Boss && Gm->BossBrain) BrainPanel(*Gm->BossBrain, W, H);
	if (Controller_ && Boss && !Gm->IsOver()) // after the fight the death camera frames the boss under these labels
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
	DrawText(TEXT("WASD move (Shift run, Ctrl crouch) | LMB combo (click on to continue) | G light | E special (SP) | Q full combo | 1 2 3 starters | R F counter | RMB guard/parry | Space dodge | Tab lock-on | V 1st/3rd person | B boss brain (next generation) | Enter restart"),
		FLinearColor(1.f, 1.f, 1.f, 0.75f), 30.f, H - 20.f, nullptr, 0.85f);
	if (Controller && !Controller->LastActionText.IsEmpty() && !Gm->IsOver())
		DrawText(FString(TEXT("You: ")) + Controller->LastActionText, FLinearColor(0.6f, 1.f, 0.6f), 30.f, H - 126.f, nullptr, 1.0f);
	if (Controller && !Controller->StateText.IsEmpty())
		DrawText(Controller->StateText, FLinearColor(0.7f, 0.85f, 1.f), 30.f, H - 148.f, nullptr, 1.0f);
	if (!Gm->Banner.IsEmpty())
		DrawText(Gm->Banner, Gm->Banner == TEXT("VICTORY") ? FLinearColor(1.f, 0.85f, 0.2f) : FLinearColor(0.9f, 0.1f, 0.1f),
			// VICTORY under the boss HUD (at 40% it covered the fallen boss); YOU DIED in the empty band between the killer
			// (top) and the player's body (bottom) of the death camera.
			W * 0.5f - 130.f, Gm->Banner == TEXT("VICTORY") ? FMath::Max(H * 0.18f, 128.f) : H * 0.42f, nullptr, 4.f);
}
