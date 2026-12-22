#include "FlowIOSaveGame.h"
#include "FlowIOComponent.h"
#include "FlowIOGraphActor.h"
#include "FlowIOWorldSubsystem.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"

FFlowIOIdentity UFlowIOWorldSubsystem::Identify(const AActor* Actor)
{
    if (IsValid(Actor))
        if (auto* C=Actor->FindComponentByClass<UFlowIOComponent>()) return {C->GetScope(),C->PersistentId};
    return {};
}

AActor* UFlowIOWorldSubsystem::Resolve(const FFlowIOIdentity& Identity) const
{
    if (Identity.Id.IsNone()) return nullptr;
    AActor* Result=nullptr;
    for (const auto& Group : Groups)
    {
        if (Group.Key.Key!=Identity.Scope) continue;
        for (auto Weak : Group.Value)
        {
            if (!Weak.IsValid() || Weak->PersistentId!=Identity.Id) continue;
            if (Result) return nullptr; // ambiguous
            Result=Weak->GetOwner();
        }
    }
    return Result;
}

int32 AFlowIOGraphActor::SaveFrame(FFlowIORootSave& Root) const
{
    const int32 Index=Root.Frames.AddDefaulted();
    FFlowIOFrameSave Frame; // Recursive children can reallocate Root.Frames.
    for (const auto& V : Active->Variables)
        if (V.bSaveGame) Frame.Variables.Add(V.Id,Variables.FindChecked(V.Id));
    Frame.MissionState=MissionState;
    for (int32 I:Plan.Events)
    {
        const auto& N=Active->Nodes[I];
        if (N.Op==EFlowIOOp::Listener) Frame.ListenerStates.Add(N.Id,!DisabledListeners.Contains(N.Id));
    }
    Frame.State=State;
    for (const auto& N : Active->Nodes)
        if (State.Contains(N.Id)) Frame.Kinds.Add(N.Id,N.Op);

    TArray<uint64> Keys;
    PendingSteps.GetKeys(Keys);
    Keys.Sort();
    for (uint64 Key : Keys)
    {
        const auto& Step=PendingSteps[Key];
        const auto& N=Active->Nodes[Step.Index];
        auto& P=Frame.Pending.AddDefaulted_GetRef();
        P.Node=N.Id;
        P.Op=N.Op;
        P.Seconds=FMath::Max(.0001f,GetWorldTimerManager().GetTimerRemaining(Timers.FindChecked(Key)));
        P.Chain=Step.Event->ChainId;
        P.SourceName=Step.Event->SourceName;
        P.SourceScope=Step.Event->SourceScope;
        P.Output=Step.Event->Output;
        P.Source=UFlowIOWorldSubsystem::Identify(Step.Event->Source.Get());
        P.Instigator=UFlowIOWorldSubsystem::Identify(Step.Event->Instigator.Get());
        P.Data=Step.Event->Data;
        if (Step.Results) P.Results=*Step.Results;
        if (auto* Data=PendingTargets.Find(Key)) P.Message=*Data;
        if (const auto* Wait=PendingOutputs.Find(Key))
        {
            P.Outstanding=Wait->Expected.Array();
            for (auto Weak : Wait->Remaining) P.Outstanding.Add(UFlowIOWorldSubsystem::Identify(Weak.Get()));
        }
        if (auto* Child=ChildCalls.FindRef(Key).Get(); IsValid(Child) && Child->Active) P.Child=Child->SaveFrame(Root);
    }
    Root.Frames[Index]=MoveTemp(Frame);
    return Index;
}

void AFlowIOGraphActor::RestoreFrame(const FFlowIORootSave& Root,int32 Index)
{
    const auto& Frame=Root.Frames[Index];
    auto* IO=GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
    auto Find=[this](FGuid Id){return Active->Nodes.IndexOfByPredicate([Id](const auto& N){return N.Id==Id;});};
    auto Skip=[this](FGuid Id)
    {
        LastError=TEXT("FlowIO restore skipped missing or incompatible entry ")+Id.ToString();
        UE_LOG(LogTemp,Display,TEXT("%s"),*LastError);
    };
    if (!Frame.MissionState.IsNone())
    {
        if (Active->MissionStates.Contains(Frame.MissionState)) MissionState=Frame.MissionState;
        else
        {
            LastError=TEXT("Missing saved mission state ")+Frame.MissionState.ToString();
            UE_LOG(LogTemp,Display,TEXT("%s"),*LastError);
        }
    }
    for (const auto& Pair : Frame.ListenerStates)
    {
        const int32 I=Find(Pair.Key);
        if (I!=INDEX_NONE && Active->Nodes[I].Op==EFlowIOOp::Listener) SetListenerEnabled(I,Pair.Value);
        else Skip(Pair.Key);
    }
    for (const auto& Pair : Frame.Variables)
    {
        const auto* V=Active->FindVariable(Pair.Key);
        if (!V || V->Initial.Type!=Pair.Value.Type) Skip(Pair.Key);
        else if (V->bSaveGame) Variables[Pair.Key]=Pair.Value;
    }
    for (const auto& Pair : Frame.State)
    {
        int32 I=Find(Pair.Key);
        if (I==INDEX_NONE || !Frame.Kinds.Contains(Pair.Key) || Active->Nodes[I].Op!=Frame.Kinds[Pair.Key]) Skip(Pair.Key);
        else State.Add(Pair.Key,Pair.Value);
    }
    for (const auto& P : Frame.Pending)
    {
        int32 I=Find(P.Node);
        if (I==INDEX_NONE || Active->Nodes[I].Op!=P.Op || !FMath::IsFinite(P.Seconds) || P.Seconds<=0)
        {
            Skip(P.Node);
            continue;
        }
        auto Event=MakeShared<FFlowIOEvent>();
        Event->ChainId=P.Chain;
        Event->SourceName=P.SourceName;
        Event->SourceScope=P.SourceScope;
        Event->Output=P.Output;
        Event->Source=IO->Resolve(P.Source);
        Event->Instigator=IO->Resolve(P.Instigator);
        Event->Data=P.Data;
        FStep Step{I,Event,{},NAME_None,"In",MakeShared<FResults>(P.Results)};
        const auto& N=Active->Nodes[I];
        switch (P.Op)
        {
        case EFlowIOOp::Delay:
        case EFlowIOOp::Timer:
            ScheduleDelay(Step,P.Seconds);
            break;
        case EFlowIOOp::WaitForOutput:
            if (P.Outstanding.IsEmpty() || P.Outstanding.ContainsByPredicate([](const auto& Id){return Id.Id.IsNone();}))
                Skip(P.Node);
            else BeginWait(Step,&P);
            break;
        case EFlowIOOp::CallSubgraph:
            if (P.Child>Index && Root.Frames.IsValidIndex(P.Child)) CallChild(Step,{},&Root,&P);
            else Skip(P.Node);
            break;
        case EFlowIOOp::CallInput:
            if (N.DeliveryMode==EFlowIODeliveryMode::WaitForTarget && N.Port.Accepts(P.Message))
                AwaitTarget(Step,P.Message,P.Seconds);
            else Skip(P.Node);
            break;
        default: Skip(P.Node); break;
        }
    }
    if (PendingTargets.Num()) GetWorldTimerManager().SetTimerForNextTick(this,&ThisClass::RetryTargets);
}

UFlowIOSaveGame* UFlowIOWorldSubsystem::CaptureSave()
{
    auto* Save=NewObject<UFlowIOSaveGame>();
    Save->Map=UGameplayStatics::GetCurrentLevelName(GetWorld(),true);
    Dormant.GenerateValueArray(Save->Graphs);
    TSet<FFlowIOIdentity> Seen;
    for (const auto& Root : Save->Graphs) Seen.Add(Root.Identity);
    for (TActorIterator<AFlowIOGraphActor> It(GetWorld()); It; ++It)
    {
        if (!It->Active || It->PersistentId.IsNone()) continue;
        const FFlowIOIdentity Identity{It->GetScope(),It->PersistentId};
        if (Seen.Contains(Identity)) return nullptr;
        Seen.Add(Identity);
        auto& Root=Save->Graphs.AddDefaulted_GetRef();
        Root.Identity=Identity;
        It->SaveFrame(Root);
    }
    Expire();
    for (const auto& Pair : Desired)
    {
        auto Snapshot=Pair.Value.Snapshot;
        Snapshot.Remaining=Pair.Value.Expires-GetWorld()->GetTimeSeconds();
        Save->States.Add(MoveTemp(Snapshot));
    }
    return Save;
}

bool UFlowIOWorldSubsystem::RestoreSave(const UFlowIOSaveGame* Save)
{
    if (!IsValid(Save) || Save->FormatVersion!=1 || Save->Map!=UGameplayStatics::GetCurrentLevelName(GetWorld(),true) ||
        Save->States.Num()>256 || DeliveryDepth) return false;
    TMap<FFlowIOIdentity,FFlowIORootSave> Pending;
    for (const auto& Root : Save->Graphs)
    {
        if (Root.Identity.Id.IsNone() || Pending.Contains(Root.Identity) || Root.Frames.IsEmpty()) return false;
        Pending.Add(Root.Identity,Root);
    }
    TMap<FFlowIOIdentity,AFlowIOGraphActor*> Live;
    for (TActorIterator<AFlowIOGraphActor> It(GetWorld()); It; ++It)
    {
        if (It->PersistentId.IsNone()) continue;
        const FFlowIOIdentity Id{It->GetScope(),It->PersistentId};
        if (!Pending.Contains(Id)) continue;
        FFlowIOPlan Plan;
        if ((It->bAuthorityOnly && GetWorld()->GetNetMode()==NM_Client) || Live.Contains(Id) || !It->Graph || !It->Graph->Compile(Plan) || It->bDraining) return false;
        Live.Add(Id,*It);
    }
    for (const auto& S : Save->States)
    {
        if (!FMath::IsFinite(S.Remaining) || S.Remaining<=0 || S.Remaining>86400 || S.Target.IsNone() ||
            S.Input.IsNone() || S.Data.Fields.Num()>32) return false;
        for (const auto& Field : S.Data.Fields) if (Field.Value.StringValue.Len()>1024) return false;
    }
    for (const auto& Pair : Live) Pair.Value->Stop();
    Dormant=MoveTemp(Pending);
    Desired.Reset();
    for (const auto& S : Save->States)
        Desired.Add(FChannelKey(FAddress(S.Scope,S.Target),S.Input),{S,GetWorld()->GetTimeSeconds()+S.Remaining,++Revision});
    for (const auto& Pair : Live) if (!Pair.Value->Start()) return false;
    for (const auto& Group : Groups)
        for (auto Weak : Group.Value) if (Weak.IsValid()) Replay(Weak.Get());
    return true;
}
