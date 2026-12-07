// Editor-only tool for the playable duel's animation blueprint (console: duel.BuildAnimBP [dump]).
//
// The duel plays every action as a montage on the bundle's ABP_GhostSamurai_Katana. Montage transitions there are plain
// crossfades: two unrelated poses are averaged for the blend time, which is what reads as a pop or a mush. An Inertialization
// node downstream of the slot lets montages blend inertially instead (the old pose's motion decays into the new one).
// The tool works on a copy, /Game/DuelPlay/ABP_Duel_Katana (the bundle's AnimBP and the training assets stay untouched):
//   dump   lists the AnimGraph's nodes and pose links (and those of nested graphs),
//   build  duplicates the AnimBP if needed, inserts the Inertialization node right before the output pose, reparents it to
//          UDuelAnimInstance and replaces the idle base pose with the locomotion blend (blend list by LocoMode: idle, walk,
//          run, crouch walk, crouch idle; walk/run/crouch walk are 8-direction blend spaces over LocoDirection at LocoRate,
//          /Game/DuelPlay/BS_Duel_*), compiles, saves. Idempotent.

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Animation/AnimBlueprint.h"
#include "AnimGraphNode_Base.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_Inertialization.h"
#include "AnimGraphNode_DeadBlending.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphSchema.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#include "AnimGraphNode_Slot.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_BlendListByInt.h"
#include "AnimGraphNode_TwoBoneIK.h"
#include "AnimGraphNode_CopyBone.h"
#include "AnimGraphNode_LocalToComponentSpace.h"
#include "AnimGraphNode_ComponentToLocalSpace.h"
#include "K2Node_VariableGet.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Duel/DuelAnimInstance.h"

namespace
{
const TCHAR* SourcePath = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Blueprints/ABP_GhostSamurai_Katana.ABP_GhostSamurai_Katana");
const TCHAR* CopyFolder = TEXT("/Game/DuelPlay");
const TCHAR* CopyName = TEXT("ABP_Duel_Katana");

void DumpGraph(const UEdGraph* Graph, int32 Depth)
{
	if (!Graph || Depth > 4) return;
	const FString Indent = FString::ChrN(Depth * 2, TEXT(' '));
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP %sgraph %s (%s) nodes=%d"), *Indent, *Graph->GetName(), *Graph->GetClass()->GetName(), Graph->Nodes.Num());
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (!Node) continue;
		FString Links;
		for (const UEdGraphPin* Pin : Node->Pins)
			if (Pin && Pin->Direction == EGPD_Input)
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
					if (Linked && Linked->GetOwningNode())
						Links += FString::Printf(TEXT(" [%s<-%s]"), *Pin->PinName.ToString(), *Linked->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString());
		UE_LOG(LogTemp, Display, TEXT("DuelAnimBP %s  %s \"%s\"%s"), *Indent, *Node->GetClass()->GetName(), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Links);
		for (const UEdGraph* Sub : Node->GetSubGraphs()) DumpGraph(Sub, Depth + 1);
	}
}

UEdGraphPin* PosePin(UEdGraphNode* Node, EEdGraphPinDirection Direction)
{
	for (UEdGraphPin* Pin : Node->Pins)
		if (Pin && Pin->Direction == Direction && Pin->PinType.PinSubCategoryObject.IsValid()
			&& Pin->PinType.PinSubCategoryObject->GetName().Contains(TEXT("PoseLink")))
			return Pin;
	return nullptr;
}

UAnimBlueprint* LoadOrCopy()
{
	const FString CopyObject = FString::Printf(TEXT("%s/%s.%s"), CopyFolder, CopyName, CopyName);
	if (UAnimBlueprint* Existing = LoadObject<UAnimBlueprint>(nullptr, *CopyObject)) return Existing;
	UAnimBlueprint* Source = LoadObject<UAnimBlueprint>(nullptr, SourcePath);
	if (!Source) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: source %s not found"), SourcePath); return nullptr; }
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	UAnimBlueprint* Copy = Cast<UAnimBlueprint>(Tools.DuplicateAsset(CopyName, CopyFolder, Source));
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: duplicated %s -> %s (%s)"), SourcePath, *CopyObject, Copy ? TEXT("ok") : TEXT("FAILED"));
	return Copy;
}

bool Save(UObject* Asset)
{
	UPackage* Package = Asset->GetOutermost();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	const bool bSaved = UPackage::SavePackage(Package, Asset, *File, Args);
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: saved %s %s"), *File, bSaved ? TEXT("ok") : TEXT("FAILED"));
	return bSaved;
}

/** Sets a field of an anim graph node's runtime struct (Node) from text, private fields included. */
bool SetNodeField(UObject* GraphNode, const TCHAR* Field, const TCHAR* Text)
{
	FStructProperty* NodeProp = FindFProperty<FStructProperty>(GraphNode->GetClass(), TEXT("Node"));
	if (!NodeProp) return false;
	void* Struct = NodeProp->ContainerPtrToValuePtr<void>(GraphNode);
	FProperty* Prop = NodeProp->Struct->FindPropertyByName(Field);
	return Prop && Prop->ImportText_InContainer(Text, Struct, GraphNode, PPF_None) != nullptr;
}

UAnimSequence* LoadClip(const FString& Folder, const FString& Name)
{
	return LoadObject<UAnimSequence>(nullptr, *FString::Printf(TEXT("%s%s.%s"), *Folder, *Name, *Name));
}

/** 8-direction blend space over the direction (-180..180 degrees, + right); back sampled at both ends. */
UBlendSpace1D* MakeDirectional(const FString& Name, const FString& Folder, const FString& Prefix)
{
	const FString Path = FString::Printf(TEXT("%s/%s"), CopyFolder, *Name);
	UBlendSpace1D* Space = LoadObject<UBlendSpace1D>(nullptr, *(Path + TEXT(".") + Name));
	if (!Space)
	{
		UPackage* Package = CreatePackage(*Path);
		Space = NewObject<UBlendSpace1D>(Package, *Name, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Space);
	}
	struct FSample { const TCHAR* Dir; float Angle; };
	static const FSample Samples[] = {{TEXT("B"), -180.f}, {TEXT("BL"), -135.f}, {TEXT("L"), -90.f}, {TEXT("FL"), -45.f}, {TEXT("F_Loop"), 0.f},
		{TEXT("FR"), 45.f}, {TEXT("R"), 90.f}, {TEXT("BR"), 135.f}, {TEXT("B"), 180.f}};
	UAnimSequence* First = LoadClip(Folder, Prefix + TEXT("F_Loop_Root"));
	if (!First) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: %sF_Loop_Root not found in %s"), *Prefix, *Folder); return nullptr; }
	Space->Modify();
	Space->SetSkeleton(First->GetSkeleton());
	FStructProperty* Params = FindFProperty<FStructProperty>(UBlendSpace::StaticClass(), TEXT("BlendParameters"));
	FBlendParameter& Axis = *Params->ContainerPtrToValuePtr<FBlendParameter>(Space, 0);
	Axis.DisplayName = TEXT("Direction");
	Axis.Min = -180.f;
	Axis.Max = 180.f;
	Axis.GridNum = 8;
	while (Space->GetNumberOfBlendSamples() > 0) Space->DeleteSample(0);
	for (const FSample& Sample : Samples)
	{
		UAnimSequence* Clip = LoadClip(Folder, Prefix + Sample.Dir + TEXT("_Root"));
		const int32 Index = Clip ? Space->AddSample(Clip, FVector(Sample.Angle, 0.f, 0.f)) : INDEX_NONE;
		UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: %s sample %s at %.0f -> %d"), *Name, *GetNameSafe(Clip), Sample.Angle, Index);
	}
	Space->ValidateSampleData();
	Space->ResampleData();
	Space->PostEditChange();
	Space->MarkPackageDirty();
	Save(Space);
	return Space;
}

UK2Node_VariableGet* MakeGet(UEdGraph& Graph, FName Variable, int32 X, int32 Y)
{
	FGraphNodeCreator<UK2Node_VariableGet> Creator(Graph);
	UK2Node_VariableGet* Get = Creator.CreateNode();
	Get->VariableReference.SetSelfMember(Variable);
	Get->NodePosX = X;
	Get->NodePosY = Y;
	Creator.Finalize();
	return Get;
}

bool Link(UEdGraph& Graph, UEdGraphPin* From, UEdGraphPin* To, const TCHAR* What)
{
	const bool bOk = From && To && Graph.GetSchema()->TryCreateConnection(From, To);
	if (!bOk) UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: could not link %s (%s -> %s)"), What, From ? *From->PinName.ToString() : TEXT("null"), To ? *To->PinName.ToString() : TEXT("null"));
	return bOk;
}

/** Idle base pose -> blend list by LocoMode with the locomotion blend spaces. */
bool BuildLocomotion(UAnimBlueprint& Blueprint, UEdGraph& Graph)
{
	UAnimGraphNode_Slot* Slot = nullptr;
	for (UEdGraphNode* Node : Graph.Nodes) if (UAnimGraphNode_Slot* Candidate = Cast<UAnimGraphNode_Slot>(Node)) Slot = Candidate;
	UEdGraphPin* SlotIn = Slot ? PosePin(Slot, EGPD_Input) : nullptr;
	if (!SlotIn || SlotIn->LinkedTo.Num() != 1) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: slot source not found")); return false; }
	UEdGraphNode* Base = SlotIn->LinkedTo[0]->GetOwningNode();
	if (Cast<UAnimGraphNode_BlendListByInt>(Base)) { UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: locomotion blend already in place")); return true; }

	const FString Root = TEXT("/Game/GhostSamurai_Bundle/GhostSamurai_Bundle_UE5/Katana/Apose/Movement/");
	UBlendSpace1D* Spaces[3] = {
		MakeDirectional(TEXT("BS_Duel_Walk"), Root + TEXT("Walk/"), TEXT("GhostSamurai_APose_Strafe_Walk_")),
		MakeDirectional(TEXT("BS_Duel_Run"), Root + TEXT("Run/"), TEXT("GhostSamurai_APose_Strafe_Run_")),
		MakeDirectional(TEXT("BS_Duel_CrouchWalk"), Root + TEXT("Crouch/"), TEXT("GhostSamurai_Crouch_Walk_"))};
	if (!Spaces[0] || !Spaces[1] || !Spaces[2]) return false;
	UAnimSequence* CrouchIdle = LoadClip(Root + TEXT("Crouch/"), TEXT("GhostSamurai_Crouch_Loop_Root"));

	const int32 X = Slot->NodePosX - 420, Y = Slot->NodePosY;
	FGraphNodeCreator<UAnimGraphNode_BlendListByInt> ListCreator(Graph);
	UAnimGraphNode_BlendListByInt* List = ListCreator.CreateNode();
	List->NodePosX = X; List->NodePosY = Y;
	ListCreator.Finalize();
	while (List->Pins.FilterByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Input && Pin->PinName.ToString().StartsWith(TEXT("BlendPose")); }).Num() < 5)
		List->AddPinToBlendList();
	SetNodeField(List, TEXT("TransitionType"), TEXT("Inertialization"));
	SetNodeField(List, TEXT("BlendTime"), TEXT("(0.25,0.25,0.25,0.25,0.25)"));
	List->ReconstructNode();

	UEdGraphPin* Feeding = SlotIn->LinkedTo[0];
	SlotIn->BreakAllPinLinks();
	bool bOk = Link(Graph, PosePin(List, EGPD_Output), SlotIn, TEXT("list -> slot"));
	bOk &= Link(Graph, Feeding, List->FindPin(TEXT("BlendPose_0")), TEXT("idle -> list 0"));

	UK2Node_VariableGet* Mode = MakeGet(Graph, TEXT("LocoMode"), X - 260, Y - 120);
	UK2Node_VariableGet* Direction = MakeGet(Graph, TEXT("LocoDirection"), X - 700, Y + 60);
	UK2Node_VariableGet* Rate = MakeGet(Graph, TEXT("LocoRate"), X - 700, Y + 160);
	bOk &= Link(Graph, Mode->GetValuePin(), List->FindPin(TEXT("ActiveChildIndex")), TEXT("LocoMode"));
	for (int32 i = 0; i < 3; ++i)
	{
		FGraphNodeCreator<UAnimGraphNode_BlendSpacePlayer> Creator(Graph);
		UAnimGraphNode_BlendSpacePlayer* Player = Creator.CreateNode();
		Player->NodePosX = X - 400; Player->NodePosY = Y + 120 * (i + 1);
		Creator.Finalize();
		Player->SetAnimationAsset(Spaces[i]);
		for (FOptionalPinFromProperty& Optional : Player->ShowPinForProperties)
			if (Optional.PropertyName == TEXT("PlayRate")) Optional.bShowPin = true;
		Player->ReconstructNode();
		bOk &= Link(Graph, Direction->GetValuePin(), Player->FindPin(TEXT("X")), TEXT("LocoDirection"));
		bOk &= Link(Graph, Rate->GetValuePin(), Player->FindPin(TEXT("PlayRate")), TEXT("LocoRate"));
		bOk &= Link(Graph, PosePin(Player, EGPD_Output), List->FindPin(*FString::Printf(TEXT("BlendPose_%d"), i + 1)), TEXT("space -> list"));
	}
	FGraphNodeCreator<UAnimGraphNode_SequencePlayer> IdleCreator(Graph);
	UAnimGraphNode_SequencePlayer* Crouch = IdleCreator.CreateNode();
	Crouch->NodePosX = X - 400; Crouch->NodePosY = Y + 480;
	IdleCreator.Finalize();
	Crouch->SetAnimationAsset(CrouchIdle);
	bOk &= Link(Graph, PosePin(Crouch, EGPD_Output), List->FindPin(TEXT("BlendPose_4")), TEXT("crouch idle -> list 4"));
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: locomotion blend built (%s)"), bOk ? TEXT("all links") : TEXT("SOME LINKS FAILED"));
	return bOk;
}

/** Blade clash IK: two-bone IK on the right arm, then the left, between the graph's local->component and
 *  component->local conversions. Effector = an offset in the hand's own space (DuelAnimInstance ClashOffsetR/L), the
 *  elbow keeps its animated bend plane (joint target = the elbow itself), weights ClashAlpha / ClashAlphaL. */
bool BuildClashIK(UEdGraph& Graph)
{
	UAnimGraphNode_ComponentToLocalSpace* ToLocal = nullptr;
	for (UEdGraphNode* Node : Graph.Nodes)
	{
		if (Cast<UAnimGraphNode_TwoBoneIK>(Node)) { UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: clash IK already in place")); return true; }
		if (UAnimGraphNode_ComponentToLocalSpace* Candidate = Cast<UAnimGraphNode_ComponentToLocalSpace>(Node)) ToLocal = Candidate;
	}
	UEdGraphPin* ToLocalIn = ToLocal ? PosePin(ToLocal, EGPD_Input) : nullptr;
	if (!ToLocalIn || ToLocalIn->LinkedTo.Num() != 1) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: no component->local conversion fed by one node")); return false; }
	UEdGraphPin* Feeding = ToLocalIn->LinkedTo[0];
	ToLocalIn->BreakAllPinLinks();
	bool bOk = true;
	struct FArm { const TCHAR* Hand; const TCHAR* Elbow; const TCHAR* Alpha; const TCHAR* Offset; };
	static const FArm Arms[] = {{TEXT("hand_r"), TEXT("lowerarm_r"), TEXT("ClashAlpha"), TEXT("ClashOffsetR")},
		{TEXT("hand_l"), TEXT("lowerarm_l"), TEXT("ClashAlphaL"), TEXT("ClashOffsetL")}};
	int32 X = ToLocal->NodePosX - 600;
	for (const FArm& Arm : Arms)
	{
		FGraphNodeCreator<UAnimGraphNode_TwoBoneIK> Creator(Graph);
		UAnimGraphNode_TwoBoneIK* Ik = Creator.CreateNode();
		Ik->NodePosX = X; Ik->NodePosY = ToLocal->NodePosY + 200;
		X += 300;
		Creator.Finalize();
		bOk &= SetNodeField(Ik, TEXT("IKBone"), *FString::Printf(TEXT("(BoneName=\"%s\")"), Arm.Hand));
		bOk &= SetNodeField(Ik, TEXT("EffectorLocationSpace"), TEXT("BCS_BoneSpace"));
		bOk &= SetNodeField(Ik, TEXT("EffectorTarget"), *FString::Printf(TEXT("(BoneReference=(BoneName=\"%s\"))"), Arm.Hand));
		bOk &= SetNodeField(Ik, TEXT("JointTargetLocationSpace"), TEXT("BCS_BoneSpace"));
		bOk &= SetNodeField(Ik, TEXT("JointTarget"), *FString::Printf(TEXT("(BoneReference=(BoneName=\"%s\"))"), Arm.Elbow));
		Ik->ReconstructNode();
		bOk &= Link(Graph, Feeding, PosePin(Ik, EGPD_Input), TEXT("pose -> clash IK"));
		bOk &= Link(Graph, MakeGet(Graph, Arm.Alpha, Ik->NodePosX - 250, Ik->NodePosY + 120)->GetValuePin(), Ik->FindPin(TEXT("Alpha")), Arm.Alpha);
		bOk &= Link(Graph, MakeGet(Graph, Arm.Offset, Ik->NodePosX - 250, Ik->NodePosY + 180)->GetValuePin(), Ik->FindPin(TEXT("EffectorLocation")), Arm.Offset);
		Feeding = PosePin(Ik, EGPD_Output);
	}
	bOk &= Link(Graph, Feeding, ToLocalIn, TEXT("clash IK -> component->local"));
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: clash IK built (%s)"), bOk ? TEXT("all set") : TEXT("SOME STEPS FAILED"));
	return bOk;
}

/** Takes an anim node out of its pose chain (its input feeds what its output fed) together with the variable reads on its pins. */
void Unchain(UEdGraph& Graph, UEdGraphNode* Node)
{
	UEdGraphPin* In = PosePin(Node, EGPD_Input);
	UEdGraphPin* Out = PosePin(Node, EGPD_Output);
	UEdGraphPin* Upstream = In && In->LinkedTo.Num() == 1 ? In->LinkedTo[0] : nullptr;
	TArray<UEdGraphPin*> Consumers = Out ? Out->LinkedTo : TArray<UEdGraphPin*>();
	TArray<UEdGraphNode*> Reads;
	for (UEdGraphPin* Pin : Node->Pins)
		if (Pin && Pin->Direction == EGPD_Input && Pin != In)
			for (UEdGraphPin* Linked : Pin->LinkedTo)
				if (Cast<UK2Node_VariableGet>(Linked->GetOwningNode())) Reads.AddUnique(Linked->GetOwningNode());
	Node->BreakAllNodeLinks();
	for (UEdGraphPin* Consumer : Consumers)
		if (Upstream) Link(Graph, Upstream, Consumer, TEXT("unchain"));
	Graph.RemoveNode(Node);
	for (UEdGraphNode* Read : Reads) { Read->BreakAllNodeLinks(); Graph.RemoveNode(Read); }
}

/** Foot lock, at the very end of the graph (after the Dead Blending / Inertialization node, so a transition's blend cannot
 *  pull a planted foot off its spot): local->component, two Copy Bone nodes that put each foot's final animated transform on
 *  its ik_foot bone (blends move the ik_foot bones on their own, straight through instead of along the leg, up to 47 cm off
 *  the foot; the foot lock reads the animation's feet from them), two-bone IK on each leg (effector = a world point,
 *  DuelAnimInstance FootTargetL/R; the knee keeps its animated bend plane, joint target = the calf itself; weights
 *  FootAlphaL/R), component->local, output. Moves a foot IK built earlier in front of the blend node out of the graph. */
bool BuildFootLock(UEdGraph& Graph)
{
	UAnimGraphNode_Root* Root = nullptr;
	TArray<UEdGraphNode*> OldIk;
	for (UEdGraphNode* Node : Graph.Nodes)
	{
		if (UAnimGraphNode_CopyBone* Copy = Cast<UAnimGraphNode_CopyBone>(Node))
			if (Copy->Node.TargetBone.BoneName == TEXT("ik_foot_l")) { UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: foot lock already in place")); return true; }
		if (UAnimGraphNode_TwoBoneIK* Ik = Cast<UAnimGraphNode_TwoBoneIK>(Node))
			if (Ik->Node.IKBone.BoneName == TEXT("foot_l") || Ik->Node.IKBone.BoneName == TEXT("foot_r")) OldIk.Add(Ik);
		if (UAnimGraphNode_Root* Candidate = Cast<UAnimGraphNode_Root>(Node)) Root = Candidate;
	}
	for (UEdGraphNode* Node : OldIk) Unchain(Graph, Node);
	if (OldIk.Num()) UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: took %d earlier foot IK nodes out"), OldIk.Num());
	UEdGraphPin* RootIn = Root ? PosePin(Root, EGPD_Input) : nullptr;
	if (!RootIn || RootIn->LinkedTo.Num() != 1) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: output pose not linked to exactly one node")); return false; }
	UEdGraphPin* Feeding = RootIn->LinkedTo[0];
	RootIn->BreakAllPinLinks();
	bool bOk = true;
	int32 X = Root->NodePosX - 2000;
	const int32 Y = Root->NodePosY + 400;
	FGraphNodeCreator<UAnimGraphNode_LocalToComponentSpace> ToCompCreator(Graph);
	UAnimGraphNode_LocalToComponentSpace* ToComp = ToCompCreator.CreateNode();
	ToComp->NodePosX = X; ToComp->NodePosY = Y; X += 250;
	ToCompCreator.Finalize();
	bOk &= Link(Graph, Feeding, PosePin(ToComp, EGPD_Input), TEXT("blend -> local->component"));
	Feeding = PosePin(ToComp, EGPD_Output);
	static const TCHAR* Sides[2] = {TEXT("l"), TEXT("r")};
	for (const TCHAR* Side : Sides)
	{
		FGraphNodeCreator<UAnimGraphNode_CopyBone> Creator(Graph);
		UAnimGraphNode_CopyBone* Copy = Creator.CreateNode();
		Copy->NodePosX = X; Copy->NodePosY = Y; X += 250;
		Creator.Finalize();
		bOk &= SetNodeField(Copy, TEXT("SourceBone"), *FString::Printf(TEXT("(BoneName=\"foot_%s\")"), Side));
		bOk &= SetNodeField(Copy, TEXT("TargetBone"), *FString::Printf(TEXT("(BoneName=\"ik_foot_%s\")"), Side));
		bOk &= SetNodeField(Copy, TEXT("ControlSpace"), TEXT("BCS_ComponentSpace"));
		Copy->ReconstructNode();
		bOk &= Link(Graph, Feeding, PosePin(Copy, EGPD_Input), TEXT("pose -> foot copy"));
		Feeding = PosePin(Copy, EGPD_Output);
	}
	struct FLeg { const TCHAR* Foot; const TCHAR* Knee; const TCHAR* Alpha; const TCHAR* Target; };
	static const FLeg Legs[] = {{TEXT("foot_l"), TEXT("calf_l"), TEXT("FootAlphaL"), TEXT("FootTargetL")},
		{TEXT("foot_r"), TEXT("calf_r"), TEXT("FootAlphaR"), TEXT("FootTargetR")}};
	for (const FLeg& Leg : Legs)
	{
		FGraphNodeCreator<UAnimGraphNode_TwoBoneIK> Creator(Graph);
		UAnimGraphNode_TwoBoneIK* Ik = Creator.CreateNode();
		Ik->NodePosX = X; Ik->NodePosY = Y; X += 300;
		Creator.Finalize();
		bOk &= SetNodeField(Ik, TEXT("IKBone"), *FString::Printf(TEXT("(BoneName=\"%s\")"), Leg.Foot));
		bOk &= SetNodeField(Ik, TEXT("EffectorLocationSpace"), TEXT("BCS_WorldSpace"));
		bOk &= SetNodeField(Ik, TEXT("JointTargetLocationSpace"), TEXT("BCS_BoneSpace"));
		bOk &= SetNodeField(Ik, TEXT("JointTarget"), *FString::Printf(TEXT("(BoneReference=(BoneName=\"%s\"))"), Leg.Knee));
		Ik->ReconstructNode();
		bOk &= Link(Graph, Feeding, PosePin(Ik, EGPD_Input), TEXT("pose -> foot lock"));
		bOk &= Link(Graph, MakeGet(Graph, Leg.Alpha, Ik->NodePosX - 250, Ik->NodePosY + 120)->GetValuePin(), Ik->FindPin(TEXT("Alpha")), Leg.Alpha);
		bOk &= Link(Graph, MakeGet(Graph, Leg.Target, Ik->NodePosX - 250, Ik->NodePosY + 180)->GetValuePin(), Ik->FindPin(TEXT("EffectorLocation")), Leg.Target);
		Feeding = PosePin(Ik, EGPD_Output);
	}
	FGraphNodeCreator<UAnimGraphNode_ComponentToLocalSpace> ToLocalCreator(Graph);
	UAnimGraphNode_ComponentToLocalSpace* ToLocal = ToLocalCreator.CreateNode();
	ToLocal->NodePosX = X; ToLocal->NodePosY = Y;
	ToLocalCreator.Finalize();
	bOk &= Link(Graph, Feeding, PosePin(ToLocal, EGPD_Input), TEXT("foot lock -> component->local"));
	bOk &= Link(Graph, PosePin(ToLocal, EGPD_Output), RootIn, TEXT("component->local -> output"));
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: foot lock built after the blend (%s)"), bOk ? TEXT("all set") : TEXT("SOME STEPS FAILED"));
	return bOk;
}

/** duel.BuildAnimBP footlock [name]: adds the leg IK (BuildFootLock) to ABP_Duel_Katana_DB (or the named AnimBP in /Game/DuelPlay). */
void BuildFootLockCommand(const TArray<FString>& Args)
{
	const FString Name = Args.Num() > 1 ? Args[1] : FString(TEXT("ABP_Duel_Katana_DB"));
	UAnimBlueprint* Blueprint = LoadObject<UAnimBlueprint>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), CopyFolder, *Name, *Name));
	if (!Blueprint) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: no %s"), *Name); return; }
	UEdGraph* AnimGraph = nullptr;
	for (UEdGraph* Graph : Blueprint->FunctionGraphs)
		if (Graph && Graph->GetFName() == TEXT("AnimGraph")) AnimGraph = Graph;
	if (!AnimGraph || !BuildFootLock(*AnimGraph)) return;
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	DumpGraph(AnimGraph, 0);
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: %s compiled status=%d"), *Name, int32(Blueprint->Status));
	Save(Blueprint);
}

/**
 * duel.BuildAnimBP deadblend [Field=Value ...]: copies ABP_Duel_Katana to ABP_Duel_Katana_DB with a Dead Blending node in place
 * of the Inertialization node before the output (it extrapolates the outgoing pose with its velocity instead of holding it,
 * so a hand cut mid-swing coasts out instead of stopping dead). The fields set FAnimNode_DeadBlending (ExtrapolationHalfLife,
 * ExtrapolationHalfLifeMin, MaximumRotationVelocity, ...). Picked at spawn by duel.AnimBP 2.
 */
void BuildDeadBlend(const TArray<FString>& Args)
{
	const TCHAR* DbName = TEXT("ABP_Duel_Katana_DB");
	UAnimBlueprint* Blueprint = LoadObject<UAnimBlueprint>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), CopyFolder, DbName, DbName));
	if (!Blueprint)
	{
		UAnimBlueprint* Source = LoadObject<UAnimBlueprint>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), CopyFolder, CopyName, CopyName));
		if (!Source) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: build %s first (duel.BuildAnimBP)"), CopyName); return; }
		IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		Blueprint = Cast<UAnimBlueprint>(Tools.DuplicateAsset(DbName, CopyFolder, Source));
		UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: duplicated %s -> %s (%s)"), CopyName, DbName, Blueprint ? TEXT("ok") : TEXT("FAILED"));
		if (!Blueprint) return;
	}
	UEdGraph* AnimGraph = nullptr;
	for (UEdGraph* Graph : Blueprint->FunctionGraphs)
		if (Graph && Graph->GetFName() == TEXT("AnimGraph")) AnimGraph = Graph;
	UAnimGraphNode_Root* Root = nullptr;
	if (AnimGraph)
		for (UEdGraphNode* Node : AnimGraph->Nodes)
			if (UAnimGraphNode_Root* Candidate = Cast<UAnimGraphNode_Root>(Node)) Root = Candidate;
	UEdGraphPin* RootIn = Root ? PosePin(Root, EGPD_Input) : nullptr;
	if (!RootIn || RootIn->LinkedTo.Num() != 1) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: %s output pose not linked to exactly one node"), DbName); return; }
	UEdGraphNode* Feeding = RootIn->LinkedTo[0]->GetOwningNode();
	UAnimGraphNode_DeadBlending* Dead = Cast<UAnimGraphNode_DeadBlending>(Feeding);
	for (UEdGraphNode* Node : AnimGraph->Nodes)
		if (!Dead) Dead = Cast<UAnimGraphNode_DeadBlending>(Node); // the foot lock sits between it and the output
	if (!Dead)
	{
		UAnimGraphNode_Inertialization* Inertial = Cast<UAnimGraphNode_Inertialization>(Feeding);
		UEdGraphPin* InertialIn = Inertial ? PosePin(Inertial, EGPD_Input) : nullptr;
		if (!InertialIn || InertialIn->LinkedTo.Num() != 1) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: %s has no Inertialization node before the output"), DbName); return; }
		UEdGraphPin* Upstream = InertialIn->LinkedTo[0];
		FGraphNodeCreator<UAnimGraphNode_DeadBlending> Creator(*AnimGraph);
		Dead = Creator.CreateNode();
		Dead->NodePosX = Inertial->NodePosX;
		Dead->NodePosY = Inertial->NodePosY;
		Creator.Finalize();
		Inertial->BreakAllNodeLinks();
		AnimGraph->RemoveNode(Inertial);
		const UEdGraphSchema* Schema = AnimGraph->GetSchema();
		const bool bA = Schema->TryCreateConnection(Upstream, PosePin(Dead, EGPD_Input));
		const bool bB = Schema->TryCreateConnection(PosePin(Dead, EGPD_Output), RootIn);
		UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: Dead Blending in place of Inertialization (%d %d)"), bA, bB);
		if (!bA || !bB) return;
	}
	for (int32 i = 1; i < Args.Num(); ++i)
	{
		FString Field, Value;
		if (Args[i].Split(TEXT("="), &Field, &Value))
			UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: dead blending %s=%s %s"), *Field, *Value, SetNodeField(Dead, *Field, *Value) ? TEXT("set") : TEXT("FAILED"));
	}
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	DumpGraph(AnimGraph, 0);
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: %s compiled status=%d"), DbName, int32(Blueprint->Status));
	Save(Blueprint);
}

void Build(const TArray<FString>& Args)
{
	if (Args.Num() > 0 && Args[0] == TEXT("deadblend")) { BuildDeadBlend(Args); return; }
	if (Args.Num() > 0 && Args[0] == TEXT("footlock")) { BuildFootLockCommand(Args); return; }
	const bool bDumpOnly = Args.Num() > 0 && Args[0] == TEXT("dump");
	UAnimBlueprint* Blueprint = bDumpOnly ? LoadObject<UAnimBlueprint>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), CopyFolder, CopyName, CopyName)) : LoadOrCopy();
	if (!Blueprint && bDumpOnly) Blueprint = LoadObject<UAnimBlueprint>(nullptr, SourcePath);
	if (!Blueprint) return;
	UEdGraph* AnimGraph = nullptr;
	for (UEdGraph* Graph : Blueprint->FunctionGraphs)
		if (Graph && Graph->GetFName() == TEXT("AnimGraph")) AnimGraph = Graph;
	if (!AnimGraph) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: no AnimGraph in %s"), *Blueprint->GetPathName()); return; }
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: %s parent=%s"), *Blueprint->GetPathName(), *GetNameSafe(Blueprint->ParentClass));
	DumpGraph(AnimGraph, 0);
	if (bDumpOnly) return;

	UAnimGraphNode_Root* Root = nullptr;
	for (UEdGraphNode* Node : AnimGraph->Nodes)
		if (UAnimGraphNode_Root* Candidate = Cast<UAnimGraphNode_Root>(Node)) Root = Candidate;
	UEdGraphPin* RootIn = Root ? PosePin(Root, EGPD_Input) : nullptr;
	if (!RootIn || RootIn->LinkedTo.Num() != 1) { UE_LOG(LogTemp, Error, TEXT("DuelAnimBP: output pose not linked to exactly one node")); return; }
	UEdGraphPin* Feeding = RootIn->LinkedTo[0];
	if (Cast<UAnimGraphNode_Inertialization>(Feeding->GetOwningNode()))
	{
		UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: Inertialization already feeds the output pose"));
	}
	else
	{
		FGraphNodeCreator<UAnimGraphNode_Inertialization> Creator(*AnimGraph);
		UAnimGraphNode_Inertialization* Inertial = Creator.CreateNode();
		Inertial->NodePosX = Root->NodePosX - 260;
		Inertial->NodePosY = Root->NodePosY;
		Creator.Finalize();
		UEdGraphPin* In = PosePin(Inertial, EGPD_Input);
		UEdGraphPin* Out = PosePin(Inertial, EGPD_Output);
		const UEdGraphSchema* Schema = AnimGraph->GetSchema();
		RootIn->BreakAllPinLinks();
		const bool bA = In && Schema->TryCreateConnection(Feeding, In);
		const bool bB = Out && Schema->TryCreateConnection(Out, RootIn);
		UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: inserted Inertialization between %s and the output pose (%d %d)"),
			*Feeding->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString(), bA, bB);
		if (!bA || !bB) return;
	}
	if (Blueprint->ParentClass != UDuelAnimInstance::StaticClass())
	{
		Blueprint->ParentClass = UDuelAnimInstance::StaticClass();
		FBlueprintEditorUtils::RefreshAllNodes(Blueprint);
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: reparented to DuelAnimInstance"));
	}
	BuildLocomotion(*Blueprint, *AnimGraph);
	BuildClashIK(*AnimGraph);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	DumpGraph(AnimGraph, 0);
	UE_LOG(LogTemp, Display, TEXT("DuelAnimBP: compiled status=%d"), int32(Blueprint->Status));
	Save(Blueprint);
}

FAutoConsoleCommand BuildCommand(TEXT("duel.BuildAnimBP"),
	TEXT("Editor: builds /Game/DuelPlay/ABP_Duel_Katana (copy of the bundle's AnimBP with an Inertialization node before the output). Arg 'dump' only lists the graph; 'deadblend [Field=Value ...]' builds the Dead Blending variant ABP_Duel_Katana_DB (duel.AnimBP 2); 'footlock [name]' adds the leg IK of duel.FootLock to ABP_Duel_Katana_DB (or the named copy)."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&Build));
}

#endif
