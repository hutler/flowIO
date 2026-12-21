#pragma once
#include "CoreMinimal.h"
#include "FlowIOGraph.h"

class UFlowIOComponent;
class AFlowIOGraphActor;

struct FFlowIOIssue
{
    FGuid Node;
    FString Message;
    bool bError;
};

struct FFlowIOScene
{
    using FGroup = TArray<TWeakObjectPtr<UFlowIOComponent>>;
    TMap<FName,FGroup> Groups;

    void Index(UWorld* World);
    static TArray<FFlowIONode> Endpoints(const AActor& Actor);
    static bool Matches(const UFlowIOComponent& Component, const FFlowIONode& Node);
    TArray<FFlowIOIssue> Check(const UFlowIOGraph* Graph) const;
    static void CheckMap(AFlowIOGraphActor* Owner);

    DECLARE_MULTICAST_DELEGATE_TwoParams(FFocus, UFlowIOGraph*, FGuid);
    static FFocus OnFocus;
};
