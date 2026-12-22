#pragma once

#include "CoreMinimal.h"
#include "FlowIOSaveGame.h"
#include "GameFramework/Actor.h"
#include "FlowIOGraphActor.generated.h"

struct FLOWIO_API FFlowIOTraceEntry
{
    uint64 Serial;
    double Time;
    FGuid Chain, Node, Previous;
    FName PreviousPin;
    FString Action, Description;
};

UCLASS()
class FLOWIO_API AFlowIOGraphActor : public AActor
{
    GENERATED_BODY()

public:
    AFlowIOGraphActor();

    // None selects the world. LevelInstance derives a stable namespace from the standalone room.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="FlowIO|Address", meta=(ExposeOnSpawn="true"))
    FName Scope;

    // Unique within Scope. Required for persisted identity, independent of TargetName.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="FlowIO|Save", meta=(ExposeOnSpawn="true"))
    FName PersistentId;

    UFUNCTION(BlueprintPure, Category="FlowIO")
    FName GetScope() const;


#if WITH_EDITOR
    DECLARE_MULTICAST_DELEGATE_OneParam(FMapCheck, AFlowIOGraphActor*);
    static FMapCheck OnMapCheck;
    DECLARE_MULTICAST_DELEGATE_ThreeParams(FBeforeNode, AFlowIOGraphActor*, FGuid, bool&);
    static FBeforeNode BeforeNode;
    FGuid GetPausedNode() const { return PausedNode; }
    void ResumeBreakpoint();
    virtual void CheckForErrors() override;
#endif

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO")
    TObjectPtr<UFlowIOGraph> Graph;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="FlowIO")
    bool bAutoStart = true;

    // Disable only for purely local effects. Graphs do not replicate their execution.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="FlowIO|Network", meta=(ExposeOnSpawn="true"))
    bool bAuthorityOnly = true;

    UFUNCTION(BlueprintPure, Category="FlowIO")
    bool IsRunning() const { return Active != nullptr; }

    UFUNCTION(BlueprintCallable, Category="FlowIO")
    bool Start();

    UFUNCTION(BlueprintCallable, Category="FlowIO")
    void Stop();

    UFUNCTION(BlueprintPure, Category="FlowIO")
    bool ReadVariable(FName Name, FFlowIOValue& Value) const;

    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="FlowIO")
    FString LastError;

    UPROPERTY(VisibleInstanceOnly,BlueprintReadOnly,Transient,Category="FlowIO|Mission")
    FName MissionState;

    void SetListenerEnabled(int32 Index,bool Enabled);

    void SetTracing(bool bEnabled);
    bool IsTracing() const { return bTracing; }
    const TArray<FFlowIOTraceEntry>& GetTrace() const { return Trace; }
    const TMap<uint64, FGuid>& GetWaiting() const { return Waiting; }

protected:
    virtual void PostInitializeComponents() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    friend class UFlowIOWorldSubsystem;
    int32 SaveFrame(FFlowIORootSave& Root) const;
    void RestoreFrame(const FFlowIORootSave& Root,int32 Index);
    using FResults = TMap<FGuid, FFlowIOPayload>;
    struct FStep
    {
        int32 Index;
        TSharedPtr<const FFlowIOEvent> Event;
        FGuid Previous;
        FName PreviousPin;
        FName Input = "In";
        TSharedPtr<const FResults> Results = nullptr;
    };

    UPROPERTY(Transient)
    TObjectPtr<UFlowIOGraph> Active;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UFlowIOListener>> Listeners;

    struct FBinding
    {
        int32 Node;
        TWeakObjectPtr<UFlowIOComponent> Source;
        TWeakObjectPtr<UFlowIOListener> Listener;
    };
    TArray<FBinding> Bindings;
    TSet<FGuid> DisabledListeners;
    FTimerHandle StartHandle;
    FName ActiveScope;
    FName AddressScope(const FFlowIONode& N) const { return N.bGlobal ? NAME_None : ActiveScope; }
    FFlowIOPlan Plan;
    TMap<FGuid, FFlowIOValue> Variables;
    TArray<FStep> Queue;
    TMap<uint64, FTimerHandle> Timers;
    TMap<uint64,FStep> PendingSteps;
    TMap<uint64,FFlowIOPayload> PendingTargets;
    void AwaitTarget(const FStep& Step, const FFlowIOPayload& Message, float Seconds);
    void RetryTargets();
    void Deliver(const FStep& Step,const FFlowIOPayload& Data);
    void ScheduleDelay(const FStep& Step,float Seconds);
    UPROPERTY(Transient)
    TMap<uint64,TObjectPtr<AFlowIOGraphActor>> ChildCalls;

    TFunction<void(const FFlowIOPayload&)> OnReturn;
    TMap<FName,FName> RoleBindings;
    void CallChild(const FStep& Step, FFlowIOPayload Arguments,const FFlowIORootSave* Root=nullptr,const FFlowIOPendingSave* Saved=nullptr);
    void CompleteChild(uint64 Key, FStep Step, const FFlowIOPayload* Result);
    void CancelChildren();

    struct FPendingOutput
    {
        FStep Step;
        TSet<TWeakObjectPtr<AActor>> Remaining;
        TSet<FFlowIOIdentity> Expected;
        TWeakObjectPtr<UFlowIOListener> Subscription;
    };
    TMap<uint64, FPendingOutput> PendingOutputs;
    void BeginWait(const FStep& Step,const FFlowIOPendingSave* Saved=nullptr);
    void FinishWait(uint64 Key, FName Exit);
    void SourceRemoved(AActor* Source);
    void Follow(const FStep& Step, FName Pin);
    TMap<FGuid, int32> State;
    TMap<FGuid, uint64> Restartable;
    uint64 NextTimer = 0;
    uint64 Generation = 0;
    bool bDraining = false;
    FGuid CurrentChain;
    bool bTracing = false;
    TArray<FFlowIOTraceEntry> Trace;
    TMap<uint64, FGuid> Waiting;
    uint64 TraceSerial = 0;
    void Record(const FStep& Step, const FString& Info);

    void RegistrationChanged(UFlowIOComponent* Component, bool bAdded);
    void Attach(int32 Index, UFlowIOComponent* Component);
    void OnEvent(const FFlowIOEvent& Event, int32 Index);
    void Run(FStep Step);
    void Drain();
#if WITH_EDITOR
    FGuid PausedNode;
    int32 PausedIndex = INDEX_NONE;
#endif
    void Execute(const FStep& Step);
};
