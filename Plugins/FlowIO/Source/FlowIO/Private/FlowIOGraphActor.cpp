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
        const TMap<FGuid,FFlowIOPayload>* Results;
        FName Stage;
        TMap<FSocket, FFlowIOValue> Cache;

        FFlowIOValue Read(int32 Index, FName Pin, EFlowIOType Type)
        {
            const FSocket* Source = Plan.Sources.Find(FSocket(Index, Pin));
            if (!Source)
            {
                const auto& Node=Asset.Nodes[Index];
                auto V = Node.Defaults.FindRef(Pin);
                if ((Node.Op==E::Delay || Node.Op==E::Timer) && Pin=="Seconds") V.FloatValue=Node.Seconds;
                if (Node.Op==E::Counter && Pin=="Threshold") V.IntValue=Node.Threshold;
                V.Type = Type;
                return V;
            }
            if (const auto* Value = Cache.Find(*Source)) return *Value;
            const auto& N = Asset.Nodes[Source->Key];
            FFlowIOValue V;
            if (N.PinListener())
            {
                if (Source->Value=="Source Name" || Source->Value=="Event Name")
                {
                    V.Type=EFlowIOType::Name;
                    V.NameValue=Source->Value=="Source Name" ? Event.SourceName : Event.Output;
                }
                else
                    for (const auto& Pair:Event.Data.Fields)
                        if (N.FieldPin(Event.Output,Pair.Key)==Source->Value) { V=Pair.Value; break; }
            }
            else if (N.IsEvent() || N.LocalRoot() || N.Op == E::Entry) V = Event.Data.Fields.FindRef(Source->Value);
            else if (N.Op == E::CallSubgraph)
            {
                if (auto* Payload = Results ? Results->Find(N.Id) : nullptr)
                    V = Payload->Fields.FindRef(Source->Value);
            }
            else if (N.Op==E::IsMissionState) V.BoolValue=Stage==N.Stage;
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
    if (Reason==EEndPlayReason::RemovedFromWorld && Active && !PersistentId.IsNone())
    {
        if (auto* IO=GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>())
        {
            FFlowIORootSave Root;
            Root.Identity={ActiveScope,PersistentId};
            SaveFrame(Root);
            const auto Identity=Root.Identity;
            IO->Dormant.Add(Identity,MoveTemp(Root));
        }
    }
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

FName AFlowIOGraphActor::GetScope() const
{
    return Active ? ActiveScope : UFlowIOWorldSubsystem::ResolveScope(this, Scope);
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
    // Non-replicated level actors may report authority even on a network client.
    if (bAuthorityOnly && GetWorld()->GetNetMode()==NM_Client)
    {
        LastError=TEXT("Server-only graph on a client");
        return false;
    }
    ActiveScope = GetScope();
    if (ActiveScope == "LevelInstance")
    {
        LastError = TEXT("LevelInstance scope requires a standalone Level Instance");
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
    Active->MissionStates=Graph->MissionStates;
    if (Active->MissionStates.Num()) MissionState=Active->MissionStates[0];
#if WITH_EDITOR
    // Freeze nested definitions too. A designer can change a child's signature
    // while the caller is suspended. Preserve GUIDs for traces and bindings.
    if (!Graph->GetTypedOuter<AFlowIOGraphActor>() || !Graph->HasAnyFlags(RF_Transient))
    {
        TMap<UFlowIOGraph*,UFlowIOGraph*> Copies;
        TArray<UFlowIOGraph*> Pending{Active.Get()};
        while (Pending.Num())
        {
            auto* Definition = Pending.Pop();
            for (auto& Call : Definition->Nodes)
            {
                if (Call.Op != E::CallSubgraph) continue;
                auto*& Copy = Copies.FindOrAdd(Call.Subgraph.Get());
                if (!Copy)
                {
                    Copy = NewObject<UFlowIOGraph>(this, NAME_None, RF_Transient);
                    Copy->Nodes = Call.Subgraph->Nodes;
                    Copy->Links = Call.Subgraph->Links;
                    Copy->Variables = Call.Subgraph->Variables;
                    Copy->MissionStates = Call.Subgraph->MissionStates;
                    Pending.Add(Copy);
                }
                Call.Subgraph = Copy;
            }
        }
    }
#endif
    for (auto& N : Active->Nodes)
    {
        if (const auto* Name = RoleBindings.Find(N.TargetName)) N.TargetName = *Name;
        for (auto& Mapping : N.Roles)
            if (const auto* Name = RoleBindings.Find(Mapping.Value)) Mapping.Value = *Name;
    }
    for (const auto& Var : Active->Variables) Variables.Add(Var.Id, Var.Initial);
    WorldIO->RegistrationChanged.AddUObject(this, &ThisClass::RegistrationChanged);
    for (int32 I : Plan.Events)
    {
        const auto& Node = Active->Nodes[I];
        if (Node.Op==E::Listener && (Node.PinListener() || !Node.bInitiallyEnabled)) { DisabledListeners.Add(Node.Id); continue; }
        if (Node.Op == E::OnOutput) Attach(I, nullptr);
        else for (const auto& Weak : WorldIO->FindTargets(Node.TargetName, AddressScope(Node)))
            if (Weak.IsValid()) Attach(I, Weak.Get());
    }
    FFlowIORootSave Root;
    if (!PersistentId.IsNone() && WorldIO->Dormant.RemoveAndCopyValue({ActiveScope,PersistentId},Root))
        RestoreFrame(Root,0);
    else if (Plan.StartNode!=INDEX_NONE)
    {
        // Defer until level actors have registered their ports and bound BeginPlay handlers.
        StartHandle=GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,[this,Epoch=Generation]
        {
            if (!Active || Epoch!=Generation) return;
            auto Event=MakeShared<FFlowIOEvent>();
            Event->ChainId=FGuid::NewGuid();
            Event->Output="OnGraphStart";
            Event->Source=this;
            Event->SourceScope=ActiveScope;
            Run({Plan.StartNode,Event,{},NAME_None});
        }));
    }
    return true;
}

void AFlowIOGraphActor::SetListenerEnabled(int32 Index,bool Enabled)
{
    const auto& N=Active->Nodes[Index];
    if (Enabled)
    {
        if (!DisabledListeners.Remove(N.Id)) return;
        auto* IO=GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
        for (auto C:IO->FindTargets(N.TargetName,AddressScope(N))) if (C.IsValid()) Attach(Index,C.Get());
        return;
    }
    DisabledListeners.Add(N.Id);
    Bindings.RemoveAll([&](const FBinding& Binding)
    {
        if (Binding.Node!=Index) return false;
        if (auto* L=Binding.Listener.Get())
        {
            L->StopListening();
            Listeners.RemoveSingleSwap(L);
        }
        return true;
    });
}

void AFlowIOGraphActor::RegistrationChanged(UFlowIOComponent* Component, bool bAdded)
{
    if (!Active) return;
    if (bAdded)
    {
        if (PendingTargets.Num()) GetWorldTimerManager().SetTimerForNextTick(this,&ThisClass::RetryTargets);
        for (int32 I : Plan.Events)
        {
            const auto& N = Active->Nodes[I];
            if (N.Op == E::Listener && N.TargetName == Component->GetTargetName() && AddressScope(N) == Component->GetScope()) Attach(I, Component);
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
    SourceRemoved(Component->GetOwner());
}

void AFlowIOGraphActor::Attach(int32 I, UFlowIOComponent* Component)
{
    const auto& Node = Active->Nodes[I];
    if (DisabledListeners.Contains(Node.Id)) return;
    auto Subscribe=[&](const FFlowIOPort& Port)
    {
        if (Component && !Component->FindOutput(Port.Id)) return;
        UClass* Class = Component ? Node.ListenerClass.Get() : UFlowIOListener::StaticClass();
        auto* L=NewObject<UFlowIOListener>(this,Class);
        L->EventReceived.AddUObject(this,&ThisClass::OnEvent,I);
        if (Component ? L->Listen(Component,Port.Id) : L->ListenInScope(this,AddressScope(Node),Node.TargetName,Port.Id))
        {
            Listeners.Add(L);
            if (Component) Bindings.Add({I,Component,L});
        }
    };
    Subscribe(Node.Port);
    if (Node.PinListener()) for (const auto& Port:Node.AdditionalEvents) Subscribe(Port);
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
    DisabledListeners.Reset();
    MissionState=NAME_None;
    if (UWorld* World = GetWorld())
    {
        if (auto* IO = World->GetSubsystem<UFlowIOWorldSubsystem>()) IO->RegistrationChanged.RemoveAll(this);
        World->GetTimerManager().ClearTimer(StartHandle);
        for (auto& Timer : Timers) World->GetTimerManager().ClearTimer(Timer.Value);
    }
    OnReturn = nullptr;
    CancelChildren();
    Timers.Reset();
    PendingSteps.Reset();
    PendingTargets.Reset();
    PendingOutputs.Reset();
    State.Reset();
    Restartable.Reset();
    Waiting.Reset();
    Trace.Empty();
    Queue.Reset();
    Variables.Reset();
    Active = nullptr;
    Plan = {};
}

void AFlowIOGraphActor::OnEvent(const FFlowIOEvent& Event, int32 Index)
{
    if (!Active || !Active->Nodes.IsValidIndex(Index)) return;
    const auto& Node = Active->Nodes[Index];
    if (DisabledListeners.Contains(Node.Id)) return;
    const auto* Contract=Node.EventPort(Event.Output);
    if (!Contract || !Contract->Accepts(Event.Data))
    {
        LastError = FString::Printf(TEXT("Incompatible event data at %s.%s"), *Node.TargetName.ToString(), *Event.Output.ToString());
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
    return Value.Display();
}

void AFlowIOGraphActor::Record(const FStep& Step, const FString& Info)
{
    if (!bTracing || !Active) return;
    const auto& N = Active->Nodes[Step.Index];
    if (Trace.Num() >= 128) Trace.RemoveAt(0, 1, EAllowShrinking::No);
    FString Action = StaticEnum<EFlowIOOp>()->GetNameStringByValue(static_cast<int64>(N.Op));
    if (N.PinListener())
        Action+=TEXT("   ")+N.TargetName.ToString()+TEXT(".")+
            ((Step.Input=="Start" || Step.Input=="Stop") ? Step.Input.ToString() : Step.Event->Output.ToString());
    else if (N.IsEvent() || N.Op == EFlowIOOp::CallInput)
        Action += TEXT("   ") + N.TargetName.ToString() + TEXT(".") + N.Port.Id.ToString();
    if (N.Op==E::CustomEvent) Action+=TEXT("   ")+N.Port.Id.ToString();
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

void AFlowIOGraphActor::Follow(const FStep& Step, FName Pin)
{
    if (const auto* Next = Plan.Next.Find(FFlowIOPlan::FSocket(Step.Index, Pin)))
        Run({Next->Key, Step.Event, Active->Nodes[Step.Index].Id, Pin, Next->Value, Step.Results});
}

void AFlowIOGraphActor::Execute(const FStep& Step)
{
    const int32 I = Step.Index;
    const auto& Node = Active->Nodes[I];
    auto Advance = [&](FName Pin) { Follow(Step, Pin); };
    FInputs Inputs{*Active, Plan, Variables, *Step.Event, Step.Results.Get(), MissionState, {}};
    switch (Node.Op)
    {
    case E::EnableListener:
    case E::DisableListener:
    {
        int32 Index=Plan.References.FindChecked(I);
        SetListenerEnabled(Index,Node.Op==E::EnableListener);
        if (bTracing) Record(Step,Active->Nodes[Index].TargetName.ToString());
        break;
    }
    case E::CallEvent:
    {
        const int32 Index=Plan.References.FindChecked(I);
        const auto& Def=Active->Nodes[Index];
        auto Local=MakeShared<FFlowIOEvent>(*Step.Event);
        Local->Data.Fields.Reset();
        for (const auto& Field:Def.Port.Fields)
            Local->Data.Fields.Add(Field.Key,Inputs.Read(I,Field.Key,Field.Value));
        if (bTracing) Record(Step,Def.Port.Id.ToString());
        Run({Index,Local,Node.Id,"Event"});
        break;
    }
    case E::SetMissionState:
    {
        const FName Old=MissionState;
        MissionState=Node.Stage;
        if (bTracing) Record(Step,Old.ToString()+TEXT(" -> ")+MissionState.ToString());
        if (Old!=MissionState)
        {
            auto Changed=MakeShared<FFlowIOEvent>(*Step.Event);
            Changed->Data.Fields.Reset();
            for (const FName Key : {FName("Previous"),FName("Current")})
            {
                auto& V=Changed->Data.Fields.Add(Key);
                V.Type=EFlowIOType::Name;
                V.NameValue=Key=="Previous"?Old:MissionState;
            }
            for (int32 Index:Plan.StateEvents) Run({Index,Changed,Node.Id,"Changed"});
        }
        break;
    }
    case E::OnGraphStart:
    case E::OnStateChanged:
    case E::CustomEvent:
    case E::OnOutput:
    case E::Listener:
        if (Node.PinListener() && (Step.Input=="Start" || Step.Input=="Stop"))
        {
            const bool StartListening=Step.Input=="Start";
            SetListenerEnabled(I,StartListening);
            if (bTracing) Record(Step,StartListening ? TEXT("Listening") : TEXT("Stopped"));
            if (StartListening)
                for (int32 B=0;B<Node.PassOutputs;++B) Advance(FFlowIONode::PassPin(B));
            return;
        }
        if (bTracing)
        {
            FString Info = GetNameSafe(Step.Event->Source.Get()) + FString(TEXT("   /   ")) + GetNameSafe(Step.Event->Instigator.Get());
            for (const auto& Pair : Step.Event->Data.Fields)
                Info += TEXT("    ") + Pair.Key.ToString() + TEXT("=") + ValueString(Pair.Value);
            Record(Step, Info);
        }
        if (Node.PinListener()) { Advance(Node.EventPin(Step.Event->Output)); return; }
        break;
    case E::Sequence:
        if (bTracing) Record(Step, FString::Printf(TEXT("%d outputs"), Node.Branches));
        for (int32 B = 0; B < Node.Branches; ++B) Advance(FFlowIONode::SequencePin(B));
        return;
    case E::Branch:
    {
        const bool bTrue = Inputs.Read(I, "Condition", EFlowIOType::Bool).BoolValue;
        if (bTracing) Record(Step, bTrue ? TEXT("True") : TEXT("False"));
        Advance(bTrue ? "True" : "False");
        return;
    }
    case E::Entry:
        if (bTracing) Record(Step, TEXT("Entry"));
        break;
    case E::CallSubgraph:
    {
        FFlowIOPayload Arguments;
        for (const auto& Pin : Node.Pins(*Active))
            if (Pin.bInput && !Pin.bExec) Arguments.Fields.Add(Pin.Name, Inputs.Read(I, Pin.Name, Pin.Type));
        CallChild(Step, MoveTemp(Arguments));
        return;
    }
    case E::Return:
    {
        FFlowIOPayload Result;
        for (const auto& Field : Node.Port.Fields)
            Result.Fields.Add(Field.Key, Inputs.Read(I, Field.Key, Field.Value));
        if (bTracing) Record(Step, TEXT("Return"));
        auto Callback = MoveTemp(OnReturn);
        if (Callback) Callback(Result);
        return;
    }
    case E::WaitForOutput:
        BeginWait(Step);
        return;
    case E::Gate:
    {
        int32& Open = State.FindOrAdd(Node.Id, Node.bStartOpen ? 1 : 0);
        if (Step.Input == "Open") Open = 1;
        if (Step.Input == "Close") Open = 0;
        if (Step.Input == "Toggle") Open = !Open;
        if (bTracing) Record(Step, Step.Input.ToString() + (Open ? TEXT("  /  open") : TEXT("  /  closed")));
        if (Open && Step.Input == "In") Advance("Out");
        return;
    }
    case E::DoOnce:
    case E::Counter:
    {
        int32& Count = State.FindOrAdd(Node.Id);
        const int32 Limit = Node.Op == E::Counter ? FMath::Max(1,Inputs.Read(I,"Threshold",EFlowIOType::Integer).IntValue) : 1;
        const bool Reset = Step.Input == "Reset";
        const bool bAdvance = !Reset && Count < Limit;
        if (Reset) Count = 0;
        if (bAdvance) ++Count;
        const bool Reached = bAdvance && Count == Limit;
        if (bTracing) Record(Step, FString::Printf(TEXT("%d / %d    %s"), Count, Limit,
            Reset ? TEXT("Reset") : Reached ? TEXT("Reached") : bAdvance ? TEXT("Counting") : TEXT("Waiting for reset")));
        if (Reached) Advance(Node.Op == E::Counter ? "Reached" : "Out");
        return;
    }
    case E::Timer:
    case E::Delay:
    {
        const bool Cancel=Node.Op==E::Timer && Step.Input=="Cancel";
        const float Duration=Cancel ? 0.f : Inputs.Read(I,"Seconds",EFlowIOType::Float).FloatValue;
        if (!Cancel && (!FMath::IsFinite(Duration) || Duration<0 || (Node.Op==E::Timer && Duration<=0)))
        {
            LastError=TEXT("Invalid Seconds input");
            if (bTracing) Record(Step,LastError);
            return;
        }
        // An invalid replacement must leave the previous timer running.
        uint64 Previous;
        if (Node.Op==E::Timer && Restartable.RemoveAndCopyValue(Node.Id, Previous))
        {
            FTimerHandle Handle;
            if (Timers.RemoveAndCopyValue(Previous, Handle)) GetWorldTimerManager().ClearTimer(Handle);
            PendingSteps.Remove(Previous);
            Waiting.Remove(Previous);
        }
        if (Cancel)
        {
            if (bTracing) Record(Step, TEXT("Cancelled"));
            return;
        }
        if (bTracing) Record(Step, FString::Printf(TEXT("%.2f s"),Duration));
        if (Duration>0)
        {
            ScheduleDelay(Step,Duration);
            return;
        }
        break;
    }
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
        auto* Registry = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
        if (Node.DeliveryMode == EFlowIODeliveryMode::WaitForTarget &&
            !Registry->HasRecipient(AddressScope(Node),Node.TargetName,Node.Port.Id,Message.Data))
        {
            AwaitTarget(Step,Message.Data,Node.Lifetime);
            return;
        }
        Deliver(Step,Message.Data);
        return;
    }
    default: break;
    }
    Advance("Out");
}

void AFlowIOGraphActor::Deliver(const FStep& Step,const FFlowIOPayload& Data)
{
    const auto& Node = Active->Nodes[Step.Index];
    FFlowIOEvent Message = *Step.Event;
    Message.Data = Data;
    if (Node.DeliveryMode == EFlowIODeliveryMode::RememberState)
    {
        const auto Epoch = Generation;
        const bool Ok = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>()->Remember(
            AddressScope(Node),Node.TargetName,Node.Port.Id,Message,Node.Lifetime);
        if (Generation != Epoch) return;
        if (!Ok) LastError = TEXT("State capacity or payload limit exceeded");
        if (bTracing) Record(Step,Ok ? TEXT("State retained") : TEXT("State rejected"));
    }
    else
    {
        const uint64 Before = Generation;
        auto* IO = GetWorld()->GetSubsystem<UFlowIOWorldSubsystem>();
        TArray<FString> Details;
        const auto Delivery = IO->Dispatch(Node.TargetName, Node.Port.Id, Message, bTracing ? &Details : nullptr,
            AddressScope(Node), Node.Recipient, Node.RequiredTag);
        if (Generation != Before) return;
        if (bTracing)
        {
            FString Info = Delivery.Matched ? FString::Printf(TEXT("%d/%d delivered   ·   %d skipped    %s"),
                Delivery.Delivered,Delivery.Matched,Delivery.Skipped,*FString::Join(Details,TEXT("    "))) : TEXT("NoTargets");
            if (Node.Recipient != EFlowIORecipient::Group) Info += TEXT("    /    ") + Node.RecipientLabel();
            for (const auto& Pair : Message.Data.Fields) Info += TEXT("    ") + Pair.Key.ToString() + TEXT("=") + ValueString(Pair.Value);
            Record(Step,Info);
        }
        if (!Delivery.Matched || Delivery.Skipped)
        {
            LastError = FString::Printf(TEXT("%s.%s: %s (%d/%d)"), *Node.TargetName.ToString(),
                *Node.Port.Id.ToString(), Delivery.Matched ? TEXT("Skipped") : TEXT("NoTargets"), Delivery.Delivered, Delivery.Matched);
        }
    }
    Follow(Step,"Out");
}
