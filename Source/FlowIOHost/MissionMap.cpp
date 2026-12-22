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
        Graph->Bookmarks.Add({TEXT("01    Infiltration"),FVector2f(-30,-30),.75f});
        Graph->Bookmarks.Add({TEXT("02    Secure"),FVector2f(-30,240),.75f});
        Graph->Bookmarks.Add({TEXT("03    Extraction"),FVector2f(-30,620),.75f});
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
        auto Section=[&](const TCHAR* Name,int X,int Y,int Width,int Height,FLinearColor Color)
        {
            auto& C=Graph->Comments.AddDefaulted_GetRef();
            C.Id=FGuid::NewGuid();
            C.Text=Name;
            C.Position={X,Y}; C.Size={Width,Height};
            C.Color=Color;
            C.FontSize=22;
        };
        Section(TEXT("01    /    INFILTRATION      ·      Arm the squad listener"),0,0,1520,254,{.025f,.24f,.27f});
        Add(E::OnGraphStart,32,88);
        Add(E::SetMissionState,240,88).Stage="Infiltration";
        Add(E::Listener,560,88,"MainButton","OnPressed");
        Add(E::DoOnce,776,88);
        Add(E::SetMissionState,950,88).Stage="Secure";
        auto& Arm=Add(E::EnableListener,1215,88);
        Wire(0,1); Wire(2,3); Wire(3,4); Wire(4,5);

        Section(TEXT("02    /    SECURE      ·      Wait for zero survivors"),0,284,1520,354,{.32f,.145f,.055f});
        auto& Squad=Add(E::Listener,32,372,"Alpha","OnMemberCountChanged");
        Squad.ListenerClass=USquadListener::StaticClass();
        Squad.bInitiallyEnabled=false;
        Squad.Port.Fields.Add("CurrentCount",EFlowIOType::Integer);
        Squad.Port.Fields.Add("PreviousCount",EFlowIOType::Integer);
        Arm.Reference=Squad.Id;
        Add(E::Compare,380,466).Comparison=EFlowIOCompare::Equal;
        Add(E::Branch,624,372);
        auto& Disarm=Add(E::DisableListener,848,372);
        Disarm.Reference=Squad.Id;
        auto& Send=Add(E::CallEvent,1216,372);
        Send.Defaults.Add("Cleared").BoolValue=true;
        Wire(6,7,"CurrentCount","A");Wire(6,8);Wire(7,8,"Result","Condition");
        Wire(8,9,"True");Wire(9,10);

        Section(TEXT("03    /    EXTRACTION      ·      Open hangar and confirm evacuation"),0,666,1520,590,{.16f,.115f,.31f});
        auto& Def=Add(E::CustomEvent,32,750,NAME_None,"AreaClear");
        Send.Reference=Def.Id;
        Def.Port.Fields.Add("Cleared",EFlowIOType::Bool);
        Add(E::Set,352,750).Variable=V.Id;
        Add(E::CallInput,624,750,"FactoryDoors","Open");
        Add(E::Timer,892,750).Seconds=2;
        Add(E::SetMissionState,1160,750).Stage="Extraction";
        Wire(11,12);Wire(11,12,"Cleared","Value");Wire(12,13);Wire(13,14);Wire(14,15);
        Add(E::OnOutput,32,952,"EvacZone","Entered");
        Add(E::Get,288,1030).Variable=V.Id;
        Add(E::IsMissionState,288,1150).Stage="Extraction";
        Add(E::And,624,1060);
        Add(E::Branch,892,952);
        Add(E::SetMissionState,1160,952).Stage="Complete";
        Wire(16,20); Wire(17,19,"Value","A");Wire(18,19,"Result","B");
        Wire(19,20,"Result","Condition");Wire(20,21,"True");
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
