#include "SFlowIORoutes.h"
#include "Editor.h"
#include "Selection.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Engine/Engine.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

namespace FlowRouteUI
{
    FString ScopeLabel(const FFlowIORoute& Row)
    {
        const auto* Runner=Row.Runner.Get();
        if (!Runner || Runner->GetScope().IsNone()) return TEXT("World");
        if (Runner->Scope=="LevelInstance")
        {
            if (auto* Levels=Runner->GetWorld()->GetSubsystem<ULevelInstanceSubsystem>())
                if (auto* Instance=Levels->GetOwningLevelInstance(Runner->GetLevel()))
                    if (const auto* Actor=Cast<AActor>(Instance)) return Actor->GetActorLabel();
        }
        return Runner->GetScope().ToString();
    }

    const FLinearColor Mint(.14f,.88f,.73f), Coral(1,.38f,.34f), Gold(1,.69f,.24f);
    const FLinearColor Sub(.55f,.61f,.69f), Ink(.016f,.020f,.026f), Panel(.031f,.037f,.047f);

    TSharedRef<STextBlock> Label(const FString& Text, FLinearColor Color=FLinearColor::White, int Size=10, bool Bold=false)
    {
        return SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(Color)
            .Font(FCoreStyle::GetDefaultFontStyle(Bold?"Bold":"Regular",Size))
            .ToolTipText(FText::FromString(Text)).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
    }

    TSharedRef<SBorder> Box(FLinearColor Color, TSharedRef<SWidget> Widget, FMargin Padding=FMargin(12,9))
    {
        return SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush"))
            .BorderBackgroundColor(Color).Padding(Padding)[Widget];
    }

    TSharedRef<SButton> Action(const FString& Text, TFunction<void()> Callback, const FString& Tip=FString())
    {
        return SNew(SButton).Text(FText::FromString(Text)).ContentPadding(FMargin(9,5))
            .ToolTipText(FText::FromString(Tip)).OnClicked_Lambda([Callback]{ Callback();return FReply::Handled(); });
    }

    FName Address(AActor* Actor)
    {
        auto* C = IsValid(Actor) ? Actor->FindComponentByClass<UFlowIOComponent>() : nullptr;
        return C ? C->GetTargetName() : NAME_None;
    }
}

using namespace FlowRouteUI;

void SFlowIORoutes::Construct(const FArguments&)
{
    GEditor->RegisterForUndo(this);
    USelection::SelectionChangedEvent.AddSPLambda(this,[this](UObject*){ bDirty=true; });
    GEngine->OnLevelActorAdded().AddSPLambda(this,[this](AActor*){ bDirty=true; });
    GEngine->OnLevelActorDeleted().AddSPLambda(this,[this](AActor*){ bDirty=true; });
    GEngine->OnLevelActorListChanged().AddSPLambda(this,[this]{ bDirty=true; });
    FEditorDelegates::MapChange.AddSPLambda(this,[this](uint32){ bDirty=true; });
    FFlowIORouteIndex::Changed.AddSPLambda(this,[this](UFlowIOGraph*){ bDirty=true; });
    FCoreUObjectDelegates::OnObjectPropertyChanged.AddSPLambda(this,[this](UObject* Object,FPropertyChangedEvent&)
    {
        if (Object && (Object->IsA<UFlowIOComponent>() || Object->IsA<AFlowIOGraphActor>() || Object->IsA<UFlowIOGraph>())) bDirty=true;
    });
    auto Header = SNew(SHorizontalBox)
        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Label(TEXT("FLOW IO"),Mint,14,true)]
        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12,0,24,0)[Label(TEXT("Level routes"),Sub,13)]
        +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
        [SNew(SSearchBox).HintText(INVTEXT("Filter by target, port or graph"))
            .OnTextChanged_Lambda([this](const FText& Text){ Filter=Text.ToString();Render(); })]
        +SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)
        [SNew(SCheckBox).IsChecked_Lambda([this]{ return DrawHandle.IsValid()?ECheckBoxState::Checked:ECheckBoxState::Unchecked; })
            .OnCheckStateChanged_Lambda([this](ECheckBoxState State){ SetLines(State==ECheckBoxState::Checked); })
            [Label(TEXT("Viewport lines"),Mint)]]
        +SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0)
        [SNew(SComboButton).OnGetMenuContent(this,&SFlowIORoutes::AddMenu)
            .ButtonContent()[Label(TEXT("+ Route"),Mint,10,true)]]
        +SHorizontalBox::Slot().AutoWidth().Padding(6,0)
        [Action(TEXT("Groups"),[this]{ GroupForm(FFlowIOGroupPlan::EMode::Copy); })]
        +SHorizontalBox::Slot().AutoWidth()
        [Action(TEXT("Refresh"),[this]{ Refresh(); })];
    ChildSlot[Box(Ink,SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight()[Box(Panel,Header)]
        +SVerticalBox::Slot().AutoHeight()[SAssignNew(Form,SVerticalBox)]
        +SVerticalBox::Slot().FillHeight(1).Padding(14,12)
        [SNew(SScrollBox)+SScrollBox::Slot()[SAssignNew(Body,SVerticalBox)]],FMargin(0))];
    Refresh();
    RegisterActiveTimer(.15f,FWidgetActiveTimerDelegate::CreateSP(this,&SFlowIORoutes::Update));
}

SFlowIORoutes::~SFlowIORoutes()
{
    SetLines(false);
    if (GEditor) GEditor->UnregisterForUndo(this);
}

EActiveTimerReturnType SFlowIORoutes::Update(double,float)
{
    if (bDirty && GEditor && !GIsTransacting) Refresh();
    return EActiveTimerReturnType::Continue;
}

void SFlowIORoutes::Refresh()
{
    UWorld* World = GEditor->GetEditorWorldContext().World();
    Index.Build(World);
    Selection.Reset();
    for (FSelectionIterator It(*GEditor->GetSelectedActors());It;++It)
        if (auto* A=Cast<AActor>(*It); IsValid(A) && A->GetWorld()==World) Selection.Add(A);
    bDirty=false;
    Render();
}

void SFlowIORoutes::Select(FName Name,TOptional<FName> Scope)
{
    auto Actors=Index.Actors(Name,nullptr,Scope);
    if (!Actors.Num() || GEditor->PlayWorld) return;
    GEditor->SelectNone(false,true);
    for (auto* A:Actors) GEditor->SelectActor(A,true,false);
    GEditor->NoteSelectionChange();
    bAll=false;
    Refresh();
}

TSharedRef<SWidget> SFlowIORoutes::Route(const FFlowIORoute& Row,bool bInput)
{
    auto End = [this,&Row](const FFlowIONode& Node)
    {
        const auto Scope=Row.ScopeFor(Node);
        int32 Count = Index.Actors(Node.TargetName,&Node,Scope).Num();
        auto Details = SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()[Label(Node.TargetName.ToString(),FLinearColor::White,11,true)]
            +SVerticalBox::Slot().AutoHeight().Padding(0,3,0,0)
            [Label(Node.Port.Id.ToString() + FString::Printf(TEXT("    ·    %d %s"), Count,Count==1?TEXT("actor"):TEXT("actors")),Count ? (Node.IsEvent()?Coral:Mint) : Gold)];
        return SNew(SButton).ButtonStyle(FAppStyle::Get(),"SimpleButton").ContentPadding(FMargin(4))
            .ToolTipText(INVTEXT("Select this TargetName group in the level"))
            .OnClicked_Lambda([this,Name=Node.TargetName,Scope]{ Select(Name,Scope);return FReply::Handled(); })[Details];
    };
    auto Cells = SNew(SHorizontalBox)
        +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[End(Row.Source)]
        +SHorizontalBox::Slot().FillWidth(.74f).VAlign(VAlign_Center)[Label(Row.Description()+TEXT("    →"), Row.bSimple?Gold:Sub)]
        +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[End(Row.Target)]
        +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
        [SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()[Label(GetNameSafe(Row.Graph.Get()),Sub)]
            +SVerticalBox::Slot().AutoHeight()[Label(ScopeLabel(Row),Gold,9)]]
        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
        [Action(TEXT("Open node"),[Row,bInput]{ FFlowIORouteIndex::Open(Row.Graph.Get(),bInput?Row.Target.Id:Row.Source.Id); })];
    if (Row.bSimple)
    {
        using E = FFlowIORoute::EChange;
        auto Button = [&](const TCHAR* Name,E Change)
        {
            Cells->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(5,0,0,0)
                [Action(Name,[this,Row,Change]{ Edit(Row,Change); })];
        };
        Button(TEXT("Edit"),E::Update);
        Button(TEXT("Copy"),E::Copy);
        Button(TEXT("Delete"),E::Delete);
    }
    return Box(Panel,Cells,FMargin(10,6));
}

void SFlowIORoutes::Render()
{
    if (!Body) return;
    Body->ClearChildren();
    TSet<FName> Names;
    for (auto& Weak:Selection) if (!Address(Weak.Get()).IsNone()) Names.Add(Address(Weak.Get()));
    TSet<FName> Scopes;
    for (auto& Weak:Selection) if (Weak.IsValid())
        if (auto* C=Weak->FindComponentByClass<UFlowIOComponent>()) Scopes.Add(C->GetScope());
    TOptional<FName> SingleScope;
    if (Scopes.Num()==1) SingleScope=Scopes.Array()[0];
    bool All = bAll || !Names.Num();
    FString Title = All ? TEXT("All level routes") : Selection.Num()==1 ?
        Selection[0]->GetActorLabel() : FString::Printf(TEXT("%d selected actors"),Selection.Num());
    if (!All && Names.Num()==1) Title += TEXT("     /     ")+Names.Array()[0].ToString();
    auto Summary = SNew(SHorizontalBox)
        +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Label(Title,FLinearColor::White,15,true)]
        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)
        [Label(FString::Printf(TEXT("%d target names    ·    %d graph actors"),Index.Groups.Num(),Index.Instances.Num()),Sub)]
        +SHorizontalBox::Slot().AutoWidth()[Action(bAll?TEXT("Follow selection"):TEXT("Show all"),[this]{ bAll=!bAll;Render(); })];
    Body->AddSlot().AutoHeight().Padding(2,2,2,10)[Summary];
    if (!All)
    {
        auto Members=SNew(SHorizontalBox);
        int32 Total=0;
        for (auto Name:Names)
        {
            for (AActor* A:Index.Actors(Name,nullptr,SingleScope))
            {
                if (++Total>6) continue;
                Members->AddSlot().AutoWidth().Padding(0,0,14,0)
                    [Label(A->GetActorLabel(),Selection.Contains(A)?Mint:Sub)];
            }
        }
        if (Total>6) Members->AddSlot().AutoWidth()[Label(FString::Printf(TEXT("+ %d"),Total-6),Sub)];
        auto Line=SNew(SHorizontalBox)
            +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,20,0)
            [Label(FString::Printf(TEXT("GROUP   /   %d"), Total),Mint,9,true)]
            +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Members];
        if (Names.Num()==1) Line->AddSlot().AutoWidth()[Action(TEXT("Select group"),[this,N=Names.Array()[0],SingleScope]{ Select(N,SingleScope); })];
        Body->AddSlot().AutoHeight().Padding(0,0,0,5)[Box(FLinearColor(.018f,.068f,.072f),Line)];
    }
    TSet<int32> Shown;
    for (bool In : {true,false})
    {
        if (All && In) continue;
        TSet<int32> Show;
        if (!All)
            for (auto Name:Names)
                for (int32 Id : (In ? Index.Incoming : Index.Outgoing).FindRef(Name)) Show.Add(Id);
        TArray<int32> Visible;
        for (int32 I=0;I<Index.Rows.Num();++I)
        {
            const auto& R=Index.Rows[I];
            if (!All && !Show.Contains(I)) continue;
            const auto& Endpoint=In?R.Target:R.Source;
            if (!All && !Selection.ContainsByPredicate([&](auto Weak){
                auto* C=Weak.IsValid()?Weak->template FindComponentByClass<UFlowIOComponent>():nullptr;
                return C && C->GetTargetName()==Endpoint.TargetName && C->GetScope()==R.ScopeFor(Endpoint);
            })) continue;
            const FString Match=R.Source.TargetName.ToString()+TEXT(" ")+R.Source.Port.Id.ToString()+TEXT(" ")+
                R.Target.TargetName.ToString()+TEXT(" ")+R.Target.Port.Id.ToString()+TEXT(" ")+GetNameSafe(R.Graph.Get())+TEXT(" ")+R.ScopeFor(R.Target).ToString()+TEXT(" ")+ScopeLabel(R);
            if (Filter.IsEmpty() || Match.Contains(Filter)) Visible.Add(I);
        }
        Shown.Append(Visible);
        const FString Head=All?TEXT("ROUTES"):In?TEXT("INPUTS"):TEXT("OUTPUTS");
        Body->AddSlot().AutoHeight().Padding(2,15,0,9)
            [Label(Head+FString::Printf(TEXT("    /    %d"),Visible.Num()),In?Mint:Coral,10,true)];
        for (int32 I:Visible) Body->AddSlot().AutoHeight().Padding(0,0,0,3)[Route(Index.Rows[I],In)];
        if (!Visible.Num()) Body->AddSlot().AutoHeight()[Box(Panel,Label(TEXT("No matching routes"),Sub))];
    }
    if (DrawHandle.IsValid()) RebuildLines(Shown);
}

TSharedRef<SWidget> SFlowIORoutes::AddMenu()
{
    FMenuBuilder Menu(true,nullptr);
    Menu.BeginSection("FlowIO.Graph",INVTEXT("Add to graph"));
    for (auto Weak : Index.Instances)
        if (Weak.IsValid()) Menu.AddMenuEntry(FText::FromString(Weak->GetActorLabel()+TEXT("   /   ")+GetNameSafe(Weak->Graph.Get())),FText(),FSlateIcon(),
            FUIAction(FExecuteAction::CreateSPLambda(this,[this,Weak]{if (Weak.IsValid()) NewRoute(Weak.Get());})));
    if (!Index.Instances.Num()) Menu.AddWidget(Label(TEXT("Place a Flow IO Graph Actor and assign its graph."),Gold),FText());
    Menu.EndSection();
    return Menu.MakeWidget();
}

void SFlowIORoutes::NewRoute(AFlowIOGraphActor* Runner)
{
    FFlowIORoute Row;
    Row.Runner=Runner;
    Row.Graph=Runner->Graph;
    Row.Target.Op=EFlowIOOp::CallInput;
    Edit(Row,FFlowIORoute::EChange::Add);
}

void SFlowIORoutes::Edit(FFlowIORoute Row, FFlowIORoute::EChange Change)
{
    using E=FFlowIORoute::EChange;
    Form->ClearChildren();
    auto Draft=MakeShared<FFlowIORoute>(Row);
    auto Fields=SNew(SHorizontalBox);
    auto PanelBody=SNew(SVerticalBox);
    bool Delete=Change==E::Delete;
    FString Title=Delete?TEXT("Delete route"):Change==E::Copy?TEXT("Copy route"):Change==E::Add?TEXT("New route"):TEXT("Edit route");
    Title+=TEXT("    /    ")+GetNameSafe(Row.Graph.Get())+TEXT("      ·      Changes affect every instance of this graph");
    PanelBody->AddSlot().AutoHeight().Padding(0,0,0,8)[Label(Title,Delete?Coral:Mint,10,true)];
    auto Picker=[this,Draft,Delete](bool Source)
    {
        return SNew(SComboButton).IsEnabled(!Delete)
        .OnGetMenuContent_Lambda([this,Draft,Source]()
        {
            FMenuBuilder Menu(true,nullptr);
            TSet<FString> Seen;
            for (auto& Pair:Index.Groups)
            for (auto& Weak:Pair.Value)
            {
                if (!Weak.IsValid()) continue;
                for (auto N:FFlowIOScene::Endpoints(*Weak->GetOwner()))
                {
                    if (N.IsEvent()!=Source) continue;
                    FString Name=N.TargetName.ToString()+TEXT("  ·  ")+N.Port.Id.ToString();
                    if (Seen.Contains(Name)) continue;
                    Seen.Add(Name);
                    Menu.AddMenuEntry(FText::FromString(Name),FText(),FSlateIcon(),
                        FUIAction(FExecuteAction::CreateLambda([Draft,N,Source]
                        {
                            auto& End=Source?Draft->Source:Draft->Target;
                            if (!End.Port.Fields.OrderIndependentCompareEqual(N.Port.Fields)) End.Defaults.Reset();
                            End.TargetName=N.TargetName;
                            End.Port=N.Port;
                        })));
                }
            }
            return Menu.MakeWidget();
        })
        .ButtonContent()[SNew(STextBlock).Text_Lambda([Draft,Source]{
            const auto& N=Source?Draft->Source:Draft->Target;
            return N.Port.Id.IsNone()?(Source?INVTEXT("Choose output"):INVTEXT("Choose input")):
                FText::FromString(N.TargetName.ToString()+TEXT("  ·  ")+N.Port.Id.ToString());
        })];
    };
    TSharedPtr<SEditableTextBox> Time;
    auto Message=Label(TEXT("Delay in seconds. Use 0 for a direct connection."),Sub);
    Fields->AddSlot().FillWidth(1)[Picker(true)];
    Fields->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(12,0,6,0)[Label(TEXT("Delay"),Gold)];
    Fields->AddSlot().AutoWidth().Padding(0,0,12,0)[SAssignNew(Time,SEditableTextBox).MinDesiredWidth(65)
        .IsReadOnly(Delete).Text(FText::FromString(FString::SanitizeFloat(Row.Seconds)))];
    Fields->AddSlot().FillWidth(1)[Picker(false)];
    Fields->AddSlot().AutoWidth().Padding(12,0,6,0)
        [Action(Delete?TEXT("Confirm delete"):TEXT("Apply"),[this,Row,Draft,Time,Message,Change]
        {
            float Wait=0;
            FString Error;
            if (!LexTryParseString(Wait,*Time->GetText().ToString())) Error=TEXT("Enter delay in seconds.");
            else if (Row.Apply(Change,Draft->Source,Draft->Target,Wait,Error))
            {
                Form->ClearChildren();
                Refresh();
                return;
            }
            Message->SetText(FText::FromString(Error));
            Message->SetColorAndOpacity(Coral);
        })];
    Fields->AddSlot().AutoWidth()[Action(TEXT("Cancel"),[this]{Form->ClearChildren();})];
    PanelBody->AddSlot().AutoHeight()[Fields];
    PanelBody->AddSlot().AutoHeight().Padding(0,7,0,0)[Message];
    Form->AddSlot().AutoHeight()[Box(FLinearColor(.025f,.058f,.067f),PanelBody,FMargin(16,12))];
}


void SFlowIORoutes::GroupForm(FFlowIOGroupPlan::EMode Mode,FString Value)
{
    using E=FFlowIOGroupPlan::EMode;
    Form->ClearChildren();
    auto Plan=MakeShared<FFlowIOGroupPlan>();
    auto Stack=SNew(SVerticalBox);
    auto Bar=SNew(SHorizontalBox);
    auto ModeButton=[this,Bar,Mode](FString LabelText,E Operation)
    {
        Bar->AddSlot().AutoWidth().Padding(0,0,6,0)
            [Action((Mode==Operation?FString(TEXT("•  ")):FString())+LabelText,
            [this,Operation]{ GroupForm(Operation,Operation==E::Independent?TEXT("Room02_"):TEXT("")); })];
    };
    ModeButton(TEXT("Copy in group"),E::Copy);
    ModeButton(TEXT("Rename group"),E::Rename);
    ModeButton(TEXT("Independent room"),E::Independent);
    auto Summary=SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FLinearColor(.83f,.89f,.92f));
    auto Reason=SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(Gold);
    auto Preview=[this,Plan,Summary,Reason,Mode](FString Name)
    {
        Plan->Preview(Index,Selection,Mode,Name);
        Summary->SetText(FText::FromString(Plan->Summary));
        Reason->SetText(FText::FromString(Plan->Error.IsEmpty()?
            FString::Printf(TEXT("%d actors    /    %d local graphs%s"),Plan->Actors.Num(),Plan->Runners.Num(),
                Mode==E::Rename?TEXT(""):TEXT("    /    offset +1200 cm Y")):Plan->Error));
    };
    Bar->AddSlot().FillWidth(1).Padding(6,0)
        [SNew(SEditableTextBox).HintText(Mode==E::Independent?INVTEXT("New prefix"):INVTEXT("New TargetName"))
            .Visibility(Mode==E::Copy?EVisibility::Hidden:EVisibility::Visible)
            .Text(FText::FromString(Value)).OnTextChanged_Lambda([Preview](const FText& Text){Preview(Text.ToString());})];
    Bar->AddSlot().AutoWidth().Padding(4,0)
        [SNew(SButton).Text(INVTEXT("Apply preview")).IsEnabled_Lambda([Plan]{return Plan->Error.IsEmpty() && !GEditor->PlayWorld;})
            .OnClicked_Lambda([this,Plan,Reason]
            {
                FString Error;
                TArray<AActor*> Actors;
                Refresh();
                if (Selection != Plan->Picked) Reason->SetText(INVTEXT("Selection changed. Reopen Groups to preview again."));
                else if (!Plan->Apply(Error,Actors)) Reason->SetText(FText::FromString(Error));
                else
                {
                    GEditor->SelectNone(false,true);
                    for (auto* A:Actors) GEditor->SelectActor(A,true,false);
                    GEditor->NoteSelectionChange();
                    Form->ClearChildren();
                    bAll=false;
                    Refresh();
                }
                return FReply::Handled();
            })];
    Bar->AddSlot().AutoWidth()[Action(TEXT("Cancel"),[this]{ Form->ClearChildren(); })];
    Stack->AddSlot().AutoHeight()[Bar];
    Stack->AddSlot().AutoHeight().Padding(0,8,0,5)[Reason];
    Stack->AddSlot().AutoHeight()[SNew(SBox).MaxDesiredHeight(190)[SNew(SScrollBox)+SScrollBox::Slot()[Summary]]];
    Form->AddSlot().AutoHeight()[Box(FLinearColor(.025f,.058f,.067f),Stack,FMargin(16,12))];
    Preview(Value);
}
