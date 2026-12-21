#pragma once
#include "FlowIOScene.h"
#include "FlowIOGraphActor.h"
#include "FlowIOComponent.h"

// A view of a connected pair, never a second editable representation of the asset.
struct FFlowIORoute
{
    TWeakObjectPtr<AFlowIOGraphActor> Runner;
    TWeakObjectPtr<UFlowIOGraph> Graph;
    FFlowIONode Source, Target;
    FGuid Delay;
    float Seconds = 0;
    bool bSimple = false;
    FName ScopeFor(const FFlowIONode& N) const { return N.bGlobal || !Runner.IsValid() ? NAME_None : Runner->GetScope(); }
    FString Description() const;
    enum class EChange { Add, Update, Copy, Delete };
    bool Apply(EChange Change, const FFlowIONode& From, const FFlowIONode& To, float Wait, FString& Error) const;
};

struct FFlowIORouteIndex : FFlowIOScene
{
    TArray<FFlowIORoute> Rows;
    TArray<TWeakObjectPtr<AFlowIOGraphActor>> Instances;
    TMap<FName,TArray<int32>> Incoming, Outgoing;
    void Build(UWorld* World);
    void Read(AFlowIOGraphActor* Runner);
    TArray<AActor*> Actors(FName Name, const FFlowIONode* Rule=nullptr,TOptional<FName> Scope={}) const;

    DECLARE_MULTICAST_DELEGATE_OneParam(FChanged,UFlowIOGraph*);
    static FChanged Changed;
    static void Open(UFlowIOGraph* Graph, FGuid Node);
};

struct FFlowIOGroupPlan
{
    enum class EMode { Copy, Rename, Independent };
    EMode Mode = EMode::Copy;
    TArray<TWeakObjectPtr<AActor>> Picked, Actors;
    TArray<TWeakObjectPtr<AFlowIOGraphActor>> Runners;
    TMap<FName,FName> Names;
    FString Value, Error, Summary, Fingerprint;
    void Preview(const FFlowIORouteIndex& Index,const TArray<TWeakObjectPtr<AActor>>& Selected,EMode Operation,FString Name);
    bool Apply(FString& Reason,TArray<AActor*>& Result) const;
};
