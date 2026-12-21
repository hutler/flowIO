#pragma once

#include "CoreMinimal.h"
#include "FlowIOTypes.h"
#include "FlowIOListener.generated.h"

class UFlowIOComponent;
class UFlowIOWorldSubsystem;

// One subscription, to either a single component or a named group in one world.
UCLASS(BlueprintType, Blueprintable)
class FLOWIO_API UFlowIOListener : public UObject
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintCallable, Category="FlowIO")
    bool Listen(UFlowIOComponent* Component, FName Output);

    UFUNCTION(BlueprintCallable, Category="FlowIO", meta=(WorldContext="WorldContextObject"))
    bool ListenByName(UObject* WorldContextObject, FName TargetName, FName Output);

    UFUNCTION(BlueprintCallable, Category="FlowIO")
    void StopListening();

    UPROPERTY(BlueprintAssignable, Category="FlowIO")
    FFlowIOOutput OnEvent;

    FFlowIONativeOutput EventReceived;
    virtual void BeginDestroy() override;

protected:
    UFUNCTION(BlueprintNativeEvent, Category="FlowIO")
    bool AcceptEvent(const FFlowIOEvent& Event) const;

private:
    TWeakObjectPtr<UFlowIOComponent> Source;
    TWeakObjectPtr<UFlowIOWorldSubsystem> Registry;
    FName Address;
    FName Port;
    FDelegateHandle Subscription;
    void HandleOutput(const FFlowIOEvent& Event);
};
