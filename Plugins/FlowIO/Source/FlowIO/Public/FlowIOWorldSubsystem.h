#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FlowIOSaveGame.h"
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

    static FName ResolveScope(const AActor* Owner, FName Scope);
    FGroup FindTargets(FName Target, FName Scope = NAME_None);
    FFlowIODelivery Dispatch(FName Target, FName Input, const FFlowIOEvent& Event, TArray<FString>* Details = nullptr,
        FName Scope = NAME_None, EFlowIORecipient Recipient = EFlowIORecipient::Group, FGameplayTag RequiredTag = {});
    bool HasRecipient(FName Scope,FName Target,FName Input,const FFlowIOPayload& Data);
    bool Remember(FName Scope,FName Target,FName Input,const FFlowIOEvent& Event,float Lifetime);

    UFUNCTION(BlueprintCallable, Category="FlowIO")
    bool ForgetState(FName Scope,FName Target,FName Input);

    UFUNCTION(BlueprintCallable, Category="FlowIO|Save")
    UFlowIOSaveGame* CaptureSave();

    UFUNCTION(BlueprintCallable, Category="FlowIO|Save")
    bool RestoreSave(const UFlowIOSaveGame* Save);

    static FFlowIOIdentity Identify(const AActor* Actor);
    AActor* Resolve(const FFlowIOIdentity& Identity) const;
    virtual void Deinitialize() override;

private:
    friend class AFlowIOGraphActor;
    TMap<FFlowIOIdentity,FFlowIORootSave> Dormant;
    friend class UFlowIOComponent;
    friend class UFlowIOListener;
    using FAddress = TPair<FName,FName>;
    using FChannelKey = TPair<FAddress,FName>;
    TMap<FChannelKey, TSharedPtr<FFlowIONativeOutput>> Channels;
    struct FDesired
    {
        FFlowIOStoredState Snapshot;
        double Expires;
        uint64 Revision;
    };
    uint64 Revision = 0;
    TMap<FChannelKey,FDesired> Desired;
    void Replay(UFlowIOComponent* Component);
    void Expire();
    int32 DeliveryDepth = 0;
    void Publish(const FFlowIOEvent& Event);
    bool Register(UFlowIOComponent* Component);
    void Unregister(UFlowIOComponent* Component);
    TMap<FAddress, FGroup> Groups;
};
