#include "Duel/DuelHUD.h"

#include "CombatCharacter.h"
#include "Duel/DuelBossController.h"
#include "Duel/DuelGameMode.h"
#include "Duel/DuelPlayerController.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "CanvasItem.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "HAL/IConsoleManager.h"

// Registered at load (it was registered on the first HUD draw, so setting it before Play did nothing).
static TAutoConsoleVariable<int32> CVarDuelShowMind(TEXT("duel.ShowMind"), 1,
	TEXT("1: the boss's mind panel (top right): what it weighs for its next move (trained value + what it learned from you), how it reads you, and its latest lessons."));

static TAutoConsoleVariable<int32> CVarDuelHudAnalysis(TEXT("duel.HudAnalysis"), 0,
	TEXT("0: only what a fight needs (bars, special attacks). 1: also the boss's mind and brain panels, its last decision, its stamina and what you did (H switches)."));
static TAutoConsoleVariable<float> CVarDuelHudHelp(TEXT("duel.HudHelp"), 12.f,
	TEXT("Seconds the controls stay on screen after the first round starts (they are always there in the analysis view)."));

float ADuelHUD::Label(const FString& Text, float X, float Y, float Px, const FLinearColor& Color, float Align, bool bBold)
{
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", FMath::Max(6, FMath::RoundToInt(Px * 0.75f)));
	const float Width = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font).X : 0.f;
	FCanvasTextItem Item(FVector2D(FMath::RoundToFloat(X - Width * Align), FMath::RoundToFloat(Y)), FText::FromString(Text), Font, Color);
	static TWeakObjectPtr<UFont> Runtime; // the canvas draws nothing without a font object; the Slate font above decides the look
	if (!Runtime.IsValid()) Runtime = LoadObject<UFont>(nullptr, TEXT("/Engine/EngineFonts/Roboto.Roboto"));
	Item.Font = Runtime.Get();
	Item.BlendMode = SE_BLEND_Translucent;
	Item.EnableShadow(FLinearColor(0.f, 0.f, 0.f, 0.75f * Color.A), FVector2D(1.f, 1.f));
	if (bBold) { Item.bOutlined = true; Item.OutlineColor = FLinearColor(0.f, 0.f, 0.f, 0.45f * Color.A); } // readable on a bright sky
	Canvas->DrawItem(Item);
	return Width;
}

void ADuelHUD::PanelText(const FString& Text, const FLinearColor& Color, float X, float Y, UFont* Font, float Scale)
{
	DrawText(Text, Color, PanelLeft + (X - PanelLeft) * PanelScale, Y * PanelScale, Font, Scale * PanelScale);
}

void ADuelHUD::PanelRect(const FLinearColor& Color, float X, float Y, float Width, float Height)
{
	DrawRect(Color, PanelLeft + (X - PanelLeft) * PanelScale, Y * PanelScale, Width * PanelScale, Height * PanelScale);
}

void ADuelHUD::Bar(float X, float Y, float Width, float Fraction, const FLinearColor& Fill, float Height)
{
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 1.f, Y - 1.f, Width + 2.f, Height + 2.f);
	DrawRect(Fill, X, Y, Width * FMath::Clamp(Fraction, 0.f, 1.f), Height);
}

void ADuelHUD::HealthBar(float X, float Y, float Width, float Fraction, float& Trail, double& HurtAt, const FLinearColor& Fill, float Height)
{
	Fraction = FMath::Clamp(Fraction, 0.f, 1.f);
	const double Now = GetWorld()->GetRealTimeSeconds();
	if (Fraction >= Trail) { Trail = Fraction; HurtAt = -1.0; }
	else if (HurtAt < 0.0) HurtAt = Now;
	else if (Now - HurtAt > 0.45) // the loss is held, then runs out
	{
		Trail = FMath::Max(Fraction, Trail - float(FApp::GetDeltaTime()) * 0.5f);
		if (Trail <= Fraction) HurtAt = -1.0;
	}
	Bar(X, Y, Width, Trail, FLinearColor(0.85f, 0.78f, 0.65f, 0.9f), Height);
	DrawRect(Fill, X, Y, Width * Fraction, Height);
	DrawRect(FLinearColor(1.f, 1.f, 1.f, 0.14f), X, Y, Width * Fraction, Height * 0.35f);
}

void ADuelHUD::PostureBar(float X, float Y, float Width, float Fraction, float Height)
{
	Fraction = FMath::Clamp(Fraction, 0.f, 1.f);
	const bool bLow = Fraction < 0.3f;
	const float Pulse = bLow ? 0.75f + 0.25f * FMath::Sin(GetWorld()->GetRealTimeSeconds() * 9.0) : 1.f;
	const FLinearColor Fill = bLow ? FLinearColor(1.f, 0.2f, 0.04f) * Pulse : FLinearColor(0.85f, 0.5f, 0.07f);
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 1.f, Y - 1.f, Width + 2.f, Height + 2.f);
	DrawRect(FLinearColor(Fill.R, Fill.G, Fill.B, 1.f), X + Width * (1.f - Fraction) * 0.5f, Y, Width * Fraction, Height);
	DrawRect(FLinearColor(1.f, 0.95f, 0.8f, 0.9f), X + Width * 0.5f - 1.f, Y - 2.f, 2.f, Height + 4.f);
}

void ADuelHUD::StaminaBar(float X, float Y, float Width, const DuelRules::FFighterLog& Log, float Height)
{
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bFlash = Now - Log.StaminaDeniedAt < 0.5 && FMath::Frac(Now * 6.0) < 0.5;
	const bool bResting = Now < Log.StaminaRestUntil;
	const FLinearColor Fill = bFlash ? FLinearColor(0.95f, 0.15f, 0.1f) : bResting ? FLinearColor(0.12f, 0.3f, 0.27f) : FLinearColor(0.2f, 0.6f, 0.5f);
	Bar(X, Y, Width, Log.Stamina / DuelRules::MaxStamina(Log), Fill, Height);
}

void ADuelHUD::Specials(float X, float Y, float S, const ADuelGameMode& Gm, int32 Next)
{
	const float Size = 22.f * S, Step = 27.f * S;
	X += Label(TEXT("E"), X, Y + 2.f * S, 14.f * S, FLinearColor(1.f, 1.f, 1.f, 0.85f), 0.f, true) + 8.f * S;
	for (int32 Action = 12; Action <= 17; ++Action, X += Step)
	{
		const float Cool = DuelRules::Cooldown(Action), Left = DuelRules::CooldownLeft(GetWorld(), Gm.PlayerLog, Action);
		const bool bCooling = Left > 0.f && Cool > 0.f, bNext = Action == Next && !bCooling;
		if (bNext) DrawRect(FLinearColor(1.f, 0.62f, 0.15f, 0.95f), X - 2.f, Y - 2.f, Size + 4.f, Size + 4.f);
		DrawRect(FLinearColor(0.02f, 0.02f, 0.025f, bNext ? 1.f : 0.6f), X, Y, Size, Size);
		if (bCooling)
		{
			const float Full = Size * (1.f - FMath::Clamp(Left / Cool, 0.f, 1.f));
			DrawRect(FLinearColor(0.5f, 0.5f, 0.5f, 0.35f), X, Y + Size - Full, Size, Full);
		}
		Label(bCooling ? FString::FromInt(FMath::CeilToInt(Left)) : FString::FromInt(Action - 11), X + Size * 0.5f, Y + 2.5f * S, 13.f * S,
			bCooling ? FLinearColor(1.f, 0.45f, 0.35f, 0.9f) : bNext ? FLinearColor(1.f, 0.85f, 0.5f) : FLinearColor(0.85f, 0.85f, 0.85f, 0.8f), 0.5f, bNext);
	}
}

void ADuelHUD::Potions(float X, float Y, float S, int32 Left, float Drinking)
{
	const FLinearColor Full(0.85f, 0.36f, 0.08f), Empty(0.12f, 0.12f, 0.12f);
	static IConsoleVariable* Count = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.Potions"));
	X += Label(TEXT("T"), X, Y + 2.f * S, 14.f * S, FLinearColor(1.f, 1.f, 1.f, 0.85f), 0.f, true) + 8.f * S;
	for (int32 I = 0; I < FMath::Clamp(Count ? Count->GetInt() : 5, 0, 10); ++I, X += 14.f * S)
	{
		// A gourd: a wide bulb, a small one, the neck. The one at the mouth empties from the top.
		const FLinearColor Color = I < Left ? Full : Empty;
		const struct { float W, Top, H; } Parts[] = {{3.f, 1.f, 3.f}, {6.f, 4.f, 6.f}, {10.f, 11.f, 10.f}};
		const float Gone = I == Left - 1 && Drinking > 0.f ? 21.f * FMath::Min(1.f, Drinking) : 0.f;
		for (const auto& P : Parts)
		{
			DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), X + (5.f - P.W * 0.5f) * S - 1.f, Y + P.Top * S - 1.f, P.W * S + 2.f, P.H * S + 2.f);
			DrawRect(P.Top < Gone ? Empty : Color, X + (5.f - P.W * 0.5f) * S, Y + P.Top * S, P.W * S, P.H * S);
		}
	}
}

void ADuelHUD::MindPanel(const ADuelBossController& Brain, float W)
{
	// What the boss weighs (trained table value + what it learned from this player), how it reads the player, and the
	// lessons of its latest moves (green: worked, red: answered).
	const float X = W - 470.f;
	float Y = 140.f;
	PanelLeft = W;
	// The panel fits what it shows (title, state, header, rows, reads, mix, learned, up to 5 lessons).
	const int32 LessonLines = FMath::Min(Brain.Lessons.Num(), 5);
	const float Height = 24.f + 20.f + 18.f + 19.f * Brain.MindTop.Num() + 6.f + 18.f + 20.f + 20.f + 17.f * LessonLines + 6.f;
	PanelRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 10.f, Y - 8.f, 460.f, Height);
	const FLinearColor Title(1.f, 0.85f, 0.4f), Dim(0.75f, 0.75f, 0.75f), Text(0.95f, 0.95f, 0.95f);
	const FLinearColor Good(0.4f, 1.f, 0.45f), Bad(1.f, 0.4f, 0.35f);
	const auto Name = [](int32 Action)
	{
		static const TCHAR* Moves[] = {TEXT("wait"), TEXT("approach"), TEXT("retreat"), TEXT("strafe left"), TEXT("strafe right")};
		FString N = Action < 5 ? Moves[Action] : DuelRules::OpeningAttacks[Action];
		N.ReplaceInline(TEXT("_ALL"), TEXT(""));
		return N;
	};
	PanelText(TEXT("BOSS MIND"), Title, X, Y, nullptr, 1.1f);
	Y += 24.f;
	PanelText(Brain.MindState, Dim, X, Y, nullptr, 0.85f);
	Y += 20.f;
	// Column headers at the value columns below.
	PanelText(TEXT("weighing"), Dim, X, Y, nullptr, 0.85f);
	PanelText(TEXT("trained"), Dim, X + 150.f, Y, nullptr, 0.85f);
	PanelText(TEXT("learned"), Dim, X + 210.f, Y, nullptr, 0.85f);
	PanelText(TEXT("again"), Dim, X + 270.f, Y, nullptr, 0.85f);
	PanelText(TEXT("total"), Dim, X + 330.f, Y, nullptr, 0.85f);
	Y += 18.f;
	const float Best = Brain.MindTop.Num() ? Brain.MindTop[0].Table + Brain.MindTop[0].Learned + Brain.MindTop[0].Again : 0.f;
	for (const ADuelBossController::FMindRow& Row : Brain.MindTop)
	{
		const bool bChosen = Row.Action == Brain.MindChosen;
		const float Total = Row.Table + Row.Learned + Row.Again;
		PanelText(FString::Printf(TEXT("%s %s"), bChosen ? TEXT(">") : TEXT(" "), *Name(Row.Action)), bChosen ? Title : Text, X, Y, nullptr, 0.95f);
		PanelText(FString::Printf(TEXT("%+.2f"), Row.Table), Text, X + 150.f, Y, nullptr, 0.95f);
		PanelText(FString::Printf(TEXT("%+.2f"), Row.Learned), Row.Learned > 0.02f ? Good : Row.Learned < -0.02f ? Bad : Dim, X + 210.f, Y, nullptr, 0.95f);
		// "again": the variety penalty of an attack used lately (duel.BossRepeatPenalty).
		PanelText(Row.Again < -0.02f ? FString::Printf(TEXT("%+.2f"), Row.Again) : FString(TEXT("  -")), Row.Again < -0.02f ? FLinearColor(1.f, 0.7f, 0.3f) : Dim,
			X + 270.f, Y, nullptr, 0.95f);
		PanelText(FString::Printf(TEXT("%+.2f"), Total), Text, X + 330.f, Y, nullptr, 0.95f);
		// Bar: this action's total against the best one's.
		const float Share = Best > 0.f ? FMath::Clamp(Total / Best, 0.f, 1.f) : Total >= Best ? 1.f : 0.3f;
		PanelRect(bChosen ? FLinearColor(1.f, 0.8f, 0.3f, 0.8f) : FLinearColor(0.6f, 0.6f, 0.6f, 0.6f), X + 390.f, Y + 4.f, 50.f * Share, 8.f);
		Y += 19.f;
	}
	Y += 6.f;
	static const TCHAR* Habits[] = {TEXT("still reading you"), TEXT("you lean on guard / parry"), TEXT("you lean on dodging")};
	PanelText(FString::Printf(TEXT("reads you: guard %d  dodge %d  nothing %d  -> %s"), Brain.Reactions(1), Brain.Reactions(2), Brain.Reactions(3),
		Habits[FMath::Clamp(Brain.Habit(), 0, 2)]), Text, X, Y, nullptr, 0.85f);
	Y += 18.f;
	static IConsoleVariable* Target = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.MixTarget"));
	static IConsoleVariable* Feint = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.MixFeintShare"));
	PanelText(FString::Printf(TEXT("mix-ups %d/%d   aim %.0f%% (base %.0f%%)   feints %.0f%% (base %.0f%%)"), Brain.MixShown(), Brain.MixCounted(),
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
	PanelText(FString::Printf(TEXT("learned (%d lessons): %s"), Memory.Lessons, Learned.IsEmpty() ? TEXT("nothing yet") : *Learned), Dim, X, Y, nullptr, 0.8f);
	Y += 20.f;
	const double Now = GetWorld()->GetTimeSeconds();
	for (int32 I = Brain.Lessons.Num() - 1, Shown = 0; I >= 0 && Shown < 5; --I, ++Shown, Y += 17.f)
	{
		const ADuelBossController::FLesson& Lesson = Brain.Lessons[I];
		FLinearColor Color = Lesson.Delta > 0.f ? Good : Bad;
		Color.A = FMath::Clamp(1.f - float(Now - Lesson.At) / 12.f, 0.35f, 1.f);
		const float Scale = Now - Lesson.At < 1.5 ? 1.0f : 0.85f; // the newest lesson pops briefly
		PanelText(Lesson.Text, Color, X, Y, nullptr, Scale);
	}
}

static TAutoConsoleVariable<int32> CVarDuelShowBrain(TEXT("duel.ShowBrain"), 1,
	TEXT("1: top-left BOSS BRAIN panel - one row per brain of duel.BossLadder (untrained, then training generations): Q values learned, and this session's share of its blows that hit / went into air, of your blows it stopped, rounds it won (B / Shift+B switch the boss's brain)."));

void ADuelHUD::BrainPanel(const ADuelBossController& Brain, float W, float H)
{
	const bool bUntrained = ADuelBossController::IsUntrained();
	PanelLeft = 0.f;
	if (CVarDuelHudAnalysis.GetValueOnGameThread() != 0 && CVarDuelShowBrain.GetValueOnGameThread() != 0)
	{
		// One row per brain of the ladder (untrained, then the generations): how much of its Q-table it learned and what it did
		// this session. Narrow: the boss's title starts at about 430 px on a 1280 px screen.
		const bool bRulesMap = ADuelBossController::IsRulesMap(GetWorld()); // one brain there, B does nothing
		TArray<FString> Steps = bRulesMap ? TArray<FString>() : ADuelBossController::Ladder();
		const FString Current = ADuelBossController::CurrentModel();
		if (!Steps.Contains(Current)) Steps.Add(Current);
		const float X = 20.f, Col[6] = {X, X + 82.f, X + 150.f, X + 200.f, X + 250.f, X + 314.f};
		float Y = 14.f;
		PanelRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 8.f, Y - 6.f, 372.f, 62.f + 19.f * Steps.Num());
		PanelText(bRulesMap ? TEXT("BOSS BRAIN") : TEXT("BOSS BRAIN   [B] next  [Shift+B] back"), FLinearColor(1.f, 0.85f, 0.4f), X, Y, nullptr, 1.0f);
		Y += 24.f;
		const FLinearColor Head(0.65f, 0.65f, 0.65f);
		const TCHAR* Heads[6] = {TEXT("brain"), TEXT("Q learned"), TEXT("hit"), TEXT("air"), TEXT("stopped"), TEXT("won")};
		for (int32 K = 0; K < 6; ++K) PanelText(Heads[K], Head, Col[K], Y, nullptr, 0.8f);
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
			for (int32 K = 0; K < 6; ++K) PanelText(Cells[K], Color, Col[K], Y, nullptr, 0.85f);
			Y += 19.f;
		}
		PanelText(FString::Printf(TEXT("of %d Q-values | hit/air: its blows | stopped: yours"), ADuelBossController::TotalCount()),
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
		const float CX = CVarDuelHudAnalysis.GetValueOnGameThread() != 0 && CVarDuelShowMind.GetValueOnGameThread() != 0 ? (W - 480.f * PanelScale) * 0.5f : W * 0.5f, Y = H * 0.27f;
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
	const ADuelPlayerController* Controller = Cast<ADuelPlayerController>(PlayerOwner);
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	// Everything is laid out for a 1280 x 720 screen and grows with it.
	const float S = FMath::Clamp(FMath::Min(W / 1280.f, H / 720.f), 0.6f, 3.f);
	PanelScale = FMath::Min(S, 1.25f);
	const bool bBlind = ADuelBossController::IsBlindMap(GetWorld()); // nothing may tell which boss this is
	const bool bAnalysis = CVarDuelHudAnalysis.GetValueOnGameThread() != 0 && !bBlind;
	const float BarWidth = 440.f * S, BossX = W * 0.5f - BarWidth * 0.5f;
	const FLinearColor Cream(0.93f, 0.88f, 0.78f);

	static IConsoleVariable* MinGap = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.MinGap"));
	if (MinGap) const_cast<ADuelGameMode*>(Gm)->DrawnCloseLimit = MinGap->GetFloat() + 5.f; // "pressed together"
	if (Boss && Player) const_cast<ADuelGameMode*>(Gm)->NoteDrawnGap(FVector::Dist2D(Boss->GetActorLocation(), Player->GetActorLocation()));
	if (Boss)
	{
		static IConsoleVariable* Skins = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.Skins"));
		Label(Skins && Skins->GetInt() != 0 ? TEXT("붉은 사무라이") : TEXT("보스"), W * 0.5f, 14.f * S, 17.f * S, Cream, 0.5f, true);
		HealthBar(BossX, 42.f * S, BarWidth, Boss->GetHealthForShowcase() / FMath::Max(1.f, Boss->GetDuelMaxHP()), BossTrail, BossHurtAt, FLinearColor(0.55f, 0.025f, 0.02f), 9.f * S);
		const float PostureWidth = BarWidth * 0.8f;
		PostureBar(W * 0.5f - PostureWidth * 0.5f, 58.f * S, PostureWidth, Boss->Posture / FMath::Max(1.f, Boss->MaxPosture), 5.f * S);
		if (bAnalysis)
		{
			if (DuelRules::StaminaOn(true)) StaminaBar(W * 0.5f - PostureWidth * 0.5f, 70.f * S, PostureWidth, Gm->BossLog, 3.f * S);
			static IConsoleVariable* Model = IConsoleManager::Get().FindConsoleVariable(TEXT("duel.BossModel"));
			const bool bUntrained = ADuelBossController::IsUntrained();
			Label(ADuelBossController::IsRules() ? FString(TEXT("RULE-BASED: hand-written rules, no Q-table")) : bUntrained ? FString(TEXT("UNTRAINED: empty Q-table, random choices"))
				: FString::Printf(TEXT("%s Q-table%s, Behavior Tree"), Model ? *Model->GetString() : TEXT("?"), ADuelBossController::AdaptOn() ? TEXT(" + live learning") : TEXT("")),
				W * 0.5f, 78.f * S, 12.f * S, bUntrained ? FLinearColor(1.f, 0.6f, 0.55f) : FLinearColor(0.8f, 0.8f, 0.8f), 0.5f);
			// Once the fight is over the last decision is stale ("chain 1: keep combo" over a fallen player).
			if (Gm->BossBrain) Label(Gm->IsOver() ? FString(Boss->GetHealthForShowcase() > 0.f ? TEXT("victorious") : TEXT("defeated")) : Gm->BossBrain->LastDecision,
				W * 0.5f, 95.f * S, 13.f * S, FLinearColor(1.f, 0.9f, 0.4f), 0.5f);
		}
	}
	if (bAnalysis && Boss && Gm->BossBrain && CVarDuelShowMind.GetValueOnGameThread() != 0 && !ADuelBossController::IsRules()) MindPanel(*Gm->BossBrain, W);
	if (Boss && Gm->BossBrain && !bBlind) BrainPanel(*Gm->BossBrain, W, H);
	if (Controller && Controller->bLockOn && Boss && !Gm->IsOver()) // after the fight the death camera frames the boss under the mark
	{
		const FVector At = Project(Boss->GetActorLocation() + FVector(0.f, 0.f, 25.f)); // on the chest
		if (At.Z > 0.f)
		{
			DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f), At.X - 4.f * S, At.Y - 4.f * S, 8.f * S, 8.f * S);
			DrawRect(FLinearColor(1.f, 0.9f, 0.8f, 0.95f), At.X - 2.5f * S, At.Y - 2.5f * S, 5.f * S, 5.f * S);
		}
	}
	if (DuelRules::StanceOn() && Player && Boss)
	{
		// Stance: the player's guard side, the boss's, and the side of the boss's next blow while it winds up (green when
		// the player's guard is already on that side, red when not; a blow down the middle is stopped by either side).
		const TCHAR* Names[2] = {TEXT("RIGHT"), TEXT("LEFT")};
		DrawText(FString::Printf(TEXT("GUARD  %s   [Z left / X right / flick]"), Names[Player->StanceSide]),
			Player->StanceSide == 1 ? FLinearColor(0.3f, 0.6f, 1.f) : FLinearColor(1.f, 0.3f, 0.25f), 30.f, H - 150.f * S - 20.f, nullptr, 1.1f);
		DrawText(FString::Printf(TEXT("Boss guard: %s"), Names[Boss->StanceSide]), FLinearColor(0.85f, 0.85f, 0.85f),
			W * 0.5f + BarWidth * 0.5f + 12.f, 40.f * S, nullptr, 1.0f);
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
	// The first round waits for its animations to load (duel.Preload): only the controls to read meanwhile.
	if (!Boss) Label(TEXT("준비 중"), W * 0.5f, H * 0.46f, 24.f * S, Cream, 0.5f, true);
	const float Left = 30.f * S;
	if (Player && Boss)
	{
		const float Width = 320.f * S;
		if (!Gm->IsOver()) Specials(Left, H - 92.f * S, S, *Gm, Controller ? Controller->NextSpecial() : 12);
		if (!Gm->IsOver()) Potions(Left + 216.f * S, H - 92.f * S, S, Gm->PlayerLog.Potions, Controller ? Controller->DrinkShare() : -1.f);
		HealthBar(Left, H - 56.f * S, Width, Player->GetHealthForShowcase() / FMath::Max(1.f, Player->GetDuelMaxHP()), PlayerTrail, PlayerHurtAt, FLinearColor(0.5f, 0.03f, 0.025f), 10.f * S);
		PostureBar(Left, H - 39.f * S, Width, Player->Posture / FMath::Max(1.f, Player->MaxPosture), 5.f * S);
		if (DuelRules::StaminaOn(false)) StaminaBar(Left, H - 27.f * S, Width, Gm->PlayerLog, 4.f * S);
	}
	if (bAnalysis && Controller)
	{
		if (!Controller->LastActionText.IsEmpty() && !Gm->IsOver()) Label(TEXT("You: ") + Controller->LastActionText, Left, H - 116.f * S, 13.f * S, FLinearColor(0.6f, 1.f, 0.6f));
		if (!Controller->StateText.IsEmpty()) Label(Controller->StateText, Left, H - 134.f * S, 13.f * S, FLinearColor(0.7f, 0.85f, 1.f));
	}
	// The controls: for the first seconds of a session (not of every round), and always in the analysis view.
	static double HelpFrom = -1.0;
	static TWeakObjectPtr<UGameInstance> HelpSession;
	const double Real = FPlatformTime::Seconds();
	if (!Boss && HelpSession.Get() == GetGameInstance() && Real - HelpFrom < 1.0) HelpFrom = Real; // counts from the first fight
	if (HelpSession.Get() != GetGameInstance()) { HelpSession = GetGameInstance(); HelpFrom = Real; }
	const float HelpFor = CVarDuelHudHelp.GetValueOnGameThread();
	const float Help = bAnalysis ? 0.8f : 0.9f * FMath::Clamp(HelpFor - float(Real - HelpFrom), 0.f, 1.f);
	if (Help > 0.f)
	{
		static const TCHAR* Lines[] = {
			TEXT("왼쪽 클릭 콤보   오른쪽 클릭 막기·패리   Space 회피   E 특수 공격   T 포션"),
			TEXT("WASD 이동   Shift 달리기   Ctrl 앉기   G 약공격   Q 긴 콤보   1 2 3 시작기   R F 반격"),
			TEXT("Tab 락온   V 시점   B 보스 뇌   H 분석 화면   Enter 다시 시작")};
		static const TCHAR* BlindLine = TEXT("Tab 락온   V 시점   판이 끝나면 1~5로 점수");
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f * Help), W - HelpWidth - 44.f * S, H - 92.f * S, HelpWidth + 28.f * S, 76.f * S);
		HelpWidth = 0.f;
		for (int32 I = 0; I < 3; ++I)
			HelpWidth = FMath::Max(HelpWidth, Label(bBlind && I == 2 ? BlindLine : Lines[I], W - 30.f * S, H - (85.f - 21.f * I) * S, 14.f * S, FLinearColor(Cream.R, Cream.G, Cream.B, Help), 1.f));
	}
	if (!Gm->Banner.IsEmpty())
	{
		// VICTORY under the boss HUD (at 40% it covered the fallen boss); YOU DIED in the empty band between the killer
		// (top) and the player's body (bottom) of the death camera.
		const bool bWon = Gm->Banner == TEXT("VICTORY");
		const float Px = 56.f * S, Y = bWon ? 128.f * S : H * 0.42f;
		for (int32 I = 0; I < 12; ++I) // a dark band that fades out to the sides
			DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.05f), W * 0.04f * I, Y - 8.f * S, W * (1.f - 0.08f * I), Px * 1.25f + 16.f * S);
		Label(Gm->Banner, W * 0.5f, Y, Px, bWon ? FLinearColor(1.f, 0.72f, 0.2f) : FLinearColor(0.6f, 0.02f, 0.015f), 0.5f, true);
	}
	if (bBlind && Gm->IsOver() && Gm->OverFor() > 1.0f)
	{
		// Blind comparison: how human the boss felt, on 1-5 (Saved/DuelBlind/ratings.csv).
		const float Alpha = FMath::Clamp((Gm->OverFor() - 1.0f) / 0.4f, 0.f, 1.f);
		const float Y = H * 0.62f, BoxW = 620.f * S, BoxH = 118.f * S;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.7f * Alpha), W * 0.5f - BoxW * 0.5f, Y - 12.f * S, BoxW, BoxH);
		const FLinearColor Text(Cream.R, Cream.G, Cream.B, Alpha), Dim(0.7f, 0.7f, 0.7f, Alpha), Pick(1.f, 0.75f, 0.3f, Alpha);
		Label(TEXT("방금 보스는 얼마나 사람처럼 싸웠나요?"), W * 0.5f, Y, 20.f * S, Text, 0.5f);
		for (int32 K = 1; K <= 5; ++K)
		{
			const float X = W * 0.5f + (K - 3) * 86.f * S;
			const bool bOn = Gm->Rating == K;
			DrawRect(bOn ? FLinearColor(1.f, 0.6f, 0.15f, 0.9f * Alpha) : FLinearColor(1.f, 1.f, 1.f, 0.12f * Alpha), X - 24.f * S, Y + 32.f * S, 48.f * S, 36.f * S);
			Label(FString::FromInt(K), X, Y + 37.f * S, 20.f * S, bOn ? FLinearColor(0.f, 0.f, 0.f, Alpha) : Text, 0.5f);
		}
		Label(TEXT("기계 같음"), W * 0.5f - 2.f * 86.f * S, Y + 74.f * S, 12.f * S, Dim, 0.5f);
		Label(TEXT("사람 같음"), W * 0.5f + 2.f * 86.f * S, Y + 74.f * S, 12.f * S, Dim, 0.5f);
		Label(Gm->Rating ? FString::Printf(TEXT("%d점 기록했습니다"), Gm->Rating) : FString(TEXT("숫자 키 1~5")), W * 0.5f, Y + 74.f * S, 12.f * S, Gm->Rating ? Pick : Dim, 0.5f);
	}
}
