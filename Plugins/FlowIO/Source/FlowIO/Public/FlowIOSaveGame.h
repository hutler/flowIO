#pragma once
#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "FlowIOGraph.h"
#include "FlowIOSaveGame.generated.h"

// A group name is a routing hint, never a persistent identity.
USTRUCT()
struct FFlowIOIdentity
{
    GENERATED_BODY()
    UPROPERTY() FName Scope;
    UPROPERTY() FName Id;
    bool operator==(const FFlowIOIdentity& B) const { return Scope==B.Scope && Id==B.Id; }
    friend uint32 GetTypeHash(const FFlowIOIdentity& Key) { return HashCombine(GetTypeHash(Key.Scope),GetTypeHash(Key.Id)); }
};

USTRUCT()
struct FFlowIOStoredState
{
    GENERATED_BODY()
    UPROPERTY() FName Scope;
    UPROPERTY() FName Target;
    UPROPERTY() FName Input;
    UPROPERTY() FFlowIOPayload Data;
    UPROPERTY() double Remaining=0;
};

USTRUCT()
struct FFlowIOPendingSave
{
    GENERATED_BODY()
    UPROPERTY() FGuid Node;
    UPROPERTY() EFlowIOOp Op=EFlowIOOp::Delay;
    UPROPERTY() float Seconds=0;
    UPROPERTY() FGuid Chain;
    UPROPERTY() FName SourceName;
    UPROPERTY() FName SourceScope;
    UPROPERTY() FName Output;
    UPROPERTY() FFlowIOIdentity Source;
    UPROPERTY() FFlowIOIdentity Instigator;
    UPROPERTY() FFlowIOPayload Data;
    UPROPERTY() FFlowIOPayload Message;
    UPROPERTY() TMap<FGuid,FFlowIOPayload> Results;
    UPROPERTY() TArray<FFlowIOIdentity> Outstanding;
    UPROPERTY() int32 Child=INDEX_NONE;
};

USTRUCT()
struct FFlowIOFrameSave
{
    GENERATED_BODY()
    UPROPERTY() FName MissionState;
    UPROPERTY() TMap<FGuid,bool> ListenerStates;
    UPROPERTY() TMap<FGuid,FFlowIOValue> Variables;
    UPROPERTY() TMap<FGuid,int32> State;
    UPROPERTY() TMap<FGuid,EFlowIOOp> Kinds;
    UPROPERTY() TArray<FFlowIOPendingSave> Pending;
};

USTRUCT()
struct FFlowIORootSave
{
    GENERATED_BODY()
    UPROPERTY() FFlowIOIdentity Identity;
    UPROPERTY() TArray<FFlowIOFrameSave> Frames;
};

UCLASS(BlueprintType)
class FLOWIO_API UFlowIOSaveGame : public USaveGame
{
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly,Category="FlowIO") int32 FormatVersion=1;
    UPROPERTY(BlueprintReadOnly,Category="FlowIO") FString Map;
    UPROPERTY() TArray<FFlowIORootSave> Graphs;
    UPROPERTY() TArray<FFlowIOStoredState> States;
};
