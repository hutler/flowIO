#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "FactoryDemo.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "GameFramework/PlayerStart.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "WorldPartition/WorldPartition.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOStreamingMap,"FlowIO.Streaming.Map",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOStreamingMap::RunTest(const FString&)
{
    const FString Root=TEXT("/Game/FlowIOExamples/");
    const FString Room=Root+TEXT("StreamRoom");
    const FString Campus=Root+TEXT("StreamCampus");
    auto File=[](const FString& Path){return FPackageName::LongPackageNameToFilename(Path,FPackageName::GetMapPackageExtension());};
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOBuildCampus")))
        return TestTrue(TEXT("Both streaming maps installed"),FPackageName::DoesPackageExist(Room) && FPackageName::DoesPackageExist(Campus));
    if (!FPackageName::DoesPackageExist(Room))
    {
        auto* W=GEditor->NewMap(false);
        auto* Button=W->SpawnActor<AFactoryButton>(FVector(-250,0,50),FRotator::ZeroRotator);
        auto* Door=W->SpawnActor<AFactoryDoor>(FVector(0,0,140),FRotator::ZeroRotator);
        auto* Runner=W->SpawnActor<AFlowIOGraphActor>();
        Button->IO->Scope=Door->IO->Scope=Runner->Scope="LevelInstance";
        Button->IO->PersistentId="Switch01";
        Door->IO->PersistentId="Panel01";
        Runner->PersistentId="Logic01";
        Runner->Graph=LoadObject<UFlowIOGraph>(nullptr,TEXT("/Game/FlowIOExamples/FG_Factory.FG_Factory"));
        Button->SetActorLabel(TEXT("MainButton"));
        Door->SetActorLabel(TEXT("FactoryDoors"));
        Runner->SetActorLabel(TEXT("Room Logic"));
        if (!Runner->Graph || !FEditorFileUtils::SaveMap(W,File(Room))) return false;
    }
    if (!FPackageName::DoesPackageExist(Campus))
    {
        auto* W=GEditor->NewMap(true);
        if (!TestNotNull(TEXT("World Partition"),W->GetWorldPartition())) return false;
        W->GetWorldPartition()->SetEnableStreaming(true);
        W->SpawnActor<APlayerStart>(FVector(-750,0,145),FRotator::ZeroRotator);
        auto* Light=W->SpawnActor<ADirectionalLight>(FVector(-500,0,640),FRotator(-35,25,0));
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetIsSpatiallyLoaded(false);
        for (int32 Sign : {-1,1})
        {
            auto* I=W->SpawnActor<ALevelInstance>(FVector(0,Sign*235,0),FRotator::ZeroRotator);
            I->SetActorLabel(Sign<0?TEXT("West Room"):TEXT("East Room"));
            I->SetDesiredRuntimeBehavior(ELevelInstanceRuntimeBehavior::LevelStreaming);
            if (!I->SetWorldAsset(TSoftObjectPtr<UWorld>(FSoftObjectPath(Room+TEXT(".StreamRoom"))))) return false;
            I->MarkPackageDirty();
        }
        if (!FEditorFileUtils::SaveMap(W,File(Campus))) return false;
    }
    return true;
}
#endif
