#include "FlowIOComponent.h"
#include "FlowIOWorldSubsystem.h"
#include "Engine/World.h"

namespace
{
    bool ValidPorts(const TArray<FFlowIOPort>& Ports)
    {
        TSet<FName> Names;
        for (const FFlowIOPort& Port : Ports)
        {
            if (Port.Id.IsNone() || Names.Contains(Port.Id) || Port.Fields.Contains(NAME_None)) return false;
            Names.Add(Port.Id);
        }
        return true;
    }
}

bool UFlowIOComponent::HasValidPorts() const
{
    return ValidPorts(Inputs) && ValidPorts(Outputs);
}

const FFlowIOPort* UFlowIOComponent::FindOutput(FName Id) const
{
    return Outputs.FindByPredicate([Id](const FFlowIOPort& Port) { return Port.Id == Id; });
}

FName UFlowIOComponent::GetScope() const
{
    return Registry.IsValid() ? RegisteredScope : UFlowIOWorldSubsystem::ResolveScope(GetOwner(),Scope);
}

void UFlowIOComponent::BeginPlay()
{
    Super::BeginPlay();
    if (UFlowIOWorldSubsystem* WorldIO = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>())
    {
        WorldIO->Register(this);
    }
}

void UFlowIOComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (UFlowIOWorldSubsystem* WorldIO = Registry.Get()) WorldIO->Unregister(this);
    Super::EndPlay(Reason);
}

bool UFlowIOComponent::SetTargetName(FName NewName)
{
    if (NewName.IsNone()) return false;
    if (!HasBegunPlay())
    {
        TargetName = NewName;
        return true;
    }
    UFlowIOWorldSubsystem* WorldIO = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
    if (!WorldIO) return false;
    if (TargetName == NewName && Registry.IsValid()) return true;
    const FName OldName = TargetName;
    const bool bWasRegistered = Registry.IsValid();
    if (bWasRegistered) WorldIO->Unregister(this);
    TargetName = NewName;
    if (WorldIO->Register(this)) return true;
    TargetName = OldName;
    if (bWasRegistered) WorldIO->Register(this);
    return false;
}

FFlowIOEvent UFlowIOComponent::MakeEvent(FName Output, const FFlowIOPayload& Data, AActor* InstigatorActor) const
{
    FFlowIOEvent Event;
    Event.ChainId = FGuid::NewGuid();
    Event.SourceName = TargetName;
    Event.SourceScope = GetScope();
    Event.Output = Output;
    Event.Source = GetOwner();
    Event.Instigator = InstigatorActor;
    Event.Data = Data;
    return Event;
}

bool UFlowIOComponent::EmitOutput(FName Output, const FFlowIOPayload& Data, AActor* InstigatorActor)
{
    const FFlowIOPort* Port = FindOutput(Output);
    UFlowIOWorldSubsystem* WorldIO = Registry.Get();
    if (!WorldIO || !Port || !Port->Accepts(Data)) return false;
    if (WorldIO->DeliveryDepth >= 32)
    {
        UE_LOG(LogTemp, Warning, TEXT("FlowIO recursion limit at %s.%s"), *TargetName.ToString(), *Output.ToString());
        return false;
    }
    TGuardValue<int32> Guard(WorldIO->DeliveryDepth, WorldIO->DeliveryDepth + 1);
    const FFlowIOEvent Event = MakeEvent(Output, Data, InstigatorActor);
    WorldIO->Publish(Event);
    OutputEmitted.Broadcast(Event);
    OnOutput.Broadcast(Event);
    return true;
}

FFlowIODelivery UFlowIOComponent::CallInput(FName Target, FName Input, const FFlowIOPayload& Data, AActor* InstigatorActor)
{
    UFlowIOWorldSubsystem* WorldIO = Registry.Get();
    return WorldIO ? WorldIO->Dispatch(Target, Input, MakeEvent(NAME_None, Data, InstigatorActor), nullptr, GetScope()) : FFlowIODelivery{};
}

bool UFlowIOComponent::Receive(FName Input, const FFlowIOEvent& Event)
{
    const FFlowIOPort* Port = Inputs.FindByPredicate([Input](const FFlowIOPort& P) { return P.Id == Input; });
    if (!Port || !Port->Accepts(Event.Data)) return false;
    InputReceived.Broadcast(Input, Event);
    OnInput.Broadcast(Input, Event);
    return true;
}
