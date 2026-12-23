#include "FlowIOAssetEditor.h"
#include "FlowIOGraphActor.h"
#include "FlowIORoutes.h"
#include "SFlowIOWorkspace.h"
#include "Editor.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Docking/TabManager.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "GraphEditorActions.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FlowIOEditor"

static FText FlowIOName() { return LOCTEXT("GraphTitle", "FlowIO Graph"); }

UFlowIOGraphFactory::UFlowIOGraphFactory()
{
    SupportedClass = UFlowIOGraph::StaticClass();
    bCreateNew = true;
    bEditAfterNew = true;
}

UObject* UFlowIOGraphFactory::FactoryCreateNew(UClass* Class, UObject* Parent, FName Name,
    EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
    return NewObject<UFlowIOGraph>(Parent, Class, Name, Flags | RF_Transactional);
}

FText UFlowIOGraphFactory::GetDisplayName() const { return FlowIOName(); }
FText UAssetDefinition_FlowIOGraph::GetAssetDisplayName() const { return FlowIOName(); }
TSoftClassPtr<UObject> UAssetDefinition_FlowIOGraph::GetAssetClass() const { return UFlowIOGraph::StaticClass(); }
FLinearColor UAssetDefinition_FlowIOGraph::GetAssetColor() const { return FLinearColor(.04f, .74f, .66f); }

TConstArrayView<FAssetCategoryPath> UAssetDefinition_FlowIOGraph::GetAssetCategories() const
{
    static const FAssetCategoryPath Categories[] = { EAssetCategoryPaths::Basic };
    return Categories;
}

class FFlowIOToolkit : public FAssetEditorToolkit
{
    static inline const FName TabId = TEXT("FlowIO.Graph");
    TSharedPtr<SFlowIOWorkspace> Workspace;
public:
    virtual FName GetToolkitFName() const override { return TEXT("FlowIOEditor"); }
    virtual FText GetBaseToolkitName() const override { return FlowIOName(); }
    virtual FString GetWorldCentricTabPrefix() const override { return TEXT("FlowIO "); }
    virtual FLinearColor GetWorldCentricTabColorScale() const override { return FLinearColor(.08f,.65f,.57f); }

    void Open(UFlowIOGraph* Asset, const FAssetOpenArgs& Args)
    {
        Workspace = SNew(SFlowIOWorkspace, Asset);
        const auto Layout = FTabManager::NewLayout("FlowIOEditor_Layout_v1")
            ->AddArea(FTabManager::NewPrimaryArea()->SetOrientation(Orient_Vertical)
                ->Split(FTabManager::NewStack()->AddTab(TabId, ETabState::OpenedTab)->SetHideTabWell(true)));
        InitAssetEditor(Args.GetToolkitMode(), Args.ToolkitHost, "FlowIOEditor", Layout, true, true, Asset);
    }
    virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& Manager) override
    {
        FAssetEditorToolkit::RegisterTabSpawners(Manager);
        Manager->RegisterTabSpawner(TabId, FOnSpawnTab::CreateSP(this, &FFlowIOToolkit::Spawn))
            .SetDisplayName(FlowIOName());
    }
    virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& Manager) override
    {
        Manager->UnregisterTabSpawner(TabId);
        FAssetEditorToolkit::UnregisterTabSpawners(Manager);
    }
    TSharedRef<SDockTab> Spawn(const FSpawnTabArgs&)
    {
        return SNew(SDockTab).Label(FlowIOName())[Workspace.ToSharedRef()];
    }
};

EAssetCommandResult UAssetDefinition_FlowIOGraph::OpenAssets(const FAssetOpenArgs& Args) const
{
    for (UFlowIOGraph* Asset : Args.LoadObjects<UFlowIOGraph>())
        MakeShared<FFlowIOToolkit>()->Open(Asset, Args);
    return EAssetCommandResult::Handled;
}

void SFlowIOWorkspace::Construct(const FArguments&, UFlowIOGraph* Asset)
{
    Asset->SetFlags(RF_Transactional);
    Canvas.Reset(NewObject<UFlowIOEdGraph>(Asset, NAME_None, RF_Transactional | RF_Transient));
    Canvas->Schema = UFlowIOSchema::StaticClass();
    Canvas->Rebuild();
    Canvas->OnStored.BindSPLambda(this, [this]
    {
        FFlowIORouteIndex::Changed.Broadcast(nullptr);
        if (Diagnostics) Diagnostics->ClearChildren();
        RefreshMatches();
        RefreshPalette();
        Status = LOCTEXT("Modified", "Graph changed    ·    Validate to check connections");
        StatusColor = FSlateColor(FLinearColor(.75f,.8f,.86f));
    });

    auto& Properties = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
    FDetailsViewArgs Args;
    Args.bAllowSearch = false;
    Args.bUpdatesFromSelection = false;
    Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
    Args.bShowOptions = false;
    Args.ColumnWidth = .63f;
    NodeDetails = Properties.CreateDetailView(Args);
    Variables = Properties.CreateDetailView(Args);
    Variables->SetObject(Asset);
    Variables->SetRootExpansionStates(true, true);
    Variables->OnFinishedChangingProperties().AddSPLambda(this, [this](const FPropertyChangedEvent&)
    {
        Canvas->RefreshPins();
        RefreshPalette();
        NodeDetails->ForceRefresh();
    });

    auto Commands = MakeShared<FUICommandList>();
    Commands->MapAction(FGenericCommands::Get().Copy, FExecuteAction::CreateSP(this, &SFlowIOWorkspace::CopySelection));
    Commands->MapAction(FGenericCommands::Get().Paste, FExecuteAction::CreateSP(this, &SFlowIOWorkspace::PasteSelection));
    Commands->MapAction(FGenericCommands::Get().Duplicate, FExecuteAction::CreateSP(this, &SFlowIOWorkspace::DuplicateSelection));
    Commands->MapAction(FGenericCommands::Get().Delete, FExecuteAction::CreateSP(this, &SFlowIOWorkspace::RemoveSelected));
    Commands->MapAction(FGraphEditorCommands::Get().CreateComment, FExecuteAction::CreateSP(this,&SFlowIOWorkspace::CreateComment));
    SGraphEditor::FGraphEditorEvents Events;
    Events.OnTextCommitted = FOnNodeTextCommitted::CreateSPLambda(this, [](const FText& Text, ETextCommit::Type How, UEdGraphNode* Node)
    {
        if (How == ETextCommit::OnCleared || !Node || !Node->IsA<UFlowIOCommentNode>() || Text.ToString() == Node->NodeComment) return;
        FScopedTransaction Tx(INVTEXT("Edit FlowIO comment"));
        Node->Modify();
        Node->OnRenameNode(Text.ToString());
    });
    Events.OnSpawnNodeByShortcutAtLocation = SGraphEditor::FOnSpawnNodeByShortcutAtLocation::CreateSP(this, &SFlowIOWorkspace::SpawnShortcut);
    Events.OnCreateActionMenuAtLocation = SGraphEditor::FOnCreateActionMenuAtLocation::CreateSP(this, &SFlowIOWorkspace::ActionMenu);
    Events.OnDropActors = SGraphEditor::FOnDropActors::CreateSP(this, &SFlowIOWorkspace::DropActors);
    FFlowIOScene::OnFocus.AddSPLambda(this,[this](UFlowIOGraph* Graph, FGuid Id)
    {
        if (Canvas->Asset() == Graph) FocusNode(Id);
    });
    FFlowIORouteIndex::Changed.AddSPLambda(this,[this](UFlowIOGraph* Graph)
    {
        if (Graph == Canvas->Asset()) PostUndo(true);
    });
    FEditorDelegates::MapChange.AddSPLambda(this,[this](uint32){ Reindex(); });
    Events.OnNodeDoubleClicked=FSingleNodeEvent::CreateSPLambda(this,[this](UEdGraphNode* Base)
    {
        if (auto* Node=Cast<UFlowIOEdNode>(Base))
        {
            if (Node->IsBlock()) ExpandBlock(Node->NodeGuid);
            else if (Node->Rule.Reference.IsValid()) FocusNode(Node->Rule.Reference);
        }
    });
    Events.OnSelectionChanged = SGraphEditor::FOnSelectionChanged::CreateSP(this, &SFlowIOWorkspace::SelectionChanged);
    GraphView = SNew(SGraphEditor)
        .GraphToEdit(Canvas.Get()).GraphEvents(Events).AdditionalCommands(Commands)
        .ShowGraphStateOverlay(false);
    BindLayoutCommands(Commands);
    SetupBreakpoints(Commands);
    GEditor->RegisterForUndo(this);
    auto Header = [](FText Name)
    {
        return SNew(SBorder).Padding(FMargin(10,7)).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
            [SNew(STextBlock).Text(Name).Font(FAppStyle::GetFontStyle("NormalFontBold"))];
    };
    ChildSlot
    [
        SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight()
        [
            SNew(SBorder).Padding(FMargin(12,7)).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
            [
                SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,14,0)
                [SNew(STextBlock).Text(LOCTEXT("Brand","FLOW IO")).ColorAndOpacity(FLinearColor(.08f,.87f,.73f))
                    .Font(FCoreStyle::GetDefaultFontStyle("Bold", 13))]
                +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                [SNew(STextBlock).Text(FText::FromString(Asset->GetName())).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3,0)
                [SNew(SButton).Text(INVTEXT("Routes")).OnClicked_Lambda([]{
                    FGlobalTabmanager::Get()->TryInvokeTab(FTabId("FlowIO.Routes"));
                    return FReply::Handled(); })]
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3,0)
                [MakeFindBar()]
                +SHorizontalBox::Slot().AutoWidth().Padding(3,0)
                [SNew(SComboButton).OnGetMenuContent(this,&SFlowIOWorkspace::NavigationMenu)
                    .ButtonContent()[SNew(STextBlock).Text(INVTEXT("Bookmarks & Blocks"))]]
                +SHorizontalBox::Slot().AutoWidth().Padding(3,0)
                [SNew(SButton).Text(INVTEXT("Comment")).ToolTipText(INVTEXT("Create comment around selection (C)"))
                    .OnClicked_Lambda([this]{ CreateComment(); return FReply::Handled(); })]
                +SHorizontalBox::Slot().AutoWidth().Padding(5,0)
                [BreakpointControls()]
                +SHorizontalBox::Slot().AutoWidth().Padding(3,0)
                [SNew(SComboButton).OnGetMenuContent(this, &SFlowIOWorkspace::DebugMenu)
                    .ToolTipText(this,&SFlowIOWorkspace::DebugLabel)
                    .ButtonContent()[SNew(SBox).MaxDesiredWidth(295)
                        [SNew(STextBlock).Text(this, &SFlowIOWorkspace::DebugLabel).ColorAndOpacity(FLinearColor(.16f,.86f,.79f))
                            .OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]]
                +SHorizontalBox::Slot().AutoWidth().Padding(3,0)
                [SNew(SComboButton).OnGetMenuContent(this, &SFlowIOWorkspace::LayoutMenu)
                    .ButtonContent()[SNew(STextBlock).Text(INVTEXT("Arrange"))]]
                +SHorizontalBox::Slot().AutoWidth().Padding(3,0)
                [SNew(SButton).Text(LOCTEXT("Fit","Frame all")).OnClicked_Lambda([this] { GraphView->ZoomToFit(false); return FReply::Handled(); })]
                +SHorizontalBox::Slot().AutoWidth().Padding(3,0)
                [SNew(SButton).Text(LOCTEXT("Remove","Delete")).OnClicked_Lambda([this] { RemoveSelected(); return FReply::Handled(); })]
                +SHorizontalBox::Slot().AutoWidth().Padding(3,0)
                [SNew(SButton).Text(LOCTEXT("Validate","Validate graph")).OnClicked(this, &SFlowIOWorkspace::Validate)]
            ]
        ]
        +SVerticalBox::Slot().FillHeight(1)
        [
            SNew(SSplitter)
            +SSplitter::Slot().Value(.17f)
            [
                SNew(SSplitter).Orientation(Orient_Vertical)
                +SSplitter::Slot().Value(.52f)[MakeScenePanel()]
                +SSplitter::Slot().Value(.48f)
                [
                    SNew(SVerticalBox)
                    +SVerticalBox::Slot().AutoHeight()[Header(LOCTEXT("Palette","Node Palette"))]
                    +SVerticalBox::Slot().FillHeight(1)[MakePalette()]
                ]
            ]
            +SSplitter::Slot().Value(.59f)
            [
                SNew(SVerticalBox)
                +SVerticalBox::Slot().FillHeight(1)[GraphView.ToSharedRef()]
                +SVerticalBox::Slot().AutoHeight()
                [SNew(SBox).MaxDesiredHeight(150)[SAssignNew(ResultScroll,SScrollBox) + SScrollBox::Slot()[SAssignNew(ResultRows,SVerticalBox)]]]
            ]
            +SSplitter::Slot().Value(.24f)
            [
                SNew(SSplitter).Orientation(Orient_Vertical)
                +SSplitter::Slot().Value(.60f)
                [
                    SNew(SVerticalBox)
                    +SVerticalBox::Slot().AutoHeight()[MissionMonitor()]
                    +SVerticalBox::Slot().AutoHeight()[Header(LOCTEXT("NodeDetails","Node Details"))]
                    +SVerticalBox::Slot().FillHeight(1)[NodeDetails.ToSharedRef()]
                ]
                +SSplitter::Slot().Value(.40f)
                [
                    SNew(SVerticalBox)
                    +SVerticalBox::Slot().AutoHeight()[Header(LOCTEXT("Variables","Variables & Mission States"))]
                    +SVerticalBox::Slot().FillHeight(1)[Variables.ToSharedRef()]
                ]
            ]
        ]
        +SVerticalBox::Slot().AutoHeight()
        [SNew(SBox).MaxDesiredHeight(162)
            [SAssignNew(TraceScroll,SScrollBox) + SScrollBox::Slot()[SAssignNew(TraceRows,SVerticalBox)]]]
        +SVerticalBox::Slot().AutoHeight()
        [SNew(SBox).MaxDesiredHeight(105)[SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(Diagnostics,SVerticalBox)]]]
        +SVerticalBox::Slot().AutoHeight().Padding(12,6)
        [
            SNew(SHorizontalBox)
            +SHorizontalBox::Slot().FillWidth(1)
            [SNew(STextBlock).Text_Lambda([this]{ return Status; }).ColorAndOpacity_Lambda([this]{ return StatusColor; })]
            +SHorizontalBox::Slot().AutoWidth()
            [SNew(STextBlock).Text(LOCTEXT("Help","Right-click to add a node    ·    Alt + click to disconnect"))]
        ]
    ];
    Validate();
    if (Asset->Nodes.Num()) GraphView->ZoomToFit(false);
}

SFlowIOWorkspace::~SFlowIOWorkspace()
{
    if (DebugActor.IsValid()) DebugActor->SetTracing(false);
    if (GEditor) GEditor->UnregisterForUndo(this);
}

void SFlowIOWorkspace::SelectionChanged(const FGraphPanelSelectionSet& Selected)
{
    UObject* Object=Selected.Num()==1 ? *Selected.CreateConstIterator() : nullptr;
    if (const auto* Node=Cast<UFlowIOEdNode>(Object); Node && Node->IsBlock()) Object=nullptr;
    NodeDetails->SetObject(Object);
    if (Selected.Num() == 1) NodeDetails->SetRootExpansionStates(true, true);
}

void SFlowIOWorkspace::RemoveSelected()
{
    auto Selected = GraphView->GetSelectedNodes();
    if (Selected.IsEmpty()) return;
    FScopedTransaction Transaction(LOCTEXT("DeleteNodes","Delete FlowIO nodes"));
    GraphView->ClearSelectionSet();
    Canvas->Modify();
    {
        TGuardValue<bool> Guard(Canvas->bUpdating, true);
        for (auto* Item : Selected)
        {
            if (auto* Node = Cast<UEdGraphNode>(Item))
            {
                if (auto* Block=Cast<UFlowIOEdNode>(Node); Block && Block->IsBlock()) continue;
                Node->Modify();
                if (auto* Rule=Cast<UFlowIOEdNode>(Node); Rule && Rule->Rule.Op==EFlowIOOp::Reroute)
                {
                    auto* In=Rule->FindPinChecked(FName("In"));
                    auto* Out=Rule->FindPinChecked(FName("Out"));
                    if (In->LinkedTo.Num()==1)
                        for (auto* Target:Out->LinkedTo) In->LinkedTo[0]->MakeLinkTo(Target);
                }
                Node->BreakAllNodeLinks();
                Canvas->RemoveNode(Node);
            }
        }
    }
    Canvas->Store();
    Canvas->NotifyGraphChanged();
}

void SFlowIOWorkspace::PostUndo(bool bSuccess)
{
    if (!bSuccess) return;
    GraphView->ClearSelectionSet();
    Canvas->Rebuild();
    Variables->ForceRefresh();
    RefreshMatches();
    RefreshPalette();
    Validate();
}

FReply SFlowIOWorkspace::Validate()
{
    Reindex();
    Diagnostics->ClearChildren();
    auto* Asset = Canvas->Asset();
    const auto Issues = Scene.Check(Asset);
    if (Issues.IsEmpty())
    {
        Status = FText::FromString(FString::Printf(TEXT("Graph valid    ·    %d nodes    ·    %d connections"), Asset->Nodes.Num(), Asset->Links.Num()));
        StatusColor = FSlateColor(FLinearColor(.18f,.85f,.54f));
    }
    else
    {
        Status = FText::FromString(FString::Printf(TEXT("%d findings   ·   Click a row to focus the node"), Issues.Num()));
        StatusColor = FSlateColor(FLinearColor(1.f,.67f,.22f));
        for (const auto& Item : Issues)
        {
            Diagnostics->AddSlot().AutoHeight().Padding(4,1)
            [SNew(SButton).HAlign(HAlign_Left)
                .OnClicked_Lambda([this, Id=Item.Node]{ FocusNode(Id); return FReply::Handled(); })
                [SNew(STextBlock).ColorAndOpacity(Item.bError ? FLinearColor(1,.32f,.24f) : FLinearColor(1,.72f,.24f))
                    .Text(FText::FromString((Item.bError ? FString(TEXT("ERROR    ")) : FString(TEXT("WARNING    "))) + Item.Message))]];
        }
    }
    return FReply::Handled();
}
#undef LOCTEXT_NAMESPACE
