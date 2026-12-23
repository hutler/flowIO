#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "FlowIOTypes.h"
#include "FlowIOComponent.generated.h"

class UFlowIOWorldSubsystem;

UCLASS(ClassGroup=(FlowIO), BlueprintType, Blueprintable, meta=(BlueprintSpawnableComponent))
class FLOWIO_API UFlowIOComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UFUNCTION(BlueprintPure, Category="FlowIO")
    FName GetTargetName() const { return TargetName; }

    UFUNCTION(BlueprintCallable, Category="FlowIO")
    bool SetTargetName(FName NewName);

    UFUNCTION(BlueprintCallable, Category="FlowIO", meta=(AutoCreateRefTerm="Data"))
    bool EmitOutput(FName Output, const FFlowIOPayload& Data, AActor* InstigatorActor = nullptr);

    UFUNCTION(BlueprintCallable, Category="FlowIO", meta=(AutoCreateRefTerm="Data"))
    FFlowIODelivery CallInput(FName Target, FName Input, const FFlowIOPayload& Data, AActor* InstigatorActor = nullptr);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="FlowIO", meta=(TitleProperty="Id"))
    TArray<FFlowIOPort> Inputs;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="FlowIO", meta=(TitleProperty="Id"))
    TArray<FFlowIOPort> Outputs;

    UPROPERTY(BlueprintAssignable, Category="FlowIO")
    FFlowIOInput OnInput;

    UPROPERTY(BlueprintAssignable, Category="FlowIO")
    FFlowIOOutput OnOutput;

    FFlowIONativeInput InputReceived;

    // None selects the world. LevelInstance derives a stable namespace from the standalone room.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="FlowIO|Address", meta=(ExposeOnSpawn="true"))
    FName Scope;

    // Exact-match filters on Call Input narrow the named group.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO|Address")
    FGameplayTagContainer RecipientTags;

    // Unique within Scope. Required for persisted identity, independent of TargetName.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="FlowIO|Save", meta=(ExposeOnSpawn="true"))
    FName PersistentId;

    UFUNCTION(BlueprintPure, Category="FlowIO")
    FName GetScope() const;

    FFlowIONativeOutput OutputEmitted;

    const FFlowIOPort* FindOutput(FName Id) const;
    bool HasValidPorts() const;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    friend class UFlowIOWorldSubsystem;
    bool Receive(FName Input, const FFlowIOEvent& Event);
    FFlowIOEvent MakeEvent(FName Output, const FFlowIOPayload& Data, AActor* InstigatorActor) const;

    UPROPERTY(EditAnywhere, Category="FlowIO", meta=(AllowPrivateAccess="true"))
    FName TargetName;

    uint64 RegistrationSerial = 0;
    FName RegisteredScope;
    TWeakObjectPtr<UFlowIOWorldSubsystem> Registry;
};
