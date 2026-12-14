#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "DuelSound.generated.h"

class ACombatCharacter;
class UAnimMontage;
class UAudioComponent;
class USoundAttenuation;
class USoundBase;

/**
 * The duel's sounds (/Game/DuelPlay/Audio: made by Tools/make_duel_sounds.py and mix_duel_sounds.py, imported by
 * import_duel_sounds.py; silent when they are missing). Most of it watches the two fighters once their poses are done for the frame, so nothing
 * that plays a motion has to know about sound: a swing sounds when its blade comes down (a feint pulled back stays silent),
 * a step when a foot's swing stops on the floor, once a step. Raising the guard and falling down are silent (the user's choice). Blows and blade contacts come from the game mode, which
 * knows the frame the blade gets there. Every sound is logged as "DuelMetric sound ...".
 */
UCLASS()
class UDuelSound : public UActorComponent
{
	GENERATED_BODY()
public:
	/** Loads the sounds and starts the wind. */
	void Prepare();
	/** One sound of a family ("Parry" = Parry_1..n, never the same twice in a row) at a place; null At = not placed (2D). */
	UAudioComponent* Play(FName Family, const FVector* At = nullptr, float Volume = 1.f, float Pitch = 1.f, const TCHAR* Who = TEXT("-"), float StartTime = 0.f);
	/** The blades meet. */
	void Contact(const ACombatCharacter& Defender, const FVector& At, bool bParry, bool bDeflect);
	/** A blow's blade gets to the body. */
	void Blow(const ACombatCharacter& Victim, bool bHeavy);
	/** A deflect has begun (its clash comes later): the posture break it causes keeps quiet, the clash speaks for it. */
	void NoteDeflect();
	/** Once per frame, after every actor ticked. */
	void Update(ACombatCharacter* Boss, ACombatCharacter* Player);

private:
	struct FFoot
	{
		bool bSeen = false, bSwing = false;
		FVector Heel = FVector::ZeroVector, Ball = FVector::ZeroVector; // the sole, last frame
		double Low = 0.0; // its lowest point, last frame
		double StoodLow = 99.0, StoodHigh = 99.0; // its lowest and highest point while the foot last stood
		double TopLow = 0.0, TopHigh = 0.0, Fastest = 0.0; // since it left
	};
	struct FFighter
	{
		TWeakObjectPtr<const ACombatCharacter> Character;
		bool bGroggy = false;
		double BreakDue = -1.0; // a posture break sounds with the blow that did it, or at this time at the latest
		TWeakObjectPtr<UAnimMontage> Motion;
		int32 SwingInstance = -1;
		uint32 SwingsDone = 0;
		TArray<float> Fastest; // of each of this montage's swings: when the blade is fastest (montage seconds)
		bool bSoles = false;
		FVector Sole[2][3]; // under the heel (in the foot bone), the ball and the toe tip (in the ball bone)
		FFoot Feet[2];
		double StepAt = -1.0;
	};
	void Breaks();
	void Watch(const ACombatCharacter& Character, FFighter& State, bool bBoss);
	/** When the blade is fastest in each hit window of a montage, from its clip. */
	TArray<float> FastestOf(const ACombatCharacter& Character, const UAnimMontage& Montage) const;
	void WatchSwings(const ACombatCharacter& Character, FFighter& State, bool bBoss);
	void WatchFeet(const ACombatCharacter& Character, FFighter& State, bool bBoss);

	FFighter Fighters[2]; // boss, player
	double DeflectAt = -10.0;
	TMap<FName, TArray<USoundBase*>> Families;
	TMap<FName, int32> LastPick;
	UPROPERTY(Transient) TArray<TObjectPtr<USoundBase>> Loaded;
	UPROPERTY(Transient) TObjectPtr<USoundAttenuation> Attenuation;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> Wind;
};
