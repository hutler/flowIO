#if WITH_DEV_AUTOMATION_TESTS
#include "SFlowIOWorkspace.h"
#include "FlowIOGraphActor.h"
#include "FlowIOComponent.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Tests/AutomationEditorCommon.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "PlayInEditorDataTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "UObject/SavePackage.h"
#include "ImageUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Editor.h"

namespace FlowIOCounter
{
    static void Populate(UFlowIOGraph* Example)
    {
        auto Add=[&](EFlowIOOp Op,int32 X,FName Name=NAME_None,FName Port=NAME_None)
        {
            auto& N=Example->Nodes.AddDefaulted_GetRef();
            N.Op=Op;
            N.Position=FIntPoint(X,0);
            N.TargetName=Name;
            N.Port.Id=Port;
        };
        Add(EFlowIOOp::OnOutput,0,"MainButton","OnPressed");
        Add(EFlowIOOp::Counter,256);
        Add(EFlowIOOp::Delay,496);
        Add(EFlowIOOp::CallInput,720,"FactoryDoors","Open");
        for (int32 I=0;I<3;++I)
            Example->Links.Add({Example->Nodes[I].Id,I==1?"Reached":"Out",Example->Nodes[I+1].Id,"In"});
    }

    class FDemo : public IAutomationLatentCommand
    {
        TStrongObjectPtr<UFlowIOGraph> Example;
        TSharedPtr<SFlowIOWorkspace> UI;
        TSharedPtr<SWindow> Window;
        TWeakObjectPtr<AFlowIOGraphActor> Runner;
        TWeakObjectPtr<UFlowIOComponent> Button;
        double Start=FPlatformTime::Seconds();
        int32 Phase=0;
        int32 FilmFrame=0;
        double LastFrame=0;
        const bool bFilm=FParse::Param(FCommandLine::Get(),TEXT("FlowIOFilm"));

        void Save(TArray<FColor>& Pixels,int32 X,int32 Y,const TCHAR* Type)
        {
            for (auto& P:Pixels) P.A=255;
            TArray64<uint8> PNG;
            FImageUtils::PNGCompressImageArray(X,Y,Pixels,PNG);
            auto Path=FPaths::ProjectSavedDir()/TEXT("FlowIOCaptures")/FString::Printf(TEXT("M5_%s_%02d.png"),Type,Phase);
            if (!FFileHelper::SaveArrayToFile(PNG,*Path)) UE_LOG(LogTemp,Error,TEXT("Cannot write %s"),*Path);
        }
        void AddStep()
        {
            auto* Canvas=UI->Canvas.Get();
            const auto& N=Example->Nodes[Phase];
            auto* New=Canvas->AddRule(N,FVector2f(N.Position));
            if (Phase)
            {
                auto* Out=Canvas->Nodes[Phase-1]->FindPinChecked(Example->Links[Phase-1].Output);
                if (!Canvas->GetSchema()->TryCreateConnection(Out,New->FindPinChecked(FName("In"))))
                    UE_LOG(LogTemp,Error,TEXT("Counter wire rejected"));
            }
            UI->GraphView->ClearSelectionSet();
            UI->GraphView->SetNodeSelection(New,true);
            UI->GraphView->ZoomToFit(false);
        }
    public:
        explicit FDemo(UFlowIOGraph* In) : Example(In) {}
        bool Update() override
        {
            UWorld* World=GEditor->PlayWorld;
            const double Elapsed=FPlatformTime::Seconds()-Start;
            if (!UI)
            {
                if (World && World->HasBegunPlay())
                {
                    for (TActorIterator<AFlowIOGraphActor> It(World); It; ++It)
                        if (It->Graph && It->Graph->GetFName()=="FG_Factory") Runner=*It;
                    for (TActorIterator<AActor> It(World);It;++It)
                        if (auto* C=It->FindComponentByClass<UFlowIOComponent>(); C && C->GetTargetName()=="MainButton") Button=C;
                }
                if (!Runner.IsValid() || !Button.IsValid())
                {
                    if (Elapsed<30) return false;
                    UE_LOG(LogTemp,Error,TEXT("Missing PIE Factory actors"));
                    return true;
                }
                Runner->Stop();
                auto* Draft=NewObject<UFlowIOGraph>(GetTransientPackage(),TEXT("FG_ThreePresses"),RF_Transient);
                UI=SNew(SFlowIOWorkspace,Draft);
                Window=SNew(SWindow).ClientSize(FVector2f(1720,832)).AdjustInitialSizeAndPositionForDPIScale(false)
                    .AutoCenter(EAutoCenter::None).SaneWindowPlacement(false).CreateTitleBar(false).UseOSWindowBorder(false)
                    .SizingRule(ESizingRule::FixedSize)[UI.ToSharedRef()];
                FSlateApplication::Get().AddWindow(Window.ToSharedRef());
                AddStep();
                Start=FPlatformTime::Seconds();
                return false;
            }
            if (!World || !Button.IsValid() || !Runner.IsValid())
            {
                UE_LOG(LogTemp,Error,TEXT("Lost PIE world"));
                Window->RequestDestroyWindow();
                return true;
            }
            if (bFilm && Phase>=4 && FPlatformTime::Seconds()-LastFrame>=1./12)
            {
                LastFrame=FPlatformTime::Seconds();
                TArray<FColor> Frame;
                FIntVector Extent;
                if (FSlateApplication::Get().TakeScreenshot(UI.ToSharedRef(),Frame,Extent))
                {
                    for (auto& P:Frame) P.A=255;
                    TArray64<uint8> Encoded;
                    FImageUtils::PNGCompressImageArray(Extent.X,Extent.Y,Frame,Encoded);
                    const auto Path=FPaths::ProjectSavedDir()/TEXT("TutorialM5")/FString::Printf(TEXT("Frame_%03d.png"),FilmFrame++);
                    FFileHelper::SaveArrayToFile(Encoded,*Path);
                }
            }
            if (Elapsed < (Phase==8?1.8:Phase>=5?(bFilm?1.2:.55):.84)) return false;
            TArray<FColor> Pixels;
            FIntVector Size;
            if (FSlateApplication::Get().TakeScreenshot(UI.ToSharedRef(),Pixels,Size))
                Save(Pixels,Size.X,Size.Y,TEXT("Counter"));
            else UE_LOG(LogTemp,Error,TEXT("Could not capture counter"));
            if ((Phase==4 || Phase==8) && World->GetGameViewport())
            {
                auto* V=World->GetGameViewport()->Viewport;
                Pixels.Reset();
                if (V && V->ReadPixels(Pixels)) Save(Pixels,V->GetSizeXY().X,V->GetSizeXY().Y,TEXT("Game"));
            }
            ++Phase;
            if (Phase<4) AddStep();
            else if (Phase==4)
            {
                UI->PostUndo(true);
                UI->GraphView->ClearSelectionSet();
                UI->GraphView->SetNodeSelection(UI->Canvas->Nodes[1],true);
                Runner->Graph=UI->Canvas->Asset();
                if (!Runner->Start()) UE_LOG(LogTemp,Error,TEXT("Counter failed to start"));
                UI->SelectTrace(Runner.Get());
            }
            else if (Phase<=7 || Phase==9)
                Button->EmitOutput("OnPressed",{},World->GetFirstPlayerController());
            else if (Phase==10)
            {
                const auto& Trace=Runner->GetTrace();
                if (Trace.Num()!=10 || !Trace[7].Description.Contains("2/2 delivered") ||
                    !Trace.Last().Description.Contains("Waiting for reset"))
                    UE_LOG(LogTemp,Error,TEXT("Expected a single delivery on press three"));
                UI->SelectTrace(nullptr);
                Runner->Stop();
                if (auto* Access=LoadObject<UFlowIOGraph>(nullptr,TEXT("/Game/FlowIOExamples/FG_Access.FG_Access")))
                {
                    Runner->Graph=Access;
                    FFlowIOValue Result;
                    Runner->Start();
                    Button->EmitOutput("OnPressed",{},World->GetFirstPlayerController());
                    if (!Runner->ReadVariable("LastGroup",Result) || Result.StringValue!=TEXT("FactoryDoors"))
                        UE_LOG(LogTemp,Error,TEXT("Not all doors acknowledged opening in PIE"));
                }
                Window->RequestDestroyWindow();
                return true;
            }
            Start=FPlatformTime::Seconds();
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOCounterExample,"FlowIO.Editor.ThreePresses",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOCounterExample::RunTest(const FString&)
{
    constexpr auto Path=TEXT("/Game/FlowIOExamples/FG_ThreePresses");
    const auto File=FPackageName::LongPackageNameToFilename(Path,FPackageName::GetAssetPackageExtension());
    auto* Example=NewObject<UFlowIOGraph>();
    FlowIOCounter::Populate(Example);
    FFlowIOPlan Plan;
    if (!TestTrue(TEXT("Counter example compiles"),Example->Compile(Plan))) return false;
    if (!IFileManager::Get().FileExists(*File) && FParse::Param(FCommandLine::Get(),TEXT("FlowIOCreateExamples")))
    {
        auto* Package=CreatePackage(Path);
        auto* Saved=DuplicateObject<UFlowIOGraph>(Example,Package,TEXT("FG_ThreePresses"));
        Saved->SetFlags(RF_Public|RF_Standalone);
        FSavePackageArgs Save;
        Save.TopLevelFlags=RF_Public|RF_Standalone;
        if (!TestTrue(TEXT("Save example"),UPackage::SavePackage(Package,Saved,*File,Save))) return false;
    }
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"))) return true;
    FRequestPlaySessionParams Request;
    Request.EditorPlaySettings=NewObject<ULevelEditorPlaySettings>();
    Request.EditorPlaySettings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
    Request.EditorPlaySettings->SetPlayNumberOfClients(1);
    Request.EditorPlaySettings->NewWindowWidth=1280;
    Request.EditorPlaySettings->NewWindowHeight=720;
    Request.bAllowOnlineSubsystem=false;
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOCounter::FDemo(Example));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
