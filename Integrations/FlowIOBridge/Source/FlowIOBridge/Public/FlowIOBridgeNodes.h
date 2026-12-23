#pragma once

#include "CoreMinimal.h"
#include "Nodes/FlowNode.h"
#include "FlowIOTypes.h"
#include "FlowIOBridgeNodes.generated.h"

class UFlowIOListener;

// Server-side command to the matching FlowIO group. One dispatch per node per frame.
UCLASS(NotBlueprintable, meta=(DisplayName="Send FlowIO", Keywords="FlowIO Call Input"))
class FLOWIOBRIDGE_API UFlowNode_SendFlowIO : public UFlowNode
{
    GENERATED_BODY()
public:
    UFlowNode_SendFlowIO();

    UPROPERTY(EditAnywhere, Category="FlowIO")
    FName TargetName;
    UPROPERTY(EditAnywhere, Category="FlowIO")
    FName Input;
    UPROPERTY(EditAnywhere, Category="FlowIO")
    FName Scope;
    UPROPERTY(EditAnywhere, Category="FlowIO")
    FFlowIOPayload Data;

#if WITH_EDITOR
    virtual FText GetNodeTitle() const override;
#endif

protected:
    virtual void ExecuteInput(const FName& PinName) override;

private:
    uint64 LastFrame=MAX_uint64;
    bool bDispatching=false;
};

// Arm before calling Send to catch a synchronous response. Completes on the first event.
UCLASS(NotBlueprintable, meta=(DisplayName="Wait FlowIO", Keywords="FlowIO Listen Output"))
class FLOWIOBRIDGE_API UFlowNode_WaitFlowIO : public UFlowNode
{
    GENERATED_BODY()
public:
    UFlowNode_WaitFlowIO();

    UPROPERTY(EditAnywhere, Category="FlowIO")
    FName TargetName;
    UPROPERTY(EditAnywhere, Category="FlowIO")
    FName Output;
    UPROPERTY(EditAnywhere, Category="FlowIO")
    FName Scope;

#if WITH_EDITOR
    virtual FText GetNodeTitle() const override;
#endif

protected:
    virtual void ExecuteInput(const FName& PinName) override;
    virtual void Cleanup() override;

private:
    UPROPERTY(Transient)
    TObjectPtr<UFlowIOListener> Listener;
    uint64 LastFrame=MAX_uint64;
    void Receive(const FFlowIOEvent& Event);
};
