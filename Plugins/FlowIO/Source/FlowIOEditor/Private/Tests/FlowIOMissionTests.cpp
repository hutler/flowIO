#if WITH_DEV_AUTOMATION_TESTS
#include "SFlowIOWorkspace.h"
#include "FlowIOGraphActor.h"
#include "FlowIOWorldSubsystem.h"
#include "FlowIOComponent.h"
#include "EngineUtils.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Tests/AutomationEditorCommon.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "ScopedTransaction.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "Kismet/GameplayStatics.h"

namespace MissionEditor
{
    static UFlowIOGraph* Load()
    {
        return LoadObject<UFlowIOGraph>(nullptr,TEXT("/Game/FlowIOExamples/FG_Mission_01.FG_Mission_01"));
    }
    static void Capture(TSharedPtr<SFlowIOWorkspace> UI,const TCHAR* Name)
    {
        TArray<FColor> Pixels;
        FIntVector Size;
        if (FSlateApplication::Get().TakeScreenshot(UI.ToSharedRef(),Pixels,Size))
        {
            for (auto& P:Pixels) P.A=255;
            TArray64<uint8> Encoded;
            FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,Encoded);
            const auto File=FPaths::ProjectSavedDir()/TEXT("FlowIOCaptures")/(FString(Name)+TEXT(".png"));
            if (FFileHelper::SaveArrayToFile(Encoded,*File)) return;
        }
        UE_LOG(LogTemp,Error,TEXT("Screenshot failed %s"),Name);
    }

    class FPlay final:public IAutomationLatentCommand
    {
        FAutomationTestBase* T;
        TSharedPtr<SWindow> Window;
        TSharedPtr<SFlowIOWorkspace> UI;
        double Started=FPlatformTime::Seconds();
        double Next=0;
        int Phase=0;
        TSharedRef<int32> Opens=MakeShared<int32>(0);
        const bool Render=FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"));
        bool Finish()
        {
            if (UI) UI->SelectTrace(nullptr);
            if (Window) Window->RequestDestroyWindow();
            return true;
        }
    public:
        explicit FPlay(FAutomationTestBase* Test):T(Test){}
        bool Update() override
        {
            UWorld* W=GEditor->PlayWorld;
            if (FPlatformTime::Seconds()-Started>35) {T->AddError(TEXT("Mission timeout"));return Finish();}
            if (!W || !W->HasBegunPlay() || W->GetTimeSeconds()<Next) return false;
            TActorIterator<AFlowIOGraphActor> It(W);
            if (!It) return false;
            auto* Runner=*It;
            auto* IO=W->GetSubsystem<UFlowIOWorldSubsystem>();
            auto Get=[&](FName Name)->UFlowIOComponent*
            {
                auto Set=IO->FindTargets(Name);
                return Set.Num()==1?Set[0].Get():nullptr;
            };
            auto* Button=Get("MainButton");
            auto* Squad=Get("Alpha");
            auto* Zone=Get("EvacZone");
            auto* Door=Get("FactoryDoors");
            if (!Button || !Squad || !Zone || !Door) return false;
            auto Count=[&](int32 Number)
            {
                FFlowIOPayload Data;
                auto& Current=Data.Fields.Add("CurrentCount");
                Current.Type=EFlowIOType::Integer;
                Current.IntValue=Number;
                auto& Previous=Data.Fields.Add("PreviousCount");
                Previous.Type=EFlowIOType::Integer;
                Previous.IntValue=Number+1;
                Squad->EmitOutput("OnMemberCountChanged",Data);
            };
            if (Phase==0)
            {
                if (Runner->MissionState!="Infiltration") return false;
                ++It;
                T->TestFalse(TEXT("Only one runner"),bool(It));
                Door->InputReceived.AddLambda([Total=Opens](FName Input,const FFlowIOEvent&){if (Input=="Open") ++*Total;});
                if (Render)
                {
                    UI=SNew(SFlowIOWorkspace,Runner->Graph.Get());
                    Window=SNew(SWindow).ClientSize(FVector2f(3200,1180)).AdjustInitialSizeAndPositionForDPIScale(false)
                        .AutoCenter(EAutoCenter::None).SaneWindowPlacement(false).CreateTitleBar(false)
                        .UseOSWindowBorder(false).SizingRule(ESizingRule::FixedSize)[UI.ToSharedRef()];
                    FSlateApplication::Get().AddWindow(Window.ToSharedRef());
                    UI->SelectTrace(Runner);
                    UI->GraphView->SetNodeSelection(UI->Canvas->Nodes[1],true);
                    UI->GraphView->SetViewLocation(FVector2f(-155,-80),1.f);
                }
                else Runner->SetTracing(true);
                Count(0);
                Zone->EmitOutput("Entered",{});
                T->TestTrue(TEXT("Squad is initially disabled and early exit denied"),*Opens==0 && Runner->MissionState=="Infiltration");
                Button->EmitOutput("OnInteracted",{},Runner);
                Count(1);
                T->TestTrue(TEXT("One survivor"),*Opens==0 && Runner->MissionState=="Secure");
                Next=W->GetTimeSeconds()+.9;
            }
            else if (Phase==1)
            {
                if (UI)
                {
                    Capture(UI,TEXT("MissionChain_Start"));
                    UI->GraphView->ClearSelectionSet();
                    UI->GraphView->SetNodeSelection(UI->Canvas->Nodes[13],true);
                    UI->GraphView->SetViewLocation(FVector2f(2050,20),1.f);
                }
                Count(0);Count(0);
                FFlowIOValue V;
                T->TestTrue(TEXT("Event sets variable and opens once"),*Opens==1 && Runner->ReadVariable("FactoryCleared",V) && V.BoolValue);
                Zone->EmitOutput("Entered",{});
                T->TestTrue(TEXT("Timer pending"),Runner->GetWaiting().Num()==1 && Runner->MissionState=="Secure");
                Next=W->GetTimeSeconds()+.55;
            }
            else if (Phase==2)
            {
                if (UI) Capture(UI,TEXT("MissionChain_Trace"));
                TArray<uint8> Bytes;
                if (!UGameplayStatics::SaveGameToMemory(IO->CaptureSave(),Bytes) ||
                    !IO->RestoreSave(Cast<UFlowIOSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes))))
                { T->AddError(TEXT("Could not restore mission"));return Finish(); }
                T->TestTrue(TEXT("Restored pending mission"),Runner->GetWaiting().Num()==1 && Runner->MissionState=="Secure");
                Next=W->GetTimeSeconds()+1.75;
            }
            else if (Phase==3)
            {
                Count(0);
                Button->EmitOutput("OnInteracted",{},Runner);
                T->TestTrue(TEXT("Resumed timer and no replay"),*Opens==1 && Runner->MissionState=="Extraction" && Runner->GetWaiting().IsEmpty());
                Zone->EmitOutput("Exited",{});
                FFlowIOValue Signal;
                T->TestTrue(TEXT("Exit uses its own pin and carries event name"),
                    Runner->MissionState=="Extraction" && Runner->ReadVariable("LastZoneEvent",Signal) && Signal.NameValue=="Exited");
                Next=W->GetTimeSeconds()+.15;
            }
            else
            {
                if (UI) Capture(UI,TEXT("MissionChain_Trigger"));
                Zone->EmitOutput("Entered",{});
                T->TestTrue(TEXT("Extraction completes mission"),Runner->MissionState=="Complete");
                return Finish();
            }
            ++Phase;
            return false;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOMissionPlay,"FlowIO.Mission.Play",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOMissionPlay::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCheckUndo")) && !FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"))) return true;
    if (!FEditorFileUtils::LoadMap(TEXT("/Game/FlowIOExamples/Mission_01"),false,true)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(MissionEditor::FPlay(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOMissionEdit,"FlowIO.Mission.Editing",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOMissionEdit::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCheckUndo"))) return true;
    const auto* Example=MissionEditor::Load();
    if (!Example || Example->Nodes.Num()!=20) return false;
    const FString Root=TEXT("/Temp/FlowIOMission_")+FGuid::NewGuid().ToString();
    auto* Package=CreatePackage(*Root);
    auto* G=DuplicateObject<UFlowIOGraph>(Example,Package,"MissionTest");
    G->SetFlags(RF_Transactional|RF_Public|RF_Standalone);
    // Keep rename and typed wire coverage independent of the playable example.
    const int32 Caller=G->Nodes.AddDefaulted();
    const int32 DeclarationIndex=G->Nodes.AddDefaulted();
    const int32 SetIndex=G->Nodes.AddDefaulted();
    G->Nodes[Caller].Op=EFlowIOOp::CallEvent;
    G->Nodes[Caller].Reference=G->Nodes[DeclarationIndex].Id;
    auto& Decl=G->Nodes[DeclarationIndex];
    Decl.Op=EFlowIOOp::CustomEvent;
    Decl.Port.Id="AreaClear";
    Decl.Port.Fields.Add("Cleared",EFlowIOType::Bool);
    auto& Setter=G->Nodes[SetIndex];
    Setter.Op=EFlowIOOp::Set;
    Setter.Variable=G->Variables[0].Id;
    G->Links.Add({Decl.Id,"Out",Setter.Id,"In"});
    G->Links.Add({Decl.Id,"Cleared",Setter.Id,"Value"});
    const int32 NodeCount=G->Nodes.Num(), LinkCount=G->Links.Num();
    auto UI=SNew(SFlowIOWorkspace,G);
    auto* C=UI->Canvas.Get();
    FFlowIOPlan Plan;
    TestTrue(TEXT("Remapped calls and listeners"),G->Compile(Plan));
    const auto Event=G->Nodes[DeclarationIndex].Id;
    {
        FScopedTransaction Tx(INVTEXT("Rename event"));
        auto* Def=CastChecked<UFlowIOEdNode>(C->Nodes[DeclarationIndex]);
        Def->Modify();
        Def->Rule.Port.Id="AllClear";
        C->RefreshPins();
    }
    UI->FindInGraph(TEXT("AllClear"));
    TestTrue(TEXT("Find caller and declaration"),UI->Matches.Num()==2 && G->Nodes[Caller].Reference==Event);
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo rename"),G->Nodes[DeclarationIndex].Port.Id=="AreaClear");
    GEditor->RedoTransaction();
    TestEqual(TEXT("Redo rename"),G->Nodes[DeclarationIndex].Port.Id,FName("AllClear"));
    if (!G->Compile(Plan)) AddError(TEXT("Compile after redo: ")+Plan.Error);
    auto* Renamed=CastChecked<UFlowIOEdNode>(C->Nodes[DeclarationIndex]);
    Renamed->Rule.Port.Fields["Cleared"]=EFlowIOType::Integer;
    C->RefreshPins();
    TestTrue(TEXT("Incompatible event wire remains visible and fails validation"),
        G->Links.Num()==LinkCount && !G->Compile(Plan) && Plan.Error.Contains(TEXT("incompatible")));
    Renamed->Rule.Port.Fields["Cleared"]=EFlowIOType::Bool;
    C->RefreshPins();
    TestTrue(TEXT("Restoring event type restores wiring"),G->Compile(Plan) && G->Links.Num()==LinkCount);
    auto Reroute=[&](FName Out,FName In)
    {
        auto* A=C->Nodes[DeclarationIndex]->FindPinChecked(Out);
        auto* B=C->Nodes[SetIndex]->FindPinChecked(In);
        C->GetSchema()->OnPinConnectionDoubleCicked(A,B,FVector2f(278,820));
    };
    Reroute("Out","In");Reroute("Cleared","Value");
    TestTrue(TEXT("Exec and typed wires"),G->Nodes.Num()==NodeCount+2 && G->Compile(Plan) &&
        Plan.Next.FindRef({DeclarationIndex,"Out"}).Key==SetIndex && Plan.Sources.FindRef({SetIndex,"Value"}).Key==DeclarationIndex);
    UI->GraphView->ClearSelectionSet();
    for (UEdGraphNode* Item : C->AllNodes())
        if (auto* N=Cast<UFlowIOEdNode>(Item); N && N->Rule.Op==EFlowIOOp::Reroute)
            UI->GraphView->SetNodeSelection(N,true);
    UI->RemoveSelected();
    TestTrue(TEXT("Reconnected both wires"),G->Nodes.Num()==NodeCount && G->Links.Num()==LinkCount && G->Compile(Plan));
    UI->AddBookmark(TEXT("Focus"));
    const int32 Index=G->Bookmarks.Num()-1;
    UI->EditBookmark(Index,TEXT("Landing"));
    UI->MoveToBookmark(Index);
    UI->AddBookmark(TEXT("Discard"));
    UI->EditBookmark(Index+1,FString());
    TestTrue(TEXT("Bookmark rename and deletion"),G->Bookmarks.Num()==Index+1 && G->Bookmarks[Index].Name=="Landing");
    const auto Before=G->Nodes[8];
    C->Breakpoints.Add(Before.Id);
    UI->GraphView->ClearSelectionSet();
    for (int I:{7,8,9}) UI->GraphView->SetNodeSelection(C->Nodes[I],true);
    UI->CollapseSelection(TEXT("Squad checks"));
    C->Store();
    if (!TestTrue(TEXT("Collapsed graph still executable"),C->Hidden.Num()==3 && G->Nodes.Num()==NodeCount &&
        G->Links.Num()==LinkCount && G->Blocks.Num()==1 && G->Compile(Plan))) return false;
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo collapse"),G->Blocks.IsEmpty());
    GEditor->RedoTransaction();
    TestTrue(TEXT("Redo collapse"),G->Blocks.Num()==1 && C->Hidden.Num()==3);
    UEdGraphNode* Declaration=*C->Nodes.FindByPredicate([Event](UEdGraphNode* N){return N->NodeGuid==Event;});
    auto* Variable=Declaration->FindPinChecked(FName("Cleared"))->LinkedTo[0];
    C->GetSchema()->OnPinConnectionDoubleCicked(Declaration->FindPinChecked(FName("Cleared")),Variable,FVector2f(282,841));
    const auto Knot=G->Nodes.Last();
    const FString File=FPackageName::LongPackageNameToFilename(Root+TEXT("_Reload"),FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Save;
    Save.TopLevelFlags=RF_Public|RF_Standalone;
    if (!UPackage::SavePackage(Package,G,*File,Save)) return false;
    auto* Loaded=LoadPackage(nullptr,*(Root+TEXT("_Reload")),LOAD_None);
    auto* Copy=Loaded?FindObject<UFlowIOGraph>(Loaded,TEXT("MissionTest")):nullptr;
    TestTrue(TEXT("Reload layout and event schema"),Copy && Copy->Bookmarks.Num()==G->Bookmarks.Num() &&
        Copy->Bookmarks.Last().Origin==G->Bookmarks.Last().Origin && Copy->Bookmarks.Last().Zoom==G->Bookmarks.Last().Zoom &&
        Copy->Blocks.Num()==1 && Copy->Nodes[DeclarationIndex].Port.Id=="AllClear" && Copy->Nodes[Caller].Reference==Event && Copy->Nodes[DeclarationIndex].Port.Fields.Contains("Cleared") &&
        Copy->Nodes[8].Position==Before.Position && Copy->Compile(Plan));
    TestTrue(TEXT("Reload typed reroute at its saved position"),Copy && Copy->Nodes.Last().Id==Knot.Id &&
        Copy->Nodes.Last().Op==EFlowIOOp::Reroute && !Copy->Nodes.Last().bExecWire &&
        Copy->Nodes.Last().Position==Knot.Position && Plan.Sources.FindRef({SetIndex,"Value"}).Key==DeclarationIndex);
    if (Loaded) ResetLoaders(Loaded);
    IFileManager::Get().Delete(*File);
    UI->FindInGraph(TEXT("Branch"));
    TestTrue(TEXT("Find inside hidden selection"),UI->Matches.Contains(Before.Id));
    UI->FocusNode(Before.Id);
    TestTrue(TEXT("Reveal without losing breakpoint"),G->Blocks.IsEmpty() && C->Breakpoints.Contains(Before.Id) &&
        G->Nodes[8].Id==Before.Id && G->Nodes[8].Position==Before.Position && G->Compile(Plan));
    return true;
}
#endif
