#include "Duel/DuelCameraManager.h"

#include "Duel/DuelPlayerController.h"

void ADuelCameraManager::UpdateViewTarget(FTViewTarget& OutVT, float DeltaTime)
{
	Super::UpdateViewTarget(OutVT, DeltaTime);
	if (ADuelPlayerController* Pc = Cast<ADuelPlayerController>(PCOwner))
	{
		FVector Eye;
		if (Pc->FirstPersonEye(DeltaTime, Eye)) OutVT.POV.Location = Eye;
	}
}
