#include "FlowIOGraphActor.h"
#include "FlowIOWorldSubsystem.h"
#include "FlowIOComponent.h"
#include "Engine/World.h"
#include "TimerManager.h"

namespace
{
    bool AcceptsInput(const UFlowIOComponent* Component,FName Input,const FFlowIOPayload& Data,bool bRetained)
    {
        return Component && Component->Inputs.ContainsByPredicate([&](const FFlowIOPort& Port)
        {
            return Port.Id == Input && (!bRetained || Port.bIdempotent) && Port.Accepts(Data);
        });
    }
}

bool UFlowIOWorldSubsystem::HasRecipient(FName Scope,FName Target,FName Input,const FFlowIOPayload& Data)
{
    for (auto Weak : FindTargets(Target,Scope))
        if (AcceptsInput(Weak.Get(),Input,Data,false)) return true;
    return false;
}

void UFlowIOWorldSubsystem::Expire()
{
    const double Now = GetWorld()->GetTimeSeconds();
    for (auto It = Desired.CreateIterator(); It; ++It)
        if (It.Value().Expires <= Now) It.RemoveCurrent();
}

bool UFlowIOWorldSubsystem::ForgetState(FName Scope,FName Target,FName Input)
{
    return Desired.Remove(FChannelKey(FAddress(Scope,Target),Input)) != 0;
}

bool UFlowIOWorldSubsystem::Remember(FName Scope,FName Target,FName Input,const FFlowIOEvent& Event,float Lifetime)
{
    Expire();
    const FChannelKey Key(FAddress(Scope,Target),Input);
    if (Target.IsNone() || Input.IsNone() || !FMath::IsFinite(Lifetime) || Lifetime <= 0 || Lifetime > 86400 ||
        (Desired.Num() >= 256 && !Desired.Contains(Key)) || Event.Data.Fields.Num() > 32 || DeliveryDepth >= 32) return false;
    for (const auto& Pair : Event.Data.Fields)
        if (Pair.Value.StringValue.Len() > 1024) return false;
    const uint64 Stamp = ++Revision;
    Desired.Add(Key,{{Scope,Target,Input,Event.Data,Lifetime},GetWorld()->GetTimeSeconds()+Lifetime,Stamp});
    TGuardValue<int32> Guard(DeliveryDepth,DeliveryDepth+1);
    for (auto Weak : FindTargets(Target,Scope))
    {
        const auto* Current = Desired.Find(Key);
        if (!Current || Current->Revision != Stamp) break;
        if (AcceptsInput(Weak.Get(),Input,Event.Data,true) && Weak->Registry.Get()==this &&
            Weak->GetScope()==Scope && Weak->GetTargetName()==Target) Weak->Receive(Input,Event);
    }
    return true;
}

void UFlowIOWorldSubsystem::Replay(UFlowIOComponent* Component)
{
    Expire();
    // Allow recipients to bind their handlers during BeginPlay. A newer write wins.
    const FAddress Address(Component->GetScope(),Component->GetTargetName());
    for (const auto& Pair : Desired)
    {
        if (Pair.Key.Key != Address) continue;
        GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,
            [this,Weak=TWeakObjectPtr<UFlowIOComponent>(Component),Key=Pair.Key,Stamp=Pair.Value.Revision,Serial=Component->RegistrationSerial]
        {
            auto* Entry = Desired.Find(Key);
            if (!Entry || Entry->Revision != Stamp || Entry->Expires <= GetWorld()->GetTimeSeconds() ||
                !Weak.IsValid() || Weak->Registry.Get()!=this || Weak->RegistrationSerial != Serial ||
                !AcceptsInput(Weak.Get(),Key.Value,Entry->Snapshot.Data,true)) return;
            FFlowIOEvent Message;
            Message.ChainId = FGuid::NewGuid();
            Message.Data = Entry->Snapshot.Data;
            Weak->Receive(Key.Value,Message);
        }));
    }
}

void AFlowIOGraphActor::ScheduleDelay(const FStep& Step,float Seconds)
{
    if (!Plan.Next.Contains(FFlowIOPlan::FSocket(Step.Index,"Out"))) return;
    const auto& Node = Active->Nodes[Step.Index];
    const uint64 Key = ++NextTimer;
    PendingSteps.Add(Key,Step);
    if (Node.Op==EFlowIOOp::Timer) Restartable.Add(Node.Id,Key);
    if (bTracing) Waiting.Add(Key,Node.Id);
    GetWorldTimerManager().SetTimer(Timers.Add(Key),FTimerDelegate::CreateWeakLambda(this,[this,Key,Id=Node.Id]
    {
        if (Restartable.FindRef(Id)==Key) Restartable.Remove(Id);
        Waiting.Remove(Key);
        Timers.Remove(Key);
        FStep Resume;
        if (PendingSteps.RemoveAndCopyValue(Key,Resume) && Active) Follow(Resume,"Out");
    }),Seconds,false);
}

void AFlowIOGraphActor::AwaitTarget(const FStep& Step,const FFlowIOPayload& Message,float Seconds)
{
    const uint64 Key = ++NextTimer;
    PendingSteps.Add(Key,Step);
    PendingTargets.Add(Key,Message);
    if (bTracing)
    {
        Waiting.Add(Key,Active->Nodes[Step.Index].Id);
        Record(Step,TEXT("Waiting for target"));
    }
    GetWorldTimerManager().SetTimer(Timers.Add(Key),FTimerDelegate::CreateWeakLambda(this,[this,Key]
    {
        Waiting.Remove(Key);
        Timers.Remove(Key);
        PendingTargets.Remove(Key);
        FStep Resume;
        if (PendingSteps.RemoveAndCopyValue(Key,Resume) && Active) Follow(Resume,"Timeout");
    }),Seconds,false);
}

void AFlowIOGraphActor::RetryTargets()
{
    TArray<uint64> Keys;
    PendingTargets.GetKeys(Keys);
    Keys.Sort();
    auto* Registry = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
    for (uint64 Key : Keys)
    {
        const FStep* Pending = PendingSteps.Find(Key);
        if (!Pending || !Active) continue;
        const auto& Node = Active->Nodes[Pending->Index];
        if (!Registry->HasRecipient(AddressScope(Node),Node.TargetName,Node.Port.Id,PendingTargets[Key])) continue;
        FStep Resume = *Pending;
        FFlowIOPayload Data = MoveTemp(PendingTargets[Key]);
        PendingTargets.Remove(Key);
        PendingSteps.Remove(Key);
        Waiting.Remove(Key);
        GetWorldTimerManager().ClearTimer(Timers[Key]);
        Timers.Remove(Key);
        Deliver(Resume,Data);
    }
}
