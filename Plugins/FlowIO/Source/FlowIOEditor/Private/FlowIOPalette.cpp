// Adapted from MothCocoon/FlowGraph v2.4-5.8: SFlowPalette,
// SGraphEditorActionMenuFlow and SFlowGraphEditor::BindGraphCommands.
// Copyright (c) https://github.com/MothCocoon/FlowGraph/graphs/contributors
// MIT license in ThirdParty/FlowGraph/LICENSE.txt.
#include "SFlowIOWorkspace.h"
#include "SGraphActionMenu.h"
#include "GraphEditorActions.h"
#include "GraphEditorDragDropAction.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Commands/GenericCommands.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "ScopedTransaction.h"

namespace
{
    const TMap<FKey,EFlowIOOp>& Shortcuts()
    {
        static const TMap<FKey,EFlowIOOp> Map{
            {EKeys::B,EFlowIOOp::Branch}, {EKeys::S,EFlowIOOp::Sequence},
            {EKeys::D,EFlowIOOp::Delay}, {EKeys::L,EFlowIOOp::Listener},
            {EKeys::I,EFlowIOOp::CallInput}, {EKeys::O,EFlowIOOp::OnOutput}};
        return Map;
    }

    class SFlowActionList final : public SBorder
    {
        UEdGraph* Graph = nullptr;
        TArray<UEdGraphPin*> Dragged;
        FVector2f Position;
        SGraphEditor::FActionMenuClosed OnClosed;

    public:
        SLATE_BEGIN_ARGS(SFlowActionList) {} SLATE_END_ARGS()
        TSharedPtr<SGraphActionMenu> Menu;
        void Construct(const FArguments&, UEdGraph* InGraph, FVector2f Location, const TArray<UEdGraphPin*>& Pins,
                       bool bExpand, SGraphEditor::FActionMenuClosed Closed)
        {
            Graph = InGraph;
            Position = Location;
            Dragged = Pins;
            OnClosed = Closed;
            SBorder::Construct(SBorder::FArguments()
                .BorderImage(FAppStyle::GetBrush("Menu.Background")).Padding(5.f)
                [SNew(SBox).WidthOverride(400.f).MaxDesiredHeight(480)
                    [SAssignNew(Menu,SGraphActionMenu)
                        .OnActionSelected(this,&SFlowActionList::Selected)
                        .OnCollectAllActions(this,&SFlowActionList::Collect)
                        .AutoExpandActionMenu(bExpand)]]);
        }

        virtual ~SFlowActionList() override { OnClosed.ExecuteIfBound(); }

        void Selected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& Actions, ESelectInfo::Type Reason)
        {
            if (Reason != ESelectInfo::OnMouseClick && Reason != ESelectInfo::OnKeyPress) return;
            for (const auto& Item : Actions)
            {
                if (!Item || !Graph) continue;
                Item->PerformAction(Graph, Dragged, Position);
                FSlateApplication::Get().DismissAllMenus();
                break;
            }
        }

        void Collect(FGraphActionListBuilderBase& Out)
        {
            FGraphContextMenuBuilder Builder(Graph);
            if (Dragged.Num()) Builder.FromPin = Dragged[0];
            Graph->GetSchema()->GetGraphContextActions(Builder);
            Out.Append(Builder);
        }
    };
}

FActionMenuContent SFlowIOWorkspace::ActionMenu(UEdGraph* Graph,const FVector2f& Pos,const TArray<UEdGraphPin*>& Pins,
    bool bExpand,SGraphEditor::FActionMenuClosed Closed)
{
    auto Menu = SNew(SFlowActionList,Graph,Pos,Pins,bExpand,Closed);
    return FActionMenuContent(Menu,Menu->Menu->GetFilterTextBox());
}

TSharedRef<SWidget> SFlowIOWorkspace::MakePalette()
{
    return SNew(SBorder).Padding(2.f).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
    [
        SAssignNew(Palette,SGraphActionMenu)
        .OnCollectAllActions_Lambda([this](FGraphActionListBuilderBase& Out)
        {
            FGraphContextMenuBuilder Builder(Canvas.Get());
            Canvas->GetSchema()->GetGraphContextActions(Builder);
            Out.Append(Builder);
        })
        .OnActionDragged_Lambda([](const TArray<TSharedPtr<FEdGraphSchemaAction>>& Actions, const FPointerEvent&)
        {
            return Actions.Num() ? FReply::Handled().BeginDragDrop(FGraphSchemaActionDragDropAction::New(Actions[0])) : FReply::Unhandled();
        })
        .OnActionDoubleClicked_Lambda([this](const TArray<TSharedPtr<FEdGraphSchemaAction>>& Actions)
        {
            FVector2f Offset;
            float Zoom;
            GraphView->GetViewLocation(Offset, Zoom);
            const FVector2f Position = Offset + GraphView->GetCachedGeometry().GetLocalSize() * .5f / FMath::Max(.1f,Zoom);
            for (auto& Item : Actions) Item->PerformAction(Canvas.Get(), nullptr, Position);
        })
        .AutoExpandActionMenu(true)
    ];
}

void SFlowIOWorkspace::RefreshPalette()
{
    if (Palette) Palette->RefreshAllActions(true,false);
}

FReply SFlowIOWorkspace::SpawnShortcut(FInputChord Chord, const FVector2f& Location)
{
    if (Chord.bCtrl || Chord.bShift || Chord.bAlt || Chord.bCmd) return FReply::Unhandled();
    const EFlowIOOp* Op = Shortcuts().Find(Chord.Key);
    if (!Op) return FReply::Unhandled();
    FScopedTransaction Transaction(INVTEXT("Create FlowIO node"));
    FFlowIONode N;
    N.Op = *Op;
    N.bStartByPin=N.Op==EFlowIOOp::Listener;
    Canvas->AddRule(N, Location);
    return FReply::Handled();
}

namespace
{
    using FLayoutOp = void (SGraphEditor::*)();
    struct FArrangement
    {
        TSharedPtr<FUICommandInfo> Command;
        FLayoutOp Apply;
    };
    TArray<FArrangement> LayoutOps()
    {
        const auto& C = FGraphEditorCommands::Get();
        return {{C.AlignNodesTop,&SGraphEditor::OnAlignTop},{C.AlignNodesMiddle,&SGraphEditor::OnAlignMiddle},
            {C.AlignNodesBottom,&SGraphEditor::OnAlignBottom},{C.AlignNodesLeft,&SGraphEditor::OnAlignLeft},
            {C.AlignNodesCenter,&SGraphEditor::OnAlignCenter},{C.AlignNodesRight,&SGraphEditor::OnAlignRight},
            {C.StraightenConnections,&SGraphEditor::OnStraightenConnections}};
    }
}

void SFlowIOWorkspace::BindLayoutCommands(const TSharedRef<FUICommandList>& Commands)
{
    Commands->MapAction(FGenericCommands::Get().SelectAll, FExecuteAction::CreateSP(GraphView.Get(),&SGraphEditor::SelectAllNodes));
    for (const auto& Op : LayoutOps())
        Commands->MapAction(Op.Command,FExecuteAction::CreateSPLambda(this,[this,Op]
        {
            FScopedTransaction Transaction(INVTEXT("Arrange FlowIO nodes"));
            (GraphView.Get()->*Op.Apply)();
            Canvas->Store();
        }));
}

TSharedRef<SWidget> SFlowIOWorkspace::LayoutMenu()
{
    FMenuBuilder Menu(true,nullptr);
    for (const auto& Op : LayoutOps())
        Menu.AddMenuEntry(Op.Command->GetLabel(),Op.Command->GetDescription(),Op.Command->GetIcon(),
            FUIAction(FExecuteAction::CreateSPLambda(this,[this,Op]
            {
                FScopedTransaction Transaction(INVTEXT("Arrange FlowIO nodes"));
                (GraphView.Get()->*Op.Apply)();
                Canvas->Store();
            })));
    return Menu.MakeWidget();
}
