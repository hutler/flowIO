#include "FlowIOGraph.h"

FString FFlowIONode::RecipientLabel() const
{
    switch (Recipient)
    {
    case EFlowIORecipient::Tagged: return TEXT("Tag  ·  ") + RequiredTag.ToString();
    case EFlowIORecipient::Source: return TEXT("Event source");
    case EFlowIORecipient::Instigator: return TEXT("Event instigator");
    default: return {};
    }
}

FName FFlowIONode::SequencePin(int32 Index)
{
    return FName(*FString::Printf(TEXT("Then %d"), Index + 1));
}

FName FFlowIONode::PassPin(int32 Index)
{
    return FName(*FString::Printf(TEXT("Pass %d"),Index+1));
}

FName FFlowIONode::EventPin(FName Output) const
{
    // Preserve wires on the primary output when switching an existing listener to Start mode.
    return Output==Port.Id ? FName("Out") : FName(*(TEXT("Event ")+Output.ToString()));
}

FName FFlowIONode::FieldPin(FName Output,FName Field) const
{
    return Output==Port.Id ? Field : FName(*(Output.ToString()+TEXT(".")+Field.ToString()));
}

const FFlowIOPort* FFlowIONode::EventPort(FName Output) const
{
    if (Port.Id==Output) return &Port;
    return PinListener() ? AdditionalEvents.FindByPredicate([Output](const auto& P){return P.Id==Output;}) : nullptr;
}

bool FFlowIONode::IsEventPin(FName Pin) const
{
    return Pin=="Out" || (PinListener() && AdditionalEvents.ContainsByPredicate([&](const auto& P){return EventPin(P.Id)==Pin;}));
}

bool FFlowIONode::OwnsField(FName ExecPin,FName Field) const
{
    if (Field=="Source Name" || Field=="Event Name") return true;
    if (ExecPin=="Out") return Port.Fields.Contains(Field);
    for (const auto& P:AdditionalEvents)
        if (EventPin(P.Id)==ExecPin)
            for (const auto& Pair:P.Fields) if (FieldPin(P.Id,Pair.Key)==Field) return true;
    return false;
}

TArray<FFlowIOPin> FFlowIONode::Pins(const UFlowIOGraph& Asset) const
{
    TArray<FFlowIOPin> Result;
    auto Exec = [&](FName Name, bool Input = false) { Result.Add({Name, Input, true}); };
    auto Data = [&](FName Name, bool Input, EFlowIOType Type) { Result.Add({Name, Input, false, Type}); };
    using E = EFlowIOOp;
    if (PinListener())
    {
        Exec("Start",true);
        Exec("Stop",true);
        for (int32 I=0;I<FMath::Clamp(PassOutputs,0,32);++I) Exec(PassPin(I));
        auto AddEvent=[&](const FFlowIOPort& P)
        {
            Exec(EventPin(P.Id));
            TArray<FName> Names;
            P.Fields.GetKeys(Names);
            Names.Sort(FNameLexicalLess());
            for (FName Name:Names) Data(FieldPin(P.Id,Name),false,P.Fields[Name]);
        };
        AddEvent(Port);
        for (const auto& P:AdditionalEvents) AddEvent(P);
        Data("Source Name",false,EFlowIOType::Name);
        Data("Event Name",false,EFlowIOType::Name);
        return Result;
    }
    if (!IsEvent() && !LocalRoot() && Op != E::IsMissionState && !(Op==E::Reroute && !bExecWire) && Op != E::Entry && Op != E::Get && Op != E::And && Op != E::Compare) Exec("In", true);
    switch (Op)
    {
    case E::Reroute:
        if (bExecWire) Exec("Out");
        else { Data("In",true,WireType); Data("Out",false,WireType); }
        break;
    case E::IsMissionState: Data("Result",false,EFlowIOType::Bool); break;
    case E::OnStateChanged:
        Exec("Out"); Data("Previous",false,EFlowIOType::Name); Data("Current",false,EFlowIOType::Name);
        break;
    case E::OnGraphStart:
    case E::EnableListener:
    case E::DisableListener:
    case E::SetMissionState: Exec("Out"); break;
    case E::CallEvent:
        Exec("Out");
        if (const auto* Def=Asset.FindNode(Reference); Def && Def->Op==E::CustomEvent)
        {
            TArray<FName> Keys;
            Def->Port.Fields.GetKeys(Keys);
            Keys.Sort(FNameLexicalLess());
            for (auto Key:Keys) Data(Key,true,Def->Port.Fields[Key]);
        }
        break;
    case E::CallSubgraph:
        Exec("Out"); Exec("Timeout");
        if (Subgraph)
        {
            for (const auto& N : Subgraph->Nodes)
            {
                if (N.Op != E::Entry && N.Op != E::Return) continue;
                TArray<FName> Fields;
                N.Port.Fields.GetKeys(Fields);
                Fields.Sort(FNameLexicalLess());
                for (FName Key : Fields)
                    Data(Key, N.Op == E::Entry, N.Port.Fields[Key]);
            }
        }
        break;
    case E::CustomEvent:
    case E::Entry:
    case E::Return:
    case E::OnOutput:
    case E::Listener:
    case E::CallInput:
    {
        if (Op != E::Return) Exec("Out");
        if (Op == E::CallInput && DeliveryMode == EFlowIODeliveryMode::WaitForTarget) Exec("Timeout");
        TArray<FName> Names;
        Port.Fields.GetKeys(Names);
        Names.Sort(FNameLexicalLess());
        for (const FName Key : Names) Data(Key, !IsEvent() && !LocalRoot() && Op != E::Entry, Port.Fields[Key]);
        break;
    }
    case E::Sequence:
        for (int32 I = 0; I < FMath::Clamp(Branches, 2, 32); ++I) Exec(SequencePin(I));
        break;
    case E::WaitForOutput:
        Exec("Cancel",true); Exec("Armed"); Exec("Completed"); Exec("Empty"); Exec("Lost"); Exec("Timeout");
        break;
    case E::Gate:
        Exec("Open",true); Exec("Close",true); Exec("Toggle",true); Exec("Out"); break;
    case E::Counter:
        Exec("Reset",true); Exec("Reached"); Data("Threshold",true,EFlowIOType::Integer); break;
    case E::DoOnce:
        Exec("Reset",true); Exec("Out"); break;
    case E::Timer:
        Exec("Cancel",true); Exec("Out"); Data("Seconds",true,EFlowIOType::Float); break;
    case E::Delay: Exec("Out"); Data("Seconds",true,EFlowIOType::Float); break;
    case E::Branch:
        Exec("True"); Exec("False"); Data("Condition", true, EFlowIOType::Bool);
        break;
    case E::Get:
    case E::Set:
        if (Op == E::Set) Exec("Out");
        if (const auto* Var = Asset.FindVariable(Variable)) Data("Value", Op == E::Set, Var->Initial.Type);
        break;
    case E::Compare:
    case E::And:
    {
        const auto Type = Op == E::And ? EFlowIOType::Bool : bUseFloat ? EFlowIOType::Float : EFlowIOType::Integer;
        Data("A", true, Type);
        Data("B", true, Type);
        Data("Result", false, EFlowIOType::Bool);
        break;
    }
    }
    return Result;
}

const FFlowIOVariable* UFlowIOGraph::FindVariable(FGuid Id) const
{
    return Variables.FindByPredicate([Id](const auto& Var) { return Var.Id == Id; });
}

void UFlowIOGraph::PostLoad()
{
    Super::PostLoad();
    FFlowIOPlan Plan;
    if (!Compile(Plan))
    {
        UE_LOG(LogTemp, Display, TEXT("FlowIO %s [%s] %s"), *GetName(), *Plan.ErrorNode.ToString(), *Plan.Error);
    }
}

void UFlowIOGraph::PostDuplicate(EDuplicateMode::Type Mode)
{
    Super::PostDuplicate(Mode);
    if (Mode != EDuplicateMode::Normal) return;
    TMap<FGuid, FGuid> Remap;
    auto Replace = [&Remap](FGuid& Id)
    {
        FGuid NewId = FGuid::NewGuid();
        Remap.Add(Id, NewId);
        Id = NewId;
    };
#if WITH_EDITORONLY_DATA
    for (auto& Comment : Comments) Comment.Id = FGuid::NewGuid();
#endif
    for (auto& V : Variables) Replace(V.Id);
    for (auto& Node : Nodes)
    {
        Replace(Node.Id);
        if (auto* Key = Remap.Find(Node.Variable)) Node.Variable = *Key;
    }
    for (auto& Node : Nodes)
        if (auto* Key=Remap.Find(Node.Reference)) Node.Reference=*Key;
#if WITH_EDITORONLY_DATA
    for (auto& Block:Blocks)
    {
        Block.Id=FGuid::NewGuid();
        for (auto& Id:Block.Members) if (auto* Key=Remap.Find(Id)) Id=*Key;
    }
#endif
    for (auto& Edge : Links)
    {
        if (auto* Key = Remap.Find(Edge.From)) Edge.From = *Key;
        if (auto* Key = Remap.Find(Edge.To)) Edge.To = *Key;
    }
}

#if WITH_EDITOR
void UFlowIOGraph::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    TSet<FGuid> Seen;
    for (auto& Var : Variables)
    {
        if (!Var.Id.IsValid() || Seen.Contains(Var.Id)) Var.Id = FGuid::NewGuid();
        Seen.Add(Var.Id);
    }
    Super::PostEditChangeProperty(Event);
}
#endif

bool UFlowIOGraph::Compile(FFlowIOPlan& Plan, const FFlowIOLink* PreviewLink) const
{
    TSet<const UFlowIOGraph*> Visiting, Checked;
    return CompileInternal(Plan, PreviewLink, Visiting, Checked);
}

bool UFlowIOGraph::CompileInternal(FFlowIOPlan& Plan, const FFlowIOLink* PreviewLink,
                                   TSet<const UFlowIOGraph*>& Visiting, TSet<const UFlowIOGraph*>& Checked) const
{
    const bool bCheckSettings = !PreviewLink;
    using E = EFlowIOOp;
    using FSocket = FFlowIOPlan::FSocket;
    Plan = {};
    auto Fail = [&](FGuid Node, const TCHAR* Message)
    {
        Plan.ErrorNode = Node;
        Plan.Error = Message;
        return false;
    };
    if (Visiting.Contains(this)) return Fail({}, TEXT("Recursive subgraph dependency"));
    if (Visiting.Num() >= 32) return Fail({}, TEXT("Subgraph nesting exceeds 32 graphs"));
    Visiting.Add(this);
    if (FormatVersion != 1) return Fail({}, TEXT("Unsupported FlowIO format"));
    TSet<FName> Names;
    TSet<FGuid> VariableIds;
    for (const auto& Var : Variables)
    {
        if (bCheckSettings && (Var.Name.IsNone() || Names.Contains(Var.Name) || !Var.Id.IsValid() || VariableIds.Contains(Var.Id)))
            return Fail({}, TEXT("Variables need unique names and IDs"));
        Names.Add(Var.Name);
        VariableIds.Add(Var.Id);
    }

    TSet<FName> Stages,LocalNames;
    for (FName Stage : MissionStates)
    {
        if (bCheckSettings && (Stage.IsNone() || Stages.Contains(Stage))) return Fail({},TEXT("Mission states need unique names"));
        Stages.Add(Stage);
    }
    TMap<FGuid, int32> Index;
    TArray<TArray<FFlowIOPin>> Pins;
    for (int32 I = 0; I < Nodes.Num(); ++I)
    {
        const auto& N = Nodes[I];
        if (!N.Id.IsValid() || Index.Contains(N.Id)) return Fail(N.Id, TEXT("Invalid or duplicate node ID"));
        Index.Add(N.Id, I);
        if (N.IsEvent()) Plan.Events.Add(I);
        if (N.Op==E::OnGraphStart)
        {
            if (Plan.StartNode!=INDEX_NONE) return Fail(N.Id,TEXT("Only one On Graph Start is allowed"));
            Plan.StartNode=I;
        }
        if (N.Op==E::OnStateChanged) Plan.StateEvents.Add(I);
        if (bCheckSettings && N.Op==E::CustomEvent)
        {
            if (N.Port.Id.IsNone() || LocalNames.Contains(N.Port.Id))
                return Fail(N.Id,TEXT("Custom Event needs a unique name"));
            if (N.Port.Fields.Contains("In") || N.Port.Fields.Contains("Out"))
                return Fail(N.Id,TEXT("In and Out are reserved event pins"));
            LocalNames.Add(N.Port.Id);
        }
        if (bCheckSettings && (N.Op==E::SetMissionState || N.Op==E::IsMissionState) && !Stages.Contains(N.Stage))
            return Fail(N.Id,TEXT("Choose a stage listed in Mission States"));
        if (N.Op == E::Entry || N.Op == E::Return)
        {
            auto& Slot = N.Op == E::Entry ? Plan.Entry : Plan.Return;
            if (Slot != INDEX_NONE) return Fail(N.Id, TEXT("Use a single Entry and Return per subgraph"));
            Slot = I;
        }
        if (bCheckSettings && N.Op == E::CallSubgraph)
        {
            if (!N.Subgraph) return Fail(N.Id, TEXT("Choose a subgraph"));
            if (!FMath::IsFinite(N.CallTimeout) || N.CallTimeout <= 0) return Fail(N.Id, TEXT("Invalid subgraph timeout"));
            for (const auto& Pair : N.Roles)
                if (Pair.Key.IsNone() || Pair.Value.IsNone()) return Fail(N.Id, TEXT("Specify both role and target name"));
            if (!Checked.Contains(N.Subgraph.Get()))
            {
                FFlowIOPlan Child;
                if (!N.Subgraph->CompileInternal(Child, nullptr, Visiting, Checked))
                    return Fail(N.Id, *(N.Subgraph->GetName() + TEXT(" / ") + Child.Error));
                if (Child.Entry == INDEX_NONE || Child.Return == INDEX_NONE)
                    return Fail(N.Id, TEXT("Subgraph needs Entry and Return"));
            }
        }
        if (bCheckSettings)
        {
            if ((N.IsEvent() || N.Op == E::CallInput || N.Op == E::WaitForOutput) && (N.TargetName.IsNone() || N.Port.Id.IsNone()))
                return Fail(N.Id, TEXT("Specify Target Name and Port ID"));
            if (N.PinListener())
            {
                if (N.PassOutputs<0 || N.PassOutputs>32) return Fail(N.Id,TEXT("Pass Outputs must be between 0 and 32"));
                TSet<FName> Outputs{N.Port.Id};
                for (const auto& P:N.AdditionalEvents)
                {
                    if (P.Id.IsNone() || Outputs.Contains(P.Id)) return Fail(N.Id,TEXT("Each listener output needs a distinct event name"));
                    for (const auto& Pair:P.Fields) if (Pair.Key.IsNone()) return Fail(N.Id,TEXT("Event fields need names"));
                    Outputs.Add(P.Id);
                }
            }
            if (N.Op == E::Listener && (!N.ListenerClass || N.ListenerClass->HasAnyClassFlags(CLASS_Abstract)))
                return Fail(N.Id, TEXT("Choose a concrete listener class"));
            if (N.Op == E::CallInput && N.Recipient != EFlowIORecipient::Group)
            {
                if (N.DeliveryMode != EFlowIODeliveryMode::Immediate)
                    return Fail(N.Id,TEXT("Recipient filters require Immediate delivery"));
                if (N.Recipient == EFlowIORecipient::Tagged && !N.RequiredTag.IsValid())
                    return Fail(N.Id,TEXT("Select a Required Tag for this recipient filter"));
            }
            if (N.Op == E::CallInput && N.DeliveryMode != EFlowIODeliveryMode::Immediate)
            {
                if (!FMath::IsFinite(N.Lifetime) || N.Lifetime <= 0 || N.Lifetime > 86400)
                    return Fail(N.Id, TEXT("Delivery lifetime must be positive and at most one day"));
                if (N.DeliveryMode == EFlowIODeliveryMode::RememberState && !N.Port.bIdempotent)
                    return Fail(N.Id, TEXT("Remember State requires an idempotent input"));
            }
            if (N.Op == E::Delay && (!FMath::IsFinite(N.Seconds) || N.Seconds < 0))
                return Fail(N.Id, TEXT("Delay must be finite and non-negative"));
            if (N.Op == E::WaitForOutput && (!FMath::IsFinite(N.Seconds) || N.Seconds <= 0))
                return Fail(N.Id, TEXT("Wait For Output needs a positive timeout"));
            if (N.Op == E::Counter && N.Threshold < 1)
                return Fail(N.Id, TEXT("Counter threshold must be at least one"));
            if (N.Op == E::Timer && (!FMath::IsFinite(N.Seconds) || N.Seconds <= 0))
                return Fail(N.Id, TEXT("Timer needs a positive duration"));
            if (N.Op == E::Sequence && (N.Branches < 2 || N.Branches > 32))
                return Fail(N.Id, TEXT("Sequence requires 2 to 32 branches"));
            if ((N.Op == E::Get || N.Op == E::Set) && !VariableIds.Contains(N.Variable))
                return Fail(N.Id, TEXT("Missing variable. Recreate this node or undo deletion"));
        }
        auto& List = Pins.Add_GetRef(N.Pins(*this));
        TSet<FName> Used;
        for (const auto& P : List)
        {
            if (P.Name.IsNone() || Used.Contains(P.Name)) return Fail(N.Id, TEXT("Empty or reserved field name"));
            Used.Add(P.Name);
            const auto* Default = N.Defaults.Find(P.Name);
            if (bCheckSettings && P.bInput && !P.bExec && Default && Default->Type != P.Type)
                return Fail(N.Id, TEXT("Literal type mismatch"));
        }
    }

    TArray<TArray<int32>> Exec, Data;
    TArray<TArray<FSocket>> Reads;
    Reads.SetNum(Nodes.Num());
    struct FActivation { int32 Origin; FName Pin; int32 First; };
    TArray<FActivation> Activations;
    Exec.SetNum(Nodes.Num());
    Data.SetNum(Nodes.Num());
    for (int32 LinkIndex = 0; LinkIndex < Links.Num() + (PreviewLink ? 1 : 0); ++LinkIndex)
    {
        const auto& L = Links.IsValidIndex(LinkIndex) ? Links[LinkIndex] : *PreviewLink;
        const int32* A = Index.Find(L.From);
        const int32* B = Index.Find(L.To);
        if (!A || !B) return Fail(A ? L.From : L.To, TEXT("Link references a missing node"));
        const auto* Out = Pins[*A].FindByPredicate([&](const auto& P) { return !P.bInput && P.Name == L.Output; });
        const auto* In = Pins[*B].FindByPredicate([&](const auto& P) { return P.bInput && P.Name == L.Input; });
        if (!Out || !In || Out->bExec != In->bExec || Out->Type != In->Type)
            return Fail(L.To, TEXT("Missing pin or incompatible types"));
        FSocket From(*A, L.Output), To(*B, L.Input);
        if (Out->bExec)
        {
            if (Plan.Next.Contains(From)) return Fail(L.From, TEXT("Use Sequence to split execution"));
            Plan.Next.Add(From, To);
            // An armed listener has separate entry points. Start only runs the pass pins,
            // Stop is a sink, and each emitted event starts a new data context.
            if (Nodes[*B].PinListener() && L.Input=="Stop") continue;
            if (Nodes[*A].PinListener() && Nodes[*A].IsEventPin(L.Output))
                Activations.Add({*A,L.Output,*B});
            else Exec[*A].Add(*B);
        }
        else
        {
            if (Plan.Sources.Contains(To)) return Fail(L.To, TEXT("Only one source per data input"));
            Plan.Sources.Add(To, From);
            Data[*B].Add(*A);
            Reads[*B].Add(From);
        }
    }

    if (Plan.Entry!=INDEX_NONE && Plan.StartNode!=INDEX_NONE)
        return Fail(Nodes[Plan.StartNode].Id,TEXT("On Graph Start is for root graphs only"));
    auto Calls=Exec;
    for (int32 I=0;I<Nodes.Num();++I)
    {
        const auto& N=Nodes[I];
        if (N.Op!=E::CallEvent && N.Op!=E::EnableListener && N.Op!=E::DisableListener) continue;
        const int32* Ref=Index.Find(N.Reference);
        const bool Local=N.Op==E::CallEvent;
        if (!Ref || Nodes[*Ref].Op!=(Local?E::CustomEvent:E::Listener))
        {
            if (bCheckSettings) return Fail(N.Id,Local ? TEXT("Missing Custom Event") : TEXT("Missing Listener"));
            continue;
        }
        Plan.References.Add(I,*Ref);
        if (Local) Calls[I].Add(*Ref);
    }

    // Topological checks ignore positive waits only for execution, never for data.
    auto CheckOrder = [&](const TArray<TArray<int32>>& Edges, bool bData)
    {
        TArray<int32> Degree, Depth, Ready;
        Degree.Init(0, Nodes.Num());
        Depth.Init(0, Nodes.Num());
        auto IsWait = [&](int32 I) { return !bData && (Nodes[I].Op == E::Delay || Nodes[I].Op == E::Timer) && Nodes[I].Seconds > 0 && !Plan.Sources.Contains({I,"Seconds"}); };
        for (int32 I = 0; I < Nodes.Num(); ++I)
            if (!IsWait(I)) for (int32 J : Edges[I]) ++Degree[J];
        for (int32 I = 0; I < Nodes.Num(); ++I) if (!Degree[I]) Ready.Add(I);
        while (!Ready.IsEmpty())
        {
            int32 I = Ready.Pop();
            if (IsWait(I)) continue;
            for (int32 J : Edges[I])
            {
                Depth[J] = FMath::Max(Depth[J], Depth[I] + 1);
                if (bData && Depth[J] > 128) return Fail(Nodes[J].Id, TEXT("Data expression exceeds 128 nodes"));
                if (--Degree[J] == 0) Ready.Add(J);
            }
        }
        for (int32 I = 0; I < Nodes.Num(); ++I)
            if (Degree[I]) return Fail(Nodes[I].Id, bData ? TEXT("Cyclic data dependency") : TEXT("Execution loop needs a positive Delay"));
        return true;
    };
    if (!CheckOrder(Data, true) || !CheckOrder(Calls, false)) return false;

    if (bCheckSettings && (Plan.Entry == INDEX_NONE) != (Plan.Return == INDEX_NONE))
        return Fail({}, TEXT("Entry and Return must be paired"));
    // Every reachable consumer must read only its own event, including via pure nodes.
    for (int32 I=0;I<Nodes.Num();++I)
        if ((Nodes[I].IsEvent() && !Nodes[I].PinListener()) || Nodes[I].LocalRoot() || I==Plan.Entry)
            Activations.Add({I,"Out",I});
    TArray<int32> Roots;
    for (const auto& Activation:Activations)
    {
        const int32 Root=Activation.Origin;
        Roots.Add(Activation.First);
        TSet<int32> Visited;
        TArray<int32> Pending{Activation.First};
        while (!Pending.IsEmpty())
        {
            const int32 I = Pending.Pop();
            if (Visited.Contains(I)) continue;
            Visited.Add(I);
            Pending.Append(Exec[I]);
            for (const auto& Read:Reads[I])
            {
                const auto& Producer=Nodes[Read.Key];
                if (Producer.IsEvent() || Producer.LocalRoot() || Producer.Op==E::Entry)
                {
                    if (Read.Key!=Root || (Producer.PinListener() && !Producer.OwnsField(Activation.Pin,Read.Value)))
                        return Fail(Nodes[I].Id,TEXT("Data belongs to another event"));
                }
                else if (Producer.Op!=E::CallSubgraph) Pending.Add(Read.Key);
            }
        }
        if (Root == Plan.Entry && bCheckSettings && !Visited.Contains(Plan.Return))
            return Fail(Nodes[Root].Id, TEXT("Entry cannot reach Return"));
    }
    // A result is available only on paths that have crossed the call's success pin.
    for (int32 Call=0; Call<Nodes.Num(); ++Call)
    {
        if (Nodes[Call].Op != E::CallSubgraph) continue;
        TSet<int32> Seen;
        TArray<int32> Pending=Roots;
        while (Pending.Num())
        {
            int32 I=Pending.Pop();
            if (Seen.Contains(I)) continue;
            Seen.Add(I);
            if (Data[I].Contains(Call)) return Fail(Nodes[I].Id, TEXT("Result requires successful subgraph execution"));
            // A payload read cannot execute the listener's Start / Pass branch.
            for (int32 Source:Data[I])
                if (!Nodes[Source].IsEvent() && !Nodes[Source].LocalRoot() &&
                    Nodes[Source].Op!=E::Entry && Nodes[Source].Op!=E::CallSubgraph)
                    Pending.Add(Source);
            if (I != Call) Pending.Append(Exec[I]);
            else if (auto* Timeout=Plan.Next.Find(FSocket(I,"Timeout"))) Pending.Add(Timeout->Key);
        }
    }
    // Reroutes are visual only. Keep the original producer and consumer in the execution plan.
    auto Flatten=[&](auto& Table,FName Pin)
    {
        for (auto It=Table.CreateIterator();It;++It)
        {
            auto Target=It.Value();
            while (Nodes[Target.Key].Op==E::Reroute)
            {
                const auto* Next=Table.Find(FSocket(Target.Key,Pin));
                if (!Next) break;
                Target=*Next;
            }
            if (Nodes[Target.Key].Op==E::Reroute) It.RemoveCurrent();
            else It.Value()=Target;
        }
    };
    Flatten(Plan.Next,"Out");
    Flatten(Plan.Sources,"In");
    Visiting.Remove(this);
    Checked.Add(this);
    return true;
}
