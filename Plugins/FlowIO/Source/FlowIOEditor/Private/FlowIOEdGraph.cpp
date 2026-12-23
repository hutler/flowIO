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
    using EFlowEditorOp = EFlowIOOp;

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

    static FText Label(EFlowEditorOp Op)
    {
        switch (Op)
        {
        case EFlowEditorOp::OnOutput: return NSLOCTEXT("FlowIO","Event","On Output");
        case EFlowEditorOp::Listener: return NSLOCTEXT("FlowIO","Listener","Listener");
        case EFlowEditorOp::CallInput: return NSLOCTEXT("FlowIO","Call","Call Input");
        case EFlowEditorOp::And: return NSLOCTEXT("FlowIO","And","AND");
        default: return StaticEnum<EFlowEditorOp>()->GetDisplayNameTextByValue(static_cast<int64>(Op));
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
                if (Pin->bOrphanedPin || (In && In->bOrphanedPin) || (Out && In && Out->PinType.PinCategory!=In->PinType.PinCategory))
                    Params.WireColor = FLinearColor::Red;
                else if (Out && In && Out->PinType.PinCategory == "exec")
                {
                    auto* Node = Cast<UFlowIOEdNode>(Out->GetOwningNode());
                    if (Node && Node->Rule.PinListener())
                        Params.WireColor=Node->Rule.IsEventPin(Out->PinName) ? FLinearColor(1,.43f,.15f) : FLinearColor(.15f,.84f,1);
                    if (Node && Node->Canvas()->bTracing)
                    {
                        const auto Key = UFlowIOEdNode::Endpoint(Out);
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

    class SListenerExecPin final : public SGraphPin
    {
        FLinearColor Tint;
    public:
        SLATE_BEGIN_ARGS(SListenerExecPin) {} SLATE_END_ARGS()
        void Construct(const FArguments&,UEdGraphPin* Pin,bool bEvent)
        {
            Tint=bEvent ? FLinearColor(1.f,.43f,.15f) : FLinearColor(.15f,.84f,1.f);
            SGraphPin::Construct(SGraphPin::FArguments(),Pin);
        }
        virtual FSlateColor GetPinTextColor() const override { return Tint; }
        virtual FSlateColor GetPinColor() const override { return Tint; }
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

    static FName Icon(EFlowEditorOp Op)
    {
        switch (Op)
        {
        case EFlowEditorOp::Listener: return "GraphEditor.EventGraph_16x";
        case EFlowEditorOp::OnOutput: return "GraphEditor.Event_16x";
        case EFlowEditorOp::CallInput: return "GraphEditor.Function_16x";
        case EFlowEditorOp::Branch: return "GraphEditor.Branch_16x";
        case EFlowEditorOp::Timer: case EFlowEditorOp::Delay: return "Sequencer.ClockSource.Platform";
        case EFlowEditorOp::Sequence: return "GraphEditor.Sequence_16x";
        case EFlowEditorOp::Set: case EFlowEditorOp::Get: return "Kismet.AllClasses.VariableIcon";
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
            if (N.Op==EFlowEditorOp::Reroute)
            {
                GetOrAddSlot(ENodeZone::Center).VAlign(VAlign_Center)
                [
                    SNew(SBorder).BorderImage(Skin("Body")).Padding(FMargin(2,1))
                    [
                        SNew(SHorizontalBox)
                        +SHorizontalBox::Slot().AutoWidth()[SAssignNew(LeftNodeBox,SVerticalBox)]
                        +SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0)[SAssignNew(RightNodeBox,SVerticalBox)]
                    ]
                ];
                CreatePinWidgets();
                return;
            }
            const bool bEndpoint = N.IsEvent() || N.Op == EFlowEditorOp::CallInput || N.Op == EFlowEditorOp::WaitForOutput;
            const bool bVariable = N.Op == EFlowEditorOp::Get || N.Op == EFlowEditorOp::Set;
            const bool Controls=N.Op==EFlowEditorOp::EnableListener || N.Op==EFlowEditorOp::DisableListener;
            const bool bConfig = Controls || bEndpoint || bVariable || N.Op == EFlowEditorOp::Gate || N.Op == EFlowEditorOp::CallSubgraph;
            FString Heading = bConfig ? Label(N.Op).ToString() : Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
            if (N.Op==EFlowEditorOp::Timer || N.Op==EFlowEditorOp::Delay) Heading=Label(N.Op).ToString();
            if (N.Op == EFlowEditorOp::Listener && N.ListenerClass && N.ListenerClass != UFlowIOListener::StaticClass())
                Heading = N.ListenerClass->GetDisplayNameText().ToString();
            FString Config;
            if (N.Op==EFlowEditorOp::CallInput && N.DeliveryMode!=EFlowIODeliveryMode::Immediate)
            {
                const FString Title=Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
                Heading=Title.Left(Title.Find(TEXT("\n")));
            }
            if (Controls)
            {
                const auto* Def=Node->Canvas()->Asset()->FindNode(N.Reference);
                Config=Def?Def->TargetName.ToString()+TEXT("  ·  ")+Def->Port.Id.ToString():FString(TEXT("[missing listener]"));
            }
            if (bEndpoint) Config = N.TargetName.ToString() + TEXT("  ·  ") + N.Port.Id.ToString();
            if (N.Op==EFlowEditorOp::CallInput && N.Recipient!=EFlowIORecipient::Group)
                Config+=TEXT("\n")+N.RecipientLabel();
            if (N.PinListener()) Config=N.TargetName.ToString()+TEXT("   /   Start by pin");
            if (N.Op==EFlowEditorOp::Listener && !N.PinListener() && !N.bInitiallyEnabled) Config+=TEXT("  /  Starts off");
            if (N.Op == EFlowEditorOp::WaitForOutput)
                Config += FString::Printf(TEXT("  /  %s  %.3g s"), N.WaitMode == EFlowIOWait::All ? TEXT("All") : TEXT("Any"), N.Seconds);
            if (bVariable)
            {
                auto* V = Node->Canvas()->Asset()->FindVariable(N.Variable);
                Config = V ? V->Name.ToString() : TEXT("[missing variable]");
            }
            if (N.Op == EFlowEditorOp::CallSubgraph) Config = GetNameSafe(N.Subgraph.Get());
            if (N.Op == EFlowEditorOp::Gate) Config = N.bStartOpen ? TEXT("Starts open") : TEXT("Starts closed");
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
            const auto& Rule=CastChecked<UFlowIOEdNode>(GraphNode)->Rule;
            if (Rule.PinListener() && Pin->Direction==EGPD_Output && Pin->PinType.PinCategory=="exec")
                return SNew(SListenerExecPin,Pin,Rule.IsEventPin(Pin->PinName));
            if (!Pin->bDefaultValueIsIgnored && Pin->Direction == EGPD_Input && Pin->PinType.PinCategory != "exec") return SNew(SValuePin, Pin);
            auto Widget=SGraphNode::CreatePinWidget(Pin);
            if (Widget && CastChecked<UFlowIOEdNode>(GraphNode)->Rule.Op==EFlowEditorOp::Reroute)
                Widget->SetShowLabel(false);
            return Widget;
        }
        virtual void MoveTo(const FVector2f& NewPosition, FNodeSet& Filter, bool bMarkDirty = true) override
        {
            SGraphNode::MoveTo(NewPosition, Filter, bMarkDirty);
            UFlowIOEdNode* Node = CastChecked<UFlowIOEdNode>(GraphNode);
            UFlowIOGraph* Asset = Node->Canvas()->Asset();
            if (Node->IsBlock()) { Node->UpdateBlockPosition(); return; }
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
        EFlowEditorOp Op;
        FGuid Variable;
        FGuid Reference;
        FName Stage;

        FAddAction(EFlowEditorOp InOp,const FString& Name,FGuid Ref,FName InStage)
            : FEdGraphSchemaAction(INVTEXT("Mission"),FText::FromString(Label(InOp).ToString()+TEXT("   ")+Name),Label(InOp),0),
              Op(InOp),Reference(Ref),Stage(InStage) {}

        FAddAction(EFlowEditorOp InOp, const TCHAR* Group, const FFlowIOVariable* Var = nullptr)
            : FEdGraphSchemaAction(FText::FromString(Group),
                Var ? FText::FromString(Label(InOp).ToString() + TEXT(" ") + Var->Name.ToString()) : Label(InOp),
                Label(InOp), 0), Op(InOp), Variable(Var ? Var->Id : FGuid()) {}

        virtual UEdGraphNode* PerformAction(UEdGraph* Parent, UEdGraphPin* From, const FVector2f& Location, bool bSelect) override
        {
            if (!Parent || !Parent->IsA<UFlowIOEdGraph>()) return nullptr;
            FScopedTransaction Transaction(NSLOCTEXT("FlowIO","New","Add FlowIO node"));
            FFlowIONode Rule;
            Rule.Op = Op;
            Rule.bStartByPin=Op==EFlowEditorOp::Listener;
            Rule.Variable = Variable;
            Rule.Reference=Reference;
            Rule.Stage=Stage;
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
    for (EFlowEditorOp Op : {EFlowEditorOp::OnOutput, EFlowEditorOp::Listener, EFlowEditorOp::CallInput})
        Builder.AddAction(MakeShared<FAddAction>(Op, TEXT("Actor I/O")));
    for (EFlowEditorOp Op : {EFlowEditorOp::Sequence, EFlowEditorOp::Delay, EFlowEditorOp::Branch, EFlowEditorOp::Compare, EFlowEditorOp::And, EFlowEditorOp::Gate, EFlowEditorOp::Counter, EFlowEditorOp::DoOnce, EFlowEditorOp::Timer, EFlowEditorOp::WaitForOutput})
        Builder.AddAction(MakeShared<FAddAction>(Op, TEXT("Logic")));
    for (EFlowEditorOp Op : {EFlowEditorOp::Entry,EFlowEditorOp::Return,EFlowEditorOp::CallSubgraph})
        Builder.AddAction(MakeShared<FAddAction>(Op, TEXT("Subgraphs")));
    const UFlowIOGraph* Asset = CastChecked<UFlowIOEdGraph>(Builder.CurrentGraph)->Asset();
    using OpType=EFlowEditorOp;
    for (auto Op : {OpType::OnGraphStart,OpType::CustomEvent,OpType::OnStateChanged})
        Builder.AddAction(MakeShared<FAddAction>(Op,TEXT("Mission")));
    for (const auto& N:Asset->Nodes)
    {
        if (N.Op==OpType::CustomEvent && !N.Port.Id.IsNone())
            Builder.AddAction(MakeShared<FAddAction>(OpType::CallEvent,N.Port.Id.ToString(),N.Id,NAME_None));
        if (N.Op==OpType::Listener)
            for (auto Op:{OpType::EnableListener,OpType::DisableListener})
                Builder.AddAction(MakeShared<FAddAction>(Op,N.TargetName.ToString()+TEXT(".")+N.Port.Id.ToString()+TEXT("  ")+N.Id.ToString().Left(5),N.Id,NAME_None));
    }
    for (FName Stage:Asset->MissionStates)
        for (auto Op:{OpType::SetMissionState,OpType::IsMissionState})
            Builder.AddAction(MakeShared<FAddAction>(Op,Stage.ToString(),FGuid(),Stage));
    for (const auto& Var : Asset->Variables)
        for (EFlowEditorOp Op : {EFlowEditorOp::Get, EFlowEditorOp::Set})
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
    const auto Source=UFlowIOEdNode::Endpoint(A), Target=UFlowIOEdNode::Endpoint(B);
    const FFlowIOLink Candidate{Source.Key,Source.Value,Target.Key,Target.Value};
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

void UFlowIOSchema::OnPinConnectionDoubleCicked(UEdGraphPin* A,UEdGraphPin* B,const FVector2f& Position) const
{
    if (!A || !B || !A->LinkedTo.Contains(B)) return;
    if (A->Direction==EGPD_Input) Swap(A,B);
    auto* Canvas=CastChecked<UFlowIOEdGraph>(A->GetOwningNode()->GetGraph());
    FScopedTransaction Tx(INVTEXT("Insert FlowIO reroute"));
    Canvas->Modify();
    FFlowIONode Knot;
    Knot.Op=EFlowIOOp::Reroute;
    Knot.bExecWire=A->PinType.PinCategory=="exec";
    for (int32 I=0;I<=int32(EFlowIOType::GameplayTag);++I)
        if (Category(EFlowIOType(I))==A->PinType.PinCategory) Knot.WireType=EFlowIOType(I);
    {
        TGuardValue<bool> Guard(Canvas->bUpdating,true);
        auto* Node=Canvas->AddRule(Knot,Position-FVector2f(23,12));
        A->Modify(); B->Modify();
        A->BreakLinkTo(B);
        A->MakeLinkTo(Node->FindPinChecked(FName("In")));
        Node->FindPinChecked(FName("Out"))->MakeLinkTo(B);
    }
    Canvas->Store();
    Canvas->NotifyGraphChanged();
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
        Pin->bDefaultValueIsIgnored = Desc.bExec || Rule.Op==EFlowIOOp::Reroute;
        if (Rule.PinListener() && Desc.bExec)
        {
            if (Desc.bInput)
                Pin->PinToolTip=Desc.Name=="Start" ? TEXT("Subscribe and run the pass outputs in order") : TEXT("Unsubscribe from all events on this listener");
            else if (Rule.IsEventPin(Desc.Name))
            {
                FName Event=Rule.Port.Id;
                for (const auto& P:Rule.AdditionalEvents) if (Rule.EventPin(P.Id)==Desc.Name) Event=P.Id;
                Pin->PinFriendlyName=Event.IsNone()? INVTEXT("Choose event") : FText::FromName(Event);
                Pin->PinToolTip=TEXT("Exec on each ")+Event.ToString()+TEXT(" event");
            }
            else Pin->PinToolTip=TEXT("Continue immediately after Start, without waiting for an event");
        }
        if (!Desc.bExec && Desc.bInput)
        {
            auto V = Rule.Defaults.FindRef(Desc.Name);
            if ((Rule.Op==EFlowIOOp::Delay || Rule.Op==EFlowIOOp::Timer) && Desc.Name=="Seconds") V.FloatValue=Rule.Seconds;
            if (Rule.Op==EFlowIOOp::Counter && Desc.Name=="Threshold") V.IntValue=Rule.Threshold;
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
        if ((Rule.Op==EFlowIOOp::Delay || Rule.Op==EFlowIOOp::Timer) && Pin->PinName=="Seconds") Rule.Seconds=Value.FloatValue;
        else if (Rule.Op==EFlowIOOp::Counter && Pin->PinName=="Threshold") Rule.Threshold=Value.IntValue;
        else Rule.Defaults.Add(Pin->PinName, Value);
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
    if (IsBlock()) return FLinearColor(.07f,.38f,.42f);
    if (Rule.Op == EFlowEditorOp::Entry || Rule.Op == EFlowEditorOp::Return || Rule.Op == EFlowEditorOp::CallSubgraph) return FLinearColor(.32f,.11f,.49f);
    if (Rule.LocalRoot()) return FLinearColor(.57f,.075f,.26f);
    if (Rule.Op==EFlowEditorOp::CallEvent) return FLinearColor(.39f,.12f,.62f);
    if (Rule.Op==EFlowEditorOp::SetMissionState || Rule.Op==EFlowEditorOp::IsMissionState) return FLinearColor(.03f,.32f,.38f);
    if (Rule.IsEvent()) return FLinearColor(.65f,.055f,.095f);
    if (Rule.Op == EFlowEditorOp::CallInput) return FLinearColor(.025f,.38f,.23f);
    if (Rule.Op == EFlowEditorOp::Delay || Rule.Op == EFlowEditorOp::Timer || Rule.Op == EFlowEditorOp::WaitForOutput) return GetGraph() && Canvas()->PendingNodes.Contains(NodeGuid) ?
        FLinearColor(1.f,.83f,.05f) : FLinearColor(.62f,.26f,.035f);
    if (Rule.Op == EFlowEditorOp::Get || Rule.Op == EFlowEditorOp::Set) return FLinearColor(.30f,.12f,.58f);
    return FLinearColor(.045f,.22f,.53f);
}

FText UFlowIOEdNode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
    if (IsBlock()) return FText::FromString(BlockName);
    FString Title = Label(Rule.Op).ToString();
    if (Rule.Op==EFlowEditorOp::CustomEvent) Title+=TEXT("   /   ")+Rule.Port.Id.ToString();
    if (Rule.Op==EFlowEditorOp::IsMissionState || Rule.Op==EFlowEditorOp::SetMissionState)
        Title+=TEXT("   /   ")+Rule.Stage.ToString();
    if (Rule.Reference.IsValid())
    {
        const auto* N=Canvas()->Asset()->FindNode(Rule.Reference);
        Title+=TEXT("   /   ");
        if (!N) Title+=TEXT("[missing]");
        else if (N->Op==EFlowEditorOp::Listener) Title+=N->TargetName.ToString()+TEXT(".")+N->Port.Id.ToString();
        else Title+=N->Port.Id.ToString();
    }
    if (Rule.Op == EFlowEditorOp::CallInput && Rule.DeliveryMode != EFlowIODeliveryMode::Immediate)
        Title = FString::Printf(TEXT("%s  ·  %.3g s"),
            Rule.DeliveryMode == EFlowIODeliveryMode::WaitForTarget ? TEXT("Wait for Target") : TEXT("Remember State"), Rule.Lifetime);
    if (Rule.IsEvent() || Rule.Op == EFlowEditorOp::CallInput || Rule.Op == EFlowEditorOp::WaitForOutput)
        Title += FString::Printf(TEXT("\n%s  ·  %s"), *Rule.TargetName.ToString(), *Rule.Port.Id.ToString());
    if (Rule.Op==EFlowEditorOp::CallInput && Rule.Recipient!=EFlowIORecipient::Group)
        Title+=TEXT("\n")+Rule.RecipientLabel();
    if (Rule.Op == EFlowEditorOp::Delay || Rule.Op == EFlowEditorOp::Timer)
    {
        const auto* Duration=FindPin(FName("Seconds"),EGPD_Input);
        if (!Duration || Duration->LinkedTo.IsEmpty()) Title += FString::Printf(TEXT("  %.2g s"), Rule.Seconds);
    }
    if (Rule.Op == EFlowEditorOp::Compare)
    {
        const TCHAR* Signs[] = { TEXT("=="), TEXT("!="), TEXT(">"), TEXT(">="), TEXT("<"), TEXT("<=") };
        Title += FString::Printf(TEXT("  %s"), Signs[static_cast<uint8>(Rule.Comparison)]);
    }
    if (Rule.Op == EFlowEditorOp::Get || Rule.Op == EFlowEditorOp::Set)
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
    TMap<FGuid,int32> Order;
    if (Hidden.Num())
        for (int32 I=0;I<Model->Nodes.Num();++I) Order.Add(Model->Nodes[I].Id,I);
    Model->Nodes.Reset();
    Model->Links.Reset();
    Model->Comments.Reset();
    for (UEdGraphNode* Base : AllNodes())
    {
        if (auto* Comment = Cast<UFlowIOCommentNode>(Base))
        {
            Model->Comments.Add(Comment->Snapshot());
            continue;
        }
        auto* Node = CastChecked<UFlowIOEdNode>(Base);
        if (Node->IsBlock()) Node->UpdateBlockPosition();
        else
        {
            Node->Rule.Position = FIntPoint(Node->NodePosX, Node->NodePosY);
            Model->Nodes.Add(Node->Rule);
        }
        for (const auto* Out : Node->Pins)
        {
            if (Out->Direction != EGPD_Output) continue;
            for (const auto* In : Out->LinkedTo)
            {
                const auto A=UFlowIOEdNode::Endpoint(Out), B=UFlowIOEdNode::Endpoint(In);
                Model->Links.Add({A.Key,A.Value,B.Key,B.Value});
            }
        }
    }
    if (Order.Num()) Model->Nodes.StableSort([&](const auto& A,const auto& B)
    {
        return (Order.Contains(A.Id)?Order[A.Id]:MAX_int32)<(Order.Contains(B.Id)?Order[B.Id]:MAX_int32);
    });
    OnStored.ExecuteIfBound();
}

static void RestoreWires(UFlowIOEdGraph& Canvas)
{
    TMap<FGuid, UEdGraphNode*> Lookup;
    for (UEdGraphNode* Node : Canvas.AllNodes()) Lookup.Add(Node->NodeGuid, Node);
    TMap<FGuid,UFlowIOEdNode*> Blocks;
    for (const auto& B:Canvas.Asset()->Blocks)
        if (auto* Block=Cast<UFlowIOEdNode>(Lookup.FindRef(B.Id)))
            for (FGuid Id:B.Members) Blocks.Add(Id,Block);
    auto Project=[&](UEdGraphPin* Pin,UFlowIOEdNode* Block)
    {
        if (!Block) return Pin;
        const FName Key(*(Pin->GetOwningNode()->NodeGuid.ToString()+TEXT("_")+Pin->PinName.ToString()));
        if (auto* Existing=Block->FindPin(Key)) return Existing;
        auto* Proxy=Block->CreatePin(Pin->Direction,Pin->PinType,Key);
        Proxy->bDefaultValueIsIgnored=true;
        Proxy->PinFriendlyName=FText::FromName(Pin->PinName);
        Block->Boundary.Add(Key,{Pin->GetOwningNode()->NodeGuid,Pin->PinName});
        return Proxy;
    };
    for (const auto& Edge : Canvas.Asset()->Links)
    {
        auto* A = Lookup.FindRef(Edge.From);
        auto* B = Lookup.FindRef(Edge.To);
        if (!A || !B) continue;
        auto* Out = A->FindPin(Edge.Output, EGPD_Output);
        auto* In = B->FindPin(Edge.Input, EGPD_Input);
        if (!Out || !In) continue;
        // A signature edit can affect multiple remote branches. Keep mismatched event
        // wires visible until the designer fixes the type or disconnects the wire.
        if (Out->PinType.PinCategory!=In->PinType.PinCategory &&
            CastChecked<UFlowIOEdNode>(A)->Rule.Op!=EFlowIOOp::CustomEvent &&
            CastChecked<UFlowIOEdNode>(B)->Rule.Op!=EFlowIOOp::CallEvent) continue;
        auto* X=Blocks.FindRef(Edge.From);
        auto* Y=Blocks.FindRef(Edge.To);
        if (X!=Y) { Out=Project(Out,X); In=Project(In,Y); }
        Out->MakeLinkTo(In,false);
    }
    // Place execution pins above the data pins on collapsed blocks.
    for (UEdGraphNode* Base : Canvas.Nodes)
        if (auto* Block=Cast<UFlowIOEdNode>(Base); Block && Block->IsBlock())
            Block->Pins.StableSort([](const UEdGraphPin& A,const UEdGraphPin& B)
            {
                return A.PinType.PinCategory=="exec" && B.PinType.PinCategory!="exec";
            });
}

void UFlowIOEdGraph::Rebuild()
{
    TGuardValue<bool> Guard(bUpdating, true);
    Nodes.Reset();
    Hidden.Reset();
    for (const auto& Rule : Asset()->Nodes)
        AddRule(Rule, FVector2f(Rule.Position.X, Rule.Position.Y));
    for (const auto& B:Asset()->Blocks)
    {
        Nodes.RemoveAll([&](UEdGraphNode* N)
        {
            if (!B.Members.Contains(N->NodeGuid)) return false;
            Hidden.Add(N);
            return true;
        });
        auto* Proxy=NewObject<UFlowIOEdNode>(this,NAME_None,RF_Transactional|RF_Transient);
        Proxy->NodeGuid=B.Id;
        Proxy->Rule.Op=EFlowIOOp::OnGraphStart;
        Proxy->BlockName=FString::Printf(TEXT("%s    ·    %d nodes"),*B.Name,B.Members.Num());
        Proxy->SetPosition(FVector2f(B.Position));
        Nodes.Add(Proxy);
    }
    for (const auto& Comment : Asset()->Comments) AddComment(Comment);
    RestoreWires(*this);
    NotifyGraphChanged();
}

void UFlowIOEdGraph::RefreshPins()
{
    if (bUpdating || GIsTransacting) return;
    // Publish changed event signatures before allocating pins on their callers.
    Asset()->Modify();
    for (UEdGraphNode* Base:Nodes)
        if (auto* N=Cast<UFlowIOEdNode>(Base); N && N->Rule.Op==EFlowIOOp::CustomEvent)
            if (auto* Def=Asset()->Nodes.FindByPredicate([&](const auto& R){ return R.Id==N->NodeGuid; })) Def->Port=N->Rule.Port;
    {
        TGuardValue<bool> Guard(bUpdating, true);
        for (UEdGraphNode* Base : AllNodes())
        {
            auto* Node = Cast<UFlowIOEdNode>(Base);
            if (!Node) continue;
            Node->Modify();
            for (auto* Pin : Node->Pins) Pin->BreakAllPinLinks(false);
            while (!Node->Pins.IsEmpty()) Node->RemovePin(Node->Pins.Last());
            if (Node->IsBlock()) { Node->Boundary.Reset(); continue; }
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
