#include "FlowIOGraphActor.h"
#include "FlowIOComponent.h"
#include "FlowIOWorldSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "TimerManager.h"

#if WITH_EDITOR
AFlowIOGraphActor::FMapCheck AFlowIOGraphActor::OnMapCheck;
AFlowIOGraphActor::FBeforeNode AFlowIOGraphActor::BeforeNode;
void AFlowIOGraphActor::CheckForErrors()
{
    Super::CheckForErrors();
    OnMapCheck.Broadcast(this);
}
#endif

namespace
{
    using E = EFlowIOOp;
    using FSocket = FFlowIOPlan::FSocket;

    // Computed values live only while one impure node is reading its inputs.
    struct FInputs
    {
        const UFlowIOGraph& Asset;
        const FFlowIOPlan& Plan;
        const TMap<FGuid, FFlowIOValue>& Variables;
        const FFlowIOEvent& Event;
        TMap<FSocket, FFlowIOValue> Cache;

        FFlowIOValue Read(int32 Index, FName Pin, EFlowIOType Type)
        {
            const FSocket* Source = Plan.Sources.Find(FSocket(Index, Pin));
            if (!Source)
            {
                auto V = Asset.Nodes[Index].Defaults.FindRef(Pin);
                V.Type = Type;
                return V;
            }
            if (const auto* Value = Cache.Find(*Source)) return *Value;
            const auto& N = Asset.Nodes[Source->Key];
            FFlowIOValue V;
            if (N.IsEvent()) V = Event.Data.Fields.FindRef(Source->Value);
            else if (N.Op == E::Get) V = Variables.FindRef(N.Variable);
            else if (N.Op == E::And)
            {
                V.BoolValue = Read(Source->Key, "A", EFlowIOType::Bool).BoolValue &&
                              Read(Source->Key, "B", EFlowIOType::Bool).BoolValue;
            }
            else
            {
                auto Number = [&](FName Key) -> double
                {
                    if (N.bUseFloat) return Read(Source->Key, Key, EFlowIOType::Float).FloatValue;
                    return Read(Source->Key, Key, EFlowIOType::Integer).IntValue;
                };
                const double A = Number("A"), B = Number("B");
                switch (N.Comparison)
                {
                case EFlowIOCompare::Equal: V.BoolValue = A == B; break;
                case EFlowIOCompare::NotEqual: V.BoolValue = A != B; break;
                case EFlowIOCompare::Less: V.BoolValue = A < B; break;
                case EFlowIOCompare::LessEqual: V.BoolValue = A <= B; break;
                case EFlowIOCompare::Greater: V.BoolValue = A > B; break;
                case EFlowIOCompare::GreaterEqual: V.BoolValue = A >= B; break;
                }
            }
            Cache.Add(*Source, V);
            return V;
        }
    };
}

AFlowIOGraphActor::AFlowIOGraphActor()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
    PrimaryActorTick.bCanEverTick = false;
}

void AFlowIOGraphActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    if (bAutoStart && Graph && GetWorld()->IsGameWorld()) Start();
}

void AFlowIOGraphActor::BeginPlay()
{
    if (bAutoStart && Graph && !Active && LastError.IsEmpty()) Start();
    Super::BeginPlay();
}

void AFlowIOGraphActor::EndPlay(const EEndPlayReason::Type Reason)
{
    Stop();
    Super::EndPlay(Reason);
}

bool AFlowIOGraphActor::ReadVariable(FName Name, FFlowIOValue& Value) const
{
    if (Active)
    {
        for (const auto& Var : Active->Variables)
        {
            if (Var.Name == Name)
            {
                Value = Variables.FindRef(Var.Id);
                return true;
            }
        }
    }
    return false;
}

bool AFlowIOGraphActor::Start()
{
    if (Active) return true;
    LastError.Reset();
    UFlowIOWorldSubsystem* WorldIO = GetWorld() ? GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>() : nullptr;
    if (!Graph || !WorldIO)
    {
        LastError = TEXT("Missing FlowIO graph or world subsystem");
        return false;
    }
    if (!Graph->Compile(Plan))
    {
        LastError = FString::Printf(TEXT("%s [%s] %s"), *Graph->GetName(), *Plan.ErrorNode.ToString(), *Plan.Error);
        UE_LOG(LogTemp, Warning, TEXT("FlowIO %s"), *LastError);
        return false;
    }

    // PIE editing must not invalidate indices of an already running instance.
    Active = NewObject<UFlowIOGraph>(this, NAME_None, RF_Transient);
    Active->Nodes = Graph->Nodes;
    Active->Variables = Graph->Variables;
    for (const auto& Var : Active->Variables) Variables.Add(Var.Id, Var.Initial);
    WorldIO->RegistrationChanged.AddUObject(this, &ThisClass::RegistrationChanged);
    for (int32 I : Plan.Events)
    {
        const auto& Node = Active->Nodes[I];
        if (Node.Op == E::OnOutput) Attach(I, nullptr);
        else for (const auto& Weak : WorldIO->FindTargets(Node.TargetName))
            if (Weak.IsValid()) Attach(I, Weak.Get());
    }
    return true;
}

void AFlowIOGraphActor::RegistrationChanged(UFlowIOComponent* Component, bool bAdded)
{
    if (!Active) return;
    if (bAdded)
    {
        for (int32 I : Plan.Events)
        {
            const auto& N = Active->Nodes[I];
            if (N.Op == E::Listener && N.TargetName == Component->GetTargetName()) Attach(I, Component);
        }
        return;
    }
    Bindings.RemoveAll([&](const FBinding& Binding)
    {
        if (Binding.Source.IsValid() && Binding.Source.Get() != Component) return false;
        if (auto* L = Binding.Listener.Get())
        {
            L->StopListening();
            Listeners.RemoveSingleSwap(L);
        }
        return true;
    });
}

void AFlowIOGraphActor::Attach(int32 I, UFlowIOComponent* Component)
{
    const auto& Node = Active->Nodes[I];
    if (Component && !Component->FindOutput(Node.Port.Id)) return;
    UClass* Class = Component ? Node.ListenerClass.Get() : UFlowIOListener::StaticClass();
    UFlowIOListener* L = NewObject<UFlowIOListener>(this, Class);
    L->EventReceived.AddUObject(this, &ThisClass::OnEvent, I);
    if (Component ? L->Listen(Component, Node.Port.Id) : L->ListenByName(this, Node.TargetName, Node.Port.Id))
    {
        Listeners.Add(L);
        if (Component) Bindings.Add({I, Component, L});
    }
}

void AFlowIOGraphActor::Stop()
{
    ++Generation;
#if WITH_EDITOR
    PausedNode.Invalidate();
    PausedIndex = INDEX_NONE;
#endif
    for (UFlowIOListener* L : Listeners) L->StopListening();
    Listeners.Reset();
    Bindings.Reset();
    if (UWorld* World = GetWorld())
    {
        if (auto* IO = World->GetSubsystem<UFlowIOWorldSubsystem>()) IO->RegistrationChanged.RemoveAll(this);
        for (auto& Timer : Timers) World->GetTimerManager().ClearTimer(Timer.Value);
    }
    Timers.Reset();
    Waiting.Reset();
    Queue.Reset();
    Variables.Reset();
    Active = nullptr;
    Plan = {};
}

void AFlowIOGraphActor::OnEvent(const FFlowIOEvent& Event, int32 Index)
{
    if (!Active || !Active->Nodes.IsValidIndex(Index)) return;
    const auto& Node = Active->Nodes[Index];
    if (!Node.Port.Accepts(Event.Data))
    {
        LastError = FString::Printf(TEXT("Incompatible event data at %s.%s"), *Node.TargetName.ToString(), *Node.Port.Id.ToString());
        return;
    }
    auto Snapshot = MakeShared<FFlowIOEvent>(Event);
    if (bDraining) Snapshot->ChainId = CurrentChain;
    Run({Index, Snapshot, FGuid(), NAME_None});
}

void AFlowIOGraphActor::SetTracing(bool bEnabled)
{
    bTracing = bEnabled;
    if (!bEnabled)
    {
        Trace.Empty();
        Waiting.Empty();
    }
}

static FString ValueString(const FFlowIOValue& Value)
{
    switch (Value.Type)
    {
    case EFlowIOType::Bool: return Value.BoolValue ? TEXT("true") : TEXT("false");
    case EFlowIOType::Integer: return LexToString(Value.IntValue);
    case EFlowIOType::Float: return FString::SanitizeFloat(Value.FloatValue);
    default: return Value.NameValue.ToString();
    }
}

void AFlowIOGraphActor::Record(const FStep& Step, const FString& Info)
{
    if (!bTracing || !Active) return;
    const auto& N = Active->Nodes[Step.Index];
    if (Trace.Num() >= 128) Trace.RemoveAt(0, 1, EAllowShrinking::No);
    FString Action = StaticEnum<EFlowIOOp>()->GetNameStringByValue(static_cast<int64>(N.Op));
    if (N.IsEvent() || N.Op == EFlowIOOp::CallInput)
        Action += TEXT("   ") + N.TargetName.ToString() + TEXT(".") + N.Port.Id.ToString();
    Trace.Add({++TraceSerial, GetWorld()->GetTimeSeconds(), Step.Event->ChainId, N.Id,
        Step.Previous, Step.PreviousPin, MoveTemp(Action), Info});
}

void AFlowIOGraphActor::Run(FStep Step)
{
    Queue.Add(MoveTemp(Step));
    if (bDraining) return;
#if WITH_EDITOR
    if (PausedNode.IsValid()) return;
#endif
    Drain();
}

#if WITH_EDITOR
void AFlowIOGraphActor::ResumeBreakpoint()
{
    if (!PausedNode.IsValid() || bDraining) return;
    PausedNode.Invalidate();
    Drain();
}
#endif

void AFlowIOGraphActor::Drain()
{
    TGuardValue<bool> Guard(bDraining, true);
    int32 Cursor = 0;
#if WITH_EDITOR
    // Keep the pending step and its snapshot. Resume exactly once at this cursor,
    // preserving the transition limit even if many breakpoints fire in sequence.
    const int32 ResumeAt = PausedIndex;
    PausedIndex = INDEX_NONE;
    if (ResumeAt != INDEX_NONE) Cursor = ResumeAt;
#endif
    for (; Cursor < Queue.Num(); ++Cursor)
    {
        // Copy before executing. A synchronous callback may grow or clear the queue.
        const FStep Work = Queue[Cursor];
        CurrentChain = Work.Event->ChainId;
        if (Cursor >= 4096)
        {
            LastError = FString::Printf(TEXT("Transition limit, chain %s at node %s"),
                *CurrentChain.ToString(), *Active->Nodes[Work.Index].Id.ToString());
            UE_LOG(LogTemp, Warning, TEXT("FlowIO %s"), *LastError);
            Stop();
            break;
        }
#if WITH_EDITOR
        if (Cursor != ResumeAt && GetWorld()->WorldType == EWorldType::PIE && BeforeNode.IsBound())
        {
            bool bPause = false;
            const auto NodeId = Active->Nodes[Work.Index].Id;
            const uint64 Before = Generation;
            BeforeNode.Broadcast(this, NodeId, bPause);
            if (Generation != Before) return;
            if (bPause)
            {
                PausedIndex = Cursor;
                PausedNode = NodeId;
                Record(Work,TEXT("Breakpoint   ·   paused before execution"));
                return;
            }
        }
#endif
        Execute(Work);
    }
    Queue.Reset();
}

void AFlowIOGraphActor::Execute(const FStep& Step)
{
    const int32 I = Step.Index;
    const auto& Node = Active->Nodes[I];
    auto Follow = [&](FName Pin)
    {
        if (const int32* Next = Plan.Next.Find(FFlowIOPlan::FSocket(I, Pin))) Queue.Add({*Next, Step.Event, Node.Id, Pin});
    };
    FInputs Inputs{*Active, Plan, Variables, *Step.Event, {}};
    switch (Node.Op)
    {
    case E::OnOutput:
    case E::Listener:
        if (bTracing)
        {
            FString Info = GetNameSafe(Step.Event->Source.Get()) + FString(TEXT("   /   ")) + GetNameSafe(Step.Event->Instigator.Get());
            for (const auto& Pair : Step.Event->Data.Fields)
                Info += TEXT("    ") + Pair.Key.ToString() + TEXT("=") + ValueString(Pair.Value);
            Record(Step, Info);
        }
        break;
    case E::Sequence:
        if (bTracing) Record(Step, FString::Printf(TEXT("%d outputs"), Node.Branches));
        for (int32 B = 0; B < Node.Branches; ++B) Follow(FFlowIONode::SequencePin(B));
        return;
    case E::Branch:
    {
        const bool bTrue = Inputs.Read(I, "Condition", EFlowIOType::Bool).BoolValue;
        if (bTracing) Record(Step, bTrue ? TEXT("True") : TEXT("False"));
        Follow(bTrue ? "True" : "False");
        return;
    }
    case E::Delay:
        if (bTracing) Record(Step, FString::Printf(TEXT("%.2f s"), Node.Seconds));
        if (Node.Seconds > 0)
        {
            if (const int32* Next = Plan.Next.Find(FFlowIOPlan::FSocket(I, "Out")))
            {
                const uint64 Key = ++NextTimer;
                FStep Resume{*Next, Step.Event, Node.Id, "Out"};
                if (bTracing) Waiting.Add(Key,Node.Id);
                auto Delegate = FTimerDelegate::CreateWeakLambda(this, [this, Key, Resume]()
                {
                    Waiting.Remove(Key);
                    if (Timers.Remove(Key) && Active) Run(Resume);
                });
                GetWorldTimerManager().SetTimer(Timers.Add(Key), Delegate, Node.Seconds, false);
            }
            return;
        }
        break;
    case E::Set:
        Variables[Node.Variable] = Inputs.Read(I, "Value", Variables[Node.Variable].Type);
        if (bTracing) Record(Step, Active->FindVariable(Node.Variable)->Name.ToString() + TEXT(" = ") + ValueString(Variables[Node.Variable]));
        break;
    case E::CallInput:
    {
        FFlowIOEvent Message = *Step.Event;
        Message.Data.Fields.Reset();
        for (const auto& Field : Node.Port.Fields)
            Message.Data.Fields.Add(Field.Key, Inputs.Read(I, Field.Key, Field.Value));
        const uint64 Before = Generation;
        auto* IO = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
        TArray<FString> Details;
        const auto Delivery = IO->Dispatch(Node.TargetName, Node.Port.Id, Message, bTracing ? &Details : nullptr);
        if (Generation != Before) return;
        if (bTracing)
        {
            FString Info = Delivery.Matched ? FString::Printf(TEXT("%d/%d delivered   ·   %d skipped    %s"),
                Delivery.Delivered,Delivery.Matched,Delivery.Skipped,*FString::Join(Details,TEXT("    "))) : TEXT("NoTargets");
            for (const auto& Pair : Message.Data.Fields) Info += TEXT("    ") + Pair.Key.ToString() + TEXT("=") + ValueString(Pair.Value);
            Record(Step,Info);
        }
        if (!Delivery.Matched || Delivery.Skipped)
        {
            LastError = FString::Printf(TEXT("%s.%s: %s (%d/%d)"), *Node.TargetName.ToString(),
                *Node.Port.Id.ToString(), Delivery.Matched ? TEXT("Skipped") : TEXT("NoTargets"), Delivery.Delivered, Delivery.Matched);
        }
        break;
    }
    default: break;
    }
    Follow("Out");
}
