#if WITH_DEV_AUTOMATION_TESTS
#include "SFlowIORoutes.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "ImageUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "Selection.h"
#include "LevelEditor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "IAssetViewport.h"
#include "EditorViewportClient.h"

class FCaptureRoutes final : public IAutomationLatentCommand
{
    TSharedPtr<SWindow> Window;
    TSharedPtr<SFlowIORoutes> Routes;
    TSharedPtr<IAssetViewport> View;
    FVector Location;
    FRotator Rotation;
    double Start=0;
    int32 Phase=0;
    TArray<TWeakObjectPtr<AActor>> Previous;
public:
    bool Update() override
    {
        if (!Routes)
        {
            for (FSelectionIterator It(*GEditor->GetSelectedActors());It;++It) Previous.Add(Cast<AActor>(*It));
            Routes=SNew(SFlowIORoutes);
            auto Doors=Routes->Index.Actors("FactoryDoors");
            if (Doors.Num()!=2){ UE_LOG(LogTemp,Error,TEXT("Expected two Factory doors"));return true; }
            GEditor->SelectNone(false,true);
            GEditor->SelectActor(Doors[0],true,true);
            Routes->Refresh();
            Window=SNew(SWindow).ClientSize(FVector2f(1190,570)).AdjustInitialSizeAndPositionForDPIScale(false)
                .AutoCenter(EAutoCenter::None).SaneWindowPlacement(false).CreateTitleBar(false).UseOSWindowBorder(false)
                .SizingRule(ESizingRule::FixedSize)[Routes.ToSharedRef()];
            FSlateApplication::Get().AddWindow(Window.ToSharedRef());
            Start=FPlatformTime::Seconds();
            return false;
        }
        if (FPlatformTime::Seconds()-Start<.85) return false;
        TArray<FColor> Pixels;
        FIntVector Size;
        if (View) View->GetActiveViewport()->Draw();
        if (FSlateApplication::Get().TakeScreenshot(View?View->AsWidget():StaticCastSharedRef<SWidget>(Routes.ToSharedRef()),Pixels,Size))
        {
            for (auto& P:Pixels) P.A=255;
            TArray64<uint8> Encoded;
            FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,Encoded);
            const FString Path=FPaths::ProjectSavedDir()/TEXT("FlowIOCaptures")/(Phase==0?TEXT("FG_Inputs.png"):Phase==1?TEXT("FG_Routes.png"):Phase==2?TEXT("FG_Groups.png"):TEXT("FG_Viewport.png"));
            if(!FFileHelper::SaveArrayToFile(Encoded,*Path)) UE_LOG(LogTemp,Error,TEXT("Cannot write route screenshot"));
        }
        else UE_LOG(LogTemp,Error,TEXT("Cannot capture route table"));
        GEditor->SelectNone(true,true);
        if (!Phase++)
        {
            Routes->Refresh();
            for (const auto& R:Routes->Index.Rows)
                if (R.Target.TargetName=="FactoryDoors") { Routes->Edit(R,FFlowIORoute::EChange::Update);break; }
            Start=FPlatformTime::Seconds();
            return false;
        }
        if (Phase==2)
        {
            auto Doors=Routes->Index.Actors("FactoryDoors");
            GEditor->SelectActor(Doors[0],true,true);
            Routes->Refresh();
            Routes->GroupForm(FFlowIOGroupPlan::EMode::Independent,TEXT("Room02_"));
            Start=FPlatformTime::Seconds();
            return false;
        }
        if (Phase==3)
        {
            View=FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").GetFirstActiveViewport();
            if (View)
            {
                auto& Client=View->GetAssetViewportClient();
                Location=Client.GetViewLocation();
                Rotation=Client.GetViewRotation();
                Client.SetViewLocation(FVector(-595,-280,475));
                Client.SetViewRotation(FRotator(-38,0,0));
                GEditor->SelectActor(Routes->Index.Actors("FactoryDoors")[0],true,true);
                Routes->SetLines(true);
                Client.Invalidate();
                Start=FPlatformTime::Seconds();
                return false;
            }
            UE_LOG(LogTemp,Error,TEXT("No Level Editor viewport"));
        }
        if (View)
        {
            if (Routes->DrawnCount!=2) UE_LOG(LogTemp,Error,TEXT("Expected two viewport arrows, got %d"),Routes->DrawnCount);
            Routes->SetLines(false);
            auto& Client=View->GetAssetViewportClient();
            Client.SetViewLocation(Location);
            Client.SetViewRotation(Rotation);
            Client.Invalidate();
        }
        for (auto Weak:Previous) if(Weak.IsValid()) GEditor->SelectActor(Weak.Get(),true,true);
        Window->RequestDestroyWindow();
        return true;
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIORoutesTest,"FlowIO.Editor.Routes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIORoutesTest::RunTest(const FString& Parameters)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"))) return true;
    FFlowIORouteIndex Index;
    Index.Build(GEditor->GetEditorWorldContext().World());
    if (!TestEqual(TEXT("Factory routes"),Index.Rows.Num(),3)) return false;
    TestEqual(TEXT("Both doors share one route"),Index.Incoming.FindRef("FactoryDoors").Num(),1);
    TestEqual(TEXT("Two button events"),Index.Outgoing.FindRef("MainButton").Num(),2);
    TestTrue(TEXT("Squad is graph only"), Index.Rows.ContainsByPredicate([](const auto& R){return !R.bSimple && R.Source.TargetName=="Alpha";}));
    auto* World=UWorld::CreateWorld(EWorldType::EditorPreview,false);
    GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
    auto* Runner=World->SpawnActor<AFlowIOGraphActor>();
    auto* Graph=NewObject<UFlowIOGraph>(Runner,NAME_None,RF_Transactional);
    Runner->Graph=Graph;
    const auto* Simple=Index.Rows.FindByPredicate([](const auto& R){return R.Target.TargetName=="FactoryDoors";});
    const auto* Complex=Index.Rows.FindByPredicate([](const auto& R){return !R.bSimple;});
    if (Simple && Complex)
    {
        Graph->Nodes=Complex->Graph->Nodes;
        Graph->Links=Complex->Graph->Links;
        Graph->Variables=Complex->Graph->Variables;
        const int Base=Graph->Nodes.Num();
        FFlowIORoute New;
        New.Graph=Graph;
        New.Runner=Runner;
        FString Error;
        using E=FFlowIORoute::EChange;
        TestTrue(TEXT("Add direct"),New.Apply(E::Add,Simple->Source,Simple->Target,0,Error));
        FFlowIORouteIndex Local;
        Local.Build(World);
        if (Local.Rows.Num()==2)
        {
            auto Direct=Local.Rows.Last();
            TestTrue(TEXT("Insert delay"),Direct.Apply(E::Update,Direct.Source,Direct.Target,1.5f,Error));
            TestEqual(TEXT("Three plus original"),Graph->Nodes.Num(),Base+3);
            TestFalse(TEXT("Reject stale edit"),Direct.Apply(E::Delete,Direct.Source,Direct.Target,0,Error));
            Local.Build(World);
            auto Timed=Local.Rows.Last();
            TestTrue(TEXT("Copy row"),Timed.Apply(E::Copy,Timed.Source,Timed.Target,2,Error));
            TestTrue(TEXT("Delete row"),Timed.Apply(E::Delete,Timed.Source,Timed.Target,0,Error));
            TestFalse(TEXT("No deletion through branch"),Local.Rows[0].Apply(E::Delete,{}, {},0,Error));
            GEditor->UndoTransaction();
            TestEqual(TEXT("Undo restores both"),Graph->Nodes.Num(),Base+6);
            GEditor->RedoTransaction();
            TestEqual(TEXT("Redo preserves complex graph"),Graph->Nodes.Num(),Base+3);
            Local.Build(World);
            TestTrue(TEXT("Duplicate delay retained"),Local.Rows.Num()==2 && Local.Rows.Last().Seconds==2);
            Runner->Destroy();
            Local.Build(World);
            TestTrue(TEXT("Removed runner has no rows"),Local.Rows.IsEmpty());
        }
        else AddError(TEXT("Missing direct or complex route"));
    }
    else AddError(TEXT("Missing sample routes"));
    GEngine->DestroyWorldContext(World);
    World->DestroyWorld(false);
    if (FParse::Param(FCommandLine::Get(),TEXT("FlowIOCheckUndo")))
    {
        using E=FFlowIOGroupPlan::EMode;
        const auto Doors=Index.Actors("FactoryDoors");
        if (Doors.Num()!=2) return false;
        TArray<TWeakObjectPtr<AActor>> Picked{Doors[0]};
        FFlowIOGroupPlan Plan;
        TArray<AActor*> Result;
        Plan.Preview(Index,Picked,E::Rename,TEXT("OfficeDoor"));
        TestFalse(TEXT("Reject collision"),Plan.Error.IsEmpty());
        for (const auto Mode : {E::Copy,E::Independent,E::Rename})
        {
            Plan.Preview(Index,Picked,Mode,Mode==E::Rename?TEXT("Workshop"):TEXT("Room02_"));
            FString Why;
            if (!Plan.Apply(Why,Result)) {AddError(Why);return false;}
            FFlowIORouteIndex Check;
            Check.Build(GEditor->GetEditorWorldContext().World());
            if (Mode==E::Copy)
                TestEqual(TEXT("Door copy joins original group"),Check.Actors("FactoryDoors").Num(),3);
            if (Mode==E::Independent)
                TestTrue(TEXT("Independent routes"),Check.Rows.Num()==6 && Check.Actors("Room02_FactoryDoors").Num()==2 &&
                    Check.Outgoing.FindRef("Room02_MainButton").Num()==2 && Check.Actors("Room02_Alpha").Num()==1);
            if (Mode==E::Rename && Check.Incoming.Contains("Workshop"))
            {
                const auto& Row=Check.Rows[Check.Incoming["Workshop"][0]];
                auto* Editors=GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
                FFlowIORouteIndex::Open(Row.Graph.Get(),Row.Target.Id);
                TestNotNull(TEXT("Open embedded level graph"),Editors->FindEditorForAsset(Row.Graph.Get(),false));
                Editors->CloseAllEditorsForAsset(Row.Graph.Get());
            }
            if (Mode==E::Rename)
                TestTrue(TEXT("Rename both doors without modifying asset"),Check.Actors("Workshop").Num()==2 &&
                    Check.Incoming.Contains("Workshop") && Simple->Graph->Nodes[2].TargetName=="FactoryDoors");
            GEditor->UndoTransaction();
            Check.Build(GEditor->GetEditorWorldContext().World());
            TestTrue(TEXT("Undo restores original group and graphs"),Check.Actors("FactoryDoors").Num()==2 &&
                Check.Rows.Num()==3 && Check.Groups.Num()==5 && Check.Incoming.Contains("FactoryDoors"));
        }
    }
    ADD_LATENT_AUTOMATION_COMMAND(FCaptureRoutes());
    return true;
}
#endif
