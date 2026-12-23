#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "FlowIOBridgeNodes.h"
#include "FlowAsset.h"
#include "FlowIOComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOBridgeRoundTrip,"FlowIO.Integration.FlowGraph.RoundTrip",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOBridgeRoundTrip::RunTest(const FString&)
{
    auto* World=UWorld::CreateWorld(EWorldType::Game,false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->InitializeActorsForPlay(FURL());
    World->GetWorldSettings()->NotifyBeginPlay();
    auto* Owner=World->SpawnActor<AActor>();
    auto* Door=NewObject<UFlowIOComponent>(World->SpawnActor<AActor>());
    Door->SetTargetName("FactoryDoors");
    Door->Inputs.AddDefaulted_GetRef().Id="Open";
    Door->Inputs.AddDefaulted_GetRef().Id="Confirm";
    Door->Outputs.AddDefaulted_GetRef().Id="OnOpened";
    Door->Outputs.AddDefaulted_GetRef().Id="Other";
    Door->RegisterComponent();
    int32 Opens=0,Replies=0;
    Door->InputReceived.AddLambda([&](FName Port,const FFlowIOEvent& Event)
    {
        TestTrue(TEXT("Flow owner supplies source"),Event.Source.Get()==Owner);
        if (Port=="Open")
        {
            ++Opens;
            Door->EmitOutput("OnOpened",{});
        }
        else if (Port=="Confirm") ++Replies;
    });

    // A real FlowGraph asset instance, with no editor or level asset required.
    auto* Template=NewObject<UFlowAsset>();
    auto* Wait=NewObject<UFlowNode_WaitFlowIO>(Template);
    auto* Send=NewObject<UFlowNode_SendFlowIO>(Template);
    auto* Confirm=NewObject<UFlowNode_SendFlowIO>(Template);
    const auto WaitId=FGuid::NewGuid(),SendId=FGuid::NewGuid(),ConfirmId=FGuid::NewGuid();
    Template->RegisterNode(WaitId,Wait);
    Template->RegisterNode(SendId,Send);
    Template->RegisterNode(ConfirmId,Confirm);
    Wait->TargetName=Send->TargetName=Confirm->TargetName="FactoryDoors";
    Wait->Output="OnOpened";
    Send->Input="Open";
    Confirm->Input="Confirm";
    Wait->SetConnections({{"Armed",{SendId,"In"}},{"Received",{ConfirmId,"In"}}});
    // A bad wire back to Send must not start another delivery in this frame.
    Confirm->SetConnections({{"Sent",{SendId,"In"}}});
    auto MakeInstance=[&]()
    {
        auto* Instance=NewObject<UFlowAsset>(GetTransientPackage(),UFlowAsset::StaticClass(),NAME_None,RF_Transient,Template);
        Instance->InitializeInstance(Owner,*Template);
        Template->AddInstance(Instance);
        return Instance;
    };
    auto Stop=[](UFlowAsset* Instance)
    {
        Instance->FinishFlowInstance(EFlowFinishPolicy::Abort);
        Instance->DeinitializeInstance();
    };
    auto* First=MakeInstance();
    First->TriggerInput(WaitId,"Start",{});
    TestTrue(TEXT("One Open, synchronous OnOpened and feedback suppressed"),Opens==1 && Replies==1);
    TestTrue(TEXT("One-shot subscription completed"),First->GetActiveNodes().IsEmpty());
    Door->EmitOutput("OnOpened",{});
    TestEqual(TEXT("No repeated acknowledgement"),Replies,1);
    Stop(First);

    Wait->SetConnections({{"Received",{ConfirmId,"In"}}});
    Confirm->SetConnections({});
    for (int32 Mode=0;Mode<3;++Mode)
    {
        auto* Instance=MakeInstance();
        Instance->TriggerInput(WaitId,"Start",{});
        Instance->TriggerInput(WaitId,"Start",{});
        Door->EmitOutput("Other",{});
        TestTrue(TEXT("Only matching output completes Wait"),Instance->GetActiveNodes().Num()==1);
        if (Mode==0) Instance->TriggerInput(WaitId,"Cancel",{});
        if (Mode==1) Instance->FinishFlowInstance(EFlowFinishPolicy::Abort);
        Door->EmitOutput("OnOpened",{});
        TestEqual(TEXT("Cancel and abort detach, next instance receives once"),Replies,Mode==2 ? 2 : 1);
        TestTrue(TEXT("No active node remains"),Instance->GetActiveNodes().IsEmpty());
        Stop(Instance);
    }
    // Load the shipped example in a fresh editor process and execute its actual Start pin.
    auto* Example=LoadObject<UFlowAsset>(nullptr,TEXT("/FlowIOBridge/Examples/FG_FactoryBridge.FG_FactoryBridge"));
    if (TestNotNull(TEXT("Bundled FlowGraph example"),Example))
    {
        Template=Example;
        auto* Demo=MakeInstance();
        Demo->StartFlow();
        TestTrue(TEXT("Saved graph opened the door and finished"),Opens==2 && Demo->GetActiveNodes().IsEmpty());
        Stop(Demo);
        Door->SetTargetName("Unrelated");
        auto* Missing=MakeInstance();
        Missing->StartFlow();
        TestTrue(TEXT("Send failure does not leave a dangling wait"),Opens==2 && Missing->GetActiveNodes().IsEmpty());
        Stop(Missing);
    }
    World->EndPlay(EEndPlayReason::Quit);
    GEngine->DestroyWorldContext(World);
    World->DestroyWorld(false);
    return true;
}
#endif
