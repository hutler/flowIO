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
    if (!IsEvent() && Op != E::Get && Op != E::And && Op != E::Compare) Exec("In", true);
    switch (Op)
    {
    case E::OnOutput:
    case E::Listener:
    case E::CallInput:
    {
        Exec("Out");
        TArray<FName> Names;
        Port.Fields.GetKeys(Names);
        Names.Sort(FNameLexicalLess());
        for (const FName Key : Names) Data(Key, !IsEvent(), Port.Fields[Key]);
        break;
    }
    case E::Sequence:
        for (int32 I = 0; I < FMath::Clamp(Branches, 2, 32); ++I) Exec(SequencePin(I));
        break;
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
        if (bCheckSettings)
        {
            if ((N.IsEvent() || N.Op == E::CallInput) && (N.TargetName.IsNone() || N.Port.Id.IsNone()))
                return Fail(N.Id, TEXT("Specify Target Name and Port ID"));
            if (N.Op == E::Listener && (!N.ListenerClass || N.ListenerClass->HasAnyClassFlags(CLASS_Abstract)))
                return Fail(N.Id, TEXT("Choose a concrete listener class"));
            if (N.Op == E::Delay && (!FMath::IsFinite(N.Seconds) || N.Seconds < 0))
                return Fail(N.Id, TEXT("Delay must be finite and non-negative"));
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
            Plan.Next.Add(From, *B);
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
        auto IsWait = [&](int32 I) { return !bData && Nodes[I].Op == E::Delay && Nodes[I].Seconds > 0; };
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

    // Every reachable consumer must read only its own event, including via pure nodes.
    for (int32 Root : Plan.Events)
    {
        TSet<int32> Visited;
        TArray<int32> Pending{Root};
        while (!Pending.IsEmpty())
        {
            const int32 I = Pending.Pop();
            if (Visited.Contains(I)) continue;
            Visited.Add(I);
            if (Nodes[I].IsEvent() && I != Root) return Fail(Nodes[Root].Id, TEXT("Data belongs to another event"));
            Pending.Append(Exec[I]);
            Pending.Append(Data[I]);
        }
    }
    return true;
}
