#include "FlowIORoutes.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "LevelUtils.h"
#include "Misc/PackageName.h"

namespace
{
    bool Endpoint(const FFlowIONode& N)
    {
        return N.IsEvent() || N.Op==EFlowIOOp::CallInput || N.Op==EFlowIOOp::WaitForOutput;
    }

    TArray<FName,TInlineAllocator<4>> Addresses(const FFlowIONode& N)
    {
        TArray<FName,TInlineAllocator<4>> Result;
        if (Endpoint(N)) Result.Add(N.TargetName);
        if (N.Op==EFlowIOOp::CallSubgraph)
            for (const auto& Pair:N.Roles) Result.AddUnique(Pair.Value);
        Result.Remove(NAME_None);
        return Result;
    }
}

void FFlowIOGroupPlan::Preview(const FFlowIORouteIndex& Index,const TArray<TWeakObjectPtr<AActor>>& Selected,
                              EMode Operation,FString Name)
{
    *this=FFlowIOGroupPlan();
    Mode=Operation;
    Value=Name.TrimStartAndEnd();
    Picked=Selected;
    for (auto& Weak:Picked)
    {
        if (!Weak.IsValid()) continue;
        auto* C=Weak->FindComponentByClass<UFlowIOComponent>();
        if (!C || C->GetTargetName().IsNone()) continue;
        Names.Add(C->GetTargetName(),C->GetTargetName());
        Actors.AddUnique(Weak);
    }
    if (!Names.Num()) { Error=TEXT("Select at least one named FlowIO actor.");return; }
    if (Mode==EMode::Rename && Names.Num()!=1) {Error=TEXT("Rename one group at a time.");return;}
    if (Mode!=EMode::Copy && (Value.IsEmpty() || Value.Len()>=NAME_SIZE || Value.Equals(TEXT("None"),ESearchCase::IgnoreCase)))
        {Error=TEXT("Specify a new name or prefix.");return;}

    // Close over the graph/endpoint network. Copying only one end would route
    // events back into the original room. Every addition is listed before apply.
    TSet<FName> Existing;
    for (auto& Pair:Index.Groups) Existing.Add(Pair.Key);
    for (auto Weak:Index.Instances)
        if (Weak.IsValid() && Weak->Graph)
            for (auto& N:Weak->Graph->Nodes) for (FName Id:Addresses(N)) Existing.Add(Id);
    bool Changed = Mode!=EMode::Copy;
    while (Changed)
    {
        Changed=false;
        for (auto Weak:Index.Instances)
        {
            if (!Weak.IsValid() || !Weak->Graph || Runners.Contains(Weak)) continue;
            if (!Weak->Graph->Nodes.ContainsByPredicate([this](const auto& N){
                for (FName Id:Addresses(N)) if (Names.Contains(Id)) return true;
                return false;
            })) continue;
            Runners.Add(Weak);
            if (Mode==EMode::Independent)
                for (auto& N:Weak->Graph->Nodes)
                    for (FName Id:Addresses(N)) if (!Names.Contains(Id))
                    {
                        Names.Add(Id,Id);
                        Changed=true;
                    }
        }
    }

    Names.KeySort(FNameLexicalLess());
    for (auto& Pair:Names)
    {
        if (Mode!=EMode::Copy)
        {
            FString NewName=Mode==EMode::Independent ? Value+Pair.Key.ToString() : Value;
            if (NewName.Len()>=NAME_SIZE) { Error=TEXT("Name too long.");return; }
            Pair.Value=FName(*NewName);
            if (Existing.Contains(Pair.Value)) Error=TEXT("Name already used on this map: ")+NewName;
            for (auto* A:Index.Actors(Pair.Key)) Actors.AddUnique(A);
        }
        TArray<FString> Members;
        for (auto Weak:Actors)
            if (Weak.IsValid() && Weak->FindComponentByClass<UFlowIOComponent>()->GetTargetName()==Pair.Key)
                Members.Add(Weak->GetActorLabel());
        Summary+=Pair.Key.ToString()+TEXT("   →   ")+Pair.Value.ToString()+TEXT("     /     ")+
            (Members.Num()?FString::Join(Members,TEXT(", ")):FString(TEXT("no loaded members")))+TEXT("\n");
    }
    for (auto Weak:Runners)
    {
        auto* G=Weak->Graph.Get();
        TArray<FString> Refs;
        for (const auto& N:G->Nodes)
            for (FName Id:Addresses(N)) if (Names.Contains(Id))
            {
                Refs.Add(Id.ToString()+TEXT(".")+(Endpoint(N)?N.Port.Id.ToString():GetNameSafe(N.Subgraph.Get())));
                Fingerprint+=N.Id.ToString();
            }
        Summary+=G->GetName()+TEXT("   →   local copy on ")+Weak->GetActorLabel()+TEXT("     /     ")+FString::Join(Refs,TEXT(", "))+TEXT("\n");
        Fingerprint+=Weak->GetPathName()+G->GetPathName();
    }
    TSet<FName> Scopes;
    for (auto Weak:Actors)
    {
        Fingerprint+=Weak->GetPathName();
        auto* Component=Weak->FindComponentByClass<UFlowIOComponent>();
        Scopes.Add(Component->GetScope());
        if (Mode!=EMode::Rename && !Component->PersistentId.IsNone())
            Error=TEXT("Copies need new persistent IDs. Duplicate the level instance instead.");
    }
    for (auto Weak:Runners) Scopes.Add(Weak->GetScope());
    if (Mode!=EMode::Copy && Scopes.Num()>1)
        Error=TEXT("Overlapping scopes. Edit the source level or use unique names.");

    Summary+=Mode==EMode::Copy ? TEXT("Copies join the existing groups. Original routes are unchanged.") :
        TEXT("Loaded actors only. Shared graph assets and unloaded maps stay unchanged. Save the level to keep local graphs.");
    Fingerprint+=Summary;
}

bool FFlowIOGroupPlan::Apply(FString& Reason,TArray<AActor*>& Result) const
{
    Result.Reset();
    UWorld* World=GEditor->GetEditorWorldContext().World();
    if (GEditor->PlayWorld || !World || !Error.IsEmpty())
        { Reason=Error.IsEmpty()?TEXT("Stop PIE first."):Error;return false; }
    FFlowIORouteIndex Index;
    Index.Build(World);
    FFlowIOGroupPlan Current;
    Current.Preview(Index,Picked,Mode,Value);
    if (!Current.Error.IsEmpty() || Current.Fingerprint!=Fingerprint)
        {Reason=TEXT("The level changed. Preview again.");return false;}
    auto Writable=[World](AActor* A)
    {
        return IsValid(A) && A->GetWorld()==World && !FLevelUtils::IsLevelLocked(A->GetLevel());
    };
    TArray<AActor*> Originals;
    for (auto Weak:Actors)
    {
        if (!Writable(Weak.Get())) {Reason=TEXT("Actor removed or level locked.");return false;}
        Originals.Add(Weak.Get());
    }
    for (auto Weak:Runners)
        if (!Writable(Weak.Get())) {Reason=TEXT("Graph actor removed or level locked.");return false;}
    auto* Subsystem=GEditor->GetEditorSubsystem<UEditorActorSubsystem>();
    if (!Subsystem || !Originals.Num()) {Reason=TEXT("No actors to edit.");return false;}
    FScopedTransaction Tx(INVTEXT("Edit FlowIO groups"));
    const bool Copy=Mode!=EMode::Rename;
    const FVector Offset(0,1200,0);
    TArray<AFlowIOGraphActor*> Destinations;
    TArray<AActor*> Created;
    auto Abort=[&]()
    {
        for (AActor* A:Created) if (IsValid(A)) World->EditorDestroyActor(A,true);
        Result.Reset();
        Tx.Cancel();
        Reason=TEXT("Could not duplicate all actors. No group edits applied.");
        return false;
    };
    if (Copy)
    {
        if (FLevelUtils::IsLevelLocked(World->GetCurrentLevel())) return Abort();
        Result=Subsystem->DuplicateActors(Originals,World,Offset);
        Created=Result;
        if (Result.Num()!=Originals.Num()) return Abort();
        for (AActor* A:Result)
        {
            auto* C=IsValid(A)?A->FindComponentByClass<UFlowIOComponent>():nullptr;
            if (!C || !Names.Contains(C->GetTargetName())) return Abort();
        }
    }
    else Result=Originals;
    for (auto Weak:Runners)
    {
        AFlowIOGraphActor* Dest=Weak.Get();
        if (Copy)
        {
            AActor* New=Subsystem->DuplicateActor(Dest,World,Offset);
            if (New) Created.Add(New);
            Dest=Cast<AFlowIOGraphActor>(New);
            if (!Dest) return Abort();
        }
        Destinations.Add(Dest);
    }
    if (Mode!=EMode::Copy)
    {
        for (auto* Actor:Result)
        {
            auto* C=Actor->FindComponentByClass<UFlowIOComponent>();
            Actor->Modify();
            C->Modify();
            C->SetTargetName(Names.FindChecked(C->GetTargetName()));
            Actor->MarkPackageDirty();
        }
        for (int32 I=0;I<Runners.Num();++I)
        {
            auto* Dest=Destinations[I];
            Dest->Modify();
            auto* Local=DuplicateObject<UFlowIOGraph>(Runners[I]->Graph.Get(),Dest,
                MakeUniqueObjectName(Dest,UFlowIOGraph::StaticClass(),TEXT("LocalFlow")));
            Local->ClearFlags(RF_Standalone | RF_Public | RF_Transient);
            Local->SetFlags(RF_Transactional);
            for (auto& N:Local->Nodes)
            {
                if (Endpoint(N)) if (auto* Mapped=Names.Find(N.TargetName)) N.TargetName=*Mapped;
                for (auto& Pair:N.Roles) if (auto* Mapped=Names.Find(Pair.Value)) Pair.Value=*Mapped;
            }
            Dest->Graph=Local;
            Dest->MarkPackageDirty();
        }
    }
    FFlowIORouteIndex::Changed.Broadcast(nullptr);
    GEditor->RedrawLevelEditingViewports();
    return true;
}
