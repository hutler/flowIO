#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "FactoryDemo.h"
#include "Engine/Blueprint.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "FileHelpers.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/SavePackage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFactoryMapTest, "FlowIO.Factory.Map",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFactoryMapTest::RunTest(const FString& Parameters)
{
    using E = EFlowIOOp;
    const FString Root = TEXT("/Game/FlowIOExamples/");
    const FString Map = FPackageName::LongPackageNameToFilename(Root + TEXT("Factory"), FPackageName::GetMapPackageExtension());
    auto Load = [&](const FString& Name)
    {
        if (!FPackageName::DoesPackageExist(Root + Name)) return static_cast<UFlowIOGraph*>(nullptr);
        return LoadObject<UFlowIOGraph>(nullptr, *(Root + Name + TEXT(".") + Name));
    };
    auto* Doors = Load(TEXT("FG_Factory"));
    auto* Squad = Load(TEXT("FG_Squad"));
    if (!Doors || !Squad) return false;
    if (!FParse::Param(FCommandLine::Get(), TEXT("FlowIOGenerate")) || IFileManager::Get().FileExists(*Map))
    {
        TestTrue(TEXT("Factory level saved"), IFileManager::Get().FileExists(*Map));
        for (auto Name : {TEXT("FG_Interaction"), TEXT("FG_Reinforcements")})
        {
            FFlowIOPlan Plan;
            auto* Asset = Load(Name);
            TestTrue(Name, Asset && Asset->Compile(Plan));
        }
        return true;
    }
    auto Save = [](UObject* Asset)
    {
        auto* Package = Asset->GetOutermost();
        const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        return UPackage::SavePackage(Package,Asset,*File,Args);
    };
    auto Graph = [&](const FString& Name)
    {
        return NewObject<UFlowIOGraph>(CreatePackage(*(Root + Name)), *Name, RF_Public | RF_Standalone);
    };
    auto* Interaction = Load(TEXT("FG_Interaction"));
    if (!Interaction)
    {
        Interaction = Graph(TEXT("FG_Interaction"));
        Interaction->Nodes = Doors->Nodes;
        Interaction->Links = Doors->Links;
        auto& Source = Interaction->Nodes[0];
        Source.Op = E::Listener;
        Source.ListenerClass = UInteractiveObjectListener::StaticClass();
        Source.Port.Id = "OnInteracted";
        Interaction->Nodes[1].Seconds = .25f;
        Interaction->Nodes[2].TargetName = "Backup";
        Interaction->Nodes[2].Port.Id = "Record";
        FFlowIOPlan Plan;
        if (!TestTrue(TEXT("Save interaction"), Interaction->Compile(Plan) && Save(Interaction))) return false;
    }
    auto* Guard = Load(TEXT("FG_Reinforcements"));
    if (!Guard)
    {
        Guard = Graph(TEXT("FG_Reinforcements"));
        Guard->Nodes = Squad->Nodes;
        Guard->Links = Squad->Links;
        Guard->Variables = Squad->Variables;
        auto& Flag = Guard->Variables.AddDefaulted_GetRef();
        Flag.Name = "bBackupCalled";
        auto& Nodes = Guard->Nodes;
        Nodes[0].ListenerClass = USquadListener::StaticClass();
        Nodes[2].Position = FIntPoint(1510,0);
        Guard->Links.RemoveAll([&](const auto& Edge){ return Edge.From == Nodes[1].Id; });
        auto Add = [&](E Op, int X, int Y)
        {
            auto& Node = Nodes.AddDefaulted_GetRef();
            Node.Op = Op;
            Node.Position = FIntPoint(X,Y);
            if (Op != E::Branch) Node.Variable = Flag.Id;
            return Node.Id;
        };
        const auto Branch = Add(E::Branch,1010,0);
        const auto Get = Add(E::Get,830,205);
        const auto Set = Add(E::Set,1210,0);
        Nodes.Last().Defaults.FindOrAdd("Value").BoolValue = true;
        Guard->Links.Add({Nodes[1].Id,"True",Branch,"In"});
        Guard->Links.Add({Get,"Value",Branch,"Condition"});
        Guard->Links.Add({Branch,"False",Set,"In"});
        Guard->Links.Add({Set,"Out",Nodes[2].Id,"In"});
        FFlowIOPlan Plan;
        if (!TestTrue(TEXT("Save guarded squad"), Guard->Compile(Plan) && Save(Guard))) return false;
    }
    const FString BPName = Root + TEXT("BP_Button");
    auto* BP = FPackageName::DoesPackageExist(BPName) ? LoadObject<UBlueprint>(nullptr, *(BPName + TEXT(".BP_Button"))) : nullptr;
    if (!BP)
    {
        BP = FKismetEditorUtilities::CreateBlueprint(AFactoryButton::StaticClass(), CreatePackage(*BPName), "BP_Button", BPTYPE_Normal);
        if (!BP || !Save(BP)) return false;
    }
    auto* World = FAutomationEditorCommonUtils::CreateNewMap();
    World->GetWorldSettings()->DefaultGameMode = AFactoryMode::StaticClass();
    World->SpawnActor<APlayerStart>(FVector(-650,0,140),FRotator::ZeroRotator);
    auto* Light = World->SpawnActor<ADirectionalLight>(FVector(-450,0,550),FRotator(-35,25,0));
    Light->SetMobility(EComponentMobility::Movable);
    auto* Control = World->SpawnActor<AFactoryDirector>(FVector(-700,0,140),FRotator::ZeroRotator);
    Control->Button = World->SpawnActor<AFactoryButton>(BP->GeneratedClass,FVector(-200,-420,50),FRotator::ZeroRotator);
    Control->Button->SetActorLabel(TEXT("MainButton"));
    Control->Squad = World->SpawnActor<AFactorySquad>(FVector(-200,-140,50),FRotator::ZeroRotator);
    Control->Squad->SetActorLabel(TEXT("Alpha"));
    Control->Backup = World->SpawnActor<AFactoryBackup>(FVector(-200,140,50),FRotator::ZeroRotator);
    Control->Backup->SetActorLabel(TEXT("Backup"));
    for (int I=0; I<3; ++I)
    {
        auto* Door = World->SpawnActor<AFactoryDoor>(FVector(0, -420+280*I, 140),FRotator::ZeroRotator);
        Control->Doors.Add(Door);
        Door->SetActorLabel(I == 2 ? TEXT("OfficeDoor") : FString::Printf(TEXT("Factory Door %d"), I+1));
        if (I == 2) Door->IO->SetTargetName("OfficeDoor");
    }
    Control->Guarded = Guard;
    Control->Repeatable = Squad;
    for (auto* Asset : {Doors,Interaction,Guard})
    {
        auto* Runner = World->SpawnActor<AFlowIOGraphActor>();
        Runner->Graph = Asset;
        Runner->SetActorLabel(Asset->GetName());
        if (Asset == Guard) Control->SquadRunner = Runner;
    }
    return TestTrue(TEXT("Write Factory"), FEditorFileUtils::SaveMap(World,Map));
}

class FExerciseFactory : public IAutomationLatentCommand
{
    double Start = FPlatformTime::Seconds();
public:
    bool Update() override
    {
        if (GEditor->PlayWorld && GEditor->PlayWorld->HasBegunPlay())
        {
            for (TActorIterator<AFactoryDirector> It(GEditor->PlayWorld); It; ++It)
            {
                It->bExercisePIE = true;
                if (It->Phase < 3) break;
                if (!It->bPassed) UE_LOG(LogTemp, Error, TEXT("Factory acceptance failed"));
                return true;
            }
        }
        if (FPlatformTime::Seconds() - Start < 45) return false;
        UE_LOG(LogTemp, Error, TEXT("Factory PIE scenario timed out"));
        return true;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFactoryPIETest, "FlowIO.Factory.PIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFactoryPIETest::RunTest(const FString& Parameters)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("FlowIOCapture"))) return true;
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FExerciseFactory());
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
