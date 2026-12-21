#if WITH_DEV_AUTOMATION_TESTS
#include "FlowIOComponent.h"
#include "FlowIOGraphActor.h"
#include "TimerManager.h"
#include "Misc/PackageName.h"
#include "FlowIOListener.h"
#include "FlowIOWorldSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"

namespace FlowIOTests
{
    struct FTestWorld
    {
        UWorld* World;

        FTestWorld()
        {
            World = UWorld::CreateWorld(EWorldType::Game, false);
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            World->InitializeActorsForPlay(FURL());
            World->GetWorldSettings()->NotifyBeginPlay();
        }

        ~FTestWorld()
        {
            World->EndPlay(EEndPlayReason::Quit);
            GEngine->DestroyWorldContext(World);
            World->DestroyWorld(false);
        }

        UFlowIOComponent* Spawn(FName Name, FName Input = NAME_None, FFlowIOPort Output = {})
        {
            AActor* Owner = World->SpawnActor<AActor>();
            UFlowIOComponent* Component = NewObject<UFlowIOComponent>(Owner);
            Component->SetTargetName(Name);
            if (!Input.IsNone()) Component->Inputs.AddDefaulted_GetRef().Id = Input;
            if (!Output.Id.IsNone()) Component->Outputs.Add(Output);
            Component->RegisterComponent();
            return Component;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOGroups, "FlowIO.Runtime.Groups",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOGroups::RunTest(const FString& Parameters)
{
    FlowIOTests::FTestWorld Scene;
    FlowIOTests::FTestWorld Other;
    FFlowIOPort Pressed;
    Pressed.Id = "OnPressed";
    UFlowIOComponent* Button = Scene.Spawn("MainButton", NAME_None, Pressed);
    UFlowIOComponent* First = Scene.Spawn("FactoryDoors", "Open");
    UFlowIOComponent* Second = Scene.Spawn("factorydoors", "Open");
    Other.Spawn("FactoryDoors", "Open");
    Scene.Spawn("OfficeDoor", "Open");
    UFlowIOListener* Listener = NewObject<UFlowIOListener>();
    int32 Calls = 0;
    First->InputReceived.AddLambda([&](FName Input, const FFlowIOEvent& Event)
    {
        TestTrue(TEXT("Open from the button"), Input == "Open" && Event.Source.Get() == Button->GetOwner());
        ++Calls;
    });
    Second->InputReceived.AddLambda([&](FName, const FFlowIOEvent&) { ++Calls; });
    FFlowIODelivery Result;
    Listener->EventReceived.AddLambda([&](const FFlowIOEvent& Event)
    {
        Result = Scene.World->GetSubsystem<UFlowIOWorldSubsystem>()->Dispatch("FactoryDoors", "Open", Event);
    });
    TestTrue(TEXT("Listener subscribes"), Listener->Listen(Button, "OnPressed"));
    Listener->Listen(Button, "OnPressed");
    TestTrue(TEXT("Emitted"), Button->EmitOutput("OnPressed", {}));
    TestEqual(TEXT("One activation, two recipients"), Calls, 2);
    TestEqual(TEXT("Only this world and this name"), Result.Matched, 2);
    TestEqual(TEXT("Both deliveries"), Result.Delivered, 2);
    TestFalse(TEXT("Reject empty name"), First->SetTargetName(NAME_None));
    First->SetTargetName("FactoryDoors");
    Scene.Spawn("FactoryDoors", "Close");
    Result = Button->CallInput("FactoryDoors", "Open", {});
    TestEqual(TEXT("Late actor joined group"), Result.Matched, 3);
    TestEqual(TEXT("Incompatible input skipped"), Result.Skipped, 1);
    TestEqual(TEXT("No wildcard"), Button->CallInput("Factory*", "Open", {}).Matched, 0);
    First->SetTargetName("OfficeDoor");
    Second->GetOwner()->Destroy();
    TestEqual(TEXT("Rename and destroy"), Button->CallInput("FactoryDoors", "Open", {}).Delivered, 0);
    Listener->StopListening();
    const int32 Before = Calls;
    Button->EmitOutput("OnPressed", {});
    TestEqual(TEXT("Stopped"), Calls, Before);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOData, "FlowIO.Runtime.SquadListener",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOData::RunTest(const FString& Parameters)
{
    FlowIOTests::FTestWorld Scene;
    FFlowIOPort Changed;
    Changed.Id = "OnMemberCountChanged";
    Changed.Fields.Add("PreviousCount", EFlowIOType::Integer);
    Changed.Fields.Add("CurrentCount", EFlowIOType::Integer);
    UFlowIOComponent* Squad = Scene.Spawn("Alpha", NAME_None, Changed);
    UFlowIOListener* Listener = NewObject<UFlowIOListener>();
    TArray<FFlowIOEvent> Events;
    Listener->EventReceived.AddLambda([&](const FFlowIOEvent& Event) { Events.Add(Event); });
    TestTrue(TEXT("Squad subscribed"), Listener->Listen(Squad, Changed.Id));
    TestFalse(TEXT("Missing fields"), Squad->EmitOutput(Changed.Id, {}));
    TestFalse(TEXT("Undeclared output"), Squad->EmitOutput("Unknown", {}));

    FFlowIOPayload Data;
    Data.Fields.Add("PreviousCount").Type = EFlowIOType::Integer;
    Data.Fields.Add("CurrentCount").Type = EFlowIOType::Bool;
    TestFalse(TEXT("Wrong type"), Squad->EmitOutput(Changed.Id, Data));
    Data.Fields["CurrentCount"].Type = EFlowIOType::Integer;
    for (int32 Count = 3; Count >= 1; --Count)
    {
        Data.Fields["PreviousCount"].IntValue = Count + 1;
        Data.Fields["CurrentCount"].IntValue = Count;
        Squad->EmitOutput(Changed.Id, Data, Squad->GetOwner());
    }
    if (!TestEqual(TEXT("Accepted events only"), Events.Num(), 3)) return false;
    TestEqual(TEXT("Independent snapshot"), Events[0].Data.Fields["CurrentCount"].IntValue, 3);
    TestTrue(TEXT("Independent chain IDs"), Events[0].ChainId != Events[1].ChainId);
    TestTrue(TEXT("Instigator preserved"), Events[0].Instigator.Get() == Squad->GetOwner());
    int32 ThresholdCrossings = 0;
    for (const FFlowIOEvent& Event : Events)
    {
        const auto& Fields = Event.Data.Fields;
        if (Fields["PreviousCount"].IntValue > 2 && Fields["CurrentCount"].IntValue <= 2) ++ThresholdCrossings;
    }
    TestEqual(TEXT("4 -> 3 -> 2 -> 1 crosses threshold once"), ThresholdCrossings, 1);
    Listener->StopListening();
    Squad->EmitOutput(Changed.Id, Data);
    TestEqual(TEXT("Unsubscribed"), Events.Num(), 3);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOChannels, "FlowIO.Runtime.NamedSubscription",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOChannels::RunTest(const FString& Parameters)
{
    FlowIOTests::FTestWorld Scene;
    FlowIOTests::FTestWorld Other;
    UFlowIOListener* Listener = NewObject<UFlowIOListener>();
    TArray<FFlowIOEvent> Events;
    Listener->EventReceived.AddLambda([&](const FFlowIOEvent& Event)
    {
        Events.Add(Event);
        if (Events.Num() == 2) Listener->StopListening();
    });
    TestTrue(TEXT("Subscribe before spawn"), Listener->ListenByName(Scene.World, "Button", "OnInteracted"));
    Listener->ListenByName(Scene.World, "Button", "OnInteracted");
    FFlowIOPort Interacted;
    Interacted.Id = "OnInteracted";
    UFlowIOComponent* A = Scene.Spawn("Button", NAME_None, Interacted);
    UFlowIOComponent* B = Scene.Spawn("Elsewhere", NAME_None, Interacted);
    Other.Spawn("Button", NAME_None, Interacted)->EmitOutput(Interacted.Id, {});
    B->EmitOutput(Interacted.Id, {});
    TestTrue(TEXT("World and name filtering"), Events.IsEmpty());
    A->EmitOutput(Interacted.Id, {}, B->GetOwner());
    A->SetTargetName("LeftGroup");
    A->EmitOutput(Interacted.Id, {});
    TestEqual(TEXT("No duplicate after resubscribe"), Events.Num(), 1);
    B->SetTargetName("Button");
    B->EmitOutput(Interacted.Id, {}, A->GetOwner());
    B->EmitOutput(Interacted.Id, {});
    if (!TestEqual(TEXT("Unsubscribe during broadcast"), Events.Num(), 2)) return false;
    TestTrue(TEXT("First initiator"), Events[0].Instigator.Get() == B->GetOwner());
    TestTrue(TEXT("Second initiator"), Events[1].Instigator.Get() == A->GetOwner());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOReentry, "FlowIO.Runtime.MutationDuringDelivery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOReentry::RunTest(const FString& Parameters)
{
    FlowIOTests::FTestWorld Scene;
    UFlowIOComponent* Button = Scene.Spawn("Button");
    UFlowIOComponent* A = Scene.Spawn("Doors", "Open");
    UFlowIOComponent* B = Scene.Spawn("Doors", "Open");
    A->InputReceived.AddLambda([&](FName, const FFlowIOEvent&) { B->GetOwner()->Destroy(); });
    B->InputReceived.AddLambda([&](FName, const FFlowIOEvent&) { A->GetOwner()->Destroy(); });
    const FFlowIODelivery Result = Button->CallInput("Doors", "Open", {});
    TestEqual(TEXT("Snapshot"), Result.Matched, 2);
    TestEqual(TEXT("Remaining component received"), Result.Delivered, 1);
    TestEqual(TEXT("Destroyed sibling skipped"), Result.Skipped, 1);

    UFlowIOComponent* Invalid = NewObject<UFlowIOComponent>(Button->GetOwner());
    Invalid->SetTargetName("Second");
    AddExpectedError(TEXT("Only one active FlowIO component"), EAutomationExpectedErrorFlags::Contains, 1);
    Invalid->RegisterComponent();
    TestTrue(TEXT("Second component rejected"), Scene.World->GetSubsystem<UFlowIOWorldSubsystem>()->FindTargets("Second").IsEmpty());
    Invalid->Inputs.AddDefaulted_GetRef().Id = "Open";
    Invalid->Inputs.AddDefaulted_GetRef().Id = "open";
    TestFalse(TEXT("Duplicate port detected"), Invalid->HasValidPorts());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOSchemas, "FlowIO.Runtime.PortContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOSchemas::RunTest(const FString& Parameters)
{
    FFlowIOPort Port;
    Port.Id = "SetState";
    Port.Fields.Add("Enabled", EFlowIOType::Bool);
    Port.Fields.Add("Time", EFlowIOType::Float);
    Port.Fields.Add("Group", EFlowIOType::Name);
    FFlowIOPayload Data;
    for (const auto& Pair : Port.Fields) Data.Fields.Add(Pair.Key).Type = Pair.Value;
    TestTrue(TEXT("All declared types"), Port.Accepts(Data));
    Data.Fields.Add("Extra");
    TestFalse(TEXT("Reject undeclared field"), Port.Accepts(Data));
    Data.Fields.Remove("Extra");
    Data.Fields["Time"].Type = EFlowIOType::Integer;
    TestFalse(TEXT("No silent numeric conversion"), Port.Accepts(Data));
    const UClass* Component = UFlowIOComponent::StaticClass();
    for (const FName FunctionName : { FName("SetTargetName"), FName("CallInput"), FName("EmitOutput") })
    {
        const UFunction* Function = Component->FindFunctionByName(FunctionName);
        TestTrue(*FunctionName.ToString(), Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
    }
    return true;
}


namespace FlowIOTests
{
    using E = EFlowIOOp;

    struct FBuilder
    {
        UFlowIOGraph* Graph = NewObject<UFlowIOGraph>();
        FFlowIONode& Add(E Op, FName Target = NAME_None, FName Port = NAME_None)
        {
            FFlowIONode& N = Graph->Nodes.AddDefaulted_GetRef();
            N.Op = Op;
            N.TargetName = Target;
            N.Port.Id = Port;
            return N;
        }

        void Link(int32 From, int32 To, FName Out = "Out", FName In = "In")
        {
            Graph->Links.Add({Graph->Nodes[From].Id, Out, Graph->Nodes[To].Id, In});
        }
    };

    class FDelayedCheck : public IAutomationLatentCommand
    {
        FAutomationTestBase* Test;
        FTestWorld Scene;
        TArray<int32> Snapshots;
        TArray<int32> Latest;
        int32 DoorCalls = 0;
        uint64 StartFrame;
    public:
        explicit FDelayedCheck(FAutomationTestBase* InTest) : Test(InTest)
        {
            FBuilder B;
            auto& V = B.Graph->Variables.AddDefaulted_GetRef();
            V.Name = "Alive";
            V.Initial.Type = EFlowIOType::Integer;
            B.Add(E::Listener, "Alpha", "Changed").Port.Fields.Add("Count", EFlowIOType::Integer);
            B.Add(E::Set).Variable = V.Id;
            B.Add(E::Delay).Seconds = .5f;
            auto& Fields = B.Add(E::CallInput, "HUD", "Show").Port.Fields;
            Fields.Add("Snapshot", EFlowIOType::Integer);
            Fields.Add("Latest", EFlowIOType::Integer);
            B.Add(E::Get).Variable = V.Id;
            B.Link(0,1);
            B.Link(0,1,"Count","Value");
            B.Link(1,2);
            B.Link(2,3);
            B.Link(0,3,"Count","Snapshot");
            B.Link(4,3,"Value","Latest");
            auto* HUD = Scene.Spawn("HUD", "Show");
            HUD->Inputs[0].Fields = B.Graph->Nodes[3].Port.Fields;
            HUD->InputReceived.AddLambda([this](FName, const FFlowIOEvent& Event)
            {
                Snapshots.Add(Event.Data.Fields["Snapshot"].IntValue);
                Latest.Add(Event.Data.Fields["Latest"].IntValue);
            });
            auto* Runner = Scene.World->SpawnActor<AFlowIOGraphActor>();
            Runner->Graph = B.Graph;
            Test->TestTrue(TEXT("Starts with no source"), Runner->Start());
            auto* Other = Scene.World->SpawnActor<AFlowIOGraphActor>();
            Other->Graph = B.Graph;
            Other->Start();
            auto* Squad = Scene.Spawn("Alpha", NAME_None, B.Graph->Nodes[0].Port);
            FFlowIOPayload Payload;
            auto& Count = Payload.Fields.Add("Count");
            Count.Type = EFlowIOType::Integer;
            for (int32 N : {3, 2})
            {
                Count.IntValue = N;
                Squad->EmitOutput("Changed", Payload);
            }
            Other->Stop();
            Other->Start();
            FFlowIOValue Local, Reset;
            Test->TestTrue(TEXT("Read variables"), Runner->ReadVariable("Alive", Local) && Other->ReadVariable("Alive", Reset));
            Test->TestEqual(TEXT("Separate live state"), Local.IntValue, 2);
            Test->TestEqual(TEXT("Restart resets only its own state"), Reset.IntValue, 0);
            Test->TestTrue(TEXT("Nothing delivered before delay"), Snapshots.IsEmpty());

            const TCHAR* Factory = TEXT("/Game/FlowIOExamples/FG_Factory.FG_Factory");
            if (FPackageName::DoesPackageExist(TEXT("/Game/FlowIOExamples/FG_Factory")))
            {
                auto* FactoryActor = Scene.World->SpawnActor<AFlowIOGraphActor>();
                FactoryActor->Graph = LoadObject<UFlowIOGraph>(nullptr, Factory);
                Test->TestTrue(TEXT("Factory starts from disk"), FactoryActor->Start());
                FFlowIOPort Port;
                Port.Id = "OnPressed";
                Scene.Spawn("MainButton", NAME_None, Port)->EmitOutput("OnPressed", {});
                for (int32 I = 0; I < 2; ++I)
                    Scene.Spawn("FactoryDoors","Open")->InputReceived.AddLambda([this](FName, const FFlowIOEvent&) { ++DoorCalls; });
            }
            else DoorCalls = -1;
            Scene.World->GetTimerManager().Tick(0.f);
            StartFrame = GFrameCounter;
        }

        virtual bool Update() override
        {
            if (GFrameCounter == StartFrame) return false;
            Scene.World->GetTimerManager().Tick(1.1f);
            Snapshots.Sort();
            Test->TestTrue(TEXT("Two event snapshots, cancelled duplicate timers"), Snapshots == TArray<int32>{2,3});
            Test->TestTrue(TEXT("Both read newest variable after wait"), Latest == TArray<int32>{2,2});
            if (DoorCalls >= 0) Test->TestEqual(TEXT("Factory resolves two late doors"), DoorCalls, 2);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIODelays, "FlowIO.Graph.DelayIsolation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIODelays::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOTests::FDelayedCheck(this));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOValidation, "FlowIO.Graph.Validation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOValidation::RunTest(const FString& Parameters)
{
    using namespace FlowIOTests;
    FBuilder B;
    B.Add(E::OnOutput, "A", "On").Port.Fields.Add("Ready", EFlowIOType::Bool);
    B.Add(E::OnOutput, "B", "On");
    B.Add(E::Branch);
    B.Add(E::Delay);
    B.Add(E::And);
    B.Add(E::And);
    B.Link(0,2);
    B.Link(0,2,"Ready","Condition");
    FFlowIOPlan Plan;
    TestTrue(TEXT("Valid graph"), B.Graph->Compile(Plan));
    auto Reject = [&](int32 From, int32 To, FName Out, FName In)
    {
        B.Link(From, To, Out, In);
        TestTrue(TEXT("Rejected invalid edge with node"), !B.Graph->Compile(Plan) && Plan.ErrorNode.IsValid());
        B.Graph->Links.Pop();
    };
    Reject(1,2,"Out","In");
    Reject(0,3,"Out","In");
    Reject(4,2,"Result","Condition");
    Reject(0,3,"Ready","In");
    Reject(1,3,"Missing","In");
    B.Link(4,5,"Result","A");
    Reject(5,4,"Result","B");
    B.Link(2,3,"True","In");
    B.Graph->Nodes[3].Seconds = 0;
    Reject(3,2,"Out","In");
    B.Graph->Nodes[3].Seconds = -1;
    TestFalse(TEXT("Reject negative wait"), B.Graph->Compile(Plan));
    B.Graph->Nodes[3].Seconds = .5f;
    B.Link(3,2);
    TestTrue(TEXT("Loop with delay allowed"), B.Graph->Compile(Plan));
    B.Graph->Links.Last().To.Invalidate();
    TestFalse(TEXT("Broken node ID"), B.Graph->Compile(Plan));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOSequence, "FlowIO.Graph.Sequence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOSequence::RunTest(const FString& Parameters)
{
    using namespace FlowIOTests;
    FTestWorld Scene;
    FBuilder B;
    B.Add(E::OnOutput, "Button", "OnPressed");
    B.Add(E::Sequence);
    B.Add(E::CallInput, "Door", "Unlock");
    B.Add(E::CallInput, "Door", "Open");
    B.Link(0,1);
    B.Link(1,3,"Then 2");
    B.Link(1,2,"Then 1");
    auto* Door = Scene.Spawn("Door", "Unlock");
    Door->Inputs.AddDefaulted_GetRef().Id = "Open";
    auto* A = Scene.Spawn("Button", NAME_None, B.Graph->Nodes[0].Port);
    auto* Runner = Scene.World->SpawnActor<AFlowIOGraphActor>();
    Runner->Graph = B.Graph;
    TestTrue(TEXT("Idempotent Start"), Runner->Start() && Runner->Start());
    TArray<FName> Order;
    Door->InputReceived.AddLambda([&](FName Input, const FFlowIOEvent&) { Order.Add(Input); });
    A->EmitOutput("OnPressed", {});
    Scene.Spawn("Button", NAME_None, B.Graph->Nodes[0].Port)->EmitOutput("OnPressed", {});
    Runner->Stop();
    A->EmitOutput("OnPressed", {});
    TestTrue(TEXT("Sequence pin order regardless of link order"), Order == TArray<FName>{"Unlock","Open","Unlock","Open"});
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOExample, "FlowIO.Graph.SquadExample",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOExample::RunTest(const FString& Parameters)
{
    using namespace FlowIOTests;
    if (!FPackageName::DoesPackageExist(TEXT("/Game/FlowIOExamples/FG_Squad"))) return true;
    FTestWorld Scene;
    auto* Runner = Scene.World->SpawnActor<AFlowIOGraphActor>();
    Runner->Graph = LoadObject<UFlowIOGraph>(nullptr, TEXT("/Game/FlowIOExamples/FG_Squad.FG_Squad"));
    if (!TestTrue(TEXT("Squad starts from saved asset"), Runner->Start())) return false;
    int32 Calls = 0;
    Scene.Spawn("Backup", "Spawn")->InputReceived.AddLambda([&](FName, const auto&){ ++Calls; });
    const auto& Port = Runner->Graph->Nodes[0].Port;
    auto* Squad = Scene.Spawn("Alpha", NAME_None, Port);
    auto Notify = [&](int32 Before, int32 Now)
    {
        FFlowIOPayload Data;
        FFlowIOValue Count;
        Count.Type = EFlowIOType::Integer;
        Count.IntValue = Before;
        Data.Fields.Add("PreviousCount", Count);
        Count.IntValue = Now;
        Data.Fields.Add("CurrentCount", Count);
        Squad->EmitOutput(Port.Id, Data);
    };
    Notify(3,2);
    Notify(2,1);
    Notify(1,2);
    TestEqual(TEXT("Only downwards crossing"), Calls, 1);
    Squad->SetTargetName("Other");
    Notify(4,1);
    TestEqual(TEXT("Moved out of group"), Calls, 1);
    Squad->SetTargetName("Alpha");
    Notify(4,1);
    TestEqual(TEXT("Rejoin once"), Calls, 2);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOTraceIsolation, "FlowIO.Graph.TraceIsolation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOTraceIsolation::RunTest(const FString& Parameters)
{
    using namespace FlowIOTests;
    FTestWorld Scene, Other;
    FBuilder B;
    auto Port = B.Add(E::OnOutput, "MainButton", "OnPressed").Port;
    B.Add(E::CallInput, "FactoryDoors", "Open");
    B.Link(0,1);
    auto* Button = Scene.Spawn("MainButton", NAME_None, Port);
    auto* A = Scene.World->SpawnActor<AFlowIOGraphActor>();
    auto* Bystander = Scene.World->SpawnActor<AFlowIOGraphActor>();
    auto* Separate = Other.World->SpawnActor<AFlowIOGraphActor>();
    for (auto* Runner : {A,Bystander,Separate})
    {
        Runner->Graph = B.Graph;
        if (!TestTrue(TEXT("Start"), Runner->Start())) return false;
        Runner->SetTracing(Runner != Bystander);
    }
    Button->EmitOutput("OnPressed", {});
    auto& Trace = A->GetTrace();
    if (!TestEqual(TEXT("Two trace records"), Trace.Num(), 2)) return false;
    TestTrue(TEXT("NoTargets"), Trace[1].Description == "NoTargets" && Trace[0].Chain == Trace[1].Chain);
    TestTrue(TEXT("Route"), Trace[1].Previous == Trace[0].Node && Trace[1].PreviousPin == "Out");
    int32 Calls = 0;
    Scene.Spawn("FactoryDoors","Open")->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){ ++Calls; });
    TestEqual(TEXT("No stale deliveries"), Calls, 0);
    for (int I=0; I<72; ++I) Button->EmitOutput("OnPressed",{});
    TestTrue(TEXT("Bounded buffer"), Trace.Num() == 128 && Trace.Last().Serial == 146);
    TestTrue(TEXT("Isolated traces"), Separate->GetTrace().IsEmpty() && Bystander->GetTrace().IsEmpty());
    A->SetTracing(false);
    Button->EmitOutput("OnPressed",{});
    TestTrue(TEXT("Disabled releases memory"), Trace.GetAllocatedSize() == 0);
    TestEqual(TEXT("Two deliveries per signal with or without trace"), Calls, 146);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOLoopGuard, "FlowIO.Graph.ReentrantSignals",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOLoopGuard::RunTest(const FString& Parameters)
{
    using namespace FlowIOTests;
    FTestWorld Scene;
    FBuilder B;
    auto Port = B.Add(E::OnOutput, "Relay", "On").Port;
    B.Add(E::CallInput, "Relay", "Trigger");
    B.Link(0,1);
    auto* Relay = Scene.Spawn("Relay", "Trigger", Port);
    auto* Runner = Scene.World->SpawnActor<AFlowIOGraphActor>();
    Runner->Graph = B.Graph;
    TestTrue(TEXT("Start relay"), Runner->Start());
    int32 Calls = 0;
    Relay->InputReceived.AddLambda([&](FName, const FFlowIOEvent&)
    {
        ++Calls;
        Relay->EmitOutput("On", {});
    });
    AddExpectedError(TEXT("FlowIO Transition limit"), EAutomationExpectedErrorFlags::Contains, 1);
    Relay->EmitOutput("On", {});
    TestTrue(TEXT("Feedback loop stopped with trace"), Calls > 32 && Calls <= 4096 && Runner->LastError.Contains(TEXT("chain")));
    const int32 WhenStopped = Calls;
    Relay->EmitOutput("On", {});
    TestEqual(TEXT("No subscriptions left"), Calls, WhenStopped);
    return true;
}
#endif
