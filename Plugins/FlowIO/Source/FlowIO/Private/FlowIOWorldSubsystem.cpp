#include "FlowIOWorldSubsystem.h"
#include "FlowIOComponent.h"
#if WITH_EDITOR
#include "Engine/World.h"
UFlowIOWorldSubsystem::FDelivered UFlowIOWorldSubsystem::OnDelivered;
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFlowIO, Log, All);

bool UFlowIOWorldSubsystem::Register(UFlowIOComponent* Component)
{
    if (!IsValid(Component) || Component->GetWorld() != GetWorld() || !IsValid(Component->GetOwner())) return false;
    if (Component->Registry.Get() == this) return true;
    if (Component->GetTargetName().IsNone() || !Component->HasValidPorts())
    {
        UE_LOG(LogFlowIO, Warning, TEXT("%s requires a TargetName and unique, named ports and fields"), *Component->GetPathName());
        return false;
    }
    TInlineComponentArray<UFlowIOComponent*> Siblings(Component->GetOwner());
    for (UFlowIOComponent* Other : Siblings)
    {
        if (Other != Component && IsValid(Other) && Other->Registry.IsValid())
        {
            UE_LOG(LogFlowIO, Warning, TEXT("Only one active FlowIO component allowed on %s"), *GetNameSafe(Component->GetOwner()));
            return false;
        }
    }
    Groups.FindOrAdd(Component->GetTargetName()).AddUnique(Component);
    Component->Registry = this;
    RegistrationChanged.Broadcast(Component, true);
    return true;
}

void UFlowIOWorldSubsystem::Unregister(UFlowIOComponent* Component)
{
    const FName Name = Component->GetTargetName();
    if (FGroup* Group = Groups.Find(Name))
    {
        Group->RemoveAllSwap([Component](const auto& Item) { return !Item.IsValid() || Item.Get() == Component; });
        if (Group->IsEmpty()) Groups.Remove(Name);
    }
    Component->Registry.Reset();
    RegistrationChanged.Broadcast(Component, false);
}

UFlowIOWorldSubsystem::FGroup UFlowIOWorldSubsystem::FindTargets(FName Target)
{
    if (FGroup* Group = Groups.Find(Target))
    {
        Group->RemoveAllSwap([](const auto& Item) { return !Item.IsValid(); });
        if (!Group->IsEmpty()) return *Group;
        Groups.Remove(Target);
    }
    return {};
}

void UFlowIOWorldSubsystem::Publish(const FFlowIOEvent& Event)
{
    // Keep a channel alive if the last listener unsubscribes inside its callback.
    if (const auto Channel = Channels.FindRef(FChannelKey(Event.SourceName, Event.Output)))
    {
        Channel->Broadcast(Event);
    }
}

FFlowIODelivery UFlowIOWorldSubsystem::Dispatch(FName Target, FName Input, const FFlowIOEvent& Event, TArray<FString>* Details)
{
    // Handlers can destroy or rename recipients during delivery.
    const FGroup Snapshot = FindTargets(Target);
    FFlowIODelivery Result;
    Result.Matched = Snapshot.Num();
    if (DeliveryDepth >= 32)
    {
        UE_LOG(LogFlowIO, Warning, TEXT("FlowIO recursion limit at %s.%s"), *Target.ToString(), *Input.ToString());
        Result.Skipped = Result.Matched;
        return Result;
    }
    TGuardValue<int32> Guard(DeliveryDepth, DeliveryDepth + 1);
    for (const auto& Weak : Snapshot)
    {
        UFlowIOComponent* Component = Weak.Get();
        const bool bPresent = Component && Component->Registry.Get() == this && IsValid(Component->GetOwner())
            && !Component->GetOwner()->IsActorBeingDestroyed();
        const FString Name = Details && bPresent ? Component->GetOwner()->GetActorNameOrLabel() : FString();
        const bool bAccepted = bPresent && Component->Receive(Input, Event);
        if (bAccepted) ++Result.Delivered;
#if WITH_EDITOR
        if (bAccepted && OnDelivered.IsBound() && Event.Source.IsValid() && Weak.IsValid() &&
            GetWorld()->WorldType == EWorldType::PIE)
            OnDelivered.Broadcast(Event.Source.Get(), Weak->GetOwner(), Event.Output, Target, Input);
#endif
        if (Details && Details->Num() < 32)
            Details->Add(!bPresent ? FString(TEXT("Removed before delivery")) :
                Name + (bAccepted ? TEXT("  OK") : TEXT("  missing input or incompatible payload")));
    }
    Result.Skipped = Result.Matched - Result.Delivered;
    return Result;
}

void UFlowIOWorldSubsystem::Deinitialize()
{
    for (auto& Pair : Groups)
    {
        for (const auto& Weak : Pair.Value)
        {
            if (UFlowIOComponent* Component = Weak.Get()) Component->Registry.Reset();
        }
    }
    Groups.Reset();
    Channels.Reset();
    RegistrationChanged.Clear();
    Super::Deinitialize();
}
