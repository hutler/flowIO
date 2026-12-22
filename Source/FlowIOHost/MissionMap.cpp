#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "MissionDemo.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "Tests/AutomationEditorCommon.h"

namespace MissionMap
{
    static void Populate(UFlowIOGraph* Graph)
    {
        using E=EFlowIOOp;
        Graph->MissionStates={"Standby","Infiltration","Secure","Extraction","Complete"};
        auto& V=Graph->Variables.AddDefaulted_GetRef();
        V.Name="FactoryCleared";
        V.bSaveGame=true;
        const auto Cleared=V.Id;
        auto& ZoneEvent=Graph->Variables.AddDefaulted_GetRef();
        ZoneEvent.Name="LastZoneEvent";
        ZoneEvent.Initial.Type=EFlowIOType::Name;
        const auto ZoneEventId=ZoneEvent.Id;
        auto& Time=Graph->Variables.AddDefaulted_GetRef();
        Time.Name="EvacDelay";
        Time.Initial.Type=EFlowIOType::Float;
        Time.Initial.FloatValue=2.f;
        Graph->Bookmarks.Add({TEXT("01    Interaction"),FVector2f(-40,-20),.85f});
        Graph->Bookmarks.Add({TEXT("02    Squad"),FVector2f(720,-20),.85f});
        Graph->Bookmarks.Add({TEXT("03    Evacuation"),FVector2f(2050,-20),.85f});
        Graph->Nodes.Reserve(32);
        auto Add=[&](E Op,int X,int Y,FName Target=NAME_None,FName Port=NAME_None)->FFlowIONode&
        {
            auto& N=Graph->Nodes.AddDefaulted_GetRef();
            N.Op=Op;
            N.Position=FIntPoint(X,Y);
            N.TargetName=Target;
            N.Port.Id=Port;
            return N;
        };
        auto Wire=[&](int From,int To,FName Out="Out",FName In="In")
        {
            Graph->Links.Add({Graph->Nodes[From].Id,Out,Graph->Nodes[To].Id,In});
        };
        // The middle row is a continuous execution path. Pass outputs run above it.
        Add(E::OnGraphStart,0,350);                                                // 0
        auto& Panel=Add(E::Listener,210,310,"MainButton","OnInteracted");
        Panel.bStartByPin=true;
        Panel.PassOutputs=2;
        Panel.ListenerClass=UInteractiveObjectListener::StaticClass();
        Add(E::SetMissionState,570,0).Stage="Infiltration";
        Add(E::Set,570,140).Variable=Cleared;
        Add(E::DoOnce,570,360);
        Wire(0,1,"Out","Start");
        Wire(1,2,"Pass 1"); Wire(1,3,"Pass 2"); Wire(1,4);

        auto& Squad=Add(E::Listener,835,360,"Alpha","OnMemberCountChanged");      // 5
        Squad.ListenerClass=USquadListener::StaticClass();
        Squad.bStartByPin=true;
        Squad.Port.Fields.Add("CurrentCount",EFlowIOType::Integer);
        Squad.Port.Fields.Add("PreviousCount",EFlowIOType::Integer);
        Add(E::SetMissionState,1240,140).Stage="Secure";
        Add(E::Compare,1240,540).Comparison=EFlowIOCompare::Equal;
        Add(E::Branch,1510,384);
        Add(E::DisableListener,1735,384).Reference=Squad.Id;
        Wire(4,5,"Out","Start"); Wire(5,6,"Pass 1");
        Wire(5,7,"CurrentCount","A");Wire(5,8);Wire(7,8,"Result","Condition");
        Wire(8,9,"True");

        auto& Mark=Add(E::Set,2065,384);                                          // 10
        Mark.Variable=Cleared;
        Mark.Defaults.Add("Value").BoolValue=true;
        Add(E::CallInput,2300,384,"FactoryDoors","Open");
        Add(E::Timer,2550,384).Seconds=10; // Connected EvacDelay overrides this fallback.
        auto& Zone=Add(E::Listener,2840,384,"EvacZone","Entered");
        Zone.bStartByPin=true;
        Zone.ListenerClass=UMissionTriggerListener::StaticClass();
        Zone.AdditionalEvents.AddDefaulted_GetRef().Id="Exited";
        Add(E::Get,3175,525).Variable=Cleared;                                     // 14
        Add(E::Branch,3425,410);
        Add(E::SetMissionState,3655,410).Stage="Complete";
        Add(E::SetMissionState,3200,140).Stage="Extraction";
        Add(E::Set,3210,700).Variable=ZoneEventId;
        Add(E::Get,2275,595).Variable=Time.Id;                                     // 19
        Wire(9,10); Wire(10,11); Wire(11,12); Wire(19,12,"Value","Seconds");
        Wire(12,13,"Out","Start"); Wire(13,17,"Pass 1");
        Wire(13,15); Wire(14,15,"Value","Condition"); Wire(15,16,"True");
        Wire(13,18,"Event Exited"); Wire(13,18,"Event Name","Value");
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMissionMapAssets,"FlowIO.Mission.Assets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMissionMapAssets::RunTest(const FString&)
{
    const FString Root=TEXT("/Game/FlowIOExamples/");
    const FString Name=Root+TEXT("FG_Mission_01");
    const FString Level=Root+TEXT("Mission_01");
    bool Create=FParse::Param(FCommandLine::Get(),TEXT("FlowIOCreateMission"));
    UFlowIOGraph* Graph=nullptr;
    if (FPackageName::DoesPackageExist(Name)) Graph=LoadObject<UFlowIOGraph>(nullptr,*(Name+TEXT(".FG_Mission_01")));
    else if (Create)
    {
        auto* Package=CreatePackage(*Name);
        Graph=NewObject<UFlowIOGraph>(Package,"FG_Mission_01",RF_Public|RF_Standalone);
        MissionMap::Populate(Graph);
        FSavePackageArgs Save;
        Save.TopLevelFlags=RF_Public|RF_Standalone;
        const FString File=FPackageName::LongPackageNameToFilename(Name,FPackageName::GetAssetPackageExtension());
        if (!UPackage::SavePackage(Package,Graph,*File,Save)) return false;
    }
    if (!TestNotNull(TEXT("Mission graph"),Graph)) return false;
    FFlowIOPlan Plan;
    if (!Graph->Compile(Plan)) { AddError(Plan.Error); return false; }
    if (FPackageName::DoesPackageExist(Level)) return true;
    if (!Create) { AddError(TEXT("Missing Mission_01"));return false; }
    auto* W=FAutomationEditorCommonUtils::CreateNewMap();
    W->GetWorldSettings()->DefaultGameMode=AMissionMode::StaticClass();
    W->SpawnActor<APlayerStart>(FVector(-680,0,140),FRotator::ZeroRotator);
    auto* Light=W->SpawnActor<ADirectionalLight>(FVector(-500,0,550),FRotator(-35,25,0));
    Light->SetMobility(EComponentMobility::Movable);
    auto* Panel=W->SpawnActor<AFactoryButton>(FVector(-240,-320,50),FRotator::ZeroRotator);
    auto* Squad=W->SpawnActor<AFactorySquad>(FVector(-180,320,50),FRotator::ZeroRotator);
    auto* Door=W->SpawnActor<AFactoryDoor>(FVector(0,0,140),FRotator::ZeroRotator);
    auto* Exit=W->SpawnActor<AMissionExit>(FVector(220,0,140),FRotator::ZeroRotator);
    Exit->SetActorScale3D(FVector(2,2,3));
    for (auto* C:{Panel->IO.Get(),Squad->IO.Get(),Door->IO.Get(),Exit->IO.Get()})
    {
        C->PersistentId=C->GetTargetName();
        C->GetOwner()->SetActorLabel(C->GetTargetName().ToString());
    }
    auto* Runner=W->SpawnActor<AFlowIOGraphActor>();
    Runner->Graph=Graph;
    Runner->PersistentId="Mission01";
    Runner->SetActorLabel(TEXT("Mission 01"));
    return FEditorFileUtils::SaveMap(W,FPackageName::LongPackageNameToFilename(Level,FPackageName::GetMapPackageExtension()));
}
#endif
