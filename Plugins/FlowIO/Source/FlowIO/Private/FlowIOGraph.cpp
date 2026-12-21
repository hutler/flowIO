#include "FlowIOGraph.h"

FName FFlowIONode::SequencePin(int32 Index)
{
    return FName(*FString::Printf(TEXT("Then %d"), Index + 1));
}

TArray<FFlowIOPin> FFlowIONode::Pins(const UFlowIOGraph& Asset) const
{
    TArray<FFlowIOPin> Result;
    auto Exec = [&](FName Name, bool Input = false) { Result.Add({Name, Input, true}); };
    auto Data = [&](FName Name, bool Input, EFlowIOType Type) { Result.Add({Name, Input, false, Type}); };
    using E = EFlowIOOp;
    if (!IsEvent() && Op != E::Entry && Op != E::Get && Op != E::And && Op != E::Compare) Exec("In", true);
    switch (Op)
    {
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
        for (const FName Key : Names) Data(Key, !IsEvent() && Op != E::Entry, Port.Fields[Key]);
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
        Exec("Reset",true); Exec("Reached"); break;
    case E::DoOnce:
        Exec("Reset",true); Exec("Out"); break;
    case E::Timer:
        Exec("Cancel",true); Exec("Out"); break;
    case E::Delay: Exec("Out"); break;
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

    TMap<FGuid, int32> Index;
    TArray<TArray<FFlowIOPin>> Pins;
    for (int32 I = 0; I < Nodes.Num(); ++I)
    {
        const auto& N = Nodes[I];
        if (!N.Id.IsValid() || Index.Contains(N.Id)) return Fail(N.Id, TEXT("Invalid or duplicate node ID"));
        Index.Add(N.Id, I);
        if (N.IsEvent()) Plan.Events.Add(I);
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
            if (N.Op == E::Listener && (!N.ListenerClass || N.ListenerClass->HasAnyClassFlags(CLASS_Abstract)))
                return Fail(N.Id, TEXT("Choose a concrete listener class"));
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
            Exec[*A].Add(*B);
        }
        else
        {
            if (Plan.Sources.Contains(To)) return Fail(L.To, TEXT("Only one source per data input"));
            Plan.Sources.Add(To, From);
            Data[*B].Add(*A);
        }
    }

    // Topological checks ignore positive waits only for execution, never for data.
    auto CheckOrder = [&](const TArray<TArray<int32>>& Edges, bool bData)
    {
        TArray<int32> Degree, Depth, Ready;
        Degree.Init(0, Nodes.Num());
        Depth.Init(0, Nodes.Num());
        auto IsWait = [&](int32 I) { return !bData && (Nodes[I].Op == E::Delay || Nodes[I].Op == E::Timer) && Nodes[I].Seconds > 0; };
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
    if (!CheckOrder(Data, true) || !CheckOrder(Exec, false)) return false;

    if (bCheckSettings && (Plan.Entry == INDEX_NONE) != (Plan.Return == INDEX_NONE))
        return Fail({}, TEXT("Entry and Return must be paired"));
    // Every reachable consumer must read only its own event, including via pure nodes.
    auto Roots = Plan.Events;
    if (Plan.Entry != INDEX_NONE) Roots.Add(Plan.Entry);
    for (int32 Root : Roots)
    {
        TSet<int32> Visited;
        TArray<int32> Pending{Root};
        while (!Pending.IsEmpty())
        {
            const int32 I = Pending.Pop();
            if (Visited.Contains(I)) continue;
            Visited.Add(I);
            if ((Nodes[I].IsEvent() || Nodes[I].Op == E::Entry) && I != Root) return Fail(Nodes[Root].Id, TEXT("Data belongs to another event"));
            Pending.Append(Exec[I]);
            for (int32 Producer : Data[I])
                if (Nodes[Producer].Op != E::CallSubgraph) Pending.Add(Producer);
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
            Pending.Append(Data[I]);
            if (I != Call) Pending.Append(Exec[I]);
            else if (auto* Timeout=Plan.Next.Find(FSocket(I,"Timeout"))) Pending.Add(Timeout->Key);
        }
    }
    Visiting.Remove(this);
    Checked.Add(this);
    return true;
}
