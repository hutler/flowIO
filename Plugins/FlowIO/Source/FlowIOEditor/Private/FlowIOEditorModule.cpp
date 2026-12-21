#include "Modules/ModuleManager.h"

#include "FlowIOGraphActor.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "FlowIOScene.h"
#include "Brushes/SlateBoxBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"

class FFlowIOEditorModule final : public IModuleInterface
{
    TSharedPtr<FSlateStyleSet> Style;
    FDelegateHandle Handle, ResumeHandle;
    static void Resume(bool)
    {
        // The user can close a graph or change the trace target while paused.
        // Native PIE Resume must still release every stopped instance.
        TArray<TWeakObjectPtr<AFlowIOGraphActor>> Suspended;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.WorldType == EWorldType::PIE && Context.World())
                for (TActorIterator<AFlowIOGraphActor> It(Context.World()); It; ++It)
                    if (It->GetPausedNode().IsValid()) Suspended.Add(*It);
        for (auto& Actor : Suspended)
            if (Actor.IsValid()) Actor->ResumeBreakpoint();
    }
public:
    void StartupModule() override
    {
        // FlowGraph v2.4-5.8, FlowEditorStyle.cpp. MIT, ThirdParty/FlowGraph/LICENSE.txt.
        Style = MakeShared<FSlateStyleSet>("FlowIOEditor");
        Style->SetContentRoot(IPluginManager::Get().FindPlugin(TEXT("FlowIO"))->GetBaseDir() / TEXT("Resources/FlowGraph"));
        auto Box = [this](const TCHAR* Name, const TCHAR* File, FMargin Margin)
        {
            Style->Set(Name, new FSlateBoxBrush(Style->RootToContentDir(File,TEXT(".png")),Margin));
        };
        Box(TEXT("Body"), TEXT("FlowNode_Body"), FMargin(16.f/64.f));
        Box(TEXT("Title"), TEXT("FlowNode_Title"), FMargin(8.f/64.f,0,0,0));
        Box(TEXT("Active"), TEXT("FlowNode_Shadow_Active"), FMargin(18.f/64.f));
        Box(TEXT("Recent"), TEXT("FlowNode_Shadow_WasActive"), FMargin(18.f/64.f));
        FSlateStyleRegistry::RegisterSlateStyle(*Style);
        ResumeHandle = FEditorDelegates::ResumePIE.AddStatic(&Resume);
        Handle = AFlowIOGraphActor::OnMapCheck.AddStatic(&FFlowIOScene::CheckMap);
    }
    void ShutdownModule() override
    {
        FEditorDelegates::ResumePIE.Remove(ResumeHandle);
        AFlowIOGraphActor::OnMapCheck.Remove(Handle);
        FSlateStyleRegistry::UnRegisterSlateStyle(*Style);
        Style.Reset();
    }
};

IMPLEMENT_MODULE(FFlowIOEditorModule, FlowIOEditor)
