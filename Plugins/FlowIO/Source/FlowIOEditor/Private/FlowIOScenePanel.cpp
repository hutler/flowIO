#include "SFlowIOWorkspace.h"
#include "FlowIOComponent.h"
#include "FlowIOGraphActor.h"
#include "Editor.h"
#include "IDetailsView.h"
#include "ScopedTransaction.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FlowIOScene"
TSharedRef<SWidget> SFlowIOWorkspace::MakeScenePanel()
{
    auto Panel = SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight().Padding(8,7)
        [
            SNew(SHorizontalBox)
            +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [SNew(STextBlock).Text(LOCTEXT("Scene","Scene I/O")).Font(FAppStyle::GetFontStyle("NormalFontBold"))]
            +SHorizontalBox::Slot().AutoWidth()
            [SNew(SButton).Text(LOCTEXT("Refresh","Refresh")).OnClicked_Lambda([this]{ return Validate(); })]
        ]
        +SVerticalBox::Slot().AutoHeight().Padding(7,0,7,5)
        [SNew(SSearchBox).HintText(LOCTEXT("Find","Target name or port"))
            .OnTextChanged_Lambda([this](const FText& InText){ Search = InText.ToString(); RefreshRows(); })]
        +SVerticalBox::Slot().FillHeight(1)
        [SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(SceneRows, SVerticalBox)]]
        +SVerticalBox::Slot().AutoHeight().Padding(9)
        [SNew(STextBlock).Text(LOCTEXT("Hint","Shift: bind   ·   Ctrl: listen / add event")).AutoWrapText(true)];
    Reindex();
    return Panel;
}

void SFlowIOWorkspace::Reindex()
{
    // PIE can add or remove components and tags independently of the edit world.
    auto* World=DebugActor.IsValid() ? DebugActor->GetWorld() :
        (GEditor ? GEditor->GetEditorWorldContext().World() : nullptr);
    Scene.Index(World);
    RefreshRows();
}

void SFlowIOWorkspace::RefreshRows()
{
    if (!SceneRows) return;
    SceneRows->ClearChildren();
    for (const auto& Pair : Scene.Groups)
    {
        TArray<FFlowIONode> Options;
        for (const auto& Weak : Pair.Value)
        {
            if (!Weak.IsValid()) continue;
            for (const auto& Rule : FFlowIOScene::Endpoints(*Weak->GetOwner()))
            {
                if (!Pair.Key.ToString().Contains(Search) && !Rule.Port.Id.ToString().Contains(Search)) continue;
                if (!Options.ContainsByPredicate([&](const auto& Existing)
                    { return Existing.Op == Rule.Op && Existing.Port.Id == Rule.Port.Id &&
                        Existing.Port.Fields.OrderIndependentCompareEqual(Rule.Port.Fields); }))
                    Options.Add(Rule);
            }
        }
        if (Options.IsEmpty()) continue;
        SceneRows->AddSlot().AutoHeight().Padding(0,7,0,2)
        [SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(FMargin(10,6))
            [SNew(STextBlock).Font(FAppStyle::GetFontStyle("NormalFontBold"))
                .Text(FText::FromString(FString::Printf(TEXT("%s   ·   %d"), *Pair.Key.ToString(), Pair.Value.Num())))]];
        for (auto Rule : Options)
        {
            int32 Count = 0;
            FString Tip;
            for (const auto& Weak : Pair.Value)
            {
                if (!Weak.IsValid()) continue;
                const bool bMatch = FFlowIOScene::Matches(*Weak, Rule);
                Count += bMatch;
                Tip += FString::Printf(TEXT("%s    %s\n"), bMatch ? TEXT("OK") : TEXT("Missing / incompatible"), *Weak->GetOwner()->GetActorLabel());
            }
            const auto Tint = Rule.IsEvent() ? FLinearColor(1,.32f,.35f) : FLinearColor(.12f,.89f,.63f);
            SceneRows->AddSlot().AutoHeight().Padding(6,1)
            [
                SNew(SButton).ContentPadding(FMargin(6,5)).ToolTipText(FText::FromString(Tip.TrimEnd()))
                .OnClicked_Lambda([this, Rule]
                {
                    FVector2f Offset;
                    float Zoom;
                    GraphView->GetViewLocation(Offset, Zoom);
                    FVector2f Center = Offset + GraphView->GetCachedGeometry().GetLocalSize() * .5f / FMath::Max(Zoom, .1f);
                    const auto Modifiers=FSlateApplication::Get().GetModifierKeys();
                    auto Endpoint=Rule;
                    if (Rule.IsEvent() && Modifiers.IsControlDown())
                    {
                        const auto Selection=GraphView->GetSelectedNodes();
                        auto* Node=Selection.Num()==1 ? Cast<UFlowIOEdNode>(*Selection.CreateConstIterator()) : nullptr;
                        if (Node && Node->Rule.PinListener() && Node->Rule.TargetName==Rule.TargetName)
                        {
                            if (Node->Rule.EventPort(Rule.Port.Id)) return FReply::Handled();
                            FScopedTransaction Tx(INVTEXT("Add listener event"));
                            Node->Modify();
                            Node->Rule.AdditionalEvents.Add(Rule.Port);
                            Canvas->RefreshPins();
                            NodeDetails->ForceRefresh();
                            return FReply::Handled();
                        }
                        Endpoint.Op=EFlowIOOp::Listener;
                        Endpoint.bStartByPin=true;
                    }
                    UseEndpoint(Endpoint, Center - FVector2f(90,40), Modifiers.IsShiftDown());
                    return FReply::Handled();
                })
                [
                    SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,6,0)
                    [SNew(STextBlock).ColorAndOpacity(Tint).Text(Rule.IsEvent() ? INVTEXT("OUT") : INVTEXT("IN"))
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold",8))]
                    +SHorizontalBox::Slot().FillWidth(1)
                    [SNew(STextBlock).Text(FText::FromName(Rule.Port.Id)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
                    +SHorizontalBox::Slot().AutoWidth().Padding(4,0,0,0)
                    [SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("%d/%d"), Count, Pair.Value.Num())))]
                ]
            ];
        }
    }
    if (SceneRows->GetChildren()->Num() == 0)
        SceneRows->AddSlot().AutoHeight().Padding(12)
        [SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("Empty","No matching ports on this map. Use the graph menu to enter a name manually."))];
}

void SFlowIOWorkspace::UseEndpoint(FFlowIONode Rule, FVector2f Position, bool bReplace)
{
    FScopedTransaction Transaction(LOCTEXT("UsePort","Bind FlowIO port"));
    UFlowIOEdNode* Node = nullptr;
    if (bReplace)
    {
        const auto& Selection = GraphView->GetSelectedNodes();
        if (Selection.Num() == 1) Node = Cast<UFlowIOEdNode>(*Selection.CreateConstIterator());
        if (!Node || (Rule.IsEvent() ? !Node->Rule.IsEvent() : Node->Rule.Op != EFlowIOOp::CallInput))
        {
            Status = LOCTEXT("Choose","Select a node of the same direction first");
            StatusColor = FSlateColor(FLinearColor(1,.65f,.2f));
            return;
        }
        Node->Modify();
        Node->Rule.TargetName = Rule.TargetName;
        Node->Rule.Port = Rule.Port;
        Canvas->RefreshPins();
        NodeDetails->ForceRefresh();
    }
    else
    {
        Rule.Id = FGuid::NewGuid();
        for (const auto& Existing : Canvas->Asset()->Nodes)
            if (FVector2f::Distance(FVector2f(Existing.Position.X,Existing.Position.Y), Position) < 40.f) Position.Y += 140.f;
        Node = Canvas->AddRule(Rule, Position);
        GraphView->ClearSelectionSet();
        GraphView->SetNodeSelection(Node,true);
    }
}

void SFlowIOWorkspace::DropActors(const TArray<TWeakObjectPtr<AActor>>& Actors, UEdGraph* Graph, const FVector2f& Position)
{
    FVector2f Here = Position;
    for (const auto& Weak : Actors)
    {
        if (!Weak.IsValid()) continue;
        const auto Options = FFlowIOScene::Endpoints(*Weak);
        if (Options.IsEmpty())
        {
            Status = LOCTEXT("NoPorts","Actor needs a named FlowIO component and at least one valid port");
            StatusColor = FSlateColor(FLinearColor(1,.65f,.2f));
        }
        else if (Options.Num() == 1 || Actors.Num() > 1)
        {
            UseEndpoint(Options[0], Here, false);
            Here.Y += 160;
        }
        else
        {
            FMenuBuilder Menu(true, nullptr);
            for (const auto& Rule : Options)
            {
                auto Label = FText::FromString((Rule.IsEvent() ? FString(TEXT("On Output   ·   ")) : FString(TEXT("Call Input   ·   "))) + Rule.Port.Id.ToString());
                Menu.AddMenuEntry(Label, FText::FromName(Rule.TargetName), FSlateIcon(),
                    FUIAction(FExecuteAction::CreateSP(this, &SFlowIOWorkspace::UseEndpoint, Rule, Here, false)));
            }
            FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), Menu.MakeWidget(),
                FSlateApplication::Get().GetCursorPos(), FPopupTransitionEffect::ContextMenu);
        }
    }
}

void SFlowIOWorkspace::FocusNode(FGuid Id)
{
    if (auto* Block=Canvas->Asset()->Blocks.FindByPredicate([Id](const auto& B){return B.Members.Contains(Id);}))
        ExpandBlock(Block->Id);
    for (UEdGraphNode* Node : Canvas->Nodes)
    {
        if (Node->NodeGuid != Id) continue;
        // Don't pan away from the rest of the chain when the hit is already visible.
        FVector2f Origin;
        float Zoom;
        GraphView->GetViewLocation(Origin,Zoom);
        const FVector2f End = Origin + GraphView->GetCachedGeometry().GetLocalSize() / FMath::Max(.01f,Zoom);
        FSlateRect Box;
        GraphView->ClearSelectionSet();
        GraphView->SetNodeSelection(Node,true);
        const bool bInView = Zoom >= .5f && GraphView->GetBoundsForNode(Node,Box,16.f) &&
            Box.Left >= Origin.X && Box.Top >= Origin.Y && Box.Right <= End.X && Box.Bottom <= End.Y;
        if (!bInView) GraphView->JumpToNode(Node,false,false);
        break;
    }
}

void SFlowIOWorkspace::CopySelection()
{
    const auto& Selected = GraphView->GetSelectedNodes();
    if (Selected.IsEmpty()) return;
    Clipboard.Reset(NewObject<UFlowIOGraph>());
    TSet<FGuid> Ids;
    for (UObject* Obj : Selected)
        if (const auto* Comment = Cast<UFlowIOCommentNode>(Obj))
            Clipboard->Comments.Add(Comment->Snapshot());
        else if (const auto* Node = Cast<UFlowIOEdNode>(Obj))
        {
            if (Node->IsBlock()) continue;
            auto Rule = Node->Rule;
            Rule.Position = FIntPoint(Node->NodePosX,Node->NodePosY);
            Clipboard->Nodes.Add(Rule);
            Ids.Add(Rule.Id);
        }
    for (const auto& Edge : Canvas->Asset()->Links)
        if (Ids.Contains(Edge.From) && Ids.Contains(Edge.To)) Clipboard->Links.Add(Edge);
}

static FIntPoint FragmentOrigin(const UFlowIOGraph& Fragment)
{
    FIntPoint Result(MAX_int32, MAX_int32);
    for (const auto& Node : Fragment.Nodes) Result = Result.ComponentMin(Node.Position);
    for (const auto& Comment : Fragment.Comments) Result = Result.ComponentMin(Comment.Position);
    return Result;
}

void SFlowIOWorkspace::PasteAt(FVector2f Position)
{
    if (!Clipboard.IsValid() || (Clipboard->Nodes.IsEmpty() && Clipboard->Comments.IsEmpty())) return;
    FScopedTransaction Transaction(LOCTEXT("Paste","Paste FlowIO nodes"));
    auto* Model = Canvas->Asset();
    Model->Modify();
    const FIntPoint Offset = FIntPoint(FMath::RoundToInt(Position.X), FMath::RoundToInt(Position.Y)) - FragmentOrigin(*Clipboard);
    TMap<FGuid,FGuid> Remap;
    for (auto Comment : Clipboard->Comments)
    {
        FGuid NewId = FGuid::NewGuid();
        Remap.Add(Comment.Id, NewId);
        Comment.Id = NewId;
        Comment.Position += Offset;
        Model->Comments.Add(Comment);
    }
    for (auto N : Clipboard->Nodes)
    {
        const FGuid Id = FGuid::NewGuid();
        Remap.Add(N.Id, Id);
        N.Id = Id;
        N.Position += Offset;
        Model->Nodes.Add(N);
    }
    for (auto& N:Model->Nodes)
        if (Remap.FindKey(N.Id))
            if (const auto* New=Remap.Find(N.Reference)) N.Reference=*New;
    for (auto Link : Clipboard->Links)
    {
        Link.From = Remap[Link.From];
        Link.To = Remap[Link.To];
        Model->Links.Add(Link);
    }
    GraphView->ClearSelectionSet();
    Canvas->Rebuild();
    for (UEdGraphNode* Node : Canvas->Nodes)
        if (Remap.FindKey(Node->NodeGuid)) GraphView->SetNodeSelection(Node,true);
    Canvas->OnStored.ExecuteIfBound();
}

void SFlowIOWorkspace::PasteSelection()
{
    PasteAt(GraphView->GetPasteLocation2f());
}

void SFlowIOWorkspace::DuplicateSelection()
{
    if (GraphView->GetSelectedNodes().IsEmpty()) return;
    auto Old = MoveTemp(Clipboard);
    CopySelection();
    if (Clipboard.IsValid() && (Clipboard->Nodes.Num() || Clipboard->Comments.Num()))
    {
        const FIntPoint Origin = FragmentOrigin(*Clipboard);
        PasteAt(FVector2f(Origin.X+48,Origin.Y+64));
    }
    Clipboard = MoveTemp(Old);
}
#undef LOCTEXT_NAMESPACE
