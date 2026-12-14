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
 * a step when a foot lands. Raising the guard and falling down are silent (the user's choice). Blade contacts come from the game mode, which knows the
 * frame the blades meet. Every sound is logged as "DuelMetric sound ...".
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
	/** A deflect has begun (its clash comes later): the posture break it causes keeps quiet, the clash speaks for it. */
	void NoteDeflect();
	/** Once per frame, after every actor ticked. */
	void Update(ACombatCharacter* Boss, ACombatCharacter* Player);

private:
	struct FFighter
	{
		TWeakObjectPtr<const ACombatCharacter> Character;
		float Hp = -1.f;
		bool bGroggy = false;
		TWeakObjectPtr<UAnimMontage> Motion;
		int32 SwingInstance = -1;
		uint32 SwingsDone = 0;
		bool bFootUp[2] = {false, false};
		FVector FootLast[2] = {FVector::ZeroVector, FVector::ZeroVector}; // last frame
		FVector FootFrom[2] = {FVector::ZeroVector, FVector::ZeroVector}; // where it last stood
		double FootAt[2] = {-1.0, -1.0};
	};
	void Watch(const ACombatCharacter& Character, FFighter& State, bool bBoss);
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
