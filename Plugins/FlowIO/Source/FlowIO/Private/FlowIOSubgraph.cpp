#include "FlowIOGraphActor.h"
#include "Engine/World.h"
#include "TimerManager.h"

void AFlowIOGraphActor::CallChild(const FStep& Step, FFlowIOPayload Arguments,
    const FFlowIORootSave* Root,const FFlowIOPendingSave* Saved)
{
    // Each activation owns its variables, queue, role mapping, listeners and timers.
    const auto Node = Active->Nodes[Step.Index];
    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const uint64 Before = Generation;
    auto* Child = GetWorld()->SpawnActor<AFlowIOGraphActor>(Params);
    if (Generation != Before)
    {
        if (Child) Child->Destroy();
        return;
    }
    if (!IsValid(Child))
    {
        LastError = TEXT("Could not start subgraph");
        Follow(Step, "Timeout");
        return;
    }
    Child->bAuthorityOnly = bAuthorityOnly;
    Child->Scope = ActiveScope;
    Child->Graph = Node.Subgraph;
    Child->RoleBindings = Node.Roles;
    if (!Child->Start() || Child->Plan.Entry == INDEX_NONE)
    {
        LastError = TEXT("Invalid subgraph at execution");
        Child->Destroy();
        Follow(Step, "Timeout");
        return;
    }
    const uint64 Key = ++NextTimer;
    ChildCalls.Add(Key, Child);
    PendingSteps.Add(Key,Step);
    if (bTracing)
    {
        Waiting.Add(Key, Node.Id);
        Record(Step, Node.Subgraph->GetName());
    }
    auto Parent = TWeakObjectPtr<AFlowIOGraphActor>(this);
    Child->OnReturn = [Parent, Key, Step](const FFlowIOPayload& Result)
    {
        if (Parent.IsValid()) Parent->CompleteChild(Key, Step, &Result);
    };
    GetWorldTimerManager().SetTimer(Timers.Add(Key), FTimerDelegate::CreateWeakLambda(this, [this, Key, Step]
    {
        CompleteChild(Key, Step, nullptr);
    }), Saved ? Saved->Seconds : Node.CallTimeout, false);
    if (Saved)
    {
        Child->RestoreFrame(*Root,Saved->Child);
        if (!Child->LastError.IsEmpty()) LastError=Child->LastError;
        return;
    }
    auto Event = MakeShared<FFlowIOEvent>(*Step.Event);
    Event->Data = MoveTemp(Arguments);
    Child->Run({Child->Plan.Entry, Event, FGuid(), NAME_None});
}

void AFlowIOGraphActor::CompleteChild(uint64 Key, FStep Step, const FFlowIOPayload* Result)
{
    TObjectPtr<AFlowIOGraphActor> Child;
    if (!ChildCalls.RemoveAndCopyValue(Key, Child)) return;
    FTimerHandle Handle;
    if (Timers.RemoveAndCopyValue(Key, Handle)) GetWorldTimerManager().ClearTimer(Handle);
    PendingSteps.Remove(Key);
    Waiting.Remove(Key);
    const uint64 Before = Generation;
    if (IsValid(Child))
    {
        Child->Stop();
        Child->Destroy();
    }
    if (Generation != Before || !Active) return;
    const FGuid Call = Active->Nodes[Step.Index].Id;
    if (Result)
    {
        auto Values = Step.Results ? MakeShared<FResults>(*Step.Results) : MakeShared<FResults>();
        Values->Add(Call, *Result);
        Step.Results = Values;
    }
    if (bTracing) Record(Step, Result ? TEXT("Returned") : TEXT("Timeout"));
    Follow(Step, Result ? "Out" : "Timeout");
}

void AFlowIOGraphActor::CancelChildren()
{
    auto Pending = MoveTemp(ChildCalls);
    for (auto& Pair : Pending)
    {
        auto* Child = Pair.Value.Get();
        if (!IsValid(Child)) continue;
        Child->Stop();
        Child->Destroy();
    }
}
