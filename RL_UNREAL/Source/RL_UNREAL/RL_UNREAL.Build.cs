// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class RL_UNREAL : ModuleRules
{
	public RL_UNREAL(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Duel/ files use `using namespace DuelRules`, which collides with same-named helpers in BossDuel.cpp when unity-merged.
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"AIModule",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"UMG",
			"Slate",
			"SlateCore"
		});

		PrivateDependencyModuleNames.AddRange(new string[] { "Sockets", "Niagara", "AnimationCore" });

		// Editor-only tools (Duel/DuelAnimBuild.cpp: builds the duel's AnimBP copy and blend spaces).
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "AnimGraph", "BlueprintGraph", "Kismet", "AssetTools" });
		}

		PublicIncludePaths.AddRange(new string[] {
			"RL_UNREAL",
			"RL_UNREAL/Variant_Platforming",
			"RL_UNREAL/Variant_Platforming/Animation",
			"RL_UNREAL/Variant_Combat",
			"RL_UNREAL/Variant_Combat/AI",
			"RL_UNREAL/Variant_Combat/Animation",
			"RL_UNREAL/Variant_Combat/Gameplay",
			"RL_UNREAL/Variant_Combat/Interfaces",
			"RL_UNREAL/Variant_Combat/UI",
			"RL_UNREAL/Variant_SideScrolling",
			"RL_UNREAL/Variant_SideScrolling/AI",
			"RL_UNREAL/Variant_SideScrolling/Gameplay",
			"RL_UNREAL/Variant_SideScrolling/Interfaces",
			"RL_UNREAL/Variant_SideScrolling/UI"
		});

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
