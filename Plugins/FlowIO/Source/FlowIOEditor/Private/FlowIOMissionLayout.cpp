#include "SFlowIOWorkspace.h"
#include "Framework/Application/SlateApplication.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

TPair<FGuid,FName> UFlowIOEdNode::Endpoint(const UEdGraphPin* Pin)
{
    auto* Node=CastChecked<UFlowIOEdNode>(Pin->GetOwningNode());
    if (const auto* Real=Node->Boundary.Find(Pin->PinName)) return *Real;
    return {Node->NodeGuid,Pin->PinName};
}

void UFlowIOEdNode::UpdateBlockPosition()
{
    auto* GraphAsset=Canvas()->Asset();
    auto* B=GraphAsset->Blocks.FindByPredicate([this](const auto& Item){return Item.Id==NodeGuid;});
    if (!B) return;
    FIntPoint Next(NodePosX,NodePosY);
    const auto Offset=Next-B->Position;
    if (Offset==FIntPoint::ZeroValue) return;
    GraphAsset->Modify();
    B->Position=Next;
    for (UEdGraphNode* N:Canvas()->Hidden)
        if (B->Members.Contains(N->NodeGuid))
        {
            N->NodePosX+=Offset.X;
            N->NodePosY+=Offset.Y;
        }
    for (auto& N:GraphAsset->Nodes) if (B->Members.Contains(N.Id)) N.Position+=Offset;
}

void SFlowIOWorkspace::AddBookmark(FString Name)
{
    auto* G=Canvas->Asset();
    Name.TrimStartAndEndInline();
    if (Name.IsEmpty()) return;
    FScopedTransaction Tx(INVTEXT("Save graph bookmark"));
    G->Modify();
    auto* Existing=G->Bookmarks.FindByPredicate([&](const auto& B){return B.Name==Name;});
    auto& Mark=Existing?*Existing:G->Bookmarks.AddDefaulted_GetRef();
    Mark.Name=Name;
    GraphView->GetViewLocation(Mark.Origin,Mark.Zoom);
}

void SFlowIOWorkspace::MoveToBookmark(int32 Index)
{
    const auto& All=Canvas->Asset()->Bookmarks;
    if (All.IsValidIndex(Index)) GraphView->SetViewLocation(All[Index].Origin,All[Index].Zoom);
}

void SFlowIOWorkspace::EditBookmark(int32 Index,FString Name)
{
    auto* G=Canvas->Asset();
    Name.TrimStartAndEndInline();
    if (!G->Bookmarks.IsValidIndex(Index) || G->Bookmarks.ContainsByPredicate([&](const auto& B){return B.Name==Name;})) return;
    FScopedTransaction Tx(INVTEXT("Edit graph bookmark"));
    G->Modify();
    if (Name.IsEmpty()) G->Bookmarks.RemoveAt(Index);
    else G->Bookmarks[Index].Name=Name;
}

void SFlowIOWorkspace::CollapseSelection(FString Name)
{
    FFlowIOBlock Block;
    Block.Position=FIntPoint(MAX_int32,MAX_int32);
    Block.Name=Name.TrimStartAndEnd();
    if (Block.Name.IsEmpty()) Block.Name=TEXT("Selection");
    Block.Id=FGuid::NewGuid();
    for (auto* Object:GraphView->GetSelectedNodes())
    {
        auto* N=Cast<UFlowIOEdNode>(Object);
        if (!N || N->IsBlock()) continue;
        Block.Members.Add(N->NodeGuid);
        Block.Position=Block.Position.ComponentMin(FIntPoint(N->NodePosX,N->NodePosY));
    }
    if (Block.Members.Num()<2) return;
    FScopedTransaction Tx(INVTEXT("Collapse FlowIO selection"));
    Canvas->Asset()->Modify();
    Canvas->Asset()->Blocks.Add(Block);
    GraphView->ClearSelectionSet();
    Canvas->Rebuild();
    RefreshMatches();
}

void SFlowIOWorkspace::ExpandBlock(FGuid Id)
{
    auto* Asset=Canvas->Asset();
    int32 I=Asset->Blocks.IndexOfByPredicate([Id](const auto& B){return B.Id==Id;});
    if (I==INDEX_NONE) return;
    FScopedTransaction Tx(INVTEXT("Expand FlowIO block"));
    Asset->Modify();
    Asset->Blocks.RemoveAt(I);
    GraphView->ClearSelectionSet();
    Canvas->Rebuild();
    RefreshMatches();
}

TSharedRef<SWidget> SFlowIOWorkspace::NavigationMenu()
{
    auto Rows=SNew(SVerticalBox);
    auto Input=SNew(SEditableTextBox).HintText(INVTEXT("Name for bookmark or selected block"));
    auto Action=[](FString Label,TFunction<void()> Function)
    {
        return SNew(SButton).Text(FText::FromString(Label)).OnClicked_Lambda([Function]
        {
            FSlateApplication::Get().DismissAllMenus();
            Function();
            return FReply::Handled();
        });
    };
    Rows->AddSlot().AutoHeight().Padding(6)[Input];
    Rows->AddSlot().AutoHeight().Padding(6,0,6,8)
    [
        SNew(SHorizontalBox)
        +SHorizontalBox::Slot().FillWidth(1)[Action(TEXT("Save view"),[this,Input]{ AddBookmark(Input->GetText().ToString()); })]
        +SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)[Action(TEXT("Collapse selection"),[this,Input]{CollapseSelection(Input->GetText().ToString());})]
    ];
    auto* Asset=Canvas->Asset();
    for (int32 I=0;I<Asset->Bookmarks.Num();++I)
    {
        Rows->AddSlot().AutoHeight().Padding(6,2)
        [
            SNew(SHorizontalBox)
            +SHorizontalBox::Slot().FillWidth(1)[Action(Asset->Bookmarks[I].Name,[this,I]{MoveToBookmark(I);})]
            +SHorizontalBox::Slot().AutoWidth().Padding(4,0)
            [Action(TEXT("Rename"),[this,I,Input]
            {
                auto Name=Input->GetText().ToString().TrimStartAndEnd();
                if (!Name.IsEmpty()) EditBookmark(I,Name);
            })]
            +SHorizontalBox::Slot().AutoWidth()[Action(TEXT("Delete"),[this,I]{EditBookmark(I,FString());})]
        ];
    }
    for (const auto& B:Asset->Blocks)
        Rows->AddSlot().AutoHeight().Padding(6,3)[Action(TEXT("Expand   /   ")+B.Name,[this,Id=B.Id]{ExpandBlock(Id);})];
    return SNew(SBox).WidthOverride(355).MaxDesiredHeight(460)
        [SNew(SScrollBox)+SScrollBox::Slot()[Rows]];
}
