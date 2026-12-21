#if WITH_DEV_AUTOMATION_TESTS
#include "SFlowIORoutes.h"
#include "Editor.h"
#include "LevelEditor.h"
#include "IAssetViewport.h"
#include "EditorViewportClient.h"
#include "FileHelpers.h"
#include "WorldPartition/LoaderAdapter/LoaderAdapterShape.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

class FCaptureCampus : public IAutomationLatentCommand
{
    TUniquePtr<FLoaderAdapterShape> Region;
    TSharedPtr<SFlowIORoutes> Routes;
    TSharedPtr<SWindow> Window;
    double Start=FPlatformTime::Seconds();
public:
    bool Update() override
    {
        if (!Region)
        {
            Region=MakeUnique<FLoaderAdapterShape>(GEditor->GetEditorWorldContext().World(),
                FBox(FVector(-4000),FVector(4000)),TEXT("FlowIO rooms"));
            Region->Load();
            Start=FPlatformTime::Seconds();
        }
        if (FPlatformTime::Seconds()-Start<1.6) return false;
        if (!Routes)
        {
            Routes=SNew(SFlowIORoutes);
            Window=SNew(SWindow).ClientSize(FVector2f(1260,310)).AdjustInitialSizeAndPositionForDPIScale(false)
                .AutoCenter(EAutoCenter::None).SaneWindowPlacement(false).CreateTitleBar(false).UseOSWindowBorder(false)
                .SizingRule(ESizingRule::FixedSize)[Routes.ToSharedRef()];
            FSlateApplication::Get().AddWindow(Window.ToSharedRef());
            Routes->SetLines(true);
            Start=FPlatformTime::Seconds();
            return false;
        }
        auto Save=[](TSharedRef<SWidget> Widget,FString Name)
        {
            TArray<FColor> Pixels;
            FIntVector Size;
            if (FSlateApplication::Get().TakeScreenshot(Widget,Pixels,Size))
            {
                for (auto& P:Pixels) P.A=255;
                TArray64<uint8> Encoded;
                FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,Encoded);
                if (FFileHelper::SaveArrayToFile(Encoded,*(FPaths::ProjectSavedDir()/TEXT("FlowIOCaptures")/Name))) return;
            }
            UE_LOG(LogTemp,Error,TEXT("Cannot write room screenshot"));
        };
        Save(Routes.ToSharedRef(),TEXT("FG_Campus.png"));
        if (auto View=FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").GetFirstActiveViewport())
        {
            auto& C=View->GetAssetViewportClient();
            auto P=C.GetViewLocation();
            auto R=C.GetViewRotation();
            C.SetViewLocation(FVector(-660,0,490));
            C.SetViewRotation(FRotator(-35,0,0));
            View->GetActiveViewport()->Draw();
            Save(View->AsWidget(),TEXT("FG_Rooms.png"));
            C.SetViewLocation(P);
            C.SetViewRotation(R);
            C.Invalidate();
        }
        if (Routes->Index.Rows.Num()!=2 || Routes->DrawnCount!=2)
            UE_LOG(LogTemp,Error,TEXT("Expected two local rows and two arrows, got %d and %d"),Routes->Index.Rows.Num(),Routes->DrawnCount);
        Routes->SetLines(false);
        Region->Unload();
        Window->RequestDestroyWindow();
        return true;
    }
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOCampusCapture,"FlowIO.Streaming.Preview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOCampusCapture::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"))) return true;
    if (!FEditorFileUtils::LoadMap(TEXT("/Game/FlowIOExamples/StreamCampus"),false,true)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FCaptureCampus());
    return true;
}
#endif
