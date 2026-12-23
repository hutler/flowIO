#if WITH_DEV_AUTOMATION_TESTS
#include "FlowIOComponent.h"
#include "FlowIOGraphActor.h"
#include "TimerManager.h"
#include "Kismet/GameplayStatics.h"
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

#include "NativeGameplayTags.h"
#include "UObject/StructOnScope.h"
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_FlowIOTestAlarm, "FlowIO.Tests.Alarm");

namespace FlowIOTests
{
    class FTypedDelay final : public IAutomationLatentCommand
    {
        FTestWorld Scene;
        FAutomationTestBase* Test;
        uint64 Frame = GFrameCounter;
        int32 Received = 0;
    public:
        explicit FTypedDelay(FAutomationTestBase* T) : Test(T)
        {
            FBuilder B;
            auto& Text = B.Graph->Variables.AddDefaulted_GetRef();
            Text.Name = "Message";
            Text.Initial.Type = EFlowIOType::String;
            B.Add(E::OnOutput, "Console", "Alert").Port.Fields = {
                {"Text", EFlowIOType::String}, {"Kind", EFlowIOType::GameplayTag}};
            B.Add(E::Set).Variable = Text.Id;
            B.Add(E::Delay).Seconds = .2f;
            B.Add(E::CallInput, "HUD", "Show");
            B.Graph->Nodes[3].Port.Fields = B.Graph->Nodes[0].Port.Fields;
            B.Add(E::Get).Variable = Text.Id;
            B.Link(0,1); B.Link(1,2); B.Link(2,3);
            B.Link(0,1,"Text","Value"); B.Link(4,3,"Value","Text"); B.Link(0,3,"Kind","Kind");
            FFlowIOPlan Plan;
            B.Graph->Nodes[3].Port.Fields["Kind"] = EFlowIOType::Name;
            Test->TestFalse(TEXT("Tag cannot bind to Name"),B.Graph->Compile(Plan));
            B.Graph->Nodes[3].Port.Fields["Kind"] = EFlowIOType::GameplayTag;
            auto* Console = Scene.Spawn("Console",NAME_None,B.Graph->Nodes[0].Port);
            auto* HUD = Scene.Spawn("HUD","Show");
            HUD->Inputs[0].Fields = B.Graph->Nodes[3].Port.Fields;
            HUD->InputReceived.AddLambda([this](FName,const FFlowIOEvent& Event)
            {
                ++Received;
                Test->TestEqual(TEXT("Unicode preserved"),Event.Data.Fields["Text"].StringValue,FString(TEXT("Дверь № 7")));
                Test->TestTrue(TEXT("Tag preserved"),Event.Data.Fields["Kind"].TagValue == TAG_FlowIOTestAlarm);
                Test->TestNull(TEXT("Destroyed instigator"),Event.Instigator.Get());
            });
            auto* Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
            Runner->Graph=B.Graph;
            Test->TestTrue(TEXT("Typed graph starts"),Runner->Start());
            auto* Sender=Scene.World->SpawnActor<AActor>();
            // Exercise the same reflected function and parameters that Blueprint calls.
            auto* Fn=Console->FindFunctionChecked(GET_FUNCTION_NAME_CHECKED(UFlowIOComponent,EmitOutput));
            FStructOnScope Args(Fn);
            auto* Memory=Args.GetStructMemory();
            FindFProperty<FNameProperty>(Fn,"Output")->SetPropertyValue_InContainer(Memory,"Alert");
            FindFProperty<FObjectProperty>(Fn,"InstigatorActor")->SetObjectPropertyValue_InContainer(Memory,Sender);
            auto* Data=FindFProperty<FStructProperty>(Fn,"Data")->ContainerPtrToValuePtr<FFlowIOPayload>(Memory);
            auto& Message=Data->Fields.Add("Text");
            Message.Type=EFlowIOType::String;
            Message.StringValue=TEXT("Дверь № 7");
            auto& Kind=Data->Fields.Add("Kind");
            Kind.Type=EFlowIOType::GameplayTag;
            Kind.TagValue=TAG_FlowIOTestAlarm;
            Console->ProcessEvent(Fn,Memory);
            Data->Fields.Reset();
            Sender->Destroy();
            Test->TestEqual(TEXT("Waits for delay"),Received,0);
            Scene.World->GetTimerManager().Tick(0);
        }
        bool Update() override
        {
            if (Frame==GFrameCounter) return false;
            Scene.World->GetTimerManager().Tick(.5f);
            Test->TestEqual(TEXT("Reflected payload delivered"),Received,1);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOTyped,"FlowIO.Graph.TypedDelay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOTyped::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOTests::FTypedDelay(this));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOControls,"FlowIO.Graph.Controls",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOControls::RunTest(const FString&)
{
    using namespace FlowIOTests;
    FTestWorld Scene;
    FBuilder B;
    B.Add(E::OnOutput,"Panel","Press");
    B.Add(E::Counter).Threshold=3;
    B.Add(E::Sequence);
    B.Add(E::Gate);
    B.Add(E::DoOnce);
    B.Add(E::CallInput,"Door","Open");
    B.Add(E::OnOutput,"Panel","Reset");
    B.Add(E::Sequence).Branches=3;
    B.Add(E::Timer);
    B.Add(E::OnOutput,"Panel","Cancel");
    B.Link(0,1); B.Link(1,2,"Reached");
    B.Link(2,3,"Then 1","Open"); B.Link(2,3,"Then 2");
    B.Link(3,4); B.Link(4,5);
    B.Link(6,7);
    B.Link(7,1,"Then 1","Reset"); B.Link(7,3,"Then 2","Close"); B.Link(7,4,"Then 3","Reset");
    B.Link(5,8); B.Link(9,8,"Out","Cancel"); B.Link(8,5);
    FFlowIOPlan Plan;
    B.Graph->Nodes[1].Threshold=0;
    TestFalse(TEXT("Reject zero threshold"),B.Graph->Compile(Plan));
    B.Graph->Nodes[1].Threshold=3;
    auto* Door=Scene.Spawn("Door","Open");
    int32 Opens=0;
    Door->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){++Opens;});
    auto* Panel=Scene.Spawn("Panel",NAME_None,B.Graph->Nodes[0].Port);
    Panel->Outputs.Add(B.Graph->Nodes[6].Port);
    Panel->Outputs.Add(B.Graph->Nodes[9].Port);
    auto Start=[&]{
        auto* R=Scene.World->SpawnActor<AFlowIOGraphActor>(); R->Graph=B.Graph;
        R->SetTracing(true);
        TestTrue(TEXT("Starts"),R->Start());
        return R;
    };
    auto Press=[&]{Panel->EmitOutput("Press",{});};
    auto* First=Start();
    Press();Press();
    auto* Second=Start();
    TestEqual(TEXT("Closed before three"),Opens,0);
    Press();
    TestEqual(TEXT("Sequence opens gate before entering"),Opens,1);
    Press();Press();Press();
    TestEqual(TEXT("Instances independent and latched"),Opens,2);
    TestEqual(TEXT("Timer pending"),First->GetWaiting().Num(),1);
    Panel->EmitOutput("Reset",{});
    Press();Press();Press();
    TestEqual(TEXT("Reset all controls"),Opens,4);
    TestEqual(TEXT("Restarts replace timer"),First->GetWaiting().Num(),1);
    Panel->EmitOutput("Cancel",{});
    TestTrue(TEXT("Cancel clears timers"),First->GetWaiting().IsEmpty() && Second->GetWaiting().IsEmpty());
    Panel->EmitOutput("Reset",{});
    Press();Press();Press();
    First->Stop(); Second->Stop();
    TestTrue(TEXT("Stop clears timers"),First->GetWaiting().IsEmpty() && Second->GetWaiting().IsEmpty());
    return true;
}


namespace FlowIOTests
{
    class FWaitCheck : public IAutomationLatentCommand
    {
        FTestWorld Scene;
        FAutomationTestBase* Test;
        uint64 Frame=GFrameCounter;
        TArray<FName> Outcomes;
    public:
        explicit FWaitCheck(FAutomationTestBase* T) : Test(T)
        {
            FBuilder B;
            B.Add(E::OnOutput,"Panel","Start");
            B.Add(E::WaitForOutput,"Doors","Opened").WaitMode=EFlowIOWait::All;
            B.Add(E::CallInput,"Doors","Open");
            B.Link(0,1); B.Link(1,2,"Armed");
            auto* Probe=Scene.Spawn("Probe");
            for (FName Exit : TArray<FName>{"Completed","Lost","Timeout","Empty"})
            {
                Probe->Inputs.AddDefaulted_GetRef().Id=Exit;
                B.Add(E::CallInput,"Probe",Exit);
                B.Link(1,B.Graph->Nodes.Num()-1,Exit);
            }
            B.Add(E::OnOutput,"Panel","Abort");
            B.Link(7,1,"Out","Cancel");
            Probe->InputReceived.AddLambda([this](FName Name,const FFlowIOEvent&){ Outcomes.Add(Name); });
            auto* Panel=Scene.Spawn("Panel",NAME_None,B.Graph->Nodes[0].Port);
            Panel->Outputs.Add(B.Graph->Nodes[7].Port);
            auto* R=Scene.World->SpawnActor<AFlowIOGraphActor>();
            R->Graph=B.Graph;
            R->SetTracing(true);
            Test->TestTrue(TEXT("Wait compiles"),R->Start());
            auto Press=[&]{Panel->EmitOutput("Start",{});};
            Press();
            Test->TestTrue(TEXT("Empty group"),Outcomes==TArray<FName>{"Empty"});
            auto* A=Scene.Spawn("Doors","Open",B.Graph->Nodes[1].Port);
            auto* C=Scene.Spawn("Doors","Open",B.Graph->Nodes[1].Port);
            A->InputReceived.AddLambda([A](FName,const FFlowIOEvent&){
                A->EmitOutput("Opened",{}); A->EmitOutput("Opened",{});
            });
            Press();
            auto* Late=Scene.Spawn("Doors","Open",B.Graph->Nodes[1].Port);
            Late->EmitOutput("Opened",{});
            Test->TestEqual(TEXT("Duplicate and late source ignored"),Outcomes.Num(),1);
            C->EmitOutput("Opened",{});
            Test->TestEqual(TEXT("Immediate reply was retained"),Outcomes.Last(),FName("Completed"));
            Press();
            C->GetOwner()->Destroy();
            Test->TestEqual(TEXT("Missing member fails All"),Outcomes.Last(),FName("Lost"));
            Press();
            Panel->EmitOutput("Abort",{});
            Late->EmitOutput("Opened",{});
            Test->TestEqual(TEXT("Cancelled wait is silent"),Outcomes.Num(),3);
            Press();
            R->Stop();
            B.Graph->Nodes[1].WaitMode=EFlowIOWait::Any;
            R->Start();
            Press();
            Test->TestTrue(TEXT("First synchronous reply completes Any"),Outcomes.Num()==4 && Outcomes.Last()=="Completed");
            A->InputReceived.Clear();
            Press();
            Scene.World->GetTimerManager().Tick(0);
        }
        bool Update() override
        {
            if (Frame==GFrameCounter) return false;
            Scene.World->GetTimerManager().Tick(2);
            Test->TestTrue(TEXT("Exactly one live timeout"),Outcomes.Num()==5 && Outcomes.Last()=="Timeout");
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOWaitTest,"FlowIO.Graph.WaitForOutput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOWaitTest::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOTests::FWaitCheck(this));
    return true;
}


namespace FlowIOTests
{
    class FRoomCheck : public IAutomationLatentCommand
    {
        FTestWorld Scene;
        FAutomationTestBase* Test;
        uint64 Frame=GFrameCounter;
        TArray<FString> Calls, Returns;
        TWeakObjectPtr<AFlowIOGraphActor> Cancelled;
        TWeakObjectPtr<UFlowIOComponent> Silent;
    public:
        explicit FRoomCheck(FAutomationTestBase* T) : Test(T)
        {
            FBuilder Room;
            Room.Add(E::Entry).Port.Fields.Add("Label",EFlowIOType::String);
            Room.Add(E::Timer).Seconds=.1f;
            Room.Add(E::WaitForOutput,"Door","Opened").Seconds=2;
            Room.Add(E::CallInput,"Door","Open").Port.Fields.Add("Label",EFlowIOType::String);
            Room.Add(E::Return).Port.Fields.Add("Receipt",EFlowIOType::String);
            Room.Link(0,1); Room.Link(1,2);
            Room.Link(2,3,"Armed"); Room.Link(2,4,"Completed");
            Room.Link(0,3,"Label","Label"); Room.Link(0,4,"Label","Receipt");

            FBuilder Parent;
            Parent.Add(E::OnOutput,"Switch","Start");
            Parent.Add(E::Counter).Threshold=1;
            Parent.Add(E::CallSubgraph).Subgraph=Room.Graph;
            Parent.Add(E::CallInput,"Log","Show").Port.Fields.Add("Receipt",EFlowIOType::String);
            Parent.Link(0,1); Parent.Link(1,2,"Reached"); Parent.Link(2,3); Parent.Link(2,3,"Receipt","Receipt");
            FFlowIOPlan Plan;
            Room.Add(E::CallSubgraph).Subgraph=Parent.Graph;
            Test->TestTrue(TEXT("A-B-A rejected"),!Parent.Graph->Compile(Plan) && Plan.Error.Contains("Recursive"));
            Room.Graph->Nodes.Pop();
            Parent.Graph->Links[2].Output="Timeout";
            Test->TestFalse(TEXT("Timeout cannot consume return data"),Parent.Graph->Compile(Plan));
            Parent.Graph->Links[2].Output="Out";
            auto* Probe=Scene.Spawn("Log","Show");
            Probe->Inputs[0].Fields=Parent.Graph->Nodes[3].Port.Fields;
            Probe->InputReceived.AddLambda([this](FName,const FFlowIOEvent& Event){
                Returns.Add(Event.Data.Fields["Receipt"].StringValue);
            });
            for (FString Name : {TEXT("West"),TEXT("East"),TEXT("Stopped"),TEXT("Silent")})
            {
                auto* Door=Scene.Spawn(FName(*Name),"Open",Room.Graph->Nodes[2].Port);
                Door->Inputs[0].Fields=Room.Graph->Nodes[3].Port.Fields;
                Door->InputReceived.AddLambda([this,Door,Name](FName,const FFlowIOEvent& Event)
                {
                    Calls.Add(Name+TEXT("/")+Event.Data.Fields["Label"].StringValue);
                    if (Name!=TEXT("Silent")) Door->EmitOutput("Opened",{});
                });
                auto& Call=Parent.Graph->Nodes[2];
                Call.Roles.Add("Door",FName(*Name));
                auto& Value=Call.Defaults.Add("Label");
                Value.Type=EFlowIOType::String;
                Value.StringValue=Name;
                Parent.Graph->Nodes[0].TargetName=FName(*(Name+TEXT("Switch")));
                auto* R=Scene.World->SpawnActor<AFlowIOGraphActor>();
                R->Graph=Parent.Graph;
                R->SetTracing(true);
                if (!Test->TestTrue(TEXT("Start parent"),R->Start())) return;
                Scene.Spawn(Parent.Graph->Nodes[0].TargetName,NAME_None,Parent.Graph->Nodes[0].Port)->EmitOutput("Start",{});
                if (Name==TEXT("Stopped")) R->Stop();
                if (Name==TEXT("Silent")) { Cancelled=R; Silent=Door; }
            }
            Test->TestTrue(TEXT("Timers have not fired"),Calls.IsEmpty());
            Scene.World->GetTimerManager().Tick(0);
        }
        bool Update() override
        {
            if (Frame==GFrameCounter) return false;
            Scene.World->GetTimerManager().Tick(.3f);
            Calls.Sort(); Returns.Sort();
            Test->TestTrue(TEXT("Scoped roles and parameters"),Calls==TArray<FString>{TEXT("East/East"),TEXT("Silent/Silent"),TEXT("West/West")});
            Test->TestTrue(TEXT("Child results"),Returns==TArray<FString>{TEXT("East"),TEXT("West")});
            if (Cancelled.IsValid() && Silent.IsValid())
            {
                Test->TestEqual(TEXT("Pending child"),Cancelled->GetWaiting().Num(),1);
                Cancelled->Stop();
                Silent->EmitOutput("Opened",{});
                Test->TestTrue(TEXT("Parent stop cancels pending subscription"),Returns.Num()==2 && Cancelled->GetWaiting().IsEmpty());
            }
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIORooms,"FlowIO.Graph.SubgraphRooms",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIORooms::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOTests::FRoomCheck(this));
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOScopeTest,"FlowIO.Streaming.Scope",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOScopeTest::RunTest(const FString&)
{
    using namespace FlowIOTests;
    FTestWorld Scene;
    FBuilder B;
    B.Add(E::Listener,"Panel","Press");
    B.Add(E::CallInput,"Door","Open");
    B.Add(E::CallInput,"WorldLog","Notify").bGlobal=true;
    B.Link(0,1);B.Link(1,2);
    auto* Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
    Runner->Scope="West";
    Runner->Graph=B.Graph;
    TestTrue(TEXT("Scoped runner"),Runner->Start());
    auto* IO=Scene.World->GetSubsystem<UFlowIOWorldSubsystem>();
    int32 Global=0,Local=0;
    Scene.Spawn("WorldLog","Notify")->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){++Global;});
    for (int Cycle=1; Cycle<=3; ++Cycle)
    {
        for (auto Scope : {"East","West"})
        {
            auto* Button=Scene.Spawn("Unbound");
            Button->Scope=Scope;
            Button->Outputs.Add(B.Graph->Nodes[0].Port);
            Button->SetTargetName("Panel");
            auto* Door=Scene.Spawn("Unbound","Open");
            Door->Scope=Scope;
            Door->SetTargetName("Door");
            Door->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){++Local;});
            Button->EmitOutput("Press",{});
            Door->GetOwner()->Destroy();
            Button->GetOwner()->Destroy();
            TestTrue(TEXT("Unload clears both addresses"),IO->FindTargets("Panel",Scope).IsEmpty() && IO->FindTargets("Door",Scope).IsEmpty());
        }
        TestTrue(TEXT("One local plus one global"),Global==Cycle && Local==Cycle);
    }
    return true;
}

namespace FlowIOTests
{
    class FLateDelivery : public IAutomationLatentCommand
    {
        FAutomationTestBase* Test;
        FTestWorld Scene;
        int Calls=0, States=0, Timeouts=0, Phase=0;
        uint64 Frame=GFrameCounter;
        AFlowIOGraphActor* Runner;
        UFlowIOComponent* Button;
        UFlowIOComponent* Door;
    public:
        explicit FLateDelivery(FAutomationTestBase* T):Test(T)
        {
            Scene.World->GetTimerManager().Tick(0);
            FBuilder B;
            B.Add(E::OnOutput,"Switch","Press");
            auto& Set=B.Add(E::CallInput,"Doors","SetOpen");
            Set.DeliveryMode=EFlowIODeliveryMode::RememberState;
            Set.Port.Fields.Add("Open",EFlowIOType::Bool);
            Set.Defaults.Add("Open").BoolValue=true;
            B.Link(0,1);
            FFlowIOPlan Plan;
            Test->TestFalse(TEXT("Reject unsafe retention"),B.Graph->Compile(Plan));
            Set.Port.bIdempotent=true;
            B.Add(E::CallInput,"Doors","Open");
            auto& Late=B.Add(E::CallInput,"Doors","Ring");
            Late.DeliveryMode=EFlowIODeliveryMode::WaitForTarget;
            Late.Lifetime=1;
            B.Add(E::CallInput,"Log","Timeout");
            B.Link(1,2); B.Link(2,3); B.Link(3,4,"Timeout");
            Button=Scene.Spawn("Switch",NAME_None,B.Graph->Nodes[0].Port);
            Scene.Spawn("Log","Timeout")->InputReceived.AddLambda([this](FName,const FFlowIOEvent&){++Timeouts;});
            Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
            Runner->Graph=B.Graph;
            Runner->SetTracing(true);
            Test->TestTrue(TEXT("Start delivery"),Runner->Start());
            auto* IO=Scene.World->GetSubsystem<UFlowIOWorldSubsystem>();
            FFlowIOEvent Closed;
            Closed.Data.Fields.Add("Open").BoolValue=false;
            IO->Remember({},"Doors","SetOpen",Closed,20);
            Button->EmitOutput("Press",{});
            Scene.Spawn("Doors","Other");
            Door=Scene.Spawn("Doors","Ring");
            Door->Inputs.Add(B.Graph->Nodes[1].Port);
            Door->Inputs.AddDefaulted_GetRef().Id="Open";
            Door->InputReceived.AddLambda([this](FName Port,const FFlowIOEvent& Event)
            {
                if (Port=="SetOpen" && Event.Data.Fields.FindChecked("Open").BoolValue) ++States;
                else if (Port=="Ring") ++Calls;
                else Test->AddError(TEXT("Unexpected replay"));
            });
        }
        virtual bool Update() override
        {
            if (Frame==GFrameCounter) return false;
            Frame=GFrameCounter;
            Scene.World->GetTimerManager().Tick(Phase ? 2 : .1f);
            if (Phase++==0)
            {
                Test->TestTrue(TEXT("Late state and command once"),States==1 && Calls==1 && Runner->GetWaiting().IsEmpty());
                Door->GetOwner()->Destroy();
                Button->EmitOutput("Press",{});
                return false;
            }
            if (Phase==2)
            {
                Test->TestTrue(TEXT("Incompatible recipient times out"),Timeouts==1 && Runner->GetWaiting().IsEmpty());
                Button->EmitOutput("Press",{});
                Runner->Stop();
                Test->TestTrue(TEXT("Cancel state"),Scene.World->GetSubsystem<UFlowIOWorldSubsystem>()->ForgetState({},"Doors","SetOpen"));
                return false;
            }
            Test->TestTrue(TEXT("Stop cancels"),Timeouts==1 && Calls==1 && Runner->GetWaiting().IsEmpty());
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOLate,"FlowIO.Streaming.Delivery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOLate::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOTests::FLateDelivery(this));
    return true;
}

namespace FlowIOTests
{
    class FSaveCheck final : public IAutomationLatentCommand
    {
        FAutomationTestBase* Test;
        FTestWorld Scene;
        AFlowIOGraphActor* Runner;
        UFlowIOComponent *Switch, *First, *Second;
        uint64 Frame=GFrameCounter;
        int Phase=0;
        TArray<FName> Calls;
    public:
        explicit FSaveCheck(FAutomationTestBase* T):Test(T)
        {
            Scene.World->GetTimerManager().Tick(0);
            FBuilder Room;
            Room.Add(E::Entry);
            Room.Add(E::Timer).Seconds=1;
            Room.Add(E::Return);
            Room.Link(0,1); Room.Link(1,2);
            FBuilder B;
            auto& Vars=B.Graph->Variables;
            Vars.SetNum(2);
            Vars[0].Name="Keep";
            Vars[0].bSaveGame=true;
            Vars[1].Name="Reset";
            B.Add(E::OnOutput,"Switch","Start").Port.Fields.Add("Label",EFlowIOType::String);
            B.Add(E::Sequence).Branches=6;
            B.Add(E::Delay).Seconds=1;
            B.Add(E::CallInput,"Log","Delay").Port.Fields.Add("Label",EFlowIOType::String);
            B.Add(E::Counter).Threshold=2;
            B.Add(E::CallInput,"Log","Count");
            B.Add(E::CallSubgraph).Subgraph=Room.Graph;
            B.Add(E::CallInput,"Log","Child");
            auto& Wait=B.Add(E::WaitForOutput,"Door","Opened");
            Wait.WaitMode=EFlowIOWait::All;
            Wait.Seconds=4;
            B.Add(E::CallInput,"Log","Ack");
            B.Add(E::CallInput,"Log","Armed");
            for (int I=0;I<2;++I)
            {
                auto& Set=B.Add(E::Set);
                Set.Variable=Vars[I].Id;
                Set.Defaults.Add("Value").BoolValue=true;
            }
            B.Add(E::CallInput,"Late","Ring").DeliveryMode=EFlowIODeliveryMode::WaitForTarget;
            B.Link(0,1); B.Link(1,2,"Then 1"); B.Link(2,3); B.Link(0,3,"Label","Label");
            B.Link(1,4,"Then 2"); B.Link(4,5,"Reached"); B.Link(1,6,"Then 3"); B.Link(6,7);
            B.Link(1,8,"Then 4"); B.Link(8,9,"Completed"); B.Link(8,10,"Armed");
            B.Link(1,11,"Then 5"); B.Link(11,12); B.Link(1,13,"Then 6");
            Switch=Scene.Spawn("Switch",NAME_None,B.Graph->Nodes[0].Port);
            Switch->PersistentId="Button01";
            First=Scene.Spawn("Door",NAME_None,B.Graph->Nodes[8].Port);
            Second=Scene.Spawn("Door",NAME_None,B.Graph->Nodes[8].Port);
            First->PersistentId="A"; Second->PersistentId="B";
            auto* Log=Scene.Spawn("Log");
            for (int I : {3,5,7,9,10}) Log->Inputs.Add(B.Graph->Nodes[I].Port);
            Log->InputReceived.AddLambda([this](FName Name,const FFlowIOEvent& Event)
            {
                Calls.Add(Name);
                if (Name=="Delay") Test->TestTrue(TEXT("Value survives missing source"),
                    Event.Data.Fields["Label"].StringValue==TEXT("original") && !Event.Source.IsValid());
            });
            Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
            Runner->PersistentId="RoomLogic";
            Runner->Graph=B.Graph;
            Runner->SetTracing(true);
            Test->TestTrue(TEXT("Start save test"),Runner->Start());
            Press();
            First->EmitOutput("Opened",{});
        }
        void Press()
        {
            FFlowIOPayload Data;
            auto& V=Data.Fields.Add("Label");
            V.Type=EFlowIOType::String;
            V.StringValue=TEXT("original");
            Switch->EmitOutput("Start",Data);
        }
        bool Update() override
        {
            if (Frame==GFrameCounter) return false;
            Frame=GFrameCounter;
            Scene.World->GetTimerManager().Tick(Phase==0?.45f:Phase==1?.25f:.35f);
            if (Phase++==0)
            {
                auto* IO=Scene.World->GetSubsystem<UFlowIOWorldSubsystem>();
                auto* Snapshot=IO->CaptureSave();
                TArray<uint8> Bytes;
                if (!Snapshot || Snapshot->Graphs.Num()!=1 || !UGameplayStatics::SaveGameToMemory(Snapshot,Bytes))
                {
                    Test->AddError(TEXT("Capture failed"));
                    return true;
                }
                auto* Copy=Cast<UFlowIOSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
                if (!Copy || Copy->Graphs.Num()!=1 || Copy->Graphs[0].Frames.Num()!=2)
                {
                    Test->AddError(TEXT("Missing child frame"));
                    return true;
                }
                Copy->FormatVersion=2;
                Test->TestFalse(TEXT("Reject unknown format"),IO->RestoreSave(Copy));
                Copy->FormatVersion=1;
                auto& Deleted=Copy->Graphs[0].Frames[0].Pending.AddDefaulted_GetRef();
                Deleted.Node=FGuid::NewGuid();
                Deleted.Seconds=1;
                Switch->GetOwner()->Destroy();
                Runner->Graph->Variables[0].Name="Renamed";
                for (int I=0;I<3;++I) Test->TestTrue(TEXT("Reload"),IO->RestoreSave(Copy));
                Test->TestTrue(TEXT("Deleted node diagnostic"),Runner->LastError.Contains(Deleted.Node.ToString()));
                FFlowIOValue V;
                Test->TestTrue(TEXT("Retain by GUID"),Runner->ReadVariable("Renamed",V) && V.BoolValue);
                Test->TestTrue(TEXT("Reset transient"),Runner->ReadVariable("Reset",V) && !V.BoolValue);
                First->EmitOutput("Opened",{});
                Test->TestTrue(TEXT("No duplicate Armed or ack"),Calls==TArray<FName>{"Armed"});
                Second->EmitOutput("Opened",{});
                Scene.Spawn("Late","Ring")->InputReceived.AddLambda([this](FName N,const FFlowIOEvent&){Calls.Add(N);});
                return false;
            }
            if (Phase==2)
            {
                Test->TestTrue(TEXT("Outstanding ack and target only"),Calls==TArray<FName>{"Armed","Ack","Ring"});
                return false;
            }
            Test->TestTrue(TEXT("Resume both remaining timers exactly once"),Calls.Num()==5 && Calls.Contains("Delay") &&
                Calls.Contains("Child") && Runner->GetWaiting().IsEmpty());
            Switch=Scene.Spawn("Switch",NAME_None,Runner->Graph->Nodes[0].Port);
            Press();
            Test->TestTrue(TEXT("One subscription and restored counter"),Calls.Num()==8 && Calls.Contains("Count"));
            Runner->Stop();
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOSaveCheck,"FlowIO.Streaming.Save",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOSaveCheck::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOTests::FSaveCheck(this));
    return true;
}

namespace FlowIOTests
{
    class FMissionRuntime final : public IAutomationLatentCommand
    {
        FAutomationTestBase* T;
        FTestWorld Scene;
        FBuilder B;
        AFlowIOGraphActor* Runner;
        UFlowIOComponent *Switch, *Control;
        int32 Starts=0,Changes=0;
        TArray<int32> Values;
        uint64 Frame=GFrameCounter;
        int Phase=0;

        void Press(int32 X)
        {
            FFlowIOPayload Data;
            auto& V=Data.Fields.Add("Number");
            V.Type=EFlowIOType::Integer;
            V.IntValue=X;
            Switch->EmitOutput("Press",Data);
        }
    public:
        explicit FMissionRuntime(FAutomationTestBase* Test):T(Test)
        {
            Scene.World->GetTimerManager().Tick(0);
            B.Graph->MissionStates={"Intro","Secure"};
            B.Add(E::OnGraphStart);
            B.Add(E::CallInput,"Log","Started");
            auto& Button=B.Add(E::Listener,"Panel","Press");
            Button.bInitiallyEnabled=false;
            Button.Port.Fields.Add("Number",EFlowIOType::Integer);
            B.Add(E::CallEvent);
            B.Add(E::CustomEvent,NAME_None,"Send").Port.Fields.Add("Number",EFlowIOType::Integer);
            B.Graph->Nodes[3].Reference=B.Graph->Nodes[4].Id;
            B.Add(E::Delay).Seconds=.4f;
            B.Add(E::CallInput,"Log","Result").Port.Fields.Add("Number",EFlowIOType::Integer);
            B.Add(E::OnOutput,"Control","Enable");
            B.Add(E::EnableListener).Reference=B.Graph->Nodes[2].Id;
            B.Add(E::SetMissionState).Stage="Secure";
            B.Add(E::OnStateChanged);
            B.Add(E::CallInput,"Log","Change");
            B.Add(E::OnOutput,"Control","Disable");
            B.Add(E::DisableListener).Reference=B.Graph->Nodes[2].Id;
            B.Link(0,1);B.Link(2,3);B.Link(2,3,"Number","Number");
            B.Link(4,5);B.Link(5,6);B.Link(4,6,"Number","Number");
            B.Link(7,8);B.Link(8,9);B.Link(10,11);B.Link(12,13);
            FFlowIOPlan Plan;
            auto& Nodes=B.Graph->Nodes;
            Nodes[4].Port.Id=NAME_None;
            T->TestFalse(TEXT("Reject empty event name"),B.Graph->Compile(Plan));
            Nodes[4].Port.Id="Renamed";
            B.Add(E::CustomEvent,NAME_None,"Renamed");
            T->TestFalse(TEXT("Reject duplicate event"),B.Graph->Compile(Plan));
            Nodes.Pop();
            Nodes[4].Port.Fields.Add("In",EFlowIOType::Bool);
            T->TestFalse(TEXT("Reject reserved field"),B.Graph->Compile(Plan));
            Nodes[4].Port.Fields.Remove("In");
            Nodes[4].Port.Fields["Number"]=EFlowIOType::String;
            T->TestFalse(TEXT("Reject stale argument type"),B.Graph->Compile(Plan));
            Nodes[4].Port.Fields["Number"]=EFlowIOType::Integer;
            Nodes[3].Reference.Invalidate();
            T->TestFalse(TEXT("Reject dangling caller"),B.Graph->Compile(Plan));
            Nodes[3].Reference=Nodes[4].Id;
            B.Graph->Links[3].To=Nodes[3].Id;
            T->TestTrue(TEXT("Reject immediate recursive event"),!B.Graph->Compile(Plan) && Plan.Error.Contains(TEXT("Execution loop")));
            B.Graph->Links[3].To=Nodes[5].Id;
            auto* Log=Scene.Spawn("Log");
            for (int I:{1,6,11}) Log->Inputs.Add(Nodes[I].Port);
            Log->InputReceived.AddLambda([this](FName Name,const FFlowIOEvent& Event)
            {
                if (Name=="Started") ++Starts;
                if (Name=="Change") ++Changes;
                if (Name=="Result") Values.Add(Event.Data.Fields["Number"].IntValue);
            });
            Control=Scene.Spawn("Control",{},Nodes[7].Port);
            Control->Outputs.Add(Nodes[12].Port);
            Switch=Scene.Spawn("Panel",{},Nodes[2].Port);
            Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
            Runner->Graph=B.Graph;
            Runner->PersistentId="MissionTest";
            Runner->SetTracing(true);
            T->TestTrue(TEXT("Start with renamed event"),Runner->Start() && Runner->Start());
            Press(0);
        }
        bool Update() override
        {
            if (Frame==GFrameCounter) return false;
            Frame=GFrameCounter;
            Scene.World->GetTimerManager().Tick(.55f);
            auto* IO=Scene.World->GetSubsystem<UFlowIOWorldSubsystem>();
            if (Phase++==0)
            {
                T->TestTrue(TEXT("Fresh start only"),Starts==1 && Values.IsEmpty() && Runner->MissionState=="Intro");
                auto* Peer=Scene.World->SpawnActor<AFlowIOGraphActor>();
                Peer->Graph=B.Graph;
                Peer->SetTracing(true);
                Peer->Start();
                Control->EmitOutput("Enable",{});
                Control->EmitOutput("Enable",{});
                Control->EmitOutput("Disable",{});
                Switch->GetOwner()->Destroy();
                Switch=Scene.Spawn("Panel",{},B.Graph->Nodes[2].Port);
                Press(0);
                T->TestTrue(TEXT("No late binding while disabled"),Runner->GetWaiting().IsEmpty());
                Peer->Stop();
                Peer->Scope="Other";
                Peer->Start();
                Press(0);
                Control->EmitOutput("Enable",{});
                Press(10); Press(20);
                T->TestTrue(TEXT("Local activation isolation"),Peer->GetWaiting().IsEmpty() && Runner->GetWaiting().Num()==2);
                Peer->Stop();
                auto* Save=IO->CaptureSave();
                T->TestTrue(TEXT("Restore delayed local activations"),IO->RestoreSave(Save));
                return false;
            }
            if (Phase==2)
            {
                Values.Sort();
                T->TestTrue(TEXT("One transition per instance and original data"),Changes==2 && Starts==1 &&
                    Runner->MissionState=="Secure" && Values==TArray<int32>{10,20});
                Press(30);
                T->TestEqual(TEXT("Restored listener bound once"),Runner->GetWaiting().Num(),1);
                Control->EmitOutput("Disable",{});
                auto* Save=IO->CaptureSave();
                B.Graph->MissionStates={"Intro","Secure","Final"};
                if (Save && Save->Graphs.Num()) Save->Graphs[0].Frames[0].MissionState="Removed";
                T->TestTrue(TEXT("Deleted stage diagnostic"),IO->RestoreSave(Save) && Runner->LastError.Contains("Removed"));
                Press(40);
                T->TestEqual(TEXT("Disabled stays disabled"),Runner->GetWaiting().Num(),1);
                Runner->Stop();
                Runner->Start();
                return false;
            }
            T->TestTrue(TEXT("Restart reinitializes and cancels pending calls"),Starts==2 && Values.Num()==2 && Runner->MissionState=="Intro");
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIORecipientTest,"FlowIO.Integration.Recipients",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIORecipientTest::RunTest(const FString&)
{
    using namespace FlowIOTests;
    FTestWorld Scene;
    FBuilder B;
    B.Add(E::OnOutput,"Doors","Signal");
    B.Add(E::CallInput,"Doors","Open");
    B.Link(0,1);
    auto& Call=B.Graph->Nodes[1];
    auto* West=Scene.Spawn("Doors","Open",B.Graph->Nodes[0].Port);
    auto* East=Scene.Spawn("Doors","Open");
    auto* Other=Scene.Spawn("Other","Open");
    West->RecipientTags.AddTag(TAG_FlowIOTestAlarm);
    Other->RecipientTags.AddTag(TAG_FlowIOTestAlarm);
    TArray<FString> Calls;
    West->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){Calls.Add("W");});
    East->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){Calls.Add("E");});
    Other->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){Calls.Add("Other");});
    auto* Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
    Runner->Graph=B.Graph;
    auto Check=[&](EFlowIORecipient Mode,AActor* Who,const TCHAR* Expected)
    {
        Calls.Reset();
        Call.Recipient=Mode;
        if (!TestTrue(TEXT("Start recipient graph"),Runner->Start())) return;
        West->EmitOutput("Signal",{},Who);
        Calls.Sort();
        TestEqual(TEXT("Only addressed recipients"),FString::Join(Calls,TEXT("")),FString(Expected));
        if (Calls.IsEmpty()) TestTrue(TEXT("No broadcast fallback"),Runner->LastError.Contains("NoTargets"));
        Runner->Stop();
    };
    Check(EFlowIORecipient::Group,nullptr,TEXT("EW"));
    FFlowIOPlan Plan;
    Call.Recipient=EFlowIORecipient::Tagged;
    TestFalse(TEXT("Reject empty tag"),B.Graph->Compile(Plan));
    Call.RequiredTag=TAG_FlowIOTestAlarm;
    Check(EFlowIORecipient::Tagged,nullptr,TEXT("W"));
    Call.RequiredTag=TAG_FlowIOTestAlarm.GetTag().RequestDirectParent();
    Check(EFlowIORecipient::Tagged,nullptr,TEXT(""));
    Check(EFlowIORecipient::Source,East->GetOwner(),TEXT("W"));
    Check(EFlowIORecipient::Instigator,East->GetOwner(),TEXT("E"));
    Check(EFlowIORecipient::Instigator,nullptr,TEXT(""));
    Check(EFlowIORecipient::Instigator,Other->GetOwner(),TEXT(""));
    Call.DeliveryMode=EFlowIODeliveryMode::WaitForTarget;
    TestFalse(TEXT("No implicit widening during late delivery"),B.Graph->Compile(Plan));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOControlDataPins,"FlowIO.Graph.ControlDataPins",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOControlDataPins::RunTest(const FString&)
{
    using namespace FlowIOTests;
    FTestWorld Scene;
    FBuilder B;
    auto& Pulse=B.Add(E::OnOutput,"Switch","Pulse");
    Pulse.Port.Fields.Add("Limit",EFlowIOType::Integer);
    Pulse.Port.Fields.Add("Duration",EFlowIOType::Float);
    auto* Switch=Scene.Spawn("Switch",{},Pulse.Port);
    B.Add(E::Delay).Seconds=10;
    B.Add(E::Counter).Threshold=5;
    B.Add(E::CallInput,"Door","Open");
    B.Link(0,1); B.Link(0,1,"Duration","Seconds");
    B.Link(1,2); B.Link(0,2,"Limit","Threshold");
    B.Link(2,3,"Reached");
    int32 Opens=0;
    auto* Door=Scene.Spawn("Door","Open");
    Door->InputReceived.AddLambda([&](FName,const FFlowIOEvent&){++Opens;});
    auto* Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
    Runner->Graph=B.Graph;
    if (!TestTrue(TEXT("Start"),Runner->Start())) return false;
    FFlowIOPayload Data;
    auto& Limit=Data.Fields.Add("Limit");
    Limit.Type=EFlowIOType::Integer;
    Limit.IntValue=2;
    auto& Duration=Data.Fields.Add("Duration");
    Duration.Type=EFlowIOType::Float;
    Duration.FloatValue=-1;
    Switch->EmitOutput("Pulse",Data);
    TestTrue(TEXT("Invalid duration is rejected"),Runner->LastError.Contains(TEXT("Seconds")));
    Duration.FloatValue=0;
    Switch->EmitOutput("Pulse",Data);
    TestEqual(TEXT("One pulse"),Opens,0);
    Switch->EmitOutput("Pulse",Data);
    TestEqual(TEXT("Connected zero delay and threshold two override literals"),Opens,1);
    Runner->Stop();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOListenerPinsTest,"FlowIO.Mission.ListenerPins",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOListenerPinsTest::RunTest(const FString&)
{
    using namespace FlowIOTests;
    FTestWorld Scene;
    FBuilder B;
    B.Add(E::OnOutput,"Switch","Arm").Port.Fields.Add("Step",EFlowIOType::Integer);
    auto& Listener=B.Add(E::Listener,"Zone","Entered");
    Listener.bStartByPin=true;
    Listener.PassOutputs=2;
    Listener.Port.Fields.Add("Count",EFlowIOType::Integer);
    auto& Exit=Listener.AdditionalEvents.AddDefaulted_GetRef();
    Exit.Id="Exited";
    Exit.Fields.Add("Count",EFlowIOType::Integer);
    B.Add(E::CallInput,"Log","First").Port.Fields.Add("Value",EFlowIOType::Integer);
    B.Add(E::CallInput,"Log","Second");
    B.Add(E::CallInput,"Log","Arrival").Port.Fields.Add("Value",EFlowIOType::Integer);
    B.Add(E::CallInput,"Log","Departure").Port.Fields.Add("Value",EFlowIOType::Integer);
    B.Add(E::OnOutput,"Switch","Disarm");
    B.Link(0,1,"Out","Start");
    B.Link(1,2,"Pass 1"); B.Link(0,2,"Step","Value");
    B.Link(1,3,"Pass 2");
    B.Link(1,4); B.Link(1,4,"Count","Value");
    B.Link(1,5,"Event Exited"); B.Link(1,5,"Exited.Count","Value");
    B.Link(6,1,"Out","Stop");
    auto& Nodes=B.Graph->Nodes;
    FFlowIOPlan Plan;
    if (!TestTrue(TEXT("Independent event scopes"),B.Graph->Compile(Plan))) return false;
    auto& Wire=B.Graph->Links[7];
    Wire.Output="Count";
    TestFalse(TEXT("Reject a field from the other event"),B.Graph->Compile(Plan));
    Wire.Output="Exited.Count";
    auto& PassData=B.Graph->Links[2];
    PassData.From=Nodes[1].Id; PassData.Output="Count";
    TestFalse(TEXT("Cannot read an event before it arrives"),B.Graph->Compile(Plan));
    PassData.From=Nodes[0].Id; PassData.Output="Step";
    Nodes[1].AdditionalEvents[0].Id="Entered";
    TestTrue(TEXT("No duplicate listener ports"),!B.Graph->Compile(Plan) && Plan.Error.Contains(TEXT("distinct")));
    Nodes[1].AdditionalEvents[0].Id="Exited";
    auto* Control=Scene.Spawn("Switch",{},Nodes[0].Port);
    Control->Outputs.Add(Nodes[6].Port);
    auto CreateZone=[&]()
    {
        auto* C=Scene.Spawn("Zone",{},Nodes[1].Port);
        C->Outputs.Add(Nodes[1].AdditionalEvents[0]);
        return C;
    };
    auto* Zone=CreateZone();
    auto* Log=Scene.Spawn("Log");
    for (int32 I=2;I<=5;++I) Log->Inputs.Add(Nodes[I].Port);
    TArray<FString> Calls;
    Log->InputReceived.AddLambda([&](FName Name,const FFlowIOEvent& Event)
    {
        Calls.Add(Name.ToString()+FString::FromInt(Event.Data.Fields.FindRef("Value").IntValue));
    });
    auto* Runner=Scene.World->SpawnActor<AFlowIOGraphActor>();
    Runner->Graph=B.Graph;
    Runner->PersistentId="PinTest";
    if (!TestTrue(TEXT("Start"),Runner->Start())) return false;
    auto Payload=[](FName Field,int32 Number)
    {
        FFlowIOPayload Data;
        auto& Value=Data.Fields.Add(Field);
        Value.Type=EFlowIOType::Integer;
        Value.IntValue=Number;
        return Data;
    };
    Zone->EmitOutput("Entered",Payload("Count",1));
    Zone->EmitOutput("Exited",Payload("Count",2));
    TestTrue(TEXT("Dormant until Start"),Calls.IsEmpty());
    Control->EmitOutput("Arm",Payload("Step",7));
    Control->EmitOutput("Arm",Payload("Step",8));
    TestTrue(TEXT("Pass order and original context"),Calls==TArray<FString>{"First7","Second0","First8","Second0"});
    Calls.Reset();
    Zone->EmitOutput("Entered",Payload("Count",11));
    Zone->EmitOutput("Exited",Payload("Count",12));
    auto* IO=Scene.World->GetSubsystem<UFlowIOWorldSubsystem>();
    TestTrue(TEXT("Reload active subscriptions"),IO->RestoreSave(IO->CaptureSave()));
    Zone->EmitOutput("Exited",Payload("Count",13));
    TestTrue(TEXT("Per-port dispatch, no replay or duplicate"),Calls==TArray<FString>{"Arrival11","Departure12","Departure13"});
    Control->EmitOutput("Disarm",{});
    Zone->EmitOutput("Entered",Payload("Count",14));
    auto* Late=CreateZone();
    Late->EmitOutput("Exited",Payload("Count",15));
    TestEqual(TEXT("Stop detaches current and late targets"),Calls.Num(),3);
    Control->EmitOutput("Arm",Payload("Step",9));
    Late->EmitOutput("Exited",Payload("Count",16));
    TestTrue(TEXT("Rearm late target once"),Calls.Num()==6 && Calls.Last()=="Departure16");
    Runner->Stop();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOMissionTest,"FlowIO.Mission.Runtime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOMissionTest::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOTests::FMissionRuntime(this));
    return true;
}
#endif
