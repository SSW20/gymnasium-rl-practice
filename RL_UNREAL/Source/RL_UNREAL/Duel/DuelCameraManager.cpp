#include "Duel/DuelCameraManager.h"

#include "Duel/DuelPlayerController.h"
#include "Camera/CameraModifier_CameraShake.h"
#include "Camera/CameraShakeBase.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<float> CVarDuelShakeScale(TEXT("duel.ShakeScale"), 1.f,
	TEXT("Scale of every camera shake (the slash and hit effects of the Ghost Samurai clips start them)."));
static TAutoConsoleVariable<float> CVarDuelShakeMerge(TEXT("duel.ShakeMerge"), 0.15f,
	TEXT("Real seconds in which a second shake of the same kind is dropped: the hit effects started two to five at once (two CameraShake_M per hit, five CameraShake_S in 80 ms), stacked into jolts of the view up to 50 cm (0 = stack)."));

UCameraShakeBase* ADuelCameraManager::StartCameraShake(TSubclassOf<UCameraShakeBase> ShakeClass, const FAddCameraShakeParams& Params)
{
	FAddCameraShakeParams Scaled = Params;
	Scaled.Scale *= FMath::Max(0.f, CVarDuelShakeScale.GetValueOnGameThread());
	const double Now = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	double& Last = LastShakeAt.FindOrAdd(ShakeClass.Get(), -1.0);
	const bool bMerged = Last >= 0.0 && Now - Last < CVarDuelShakeMerge.GetValueOnGameThread();
	UE_LOG(LogTemp, Display, TEXT("DuelMetric shake class=%s scale=%.2f merged=%d"), *GetNameSafe(ShakeClass.Get()), Scaled.Scale, bMerged ? 1 : 0);
	if (bMerged || Scaled.Scale <= 0.f) return nullptr;
	Last = Now;
	return Super::StartCameraShake(ShakeClass, Scaled);
}

void ADuelCameraManager::UpdateViewTarget(FTViewTarget& OutVT, float DeltaTime)
{
	Super::UpdateViewTarget(OutVT, DeltaTime);
	if (ADuelPlayerController* Pc = Cast<ADuelPlayerController>(PCOwner))
	{
		FVector Eye;
		if (Pc->FirstPersonEye(DeltaTime, Eye)) OutVT.POV.Location = Eye;
		// The first-person arms are posed against this view (same frame, after the body's pose and root motion).
		Pc->UpdateFirstPersonArms(OutVT.POV, DeltaTime);
	}
}
