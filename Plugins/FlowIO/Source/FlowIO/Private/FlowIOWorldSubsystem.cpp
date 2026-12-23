#include "FlowIOWorldSubsystem.h"
#include "FlowIOComponent.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "LevelInstance/LevelInstanceInterface.h"
#if WITH_EDITOR
UFlowIOWorldSubsystem::FDelivered UFlowIOWorldSubsystem::OnDelivered;
#endif

DEFINE_LOG_CATEGORY_STATIC(LogFlowIO, Log, All);

FName UFlowIOWorldSubsystem::ResolveScope(const AActor* Owner, FName Scope)
{
    if (Scope != "LevelInstance") return Scope;
    auto* World = Owner ? Owner->GetWorld() : nullptr;
    auto* Levels = World ? World->GetSubsystem<ULevelInstanceSubsystem>() : nullptr;
    const auto* Instance = Levels ? Levels->GetOwningLevelInstance(Owner->GetLevel()) : nullptr;
    if (!Instance || !Instance->HasValidLevelInstanceID()) return "LevelInstance";
    return FName(*FString::Printf(TEXT("LI_%s"), *Instance->GetLevelInstanceID().GetContainerID().ToString()));
}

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
    Component->RegisteredScope = ResolveScope(Component->GetOwner(),Component->Scope);
    if (Component->RegisteredScope == "LevelInstance") return false;
    Groups.FindOrAdd(FAddress(Component->RegisteredScope, Component->GetTargetName())).AddUnique(Component);
    Component->Registry = this;
    ++Component->RegistrationSerial;
    Replay(Component);
    RegistrationChanged.Broadcast(Component, true);
    return true;
}

void UFlowIOWorldSubsystem::Unregister(UFlowIOComponent* Component)
{
    const FAddress Name(Component->RegisteredScope, Component->GetTargetName());
    if (FGroup* Group = Groups.Find(Name))
    {
        Group->RemoveAllSwap([Component](const auto& Item) { return !Item.IsValid() || Item.Get() == Component; });
        if (Group->IsEmpty()) Groups.Remove(Name);
    }
    Component->Registry.Reset();
    RegistrationChanged.Broadcast(Component, false);
}

UFlowIOWorldSubsystem::FGroup UFlowIOWorldSubsystem::FindTargets(FName Name, FName Scope)
{
    const FAddress Target(Scope,Name);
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
    if (const auto Channel = Channels.FindRef(FChannelKey(FAddress(Event.SourceScope, Event.SourceName), Event.Output)))
    {
        Channel->Broadcast(Event);
    }
}

FFlowIODelivery UFlowIOWorldSubsystem::Dispatch(FName Target, FName Input, const FFlowIOEvent& Event, TArray<FString>* Details,
    FName Scope, EFlowIORecipient Recipient, FGameplayTag RequiredTag)
{
    // Resolve membership before invoking any callback, including changes to recipient tags.
    FGroup Snapshot = FindTargets(Target,Scope);
    if (Recipient != EFlowIORecipient::Group)
    {
        Snapshot.RemoveAll([&](const TWeakObjectPtr<UFlowIOComponent>& Weak)
        {
            auto* C = Weak.Get();
            if (!C || !IsValid(C->GetOwner())) return true;
            switch (Recipient)
            {
            case EFlowIORecipient::Tagged: return !C->RecipientTags.HasTagExact(RequiredTag);
            case EFlowIORecipient::Source: return C->GetOwner() != Event.Source.Get();
            case EFlowIORecipient::Instigator: return C->GetOwner() != Event.Instigator.Get();
            default: return true;
            }
        });
    }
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
    Desired.Reset();
    Groups.Reset();
    Channels.Reset();
    RegistrationChanged.Clear();
    Super::Deinitialize();
}
