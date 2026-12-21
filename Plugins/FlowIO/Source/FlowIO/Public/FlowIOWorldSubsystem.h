#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FlowIOTypes.h"
#include "FlowIOWorldSubsystem.generated.h"

class UFlowIOComponent;

UCLASS()
class FLOWIO_API UFlowIOWorldSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
#if WITH_EDITOR
    DECLARE_MULTICAST_DELEGATE_FiveParams(FDelivered, AActor*, AActor*, FName, FName, FName);
    static FDelivered OnDelivered;
#endif
    using FGroup = TArray<TWeakObjectPtr<UFlowIOComponent>>;
    DECLARE_MULTICAST_DELEGATE_TwoParams(FRegistrationChanged, UFlowIOComponent*, bool);
    FRegistrationChanged RegistrationChanged;

    FGroup FindTargets(FName Target);
    FFlowIODelivery Dispatch(FName Target, FName Input, const FFlowIOEvent& Event, TArray<FString>* Details = nullptr);
    virtual void Deinitialize() override;

private:
    friend class UFlowIOComponent;
    friend class UFlowIOListener;
    using FChannelKey = TPair<FName, FName>;
    TMap<FChannelKey, TSharedPtr<FFlowIONativeOutput>> Channels;
    int32 DeliveryDepth = 0;
    void Publish(const FFlowIOEvent& Event);
    bool Register(UFlowIOComponent* Component);
    void Unregister(UFlowIOComponent* Component);
    TMap<FName, FGroup> Groups;
};
