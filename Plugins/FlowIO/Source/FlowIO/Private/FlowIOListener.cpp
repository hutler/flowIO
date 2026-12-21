#include "FlowIOListener.h"
#include "FlowIOComponent.h"
#include "FlowIOWorldSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

bool UFlowIOListener::Listen(UFlowIOComponent* Component, FName Output)
{
    StopListening();
    if (!IsValid(Component) || Component->GetTargetName().IsNone()
        || !Component->HasValidPorts() || !Component->FindOutput(Output))
    {
        UE_LOG(LogTemp, Warning, TEXT("FlowIO listener cannot bind %s on %s"), *Output.ToString(), *GetNameSafe(Component));
        return false;
    }
    Source = Component;
    BoundScope = Component->GetScope();
    Address = Component->GetTargetName();
    Port = Output;
    Subscription = Component->OutputEmitted.AddUObject(this, &ThisClass::HandleOutput);
    return true;
}

bool UFlowIOListener::ListenByName(UObject* WorldContextObject, FName TargetName, FName Output)
{
    return ListenInScope(WorldContextObject,NAME_None,TargetName,Output);
}

bool UFlowIOListener::ListenInScope(UObject* WorldContextObject,FName Scope,FName TargetName,FName Output)
{
    StopListening();
    BoundScope = Scope;
    if (!GEngine || TargetName.IsNone() || Output.IsNone()) return false;
    UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
    UFlowIOWorldSubsystem* WorldIO = World ? World->GetSubsystem<UFlowIOWorldSubsystem>() : nullptr;
    if (!WorldIO) return false;
    Registry = WorldIO;
    Address = TargetName;
    Port = Output;
    auto& Channel = WorldIO->Channels.FindOrAdd(UFlowIOWorldSubsystem::FChannelKey(UFlowIOWorldSubsystem::FAddress(BoundScope, Address), Port));
    if (!Channel) Channel = MakeShared<FFlowIONativeOutput>();
    Subscription = Channel->AddUObject(this, &ThisClass::HandleOutput);
    return true;
}

void UFlowIOListener::StopListening()
{
    if (UFlowIOWorldSubsystem* WorldIO = Registry.Get())
    {
        const UFlowIOWorldSubsystem::FChannelKey Key(UFlowIOWorldSubsystem::FAddress(BoundScope, Address), Port);
        if (const auto Channel = WorldIO->Channels.FindRef(Key))
        {
            Channel->Remove(Subscription);
            if (!Channel->IsBound()) WorldIO->Channels.Remove(Key);
        }
    }
    Registry.Reset();
    if (UFlowIOComponent* Component = Source.Get())
    {
        Component->OutputEmitted.Remove(Subscription);
    }
    Subscription.Reset();
    Source.Reset();
}

void UFlowIOListener::BeginDestroy()
{
    StopListening();
    Super::BeginDestroy();
}

bool UFlowIOListener::AcceptEvent_Implementation(const FFlowIOEvent& Event) const
{
    return true;
}

void UFlowIOListener::HandleOutput(const FFlowIOEvent& Event)
{
    if ((Source.IsValid() || Registry.IsValid()) && Event.SourceScope == BoundScope && Event.SourceName == Address && Event.Output == Port && AcceptEvent(Event))
    {
        EventReceived.Broadcast(Event);
        OnEvent.Broadcast(Event);
    }
}
