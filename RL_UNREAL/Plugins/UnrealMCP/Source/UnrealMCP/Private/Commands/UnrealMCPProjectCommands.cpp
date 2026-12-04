#include "Commands/UnrealMCPProjectCommands.h"
#include "Commands/UnrealMCPCommonUtils.h"
#include "GameFramework/InputSettings.h"
#include "Editor.h"
#include "IPythonScriptPlugin.h"
#include "Settings/LevelEditorPlaySettings.h"

FUnrealMCPProjectCommands::FUnrealMCPProjectCommands()
{
}

TSharedPtr<FJsonObject> FUnrealMCPProjectCommands::HandleCommand(const FString& CommandType, const TSharedPtr<FJsonObject>& Params)
{
    if (CommandType == TEXT("create_input_mapping"))
    {
        return HandleCreateInputMapping(Params);
    }
    
    if (CommandType == TEXT("run_python")) return HandleRunPython(Params);
    if (CommandType == TEXT("pie_start")) return HandlePieStart(Params);
    if (CommandType == TEXT("pie_stop")) return HandlePieStop();
    if (CommandType == TEXT("pie_status")) return HandlePieStatus();

    return FUnrealMCPCommonUtils::CreateErrorResponse(FString::Printf(TEXT("Unknown project command: %s"), *CommandType));
}

TSharedPtr<FJsonObject> FUnrealMCPProjectCommands::HandleCreateInputMapping(const TSharedPtr<FJsonObject>& Params)
{
    // Get required parameters
    FString ActionName;
    if (!Params->TryGetStringField(TEXT("action_name"), ActionName))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'action_name' parameter"));
    }

    FString Key;
    if (!Params->TryGetStringField(TEXT("key"), Key))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'key' parameter"));
    }

    // Get the input settings
    UInputSettings* InputSettings = GetMutableDefault<UInputSettings>();
    if (!InputSettings)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Failed to get input settings"));
    }

    // Create the input action mapping
    FInputActionKeyMapping ActionMapping;
    ActionMapping.ActionName = FName(*ActionName);
    ActionMapping.Key = FKey(*Key);

    // Add modifiers if provided
    if (Params->HasField(TEXT("shift")))
    {
        ActionMapping.bShift = Params->GetBoolField(TEXT("shift"));
    }
    if (Params->HasField(TEXT("ctrl")))
    {
        ActionMapping.bCtrl = Params->GetBoolField(TEXT("ctrl"));
    }
    if (Params->HasField(TEXT("alt")))
    {
        ActionMapping.bAlt = Params->GetBoolField(TEXT("alt"));
    }
    if (Params->HasField(TEXT("cmd")))
    {
        ActionMapping.bCmd = Params->GetBoolField(TEXT("cmd"));
    }

    // Add the mapping
    InputSettings->AddActionMapping(ActionMapping);
    InputSettings->SaveConfig();

    TSharedPtr<FJsonObject> ResultObj = MakeShared<FJsonObject>();
    ResultObj->SetStringField(TEXT("action_name"), ActionName);
    ResultObj->SetStringField(TEXT("key"), Key);
    return ResultObj;
} 

// Runs Python code inside the running editor and returns its captured output. Executes on the game thread like every other command.
TSharedPtr<FJsonObject> FUnrealMCPProjectCommands::HandleRunPython(const TSharedPtr<FJsonObject>& Params)
{
    FString Code;
    if (!Params->TryGetStringField(TEXT("code"), Code))
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Missing 'code' parameter"));
    }
    IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
    if (!Python || !Python->IsPythonAvailable())
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Python is not available in this editor"));
    }
    FPythonCommandEx Command;
    Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
    Command.FileExecutionScope = EPythonFileExecutionScope::Public;
    Command.Command = Code;
    const bool bOk = Python->ExecPythonCommandEx(Command);

    FString Output;
    for (const FPythonLogOutputEntry& Entry : Command.LogOutput)
    {
        Output += FString::Printf(TEXT("[%s] %s\n"), LexToString(Entry.Type), *Entry.Output);
    }
    if (!bOk)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(Output + Command.CommandResult);
    }
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetBoolField(TEXT("success"), true);
    Result->SetStringField(TEXT("output"), Output);
    Result->SetStringField(TEXT("result"), Command.CommandResult);
    return Result;
}

TSharedPtr<FJsonObject> FUnrealMCPProjectCommands::HandlePieStart(const TSharedPtr<FJsonObject>& Params)
{
    if (!GEditor)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Editor is not available"));
    }
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    if (GEditor->PlayWorld)
    {
        Result->SetBoolField(TEXT("success"), true);
        Result->SetStringField(TEXT("message"), TEXT("PIE already running"));
        return Result;
    }
    FRequestPlaySessionParams PlayParams;
    PlayParams.WorldType = EPlaySessionWorldType::PlayInEditor;
    GEditor->RequestPlaySession(PlayParams);
    Result->SetBoolField(TEXT("success"), true);
    Result->SetStringField(TEXT("message"), TEXT("PIE requested; it starts on the next editor tick (poll pie_status)"));
    return Result;
}

TSharedPtr<FJsonObject> FUnrealMCPProjectCommands::HandlePieStop()
{
    if (!GEditor)
    {
        return FUnrealMCPCommonUtils::CreateErrorResponse(TEXT("Editor is not available"));
    }
    if (GEditor->PlayWorld) GEditor->RequestEndPlayMap();
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetBoolField(TEXT("success"), true);
    Result->SetStringField(TEXT("message"), TEXT("PIE stop requested"));
    return Result;
}

TSharedPtr<FJsonObject> FUnrealMCPProjectCommands::HandlePieStatus()
{
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetBoolField(TEXT("success"), true);
    Result->SetBoolField(TEXT("running"), GEditor && GEditor->PlayWorld != nullptr);
    return Result;
}
