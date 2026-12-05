#pragma once

#include "CoreMinimal.h"

class ACombatCharacter;
class UAnimMontage;
class UAnimInstance;
class UDuelAnimInstance;

/**
 * Combat rules and state helpers shared by the playable duel (player and boss). They repeat, bit for bit, what the
 * training harness (BossDuel.cpp) does, so that the exported Q tables see the same state and the same damage rules
 * they were trained on: single big attacks x1.3, combo ramp 0.6..1.0 with a total cap of 2.0, repeating the same
 * attack group deals x0.5, guarded big attacks cost 3x posture, a dodged attacker loses 4 posture (2 for singles).
 */
namespace DuelRules
{
	extern const TCHAR* OpeningAttacks[23];
	/** Deflect pairs start this many clip seconds before their blade contact (the alignment table in StartDeflect is
	 *  measured for it: change both together). */
	constexpr float DeflectLead = 0.12f;

	/** What a fighter did with its attacks: current montage, hit-window ends (combo decision points), last group. */
	struct FFighterLog
	{
		TWeakObjectPtr<UAnimMontage> Attack;
		TArray<float> ChainEnds;
		int32 ChainNext = 0;
		int32 LastGroup = 0;
		double ReadyAt[23] = {}; // world time each attack is off cooldown (duel.SPCooldown)
		int32 PunishedOrdinal = -1; // hit window of Attack whose dodge already cost posture
	};

	/** Seconds of cooldown of attack `Action` after it starts (duel.SPCooldown; 0 = none). */
	float Cooldown(int32 Action);
	/** Seconds left before `Action` can be played again by the fighter with this log. */
	float CooldownLeft(const UWorld* World, const FFighterLog& Log, int32 Action);

	UAnimInstance* Anim(ACombatCharacter& Character);
	int32 SectorOf(const ACombatCharacter& Origin, const ACombatCharacter& Other);
	float UpcomingHit(const UAnimMontage* Montage, float Position, int32* HitOrdinal = nullptr, float* HitEnd = nullptr);
	int32 AttackClass(const UAnimMontage* Montage);
	void MoveFighter(ACombatCharacter& Character, FVector Direction, float Distance);
	int32 GroupOf(int32 Action);

	/** The fighter's AnimBP locomotion (duel AnimBP copy + duel.AnimLoco), or null when it walks with montages. */
	UDuelAnimInstance* AnimLoco(ACombatCharacter& Character);

	/** Root motion from montages only, animation always ticking. Call once after spawning a fighter. */
	void Prepare(ACombatCharacter& Character);

	/** Plays opening attack `Action` (5..22) with the training damage rules; returns the montage or null. */
	UAnimMontage* PlayAttack(ACombatCharacter& Character, int32 Action, FFighterLog& Log, float Rate = 1.f);

	/** Direction 0 back, 1 left, 2 right. */
	bool PlayDodge(ACombatCharacter& Character, int32 Direction);

	/** The attacker overextended into a dodge: it loses posture, more for a multi-hit attack — only when the dodge really
	 *  evaded one of its hit windows (open or about to open, in reach), once per window. */
	void PunishDodge(ACombatCharacter& Attacker, const ACombatCharacter& Dodger, FFighterLog& AttackerLog);

	/** Every animation the duel loads while fighting (attacks, dodges, recoils, locomotion, death, stagger, sheath) and the
	 *  Niagara systems its attacks fire, so the game mode can stream them in asynchronously at the start instead of a
	 *  blocking load (or effect compile) on first use mid-fight. */
	TArray<FSoftObjectPath> PreloadPaths();

	/** Facing turn that eases in and out: a critically damped spring on the yaw (duel.TurnSpring, rad/s; 0 = the old
	 *  constant-rate turn), its speed capped at the caller's rate. Observe() every frame measures how fast the fighter
	 *  really turns (root motion included), so a clip's own turn hands over to the facing turn without a kink. */
	struct FYawSpring
	{
		float Velocity = 0.f; // degrees per second
		float Last = 0.f;
		bool bHasLast = false;
		void Observe(float Yaw, float DeltaSeconds);
		/** The yaw this frame when turning toward Target (degrees); MaxRate <= 0 snaps. */
		float Step(float Yaw, float Target, float DeltaSeconds, float MaxRate);
		/** The yaw was set instantly (a snap): no speed carried over. */
		void Reset(float Yaw) { Last = Yaw; bHasLast = true; Velocity = 0.f; }
		/** While a clip plays (its root motion may turn the fighter too): an added turn toward Target with its own eased
		 *  speed (Assisting), capped at MaxRate. Returns the yaw this frame. */
		float Assist(float Yaw, float Target, float DeltaSeconds, float MaxRate);
		void StopAssist() { Assisting = 0.f; }
		float Assisting = 0.f;
	};
}
