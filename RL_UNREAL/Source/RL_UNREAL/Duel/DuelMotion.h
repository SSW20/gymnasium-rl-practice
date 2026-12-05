#pragma once

#include "CoreMinimal.h"
#include "Variant_Combat/CombatCharacter.h"

class UAnimMontage;
class UAnimSequenceBase;

/**
 * The playable duel's motion arbiter. Every clip or montage either fighter starts — attacks, dodges, walk loops, guard,
 * parry, hit reactions, stagger, death — goes through here instead of being played directly by whichever code decided it.
 * It decides two things the callers used to decide each on their own:
 *
 *   priority   a stronger motion is never replaced by a weaker one (death > groggy/deflect > hit > guard hit / parry >
 *              recoil > attack / dodge > guard > walk); a hit reaction is not restarted while the previous one is
 *              still in its first 0.3 s (each restart from frame 0 was a jolt);
 *   blend      the transition time depends on what it comes from and goes to (duel.MotionBlendScale), not on the caller;
 *              with duel.Inertialize (and an AnimBP with an Inertialization node) the transition is inertial instead of
 *              a crossfade, so no pose is ever averaged with an unrelated one.
 *
 * Refusals and every change of motion are logged as "DuelMotion ..." for tuning.
 */
namespace DuelMotion
{
	/** Routes CombatCharacter::PlayMotion through the arbiter (called by DuelRules::Prepare). */
	void Install(ACombatCharacter& Character);

	/** A clip (dynamic montage on DefaultSlot). Null when refused. */
	UAnimMontage* Play(ACombatCharacter& Character, ECombatMotion Kind, UAnimSequenceBase* Clip, float BlendIn, float BlendOut,
		float Rate = 1.f, int32 Loops = 1, float Start = 0.f);

	/** A montage asset (the attacks). Its own blend-in is the request; null when refused. */
	UAnimMontage* PlayMontage(ACombatCharacter& Character, ECombatMotion Kind, UAnimMontage* Montage, float Rate = 1.f);

	/** Stops one montage (combo cut, walk loop end, recovery cancel) with the arbiter's blend. */
	void Stop(ACombatCharacter& Character, UAnimMontage* Montage, float BlendOut);

	/** What the fighter is doing now (Other when nothing plays). */
	ECombatMotion Current(const ACombatCharacter& Character);

	/** Per-frame upkeep: attack recoveries blend out into the base pose over duel.MotionEndBlend instead of their short
	 *  asset blend; queued stops run once their transition point is reached. Call once per frame for each fighter. */
	void Tick(ACombatCharacter& Character, float DeltaSeconds);

	/** Transition point: true unless an attack is mid-swing. Inside a hit window never; otherwise once the sword hand has
	 *  slowed below duel.SettleSpeed, the next window is about to open, or duel.SettleMaxWait has passed since the last
	 *  window closed. Decisions that end an attack voluntarily (combo cut, attack-to-attack cancel, walking out of a
	 *  recovery) wait for it; defence (dodge, guard, parry) and reactions do not. */
	bool Settled(const ACombatCharacter& Character);

	/** Stops the attack at its next transition point (now if already there); then runs Then. */
	void StopWhenSettled(ACombatCharacter& Character, UAnimMontage* Montage, float BlendOut, TFunction<void()> Then = nullptr);

	const TCHAR* Name(ECombatMotion Kind);
}
