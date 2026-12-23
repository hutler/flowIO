#include "FlowIORoutes.h"
#include "EngineUtils.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"

FFlowIORouteIndex::FChanged FFlowIORouteIndex::Changed;
using EOp = EFlowIOOp;

FString FFlowIORoute::Description() const
{
    if (!bSimple) return TEXT("Via graph");
    return Delay.IsValid() ? FString::Printf(TEXT("Delay  %g s"),Seconds) : FString(TEXT("Direct"));
}

void FFlowIORouteIndex::Open(UFlowIOGraph* Graph, FGuid Node)
{
    if (!IsValid(Graph) || !GEditor) return;
    GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Graph);
    OnFocus.Broadcast(Graph, Node);
}

void FFlowIORouteIndex::Build(UWorld* World)
{
    Index(World);
    Rows.Reset();
    Instances.Reset();
    Incoming.Reset();
    Outgoing.Reset();
    if (!World) return;
    for (TActorIterator<AFlowIOGraphActor> It(World); It; ++It)
        if (IsValid(It->Graph) && !It->IsActorBeingDestroyed()) Read(*It);
}

TArray<AActor*> FFlowIORouteIndex::Actors(FName Name, const FFlowIONode* Rule,TOptional<FName> Scope) const
{
    TArray<AActor*> Result;
    if (const auto* Group = Groups.Find(Name))
        for (auto& Weak : *Group)
            if (Weak.IsValid() && (!Scope || Weak->GetScope()==*Scope) && (!Rule || Matches(*Weak, *Rule))) Result.AddUnique(Weak->GetOwner());
    return Result;
}

void FFlowIORouteIndex::Read(AFlowIOGraphActor* Runner)
{
    auto* Asset = Runner->Graph.Get();
    Instances.Add(Runner);
    TMap<FGuid,const FFlowIONode*> Nodes;
    TMap<FGuid,TArray<FGuid>> Next;
    TMap<TPair<FGuid,FName>,FGuid> EventTargets;
    TMap<FGuid,int32> Degree;
    for (auto& N : Asset->Nodes) Nodes.Add(N.Id,&N);
    for (auto& Link : Asset->Links)
    {
        ++Degree.FindOrAdd(Link.From);
        ++Degree.FindOrAdd(Link.To);
        auto* N = Nodes.FindRef(Link.From);
        if (!N || !Nodes.Contains(Link.To)) continue;
        const auto Pins = N->Pins(*Asset);
        if (Pins.ContainsByPredicate([&](const auto& P){return !P.bInput && P.bExec && P.Name == Link.Output;}))
        {
            if (Nodes[Link.To]->PinListener() && Link.Input=="Stop") continue;
            if (N->PinListener() && N->IsEventPin(Link.Output))
                EventTargets.Add({Link.From,Link.Output},Link.To);
            else Next.FindOrAdd(Link.From).Add(Link.To);
        }
    }
    for (const auto& N:Asset->Nodes)
        if (N.Op==EOp::CallEvent && Nodes.Contains(N.Reference)) Next.FindOrAdd(N.Id).AddUnique(N.Reference);
    for (const auto& Event : Asset->Nodes)
    {
        if (!Event.IsEvent()) continue;
        auto VisitEvent=[&](const FFlowIOPort& Port)
        {
            // Visit each reachable command once per event, including graphs with cycles.
            TArray<FGuid> Pending;
            if (Event.PinListener())
            {
                const auto* Target=EventTargets.Find({Event.Id,Event.EventPin(Port.Id)});
                if (!Target) return;
                Pending.Add(*Target);
            }
            else Pending.Add(Event.Id);
            TSet<FGuid> Seen;
            for (int32 I=0; I<Pending.Num(); ++I)
            {
                FGuid Id = Pending[I];
                if (Seen.Contains(Id)) continue;
                Seen.Add(Id);
                if (auto* Edges = Next.Find(Id)) Pending.Append(*Edges);
                const auto* Command = Nodes.FindRef(Id);
                if (!Command || Command->Op != EOp::CallInput) continue;
                int32 Slot = Rows.AddDefaulted();
                auto& Row = Rows[Slot];
                Row.Runner = Runner;
                Row.Graph = Asset;
                Row.Source = Event;
                Row.Source.Port=Port;
                Row.Target = *Command;
                Incoming.FindOrAdd(Command->TargetName).Add(Slot);
                Outgoing.FindOrAdd(Event.TargetName).Add(Slot);
                if (Event.PinListener() || Command->Recipient!=EFlowIORecipient::Group || Command->DeliveryMode != EFlowIODeliveryMode::Immediate) continue;
                // Any extra wire, even a data edge, makes this a graph-only route.
                if (Degree.FindRef(Event.Id)!=1 || Degree.FindRef(Id)!=1 || !Next.Contains(Event.Id)) continue;
                const auto* Mid = Nodes.FindRef(Next[Event.Id][0]);
                if (Mid == Command) Row.bSimple = true;
                else if (Mid && Mid->Op == EOp::Delay && Degree.FindRef(Mid->Id)==2 &&
                    Next.Contains(Mid->Id) && Next[Mid->Id][0]==Id)
                {
                    Row.bSimple = true;
                    Row.Delay = Mid->Id;
                    Row.Seconds = Mid->Seconds;
                }
            }
        };
        VisitEvent(Event.Port);
        if (Event.PinListener()) for (const auto& P:Event.AdditionalEvents) VisitEvent(P);
    }
}

#include "ScopedTransaction.h"

bool FFlowIORoute::Apply(EChange Change, const FFlowIONode& From, const FFlowIONode& To, float Wait, FString& Error) const
{
    auto* Asset = Graph.Get();
    auto Fail=[&](FString Text){ Error=MoveTemp(Text); return false; };
    if (!Runner.IsValid() || !Asset || Runner->Graph!=Asset || GEditor->PlayWorld)
        return Fail(TEXT("Graph instance changed or PIE is running. Refresh the table."));
    if (!FMath::IsFinite(Wait) || Wait<0) return Fail(TEXT("Delay must be finite and non-negative."));
    const bool bNew = Change==EChange::Add || Change==EChange::Copy;
    if (Change!=EChange::Add)
    {
        FFlowIORouteIndex Live;
        Live.Read(Runner.Get());
        if (!Live.Rows.ContainsByPredicate([&](const auto& R){
            return R.bSimple && R.Source.Id==Source.Id && R.Target.Id==Target.Id && R.Delay==Delay &&
                FFlowIONode::StaticStruct()->CompareScriptStruct(&R.Source,&Source,0) &&
                FFlowIONode::StaticStruct()->CompareScriptStruct(&R.Target,&Target,0) && R.Seconds==Seconds;
        })) return Fail(TEXT("Route changed or uses shared nodes. Reopen the row."));
    }

    auto* Draft=NewObject<UFlowIOGraph>();
    Draft->FormatVersion=Asset->FormatVersion;
    Draft->Nodes=Asset->Nodes;
    Draft->Variables=Asset->Variables;
    Draft->Links=Asset->Links;
    const TSet<FGuid> Ids{Source.Id,Target.Id,Delay};
    if (!bNew)
    {
        Draft->Nodes.RemoveAll([&](auto& N){return Ids.Contains(N.Id);});
        Draft->Links.RemoveAll([&](auto& L){return Ids.Contains(L.From)||Ids.Contains(L.To);});
    }
    if (Change!=EChange::Delete)
    {
        if (!From.IsEvent() || To.Op!=EOp::CallInput) return Fail(TEXT("Choose an output and an input."));
        FFlowIONode A=From, B=To, D;
        if (bNew)
        {
            A.Id=FGuid::NewGuid();
            B.Id=FGuid::NewGuid();
            int32 Y=0;
            for (const auto& N:Draft->Nodes) Y=FMath::Max(Y,N.Position.Y+200+28*N.Port.Fields.Num());
            A.Position=FIntPoint(0,Y);
            B.Position=FIntPoint(Wait>0?640:380,Y);
        }
        else
        {
            A.Id=Source.Id;
            B.Id=Target.Id;
            A.Position=Source.Position;
            B.Position=Target.Position;
            if (Wait>0 && !Delay.IsValid() && B.Position.X-A.Position.X<600) B.Position.X=A.Position.X+640;
        }
        Draft->Nodes.Add(A);
        FGuid Tail=A.Id;
        if (Wait>0)
        {
            D.Op=EOp::Delay;
            D.Seconds=Wait;
            D.Position=(A.Position+B.Position)/2;
            if (!bNew && Delay.IsValid())
                for (auto& N:Asset->Nodes) if (N.Id==Delay){ D.Id=N.Id; D.Position=N.Position; }
            Draft->Nodes.Add(D);
            Draft->Links.Add({Tail,"Out",D.Id,"In"});
            Tail=D.Id;
        }
        Draft->Nodes.Add(B);
        Draft->Links.Add({Tail,"Out",B.Id,"In"});
    }
    FFlowIOPlan Plan;
    if (!Draft->Compile(Plan)) return Fail(Plan.Error);
    FScopedTransaction Transaction(INVTEXT("Edit FlowIO route"));
    Asset->SetFlags(RF_Transactional);
    Asset->Modify();
    Asset->Nodes=MoveTemp(Draft->Nodes);
    Asset->Links=MoveTemp(Draft->Links);
    FFlowIORouteIndex::Changed.Broadcast(Asset);
    return true;
}
