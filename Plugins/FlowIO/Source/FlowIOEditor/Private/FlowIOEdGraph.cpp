#include "FlowIOEdGraph.h"
#include "ConnectionDrawingPolicy.h"
#include "SGraphNode.h"
#include "Styling/SlateStyleRegistry.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "SGraphPin.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SEditableTextBox.h"

namespace FlowIOEditor
{
    using E = EFlowIOOp;

    static FName Category(EFlowIOType Type)
    {
        switch (Type)
        {
        case EFlowIOType::Bool: return "bool";
        case EFlowIOType::Integer: return "int";
        case EFlowIOType::Float: return "float";
        case EFlowIOType::String: return "string";
        case EFlowIOType::GameplayTag: return "tag";
        default: return "name";
        }
    }

    static FLinearColor Color(FName Pin)
    {
        if (Pin == "bool") return FLinearColor(1.f, .08f, .16f);
        if (Pin == "int") return FLinearColor(.04f, .83f, .74f);
        if (Pin == "float") return FLinearColor(.46f, .9f, .12f);
        if (Pin == "string") return FLinearColor(1.f,.14f,.68f);
        if (Pin == "tag") return FLinearColor(1.f,.62f,.08f);
        if (Pin == "name") return FLinearColor(.69f, .28f, 1.f);
        return FLinearColor(.92f, .94f, 1.f);
    }

    static FString Text(const FFlowIOValue& Value)
    {
        return Value.Display();
    }

    static bool Parse(FName Type, const FString& String, FFlowIOValue& Out)
    {
        if (Type == "int")
        {
            Out.Type = EFlowIOType::Integer;
            int64 Number;
            if (!LexTryParseString(Number, *String) || Number < MIN_int32 || Number > MAX_int32) return false;
            Out.IntValue = static_cast<int32>(Number);
        }
        else if (Type == "float")
        {
            Out.Type = EFlowIOType::Float;
            if (!LexTryParseString(Out.FloatValue, *String) || !FMath::IsFinite(Out.FloatValue)) return false;
        }
        else if (Type == "bool")
        {
            Out.Type = EFlowIOType::Bool;
            if (!LexTryParseString(Out.BoolValue, *String)) return false;
        }
        else if (Type == "string")
        {
            Out.Type = EFlowIOType::String;
            Out.StringValue = String;
        }
        else if (Type == "tag")
        {
            Out.Type = EFlowIOType::GameplayTag;
            if (String.Len() >= NAME_SIZE) return false;
            if (!String.IsEmpty() && !String.Equals(TEXT("None"), ESearchCase::IgnoreCase))
            {
                Out.TagValue = FGameplayTag::RequestGameplayTag(FName(*String), false);
                if (!Out.TagValue.IsValid()) return false;
            }
        }
        else if (Type == "name")
        {
            Out.Type = EFlowIOType::Name;
            Out.NameValue = FName(*String);
        }
        else return false;
        return true;
    }

    static FText Label(E Op)
    {
        switch (Op)
        {
        case E::OnOutput: return NSLOCTEXT("FlowIO","Event","On Output");
        case E::Listener: return NSLOCTEXT("FlowIO","Listener","Listener");
        case E::CallInput: return NSLOCTEXT("FlowIO","Call","Call Input");
        case E::And: return NSLOCTEXT("FlowIO","And","AND");
        default: return StaticEnum<E>()->GetDisplayNameTextByValue(static_cast<int64>(Op));
        }
    }

    // Adapted from FlowGraph v2.4-5.8, FlowGraphConnectionDrawingPolicy.cpp.
    // Copyright (c) https://github.com/MothCocoon/FlowGraph/graphs/contributors
    // MIT, see ThirdParty/FlowGraph/LICENSE.txt.
    class FWirePolicy final : public FConnectionDrawingPolicy
    {
    public:
        using FConnectionDrawingPolicy::FConnectionDrawingPolicy;
        virtual void DetermineWiringStyle(UEdGraphPin* Out, UEdGraphPin* In, FConnectionParams& Params) override
        {
            Params.AssociatedPin1 = Out;
            Params.AssociatedPin2 = In;
            if (const auto* Pin = Out ? Out : In)
            {
                Params.WireColor = Color(Pin->PinType.PinCategory);
                Params.WireThickness = Pin->PinType.PinCategory == "exec" ? 3.f : 2.f;
                if (Pin->bOrphanedPin || (In && In->bOrphanedPin))
                    Params.WireColor = FLinearColor::Red;
                else if (Out && In && Out->PinType.PinCategory == "exec")
                {
                    auto* Node = Cast<UFlowIOEdNode>(Out->GetOwningNode());
                    if (Node && Node->Canvas()->bTracing)
                    {
                        const auto Key = TPair<FGuid,FName>(Node->NodeGuid,Out->PinName);
                        const bool bRecent = Node->Canvas()->HotOutputs.Contains(Key);
                        const bool bRecorded = Node->Canvas()->RecordedOutputs.Contains(Key);
                        Params.WireColor = bRecent ? FLinearColor(1.f,.63f,.05f) :
                            bRecorded ? FLinearColor(.07f,.77f,.7f) : FLinearColor(.24f,.27f,.32f);
                        Params.WireThickness = bRecent ? 4.5f : bRecorded ? 3.f : 1.5f;
                        Params.bDrawBubbles = bRecent;
                    }
                }
                if (HoveredPins.Num()) ApplyHoverDeemphasis(Out, In, Params.WireThickness, Params.WireColor);
            }
        }
    };

    class SValuePin : public SGraphPin
    {
    public:
        SLATE_BEGIN_ARGS(SValuePin) {} SLATE_END_ARGS()
        void Construct(const FArguments&, UEdGraphPin* Pin)
        {
            SGraphPin::Construct(SGraphPin::FArguments(), Pin);
        }
        virtual TSharedRef<SWidget> GetDefaultValueWidget() override
        {
            return SNew(SEditableTextBox)
                .MinDesiredWidth(44.f)
                .Visibility(this, &SValuePin::GetDefaultValueVisibility)
                .Text_Lambda([this] { return FText::FromString(GraphPinObj->DefaultValue); })
                .OnVerifyTextChanged_Lambda([this](const FText& Value, FText& Error)
                {
                    if (!GraphPinObj || GraphPinObj->PinType.PinCategory != "tag") return true;
                    FFlowIOValue Parsed;
                    if (Parse("tag", Value.ToString(), Parsed)) return true;
                    Error = INVTEXT("Choose a registered Gameplay Tag or leave the field empty.");
                    return false;
                })
                .OnTextCommitted_Lambda([this](const FText& Value, ETextCommit::Type)
                {
                    if (GraphPinObj) GraphPinObj->GetSchema()->TrySetDefaultValue(*GraphPinObj, Value.ToString());
                });
        }
    };

    // Adapted from FlowGraph v2.4-5.8, SFlowGraphNode and FlowEditorStyle.
    // Copyright (c) https://github.com/MothCocoon/FlowGraph/graphs/contributors
    // MIT, see ThirdParty/FlowGraph/LICENSE.txt. Original FlowNode brushes in Resources/FlowGraph.
    static const FSlateBrush* Skin(FName Name)
    {
        return FSlateStyleRegistry::FindSlateStyle("FlowIOEditor")->GetBrush(Name);
    }

    static FName Icon(E Op)
    {
        switch (Op)
        {
        case E::Listener: return "GraphEditor.EventGraph_16x";
        case E::OnOutput: return "GraphEditor.Event_16x";
        case E::CallInput: return "GraphEditor.Function_16x";
        case E::Branch: return "GraphEditor.Branch_16x";
        case E::Timer: case E::Delay: return "Sequencer.ClockSource.Platform";
        case E::Sequence: return "GraphEditor.Sequence_16x";
        case E::Set: case E::Get: return "Kismet.AllClasses.VariableIcon";
        default: return "GraphEditor.Macro_16x";
        }
    }

    class SRuleNode final : public SGraphNode
    {
    public:
        SLATE_BEGIN_ARGS(SRuleNode) {} SLATE_END_ARGS()
        void Construct(const FArguments&, UFlowIOEdNode* InNode)
        {
            GraphNode = InNode;
            SetCursor(EMouseCursor::CardinalCross);
            UpdateGraphNode();
        }
        virtual void GetOverlayBrushes(bool bSelected, const FVector2f& Size, TArray<FOverlayBrushInfo>& Brushes) const override
        {
            SGraphNode::GetOverlayBrushes(bSelected,Size,Brushes);
            auto* Node = CastChecked<UFlowIOEdNode>(GraphNode);
            if (Node->Canvas()->Breakpoints.Contains(Node->NodeGuid))
            {
                auto& Mark = Brushes.AddDefaulted_GetRef();
                Mark.Brush = FAppStyle::GetBrush("Kismet.DebuggerOverlay.Breakpoint.EnabledAndValid");
                Mark.OverlayOffset = FVector2f(-16,-16);
            }
        }
        virtual const FSlateBrush* GetShadowBrush(bool bSelected) const override
        {
            auto* Node = CastChecked<UFlowIOEdNode>(GraphNode);
            if (Node->Canvas()->HitNode == Node->NodeGuid) return Skin("Active");
            if (Node->Canvas()->PendingNodes.Contains(Node->NodeGuid)) return Skin("Recent");
            return SGraphNode::GetShadowBrush(bSelected);
        }

        virtual void UpdateGraphNode() override
        {
            InputPins.Reset();
            OutputPins.Reset();
            LeftNodeBox.Reset();
            RightNodeBox.Reset();
            auto* Node = CastChecked<UFlowIOEdNode>(GraphNode);
            const auto& N = Node->Rule;
            const bool bEndpoint = N.IsEvent() || N.Op == E::CallInput || N.Op == E::WaitForOutput;
            const bool bVariable = N.Op == E::Get || N.Op == E::Set;
            const bool bConfig = bEndpoint || bVariable || N.Op == E::Delay || N.Op == E::Timer ||
                N.Op == E::Counter || N.Op == E::Gate || N.Op == E::CallSubgraph;
            FString Heading = bConfig ? Label(N.Op).ToString() : Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
            if (N.Op == E::Listener && N.ListenerClass && N.ListenerClass != UFlowIOListener::StaticClass())
                Heading = N.ListenerClass->GetDisplayNameText().ToString();
            FString Config;
            if (bEndpoint) Config = N.TargetName.ToString() + TEXT("  ·  ") + N.Port.Id.ToString();
            if (N.Op == E::WaitForOutput)
                Config += FString::Printf(TEXT("  /  %s  %.3g s"), N.WaitMode == EFlowIOWait::All ? TEXT("All") : TEXT("Any"), N.Seconds);
            if (bVariable)
            {
                auto* V = Node->Canvas()->Asset()->FindVariable(N.Variable);
                Config = V ? V->Name.ToString() : TEXT("[missing variable]");
            }
            if (N.Op == E::CallSubgraph) Config = GetNameSafe(N.Subgraph.Get());
            if (N.Op == E::Counter) Config = FString::Printf(TEXT("Threshold   /   %d"), N.Threshold);
            if (N.Op == E::Gate) Config = N.bStartOpen ? TEXT("Starts open") : TEXT("Starts closed");
            if (N.Op == E::Delay || N.Op == E::Timer) Config = FString::Printf(TEXT("%.3g s"), N.Seconds);
            auto Inner = SNew(SVerticalBox)
                +SVerticalBox::Slot().AutoHeight().Padding(2,2,2,0)
                [
                    SNew(SBorder).BorderImage(Skin("Title")).Padding(FMargin(10,6))
                        .BorderBackgroundColor_Lambda([Node] { return FSlateColor(Node->GetNodeTitleColor()); })
                    [
                        SNew(SHorizontalBox)
                        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,7,0)
                        [SNew(SImage).Image(FAppStyle::GetBrush(Icon(Node->Rule.Op))).DesiredSizeOverride(FVector2D(16,16))]
                        +SHorizontalBox::Slot().VAlign(VAlign_Center)
                        [SNew(STextBlock).Text(FText::FromString(Heading)).Font(FCoreStyle::GetDefaultFontStyle("Bold",11))
                            .ColorAndOpacity(FLinearColor::White).ShadowOffset(FVector2D(0,1)).ShadowColorAndOpacity(FLinearColor::Black)]
                    ]
                ]
                +SVerticalBox::Slot().AutoHeight().Padding(0,5,0,6)
                [
                    SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Left)[SAssignNew(LeftNodeBox,SVerticalBox)]
                    +SHorizontalBox::Slot().AutoWidth().Padding(12,0,0,0).HAlign(HAlign_Right)[SAssignNew(RightNodeBox,SVerticalBox)]
                ];
            if (bConfig)
                Inner->AddSlot().AutoHeight().Padding(3,0,3,3)
                [
                    SNew(SBorder).Padding(FMargin(10,5)).BorderImage(FAppStyle::GetBrush("WhiteBrush"))
                        .BorderBackgroundColor(FLinearColor(.056f,.062f,.073f))
                    [SNew(STextBlock).Text(FText::FromString(Config)).Font(FCoreStyle::GetDefaultFontStyle("Regular",10))
                        .ColorAndOpacity(FLinearColor(.85f,.88f,.95f))]
                ];
            GetOrAddSlot(ENodeZone::Center).HAlign(HAlign_Fill).VAlign(VAlign_Center)
            [
                SNew(SBox).MinDesiredWidth(bConfig ? 150.f : 104.f)
                [SNew(SBorder).BorderImage(Skin("Body")).Padding(0)[Inner]]
            ];
            CreatePinWidgets();
        }
        virtual TSharedPtr<SGraphPin> CreatePinWidget(UEdGraphPin* Pin) const override
        {
            if (Pin->Direction == EGPD_Input && Pin->PinType.PinCategory != "exec") return SNew(SValuePin, Pin);
            return SGraphNode::CreatePinWidget(Pin);
        }
        virtual void MoveTo(const FVector2f& NewPosition, FNodeSet& Filter, bool bMarkDirty = true) override
        {
            SGraphNode::MoveTo(NewPosition, Filter, bMarkDirty);
            UFlowIOEdNode* Node = CastChecked<UFlowIOEdNode>(GraphNode);
            UFlowIOGraph* Asset = Node->Canvas()->Asset();
            if (auto* Stored = Asset->Nodes.FindByPredicate([Node](const auto& N){ return N.Id == Node->NodeGuid; }))
            {
                const FIntPoint Pos(Node->NodePosX, Node->NodePosY);
                if (Stored->Position != Pos)
                {
                    Asset->Modify();
                    Stored->Position = Node->Rule.Position = Pos;
                }
            }
        }
    };

    struct FAddAction : FEdGraphSchemaAction
    {
        E Op;
        FGuid Variable;

        FAddAction(E InOp, const TCHAR* Group, const FFlowIOVariable* Var = nullptr)
            : FEdGraphSchemaAction(FText::FromString(Group),
                Var ? FText::FromString(Label(InOp).ToString() + TEXT(" ") + Var->Name.ToString()) : Label(InOp),
                Label(InOp), 0), Op(InOp), Variable(Var ? Var->Id : FGuid()) {}

        virtual UEdGraphNode* PerformAction(UEdGraph* Parent, UEdGraphPin* From, const FVector2f& Location, bool bSelect) override
        {
            if (!Parent || !Parent->IsA<UFlowIOEdGraph>()) return nullptr;
            FScopedTransaction Transaction(NSLOCTEXT("FlowIO","New","Add FlowIO node"));
            FFlowIONode Rule;
            Rule.Op = Op;
            Rule.Variable = Variable;
            auto* Node = CastChecked<UFlowIOEdGraph>(Parent)->AddRule(Rule, Location);
            if (From)
            {
                for (auto* Pin : Node->Pins)
                    if (Parent->GetSchema()->TryCreateConnection(From, Pin)) break;
            }
            return Node;
        }
    };
}

using namespace FlowIOEditor;

void UFlowIOSchema::GetGraphContextActions(FGraphContextMenuBuilder& Builder) const
{
    for (E Op : {E::OnOutput, E::Listener, E::CallInput})
        Builder.AddAction(MakeShared<FAddAction>(Op, TEXT("Actor I/O")));
    for (E Op : {E::Sequence, E::Delay, E::Branch, E::Compare, E::And, E::Gate, E::Counter, E::DoOnce, E::Timer, E::WaitForOutput})
        Builder.AddAction(MakeShared<FAddAction>(Op, TEXT("Logic")));
    for (E Op : {E::Entry,E::Return,E::CallSubgraph})
        Builder.AddAction(MakeShared<FAddAction>(Op, TEXT("Subgraphs")));
    const UFlowIOGraph* Asset = CastChecked<UFlowIOEdGraph>(Builder.CurrentGraph)->Asset();
    for (const auto& Var : Asset->Variables)
        for (E Op : {E::Get, E::Set})
            Builder.AddAction(MakeShared<FAddAction>(Op, TEXT("Variables"), &Var));
}

const FPinConnectionResponse UFlowIOSchema::CanCreateConnection(const UEdGraphPin* A, const UEdGraphPin* B) const
{
    auto Reject = [](const FString& Reason)
    {
        return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, FText::FromString(Reason));
    };
    if (!A || !B || A->Direction == B->Direction || A->GetOwningNode() == B->GetOwningNode())
        return Reject(TEXT("Connect an output to an input on a different node"));
    if (A->PinType.PinCategory != B->PinType.PinCategory) return Reject(TEXT("Pin types differ"));
    if (A->Direction == EGPD_Input) Swap(A, B);
    if (A->LinkedTo.Contains(B)) return Reject(TEXT("Already connected"));
    auto* Canvas = CastChecked<UFlowIOEdGraph>(A->GetOwningNode()->GetGraph());
    if (B->GetOwningNode()->GetGraph() != Canvas) return Reject(TEXT("Different graphs"));
    // Validate the candidate against the same rules as the runtime without mutating the asset.
    const FFlowIOLink Candidate{A->GetOwningNode()->NodeGuid, A->PinName, B->GetOwningNode()->NodeGuid, B->PinName};
    FFlowIOPlan Plan;
    if (!Canvas->Asset()->Compile(Plan, &Candidate)) return Reject(Plan.Error);
    return FPinConnectionResponse(CONNECT_RESPONSE_MAKE, FText::GetEmpty());
}

FLinearColor UFlowIOSchema::GetPinTypeColor(const FEdGraphPinType& Type) const
{
    return Color(Type.PinCategory);
}

FConnectionDrawingPolicy* UFlowIOSchema::CreateConnectionDrawingPolicy(int32 Back, int32 Front, float Zoom,
    const FSlateRect& Clip, FSlateWindowElementList& Draw, UEdGraph* Graph) const
{
    return new FWirePolicy(Back, Front, Zoom, Clip, Draw);
}

void UFlowIOSchema::TrySetDefaultValue(UEdGraphPin& Pin, const FString& Value, bool bMarkAsModified) const
{
    FFlowIOValue Parsed;
    if (Pin.Direction != EGPD_Input || !Parse(Pin.PinType.PinCategory, Value, Parsed)) return;
    if (Pin.DefaultValue == Text(Parsed)) return;
    FScopedTransaction Transaction(NSLOCTEXT("FlowIO", "Literal", "Edit FlowIO literal"));
    Pin.Modify();
    Pin.DefaultValue = Text(Parsed);
    Pin.GetOwningNode()->PinDefaultValueChanged(&Pin);
}

void UFlowIOEdNode::AllocateDefaultPins()
{
    TSet<FName> Names;
    for (const auto& Desc : Rule.Pins(*Canvas()->Asset()))
    {
        if (Desc.Name.IsNone() || Names.Contains(Desc.Name)) continue;
        Names.Add(Desc.Name);
        UEdGraphPin* Pin = CreatePin(Desc.bInput ? EGPD_Input : EGPD_Output,
            Desc.bExec ? FName("exec") : Category(Desc.Type), Desc.Name);
        Pin->bDefaultValueIsIgnored = Desc.bExec;
        if (!Desc.bExec && Desc.bInput)
        {
            auto V = Rule.Defaults.FindRef(Desc.Name);
            V.Type = Desc.Type;
            Pin->DefaultValue = Text(V);
            Pin->PinToolTip = Desc.Name.ToString() + TEXT(" • ") + Category(Desc.Type).ToString();
        }
    }
}

void UFlowIOEdNode::PinDefaultValueChanged(UEdGraphPin* Pin)
{
    FFlowIOValue Value;
    if (Parse(Pin->PinType.PinCategory, Pin->DefaultValue, Value))
    {
        Modify();
        Rule.Defaults.Add(Pin->PinName, Value);
        Canvas()->Store();
    }
}

void UFlowIOEdNode::NodeConnectionListChanged()
{
    if (GetGraph()) Canvas()->Store();
}

void UFlowIOEdNode::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    Super::PostEditChangeProperty(Event);
    if (GetGraph() && !HasAnyFlags(RF_ClassDefaultObject)) Canvas()->RefreshPins();
}

TSharedPtr<SGraphNode> UFlowIOEdNode::CreateVisualWidget()
{
    return SNew(SRuleNode, this);
}

FLinearColor UFlowIOEdNode::GetNodeTitleColor() const
{
    if (Rule.Op == E::Entry || Rule.Op == E::Return || Rule.Op == E::CallSubgraph) return FLinearColor(.32f,.11f,.49f);
    if (Rule.IsEvent()) return FLinearColor(.65f,.055f,.095f);
    if (Rule.Op == E::CallInput) return FLinearColor(.025f,.38f,.23f);
    if (Rule.Op == E::Delay || Rule.Op == E::Timer || Rule.Op == E::WaitForOutput) return GetGraph() && Canvas()->PendingNodes.Contains(NodeGuid) ?
        FLinearColor(1.f,.83f,.05f) : FLinearColor(.62f,.26f,.035f);
    if (Rule.Op == E::Get || Rule.Op == E::Set) return FLinearColor(.30f,.12f,.58f);
    return FLinearColor(.045f,.22f,.53f);
}

FText UFlowIOEdNode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
    FString Title = Label(Rule.Op).ToString();
    if (Rule.IsEvent() || Rule.Op == E::CallInput || Rule.Op == E::WaitForOutput)
        Title += FString::Printf(TEXT("\n%s  ·  %s"), *Rule.TargetName.ToString(), *Rule.Port.Id.ToString());
    if (Rule.Op == E::Delay || Rule.Op == E::Timer) Title += FString::Printf(TEXT("  %.2g s"), Rule.Seconds);
    if (Rule.Op == E::Compare)
    {
        const TCHAR* Signs[] = { TEXT("=="), TEXT("!="), TEXT(">"), TEXT(">="), TEXT("<"), TEXT("<=") };
        Title += FString::Printf(TEXT("  %s"), Signs[static_cast<uint8>(Rule.Comparison)]);
    }
    if (Rule.Op == E::Get || Rule.Op == E::Set)
    {
        const FFlowIOVariable* V = Canvas()->Asset()->FindVariable(Rule.Variable);
        Title += TEXT("  ");
        Title += V ? V->Name.ToString() : TEXT("[missing variable]");
    }
    return FText::FromString(Title);
}

UFlowIOEdNode* UFlowIOEdGraph::AddRule(FFlowIONode Rule, FVector2f Position)
{
    if (!bUpdating) Modify();
    auto* Node = NewObject<UFlowIOEdNode>(this, NAME_None, RF_Transactional | RF_Transient);
    Node->Rule = MoveTemp(Rule);
    Node->NodeGuid = Node->Rule.Id;
    Node->SetPosition(Position);
    Node->AllocateDefaultPins();
    if (bUpdating) Nodes.Add(Node);
    else AddNode(Node, true, true);
    Store();
    return Node;
}

void UFlowIOEdGraph::Store()
{
    // During undo/redo transient pins are restored independently of the model.
    // The workspace rebuilds them from the restored asset in PostUndo/PostRedo.
    if (bUpdating || GIsTransacting) return;
    auto* Model = Asset();
    Model->Modify();
    Model->Nodes.Reset();
    Model->Links.Reset();
    Model->Comments.Reset();
    for (UEdGraphNode* Base : Nodes)
    {
        if (auto* Comment = Cast<UFlowIOCommentNode>(Base))
        {
            Model->Comments.Add(Comment->Snapshot());
            continue;
        }
        auto* Node = CastChecked<UFlowIOEdNode>(Base);
        Node->Rule.Position = FIntPoint(Node->NodePosX, Node->NodePosY);
        Model->Nodes.Add(Node->Rule);
        for (const auto* Out : Node->Pins)
        {
            if (Out->Direction != EGPD_Output) continue;
            for (const auto* In : Out->LinkedTo)
                Model->Links.Add({Node->NodeGuid, Out->PinName, In->GetOwningNode()->NodeGuid, In->PinName});
        }
    }
    OnStored.ExecuteIfBound();
}

static void RestoreWires(UFlowIOEdGraph& Canvas)
{
    TMap<FGuid, UEdGraphNode*> Lookup;
    for (UEdGraphNode* Node : Canvas.Nodes) Lookup.Add(Node->NodeGuid, Node);
    for (const auto& Edge : Canvas.Asset()->Links)
    {
        auto* A = Lookup.FindRef(Edge.From);
        auto* B = Lookup.FindRef(Edge.To);
        if (!A || !B) continue;
        auto* Out = A->FindPin(Edge.Output, EGPD_Output);
        auto* In = B->FindPin(Edge.Input, EGPD_Input);
        if (Out && In && Out->PinType.PinCategory == In->PinType.PinCategory) Out->MakeLinkTo(In, false);
    }
}

void UFlowIOEdGraph::Rebuild()
{
    TGuardValue<bool> Guard(bUpdating, true);
    Nodes.Reset();
    for (const auto& Rule : Asset()->Nodes)
        AddRule(Rule, FVector2f(Rule.Position.X, Rule.Position.Y));
    for (const auto& Comment : Asset()->Comments) AddComment(Comment);
    RestoreWires(*this);
    NotifyGraphChanged();
}

void UFlowIOEdGraph::RefreshPins()
{
    if (bUpdating) return;
    {
        TGuardValue<bool> Guard(bUpdating, true);
        for (UEdGraphNode* Base : Nodes)
        {
            auto* Node = Cast<UFlowIOEdNode>(Base);
            if (!Node) continue;
            Node->Modify();
            for (auto* Pin : Node->Pins) Pin->BreakAllPinLinks(false);
            while (!Node->Pins.IsEmpty()) Node->RemovePin(Node->Pins.Last());
            Node->AllocateDefaultPins();
            for (auto It = Node->Rule.Defaults.CreateIterator(); It; ++It)
            {
                auto* Pin = Node->FindPin(It.Key(), EGPD_Input);
                if (!Pin || Pin->PinType.PinCategory != Category(It.Value().Type)) It.RemoveCurrent();
            }
        }
        RestoreWires(*this);
    }
    Store();
    NotifyGraphChanged();
}
