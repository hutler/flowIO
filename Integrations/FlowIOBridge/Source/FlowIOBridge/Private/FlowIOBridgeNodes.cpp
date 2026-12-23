#include "FlowIOBridgeNodes.h"
#include "FlowIOListener.h"
#include "FlowTags.h"
#include "FlowIOWorldSubsystem.h"
#include "Engine/World.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, FlowIOBridge)

UFlowNode_SendFlowIO::UFlowNode_SendFlowIO()
{
#if WITH_EDITOR
    Category=TEXT("FlowIO");
#endif
    OutputPins={FFlowPin(TEXT("Sent")),FFlowPin(TEXT("Failed"))};
}

UFlowNode_WaitFlowIO::UFlowNode_WaitFlowIO()
{
#if WITH_EDITOR
    Category=TEXT("FlowIO");
    NodeDisplayStyle=FlowNodeStyle::Latent;
#endif
    InputPins={FFlowPin(TEXT("Start")),FFlowPin(TEXT("Cancel"))};
    OutputPins={FFlowPin(TEXT("Armed")),FFlowPin(TEXT("Received")),FFlowPin(TEXT("Failed"))};
}

#if WITH_EDITOR
FText UFlowNode_SendFlowIO::GetNodeTitle() const
{
    if (TargetName.IsNone()) return Super::GetNodeTitle();
    return FText::Format(INVTEXT("Send FlowIO\n{0}.{1}"),FText::FromName(TargetName),FText::FromName(Input));
}
FText UFlowNode_WaitFlowIO::GetNodeTitle() const
{
    if (TargetName.IsNone()) return Super::GetNodeTitle();
    return FText::Format(INVTEXT("Wait FlowIO\n{0}.{1}"),FText::FromName(TargetName),FText::FromName(Output));
}
#endif

void UFlowNode_SendFlowIO::ExecuteInput(const FName&)
{
    // A synchronous acknowledgement or a deferred Flow transition can re-enter this node.
    if (bDispatching) return;
    if (LastFrame==GFrameCounter) { Finish(); return; }
    LastFrame=GFrameCounter;
    auto* W=GetWorld();
    auto* IO=W ? W->GetSubsystem<UFlowIOWorldSubsystem>() : nullptr;
    AActor* Owner=TryGetRootFlowActorOwner();
    const FName Resolved=UFlowIOWorldSubsystem::ResolveScope(Owner,Scope);
    if (!IO || W->GetNetMode()==NM_Client || TargetName.IsNone() || Input.IsNone() || Resolved=="LevelInstance")
    {
        TriggerOutput(FName("Failed"),true);
        return;
    }
    FFlowIOEvent Event;
    Event.ChainId=FGuid::NewGuid();
    Event.Source=Owner;
    Event.Instigator=Owner;
    Event.SourceScope=Resolved;
    Event.Data=Data;
    bDispatching=true;
    const auto Result=IO->Dispatch(TargetName,Input,Event,nullptr,Event.SourceScope);
    bDispatching=false;
    if (!HasFinished()) TriggerOutput(Result.Delivered>0 ? FName("Sent") : FName("Failed"),true);
}

void UFlowNode_WaitFlowIO::ExecuteInput(const FName& PinName)
{
    if (PinName=="Cancel") { Finish(); return; }
    if (Listener) return;
    if (LastFrame==GFrameCounter) { Finish(); return; }
    LastFrame=GFrameCounter;
    auto* W=GetWorld();
    auto* Owner=TryGetRootFlowActorOwner();
    const FName Resolved=UFlowIOWorldSubsystem::ResolveScope(Owner,Scope);
    if (!W || W->GetNetMode()==NM_Client || Resolved=="LevelInstance")
    {
        TriggerOutput(FName("Failed"),true);
        return;
    }
    Listener=NewObject<UFlowIOListener>(this);
    Listener->EventReceived.AddUObject(this,&ThisClass::Receive);
    if (!Listener->ListenInScope(W,Resolved,TargetName,Output))
    {
        TriggerOutput(FName("Failed"),true);
        return;
    }
    TriggerOutput(FName("Armed"));
}

void UFlowNode_WaitFlowIO::Receive(const FFlowIOEvent&)
{
    if (Listener && !HasFinished()) TriggerOutput(FName("Received"),true);
}

void UFlowNode_WaitFlowIO::Cleanup()
{
    if (Listener)
    {
        Listener->EventReceived.RemoveAll(this);
        Listener->StopListening();
        Listener=nullptr;
    }
    Super::Cleanup();
}
