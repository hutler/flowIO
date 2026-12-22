#pragma once

#include "CoreMinimal.h"
#include "FlowIOComponent.h"
#include "FlowIOGraphActor.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/GameModeBase.h"
#include "FactoryDemo.generated.h"

UCLASS()
class UInteractiveObjectListener : public UFlowIOListener
{
    GENERATED_BODY()
    virtual bool AcceptEvent_Implementation(const FFlowIOEvent& Event) const override;
};

UCLASS()
class USquadListener : public UFlowIOListener
{
    GENERATED_BODY()
    virtual bool AcceptEvent_Implementation(const FFlowIOEvent& Event) const override;
};

UCLASS()
class AFactoryDevice : public AActor
{
    GENERATED_BODY()
public:
    AFactoryDevice();
    UPROPERTY(VisibleAnywhere) TObjectPtr<UFlowIOComponent> IO;
};

UCLASS()
class AFactoryButton : public AFactoryDevice
{
    GENERATED_BODY()
public:
    AFactoryButton();
    UFUNCTION(BlueprintCallable) void Press(AActor* Initiator);
};

UCLASS()
class AFactoryDoor : public AFactoryDevice
{
    GENERATED_BODY()
public:
    AFactoryDoor();
    virtual void BeginPlay() override;
    void Close();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
    UPROPERTY(Replicated) int32 Opens = 0;
    UPROPERTY(ReplicatedUsing=OnRep_Open) bool bOpen = false;
    UFUNCTION() void OnRep_Open();
private:
    FVector ClosedPosition;
    void Receive(FName Port, const FFlowIOEvent& Event);
};

UCLASS()
class AFactorySquad : public AFactoryDevice
{
    GENERATED_BODY()
public:
    AFactorySquad();
    virtual void BeginPlay() override;
    DECLARE_MULTICAST_DELEGATE_TwoParams(FCountChanged, int32, int32);
    FCountChanged OnMemberCountChanged;
    UFUNCTION(BlueprintCallable) void SetCount(int32 Value);
    int32 Count = 4;
private:
    void Publish(int32 Before, int32 After);
};

UCLASS()
class AFactoryBackup : public AFactoryDevice
{
    GENERATED_BODY()
public:
    AFactoryBackup();
    virtual void BeginPlay() override;
    int32 Calls = 0;
    TArray<FFlowIOEvent> Interactions;
private:
    void Receive(FName Port, const FFlowIOEvent& Event);
};

UCLASS()
class AFactoryDirector : public AActor
{
    GENERATED_BODY()
public:
    AFactoryDirector();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY(EditInstanceOnly) TObjectPtr<UFlowIOGraph> Guarded;
    UPROPERTY(EditInstanceOnly) TObjectPtr<UFlowIOGraph> Repeatable;
    UPROPERTY(EditInstanceOnly) TObjectPtr<AFlowIOGraphActor> SquadRunner;
    UPROPERTY(EditInstanceOnly) TObjectPtr<AFactoryButton> Button;
    UPROPERTY(EditInstanceOnly) TObjectPtr<AFactorySquad> Squad;
    UPROPERTY(EditInstanceOnly) TObjectPtr<AFactoryBackup> Backup;
    UPROPERTY(EditInstanceOnly) TArray<TObjectPtr<AFactoryDoor>> Doors;
    bool bExercisePIE = false;
    int32 Phase = 0;
    bool bPassed = true;
private:
    float Elapsed = 0;
    void AddDoor();
    void ToggleGuard();
    void Exercise();
    void CheckNetwork();
    bool bNetReady=false;
    bool bNetChecked=false;
    TMap<FGuid,TWeakObjectPtr<AActor>> ExpectedInitiators;
};

UCLASS()
class AFactoryHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class AFactoryController : public APlayerController
{
    GENERATED_BODY()
public:
    UFUNCTION(Server,Reliable)
    void ServerPressButton();
private:
    double NextPress=0;
};

UCLASS()
class AFactoryMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    AFactoryMode();
};
