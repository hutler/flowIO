#include "FlowIOGraphActor.h"
#include "FlowIOComponent.h"
#include "FlowIOWorldSubsystem.h"
#include "Engine/World.h"
#include "TimerManager.h"

void AFlowIOGraphActor::BeginWait(const FStep& Step,const FFlowIOPendingSave* Saved)
{
    const auto& N = Active->Nodes[Step.Index];
    if (Step.Input == "Cancel")
    {
        TArray<uint64> Cancelled;
        for (const auto& Pair : PendingOutputs)
            if (Pair.Value.Step.Index == Step.Index) Cancelled.Add(Pair.Key);
        for (auto Key : Cancelled) FinishWait(Key, NAME_None);
        return;
    }

    FPendingOutput Wait;
    Wait.Step = Step;
    auto* Registry = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
    if (Saved)
    {
        for (auto Identity : Saved->Outstanding) Wait.Expected.Add(Identity);
    }
    else for (auto Weak : Registry->FindTargets(N.TargetName, AddressScope(N)))
    {
        if (!Weak.IsValid()) continue;
        auto* Actor = Weak->GetOwner();
        auto* Port = Weak->FindOutput(N.Port.Id);
        if (!IsValid(Actor) || !Port || (N.bOriginalSourceOnly && Actor != Step.Event->Source.Get())) continue;
        if (!N.Port.Fields.IsEmpty() && !N.Port.Fields.OrderIndependentCompareEqual(Port->Fields)) continue;
        Wait.Remaining.Add(Actor);
    }
    if (Wait.Remaining.IsEmpty() && Wait.Expected.IsEmpty())
    {
        if (bTracing) Record(Step, TEXT("Empty"));
        Follow(Step, "Empty");
        return;
    }

    const uint64 Key = ++NextTimer;
    auto* L = NewObject<UFlowIOListener>(this);
    L->EventReceived.AddWeakLambda(this, [this, Key](const FFlowIOEvent& Event)
    {
        auto* Pending = PendingOutputs.Find(Key);
        if (!Pending || !Event.Source.IsValid()) return;
        if (!Pending->Remaining.Remove(Event.Source) &&
            !Pending->Expected.Remove(UFlowIOWorldSubsystem::Identify(Event.Source.Get()))) return;
        if ((Pending->Remaining.IsEmpty() && Pending->Expected.IsEmpty()) || Active->Nodes[Pending->Step.Index].WaitMode == EFlowIOWait::Any)
            FinishWait(Key, "Completed");
    });
    if (!L->ListenInScope(this, AddressScope(N), N.TargetName, N.Port.Id))
    {
        Follow(Step, "Lost");
        return;
    }
    Wait.Subscription = L;
    Listeners.Add(L);
    if (bTracing)
    {
        Waiting.Add(Key, N.Id);
        Record(Step, FString::Printf(TEXT("Armed   /   %d sources"), Wait.Remaining.Num()));
    }
    PendingSteps.Add(Key,Step);
    PendingOutputs.Add(Key, MoveTemp(Wait));
    GetWorldTimerManager().SetTimer(Timers.Add(Key), FTimerDelegate::CreateWeakLambda(this, [this, Key]
    {
        FinishWait(Key, "Timeout");
    }), Saved ? Saved->Seconds : N.Seconds, false);
    // Armed can immediately issue a command whose handler replies synchronously.
    if (!Saved) Follow(Step, "Armed");
}

void AFlowIOGraphActor::FinishWait(uint64 Key, FName Exit)
{
    FPendingOutput Wait;
    if (!PendingOutputs.RemoveAndCopyValue(Key, Wait)) return;
    FTimerHandle Handle;
    if (Timers.RemoveAndCopyValue(Key, Handle)) GetWorldTimerManager().ClearTimer(Handle);
    PendingSteps.Remove(Key);
    Waiting.Remove(Key);
    if (auto* L = Wait.Subscription.Get())
    {
        L->StopListening();
        Listeners.RemoveSingleSwap(L);
    }
    if (bTracing) Record(Wait.Step, Exit.IsNone() ? TEXT("Cancelled") : Exit.ToString());
    if (!Exit.IsNone()) Follow(Wait.Step, Exit);
}

void AFlowIOGraphActor::SourceRemoved(AActor* Source)
{
    TArray<uint64> Lost;
    for (auto& Pair : PendingOutputs)
    {
        auto& Wait = Pair.Value;
        if ((Wait.Remaining.Remove(Source) || Wait.Expected.Remove(UFlowIOWorldSubsystem::Identify(Source))) &&
            ((Wait.Remaining.IsEmpty() && Wait.Expected.IsEmpty()) || Active->Nodes[Wait.Step.Index].WaitMode == EFlowIOWait::All))
            Lost.Add(Pair.Key);
    }
    // A continuation can stop this actor or start a new wait.
    for (uint64 Key : Lost) FinishWait(Key, "Lost");
}
