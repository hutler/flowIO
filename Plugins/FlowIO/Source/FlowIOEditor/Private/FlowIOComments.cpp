// Adapted from SFlowGraphEditor::OnCreateComment in FlowGraph v2.4-5.8.
// Copyright (c) https://github.com/MothCocoon/FlowGraph/graphs/contributors
// MIT license in ThirdParty/FlowGraph/LICENSE.txt.
#include "SFlowIOWorkspace.h"
#include "SGraphNodeComment.h"
#include "ScopedTransaction.h"

namespace
{
    class SFlowIOComment : public SGraphNodeComment
    {
    public:
        virtual void MoveTo(const FVector2f& Position, FNodeSet& Filter, bool bMarkDirty) override
        {
            SGraphNodeComment::MoveTo(Position, Filter, bMarkDirty);
            // Group movement changes child positions without calling their Slate MoveTo.
            if (bMarkDirty) CastChecked<UFlowIOEdGraph>(GraphNode->GetGraph())->Store();
        }
    };
}

TSharedPtr<SGraphNode> UFlowIOCommentNode::CreateVisualWidget()
{
    return SNew(SFlowIOComment, this);
}

FFlowIOComment UFlowIOCommentNode::Snapshot() const
{
    FFlowIOComment Data;
    Data.Id = NodeGuid;
    Data.Position = FIntPoint(NodePosX,NodePosY);
    Data.Size = FIntPoint(NodeWidth,NodeHeight);
    Data.Text = NodeComment;
    Data.Color = CommentColor;
    Data.FontSize = FontSize;
    Data.Details = NodeDetails;
    Data.bShowBubble = bCommentBubbleVisible_InDetailsPanel;
    Data.bTintBubble = bColorCommentBubble;
    Data.bMoveGroup = MoveMode == ECommentBoxMode::GroupMovement;
    return Data;
}

void UFlowIOCommentNode::ResizeNode(const FVector2f& Size)
{
    Super::ResizeNode(Size);
    if (auto* Graph = Cast<UFlowIOEdGraph>(GetGraph())) Graph->Store();
}

void UFlowIOCommentNode::OnRenameNode(const FString& NewName)
{
    Super::OnRenameNode(NewName);
    if (auto* Graph = Cast<UFlowIOEdGraph>(GetGraph())) Graph->Store();
}

void UFlowIOCommentNode::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    Super::PostEditChangeProperty(Event);
    if (auto* Graph = Cast<UFlowIOEdGraph>(GetGraph())) Graph->Store();
}

UFlowIOCommentNode* UFlowIOEdGraph::AddComment(const FFlowIOComment& Data)
{
    if (!bUpdating) Modify();
    auto* Node = NewObject<UFlowIOCommentNode>(this, NAME_None, RF_Transactional | RF_Transient);
    Node->NodeGuid = Data.Id.IsValid() ? Data.Id : FGuid::NewGuid();
    Node->NodeComment = Data.Text;
    Node->NodeDetails = Data.Details;
    Node->CommentColor = Data.Color;
    Node->FontSize = Data.FontSize;
    Node->MoveMode = Data.bMoveGroup ? ECommentBoxMode::GroupMovement : ECommentBoxMode::NoGroupMovement;
    Node->bCommentBubbleVisible_InDetailsPanel = Data.bShowBubble;
    Node->bCommentBubbleVisible = Data.bShowBubble;
    Node->bColorCommentBubble = Data.bTintBubble;
    Node->NodePosX = Data.Position.X;
    Node->NodePosY = Data.Position.Y;
    Node->NodeWidth = Data.Size.X;
    Node->NodeHeight = Data.Size.Y;
    if (bUpdating) Nodes.Add(Node);
    else AddNode(Node,true,true);
    Store();
    return Node;
}

void SFlowIOWorkspace::CreateComment()
{
    FScopedTransaction Tx(INVTEXT("Add FlowIO comment"));
    FFlowIOComment Data;
    Data.Text = TEXT("Comment");
    FSlateRect Bounds;
    if (GraphView->GetBoundsForSelectedNodes(Bounds, 35.f))
    {
        Data.Position = FIntPoint(FMath::FloorToInt(Bounds.Left), FMath::FloorToInt(Bounds.Top)-30);
        Data.Size = FIntPoint(FMath::CeilToInt(Bounds.Right - Bounds.Left), FMath::CeilToInt(Bounds.Bottom - Bounds.Top)+30);
    }
    else
    {
        FVector2f Origin;
        float Zoom;
        GraphView->GetViewLocation(Origin,Zoom);
        const auto Center = Origin + GraphView->GetCachedGeometry().GetLocalSize() * .5f / FMath::Max(.1f,Zoom);
        Data.Position = FIntPoint(FMath::RoundToInt(Center.X)-220,FMath::RoundToInt(Center.Y)-120);
    }
    auto* Node = Canvas->AddComment(Data);
    GraphView->ClearSelectionSet();
    GraphView->SetNodeSelection(Node,true);
    GraphView->JumpToNode(Node,true);
}
