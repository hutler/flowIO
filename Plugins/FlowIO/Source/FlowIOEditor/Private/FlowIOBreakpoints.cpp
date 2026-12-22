// Node breakpoint controls adapted from FlowGraph v2.4-5.8, FlowGraphEditor.cpp
// and FlowDebuggerSubsystem.cpp. Copyright (c) https://github.com/MothCocoon/FlowGraph/graphs/contributors
// MIT license in ThirdParty/FlowGraph/LICENSE.txt.
#include "SFlowIOWorkspace.h"
#include "FlowIOGraphActor.h"
#include "Editor.h"
#include "GraphEditorActions.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
    const TCHAR* Section = TEXT("FlowIO.Breakpoints");

    bool IsExecutable(const UObject* Object)
    {
        const auto* Node = Cast<UFlowIOEdNode>(Object);
        return Node && !Node->IsBlock() && Node->Rule.Op!=EFlowIOOp::IsMissionState &&
            Node->Rule.Op!=EFlowIOOp::Reroute && Node->Rule.Op != EFlowIOOp::Compare && Node->Rule.Op != EFlowIOOp::Get &&
            Node->Rule.Op != EFlowIOOp::And;
    }
}

void SFlowIOWorkspace::SetupBreakpoints(const TSharedRef<FUICommandList>& Commands)
{
    Commands->MapAction(FGraphEditorCommands::Get().ToggleBreakpoint,
        FExecuteAction::CreateSP(this,&SFlowIOWorkspace::ToggleBreakpoints),
        FCanExecuteAction::CreateSP(this,&SFlowIOWorkspace::CanToggleBreakpoint));
    TArray<FString> Saved;
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture")))
        GConfig->GetArray(Section,*Canvas->Asset()->GetPathName(),Saved,GEditorPerProjectIni);
    for (const FString& Item : Saved)
    {
        FGuid Id;
        if (FGuid::Parse(Item,Id)) Canvas->Breakpoints.Add(Id);
    }
    AFlowIOGraphActor::BeforeNode.AddSP(this,&SFlowIOWorkspace::BeforeNode);
}

bool SFlowIOWorkspace::CanToggleBreakpoint() const
{
    for (auto* Item : GraphView->GetSelectedNodes())
        if (IsExecutable(Item)) return true;
    return false;
}

void SFlowIOWorkspace::ToggleBreakpoints()
{
    for (auto* Item : GraphView->GetSelectedNodes())
        if (IsExecutable(Item))
        {
            const FGuid Id = CastChecked<UFlowIOEdNode>(Item)->NodeGuid;
            if (!Canvas->Breakpoints.Remove(Id)) Canvas->Breakpoints.Add(Id);
        }
    auto* Asset = Canvas->Asset();
    if (Asset->GetOutermost() != GetTransientPackage() && !FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture")))
    {
        TArray<FString> Saved;
        for (const auto& Id : Canvas->Breakpoints) Saved.Add(Id.ToString());
        GConfig->SetArray(Section,*Asset->GetPathName(),Saved,GEditorPerProjectIni);
    }
    GraphView->Invalidate(EInvalidateWidgetReason::Paint);
}

void SFlowIOWorkspace::BeforeNode(AFlowIOGraphActor* Runner, FGuid Id, bool& bPause)
{
    if (bPause || Runner->Graph != Canvas->Asset() || !Canvas->Breakpoints.Contains(Id) ||
        (DebugActor.IsValid() && Runner != DebugActor.Get()) || !GEditor || !GEditor->IsPlayingSessionInEditor()) return;
    if (!DebugActor.IsValid()) SelectTrace(Runner);
    bPause = true;
    Canvas->HitNode = Id;
    GEditor->SetPIEWorldsPaused(true);
    GEditor->PlaySessionPaused();
    FocusNode(Id);
}

FReply SFlowIOWorkspace::ContinuePIE()
{
    if (GEditor && GEditor->IsPlayingSessionInEditor() && DebugActor.IsValid() && DebugActor->GetPausedNode().IsValid())
    {
        GEditor->SetPIEWorldsPaused(false);
        GEditor->PlaySessionResumed();
    }
    return FReply::Handled();
}

TSharedRef<SWidget> SFlowIOWorkspace::BreakpointControls()
{
    return SNew(SHorizontalBox)
        +SHorizontalBox::Slot().AutoWidth()
        [
            SNew(SButton).ToolTipText(INVTEXT("Toggle breakpoint on selected execution nodes (F9)"))
            .IsEnabled(this,&SFlowIOWorkspace::CanToggleBreakpoint)
            .OnClicked_Lambda([this]{ ToggleBreakpoints(); return FReply::Handled(); })
            [
                SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [SNew(SImage).Image(FAppStyle::GetBrush("Kismet.Breakpoint.EnabledAndValid"))]
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3,0,0,0)
                [SNew(STextBlock).Text(INVTEXT("F9"))]
            ]
        ]
        +SHorizontalBox::Slot().AutoWidth().Padding(4,0,0,0)
        [
            SNew(SButton).Text(INVTEXT("Continue")).OnClicked(this,&SFlowIOWorkspace::ContinuePIE)
                .ButtonColorAndOpacity(FLinearColor(.07f,.52f,.39f))
                .Visibility_Lambda([this]{ return DebugActor.IsValid() && DebugActor->GetPausedNode().IsValid()
                    ? EVisibility::Visible : EVisibility::Collapsed; })
        ];
}
