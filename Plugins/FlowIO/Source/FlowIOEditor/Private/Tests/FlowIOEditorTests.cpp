#if WITH_DEV_AUTOMATION_TESTS
#include "SFlowIORoutes.h"
#include "FileHelpers.h"
#include "FlowIOAssetEditor.h"
#include "FlowIOGraphActor.h"
#include "FlowIOComponent.h"
#include "EngineUtils.h"
#include "Tests/AutomationEditorCommon.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "PlayInEditorDataTypes.h"
#include "Engine/Engine.h"
#include "SFlowIOWorkspace.h"
#include "EdGraph/EdGraphPin.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/FileHelper.h"
#include "UObject/SavePackage.h"
#include "ImageUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ScopedTransaction.h"

namespace FlowIOExamples
{
    using E = EFlowIOOp;

    static UFlowIOGraph* Create(UObject* Outer, FName Name, EObjectFlags Flags)
    {
        auto* Factory = NewObject<UFlowIOGraphFactory>();
        return CastChecked<UFlowIOGraph>(Factory->FactoryCreateNew(UFlowIOGraph::StaticClass(), Outer, Name, Flags, nullptr, GWarn));
    }

    static void Populate(UFlowIOGraph& Asset, bool bSquad)
    {
        auto* Canvas = NewObject<UFlowIOEdGraph>(&Asset, NAME_None, RF_Transient);
        Canvas->Schema = UFlowIOSchema::StaticClass();
        auto Add = [&](E Op, float X, float Y, FName Target = NAME_None, FName Port = NAME_None)
        {
            FFlowIONode Spec;
            Spec.Op = Op;
            Spec.TargetName = Target;
            Spec.Port.Id = Port;
            if (Op == E::Listener)
            {
                Spec.Port.Fields.Add("PreviousCount", EFlowIOType::Integer);
                Spec.Port.Fields.Add("CurrentCount", EFlowIOType::Integer);
            }
            if (Op == E::Get) Spec.Variable = Asset.Variables[0].Id;
            return Canvas->AddRule(Spec, FVector2f(X,Y));
        };
        auto Wire = [&](UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
        {
            auto* A = From->FindPinChecked(Output, EGPD_Output);
            auto* B = To->FindPinChecked(Input, EGPD_Input);
            if (!Canvas->GetSchema()->TryCreateConnection(A,B))
                UE_LOG(LogTemp, Error, TEXT("Failed to connect %s to %s"), *Output.ToString(), *Input.ToString());
        };
        if (!bSquad)
        {
            auto* Button = Add(E::OnOutput, 0, 0, "MainButton", "OnPressed");
            auto* Delay = Add(E::Delay, 320, 0);
            auto* Door = Add(E::CallInput, 560, 0, "FactoryDoors", "Open");
            Wire(Button, "Out", Delay, "In");
            Wire(Delay, "Out", Door, "In");
        }
        else
        {
            auto& Var = Asset.Variables.AddDefaulted_GetRef();
            Var.Name = "ReinforcementThreshold";
            Var.Initial.Type = EFlowIOType::Integer;
            Var.Initial.IntValue = 2;
            auto* Source = Add(E::Listener, 0, 0, "Alpha", "OnMemberCountChanged");
            auto* Branch = Add(E::Branch, 800, 0);
            auto* Spawn = Add(E::CallInput, 1040, 0, "Backup", "Spawn");
            auto* Value = Add(E::Get, 0, 400);
            auto* Before = Add(E::Compare, 368, 400);
            auto* After = Add(E::Compare, 368, 176);
            Before->Rule.Comparison = EFlowIOCompare::Greater;
            After->Rule.Comparison = EFlowIOCompare::LessEqual;
            auto* Both = Add(E::And, 608, 224);
            Wire(Source, "Out", Branch, "In");
            Wire(Branch, "True", Spawn, "In");
            Wire(Source, "PreviousCount", Before, "A");
            Wire(Source, "CurrentCount", After, "A");
            Wire(Value, "Value", Before, "B");
            Wire(Value, "Value", After, "B");
            Wire(After, "Result", Both, "A");
            Wire(Before, "Result", Both, "B");
            Wire(Both, "Result", Branch, "Condition");
        }
    }

    static UFlowIOGraph* MakeAccessGraph(FString Name, UFlowIOGraph* Child)
    {
        const FString Path=TEXT("/Game/FlowIOExamples/")+Name;
        const FString File=FPackageName::LongPackageNameToFilename(Path,FPackageName::GetAssetPackageExtension());
        if (IFileManager::Get().FileExists(*File))
            return LoadObject<UFlowIOGraph>(nullptr,*(Path+TEXT(".")+Name));
        if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCreateExamples"))) return nullptr;
        auto* Package=CreatePackage(*Path);
        auto* Graph=Create(Package,FName(*Name),RF_Public|RF_Standalone);
        auto Add=[&](E Op,int X,int Y,FName Target=NAME_None,FName Port=NAME_None)->FFlowIONode&
        {
            auto& N=Graph->Nodes.AddDefaulted_GetRef();
            N.Op=Op;
            N.Position=FIntPoint(X,Y);
            N.TargetName=Target;
            N.Port.Id=Port;
            return N;
        };
        auto Wire=[&](int A,int B,FName From="Out",FName To="In")
        {
            Graph->Links.Add({Graph->Nodes[A].Id,From,Graph->Nodes[B].Id,To});
        };
        if (Name == TEXT("FG_DoorState"))
        {
            Add(E::OnOutput,0,0,"MainButton","OnPressed");
            auto& State=Add(E::CallInput,312,0,"FactoryDoors","SetOpen");
            State.DeliveryMode=EFlowIODeliveryMode::RememberState;
            State.Lifetime=300;
            State.Port.bIdempotent=true;
            State.Port.Fields.Add("Open",EFlowIOType::Bool);
            State.Defaults.Add("Open").BoolValue=true;
            auto& Wait=Add(E::CallInput,720,0,"SignalLight","Flash");
            Wait.DeliveryMode=EFlowIODeliveryMode::WaitForTarget;
            Wait.Lifetime=5;
            Wire(0,1); Wire(1,2);
        }
        else if (!Child)
        {
            Add(E::Entry,0,200).Port.Fields.Add("Label",EFlowIOType::String);
            auto& Wait=Add(E::WaitForOutput,280,-40,"Door","OnOpened");
            Wait.WaitMode=EFlowIOWait::All;
            Wait.Seconds=3;
            Add(E::CallInput,672,-40,"Door","Open");
            Add(E::Return,672,200).Port.Fields.Add("Confirmed",EFlowIOType::String);
            Wire(0,1); Wire(1,2,"Armed"); Wire(1,3,"Completed"); Wire(0,3,"Label","Confirmed");
        }
        else
        {
            auto& V=Graph->Variables.AddDefaulted_GetRef();
            V.Name="LastGroup";
            V.Initial.Type=EFlowIOType::String;
            Add(E::OnOutput,0,0,"MainButton","OnPressed");
            Add(E::DoOnce,240,0);
            auto& Call=Add(E::CallSubgraph,440,0);
            Call.Subgraph=Child;
            Call.Roles.Add("Door","FactoryDoors");
            Call.CallTimeout=4;
            auto& Label=Call.Defaults.Add("Label");
            Label.Type=EFlowIOType::String;
            Label.StringValue=TEXT("FactoryDoors");
            Add(E::Set,776,0).Variable=V.Id;
            Wire(0,1); Wire(1,2); Wire(2,3); Wire(2,3,"Confirmed","Value");
        }
        FSavePackageArgs Save;
        Save.TopLevelFlags=RF_Public|RF_Standalone;
        FFlowIOPlan Plan;
        if (!Graph->Compile(Plan) || !UPackage::SavePackage(Package,Graph,*File,Save))
        {
            UE_LOG(LogTemp,Error,TEXT("Save failed %s %s"),*Name,*Plan.Error);
            return nullptr;
        }
        return Graph;
    }

    class FCapture : public IAutomationLatentCommand
    {
        TStrongObjectPtr<UFlowIOGraph> Graph;
        TSharedPtr<SWindow> Window;
        TSharedPtr<SFlowIOWorkspace> Workspace;
        TSharedPtr<SFlowIORoutes> Routes;
        double Start = 0;
        bool bPIE;
        bool bAnnotated;
        bool bBreakpoint;
        bool bNetwork;
        TSharedRef<int32> Deliveries = MakeShared<int32>(0);
        TWeakObjectPtr<AFlowIOGraphActor> Debug, Peer;
        double Requested = FPlatformTime::Seconds();
    public:
        explicit FCapture(UFlowIOGraph* Asset, bool bLive=false, bool bTools=false, bool bStop=false, bool bServer=false)
            : Graph(Asset), bPIE(bLive), bAnnotated(bTools), bBreakpoint(bStop), bNetwork(bServer) {}
        virtual bool Update() override
        {
            const bool Tagged = Graph->GetFName()=="FG_TaggedDoors";
            if (!Window)
            {
                if (bPIE)
                {
                    if (GEditor->PlayWorld && GEditor->PlayWorld->HasBegunPlay())
                    {
                        for (TActorIterator<AFlowIOGraphActor> It(GEditor->PlayWorld); It; ++It)
                            if (It->Graph == Graph.Get() || (Tagged && It->Graph && It->Graph->GetFName()=="FG_Factory")) Debug = *It;
                    }
                    if (Debug.IsValid())
                        for (const FWorldContext& Context : GEngine->GetWorldContexts())
                        {
                            if (Context.WorldType != EWorldType::PIE || !Context.World() ||
                                Context.World() == Debug->GetWorld() || !Context.World()->HasBegunPlay()) continue;
                            for (TActorIterator<AFlowIOGraphActor> It(Context.World()); It; ++It)
                                if (It->Graph == Graph.Get() || (Tagged && It->Graph && It->Graph->GetFName()=="FG_Factory")) Peer = *It;
                        }
                    if (bNetwork && Debug.IsValid() && Peer.IsValid() && Debug->GetWorld()->GetNetMode()==NM_Client)
                        Swap(Debug,Peer);
                    if (!Debug.IsValid() || !Peer.IsValid())
                    {
                        if (FPlatformTime::Seconds() - Requested < 30) return false;
                        UE_LOG(LogTemp, Error, TEXT("PIE graph not found"));
                        return true;
                    }
                }
                if (Tagged)
                {
                    Debug->Stop();
                    Debug->Graph=Graph.Get();
                    Debug->SetActorLabel(TEXT("Tagged doors"));
                    int32 Doors=0;
                    for (TActorIterator<AActor> It(Debug->GetWorld());It;++It)
                    {
                        auto* C=It->FindComponentByClass<UFlowIOComponent>();
                        if (C && C->GetTargetName()=="FactoryDoors" && ++Doors==1)
                            C->RecipientTags.AddTag(Graph->Nodes[2].RequiredTag);
                    }
                    if (Doors!=2 || !Debug->Start()) { UE_LOG(LogTemp,Error,TEXT("Cannot start tagged door example")); return true; }
                }
                if (bAnnotated)
                {
                    FFlowIOComment Comment;
                    Comment.Text = TEXT("Reinforcement threshold");
                    Comment.Position = FIntPoint(321,106);
                    Comment.Size = FIntPoint(464,452);
                    Comment.Color = FLinearColor(.07f,.29f,.30f);
                    Comment.Id = FGuid::NewGuid();
                    Graph->Comments.Add(Comment);
                }
                Workspace = SNew(SFlowIOWorkspace, Graph.Get());
                if (bAnnotated) Workspace->FindInGraph(TEXT("reinforcement"));
                Window = SNew(SWindow).ClientSize(Graph->GetName().StartsWith(TEXT("FG_Mission")) ? FVector2f(3200,1180) : FVector2f(1720, 832)).AdjustInitialSizeAndPositionForDPIScale(false)
                    .AutoCenter(EAutoCenter::None).SaneWindowPlacement(false)
                    .CreateTitleBar(false).UseOSWindowBorder(false).SizingRule(ESizingRule::FixedSize)[Workspace.ToSharedRef()];
                FSlateApplication::Get().AddWindow(Window.ToSharedRef());
                Workspace->GraphView->SetNodeSelection(Workspace->Canvas->Nodes[bBreakpoint || Tagged || Graph->GetFName()=="FG_Access" ? 2 : Graph->GetFName()=="FG_OpenGroup" || Graph->GetFName()=="FG_DoorState" ? 1 : Graph->GetFName()=="FG_Mission_01" ? 13 : 0], true);
                if (Graph->GetFName()=="FG_Mission_Block")
                {
                    Workspace->GraphView->ClearSelectionSet();
                    for (int I:{7,8,9}) Workspace->GraphView->SetNodeSelection(Workspace->Canvas->Nodes[I],true);
                    Workspace->CollapseSelection(TEXT("Check squad and disarm"));
                    Workspace->FindInGraph(TEXT("Exited"));
                }
                if (bBreakpoint) Workspace->ToggleBreakpoints();
                Workspace->GraphView->ZoomToFit(false);
                Start = FPlatformTime::Seconds();
                if (bPIE)
                {
                    if (bNetwork && (!Debug->IsRunning() || Peer->IsRunning() ||
                        Debug->GetWorld()->GetNetMode()!=NM_ListenServer || Peer->GetWorld()->GetNetMode()!=NM_Client))
                        UE_LOG(LogTemp,Error,TEXT("Expected a listen server and an inactive client graph"));
                    Routes=SNew(SFlowIORoutes);
                    Routes->SetLines(true);
                    Peer->SetTracing(true);
                    Workspace->SelectTrace(Debug.Get());
                    for (TActorIterator<AActor> It(Debug->GetWorld()); It; ++It)
                        {
                        auto* C = It->FindComponentByClass<UFlowIOComponent>();
                        if (!C) continue;
                        if (bBreakpoint && C->GetTargetName() == "FactoryDoors")
                            C->InputReceived.AddLambda([Count=Deliveries](FName Port,const FFlowIOEvent&)
                            {
                                if (Port=="Open") ++*Count;
                            });
                        if (C->GetTargetName() == "MainButton" && (Tagged || Graph->GetFName() == "FG_Factory"))
                            C->EmitOutput("OnPressed", {}, GEditor->PlayWorld->GetFirstPlayerController());
                        if (C->GetTargetName() == "Alpha" && Graph->GetFName() == "FG_Reinforcements")
                        {
                            FFlowIOPayload Data;
                            FFlowIOValue Count;
                            Count.Type = EFlowIOType::Integer;
                            Count.IntValue = 3;
                            Data.Fields.Add("PreviousCount", Count);
                            Count.IntValue = 2;
                            Data.Fields.Add("CurrentCount", Count);
                            C->EmitOutput("OnMemberCountChanged", Data);
                        }
                    }
                }
                return false;
            }
            if (FPlatformTime::Seconds() - Start < 1.8) return false;
            if (bPIE)
            {
                if (!Debug.IsValid()) { UE_LOG(LogTemp, Error, TEXT("Lost PIE actor")); return true; }
                if (!Peer.IsValid() || Peer->GetTrace().Num()) UE_LOG(LogTemp, Error, TEXT("PIE world isolation failed"));
                const auto& Trace = Debug->GetTrace();
                if (Trace.Num() < 3 && FPlatformTime::Seconds() - Start < 10) return false;
                const bool bDoors = Graph->GetFName() == "FG_Factory";
                if (Routes->PulseCount()!=(bBreakpoint?0:bDoors?2:1))
                    UE_LOG(LogTemp,Error,TEXT("Unexpected number of delivery pulses: %d"),Routes->PulseCount());
                Routes->SetLines(false);
                if (Routes->PulseCount()) UE_LOG(LogTemp,Error,TEXT("Lines disabled but pulses remain"));
                if (bBreakpoint)
                {
                    if (Trace.Num() != 3 || Debug->GetPausedNode() != Graph->Nodes[2].Id || *Deliveries != 0 ||
                        !Trace.Last().Description.Contains("paused") || !Debug->GetWorld()->IsPaused())
                        UE_LOG(LogTemp,Error,TEXT("Expected a suspended command before delivery"));
                }
                else if (Trace.Num() != (bDoors || Tagged ? 3 : 5) || !Trace.Last().Description.Contains(bDoors ? "2/2 delivered" : "1/1 delivered") ||
                    Trace[0].Chain != Trace.Last().Chain || Debug->GetWaiting().Num())
                    UE_LOG(LogTemp, Error, TEXT("Unexpected PIE delivery trace"));
            }
            TArray<FColor> Pixels;
            FIntVector Size;
            if (FSlateApplication::Get().TakeScreenshot(Workspace.ToSharedRef(), Pixels, Size))
            {
                for (auto& P : Pixels) P.A = 255;
                TArray64<uint8> Encoded;
                FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Encoded);
                const FString Filename = FPaths::ProjectSavedDir() / TEXT("FlowIOCaptures") / (bNetwork ? FString(TEXT("FG_Authority.png")) : bBreakpoint ? FString(TEXT("FG_Breakpoint.png")) : bAnnotated ? FString(TEXT("FG_Tools.png")) : Graph->GetName() + (bPIE ? TEXT("_PIE.png") : TEXT(".png")));
                if (!FFileHelper::SaveArrayToFile(Encoded, *Filename))
                    UE_LOG(LogTemp, Error, TEXT("Cannot save %s"), *Filename);
            }
            else UE_LOG(LogTemp, Error, TEXT("Cannot capture FlowIO editor"));
            if (bBreakpoint)
            {
                Workspace->ContinuePIE();
                const auto& History = Debug->GetTrace();
                if (Debug->GetPausedNode().IsValid() || *Deliveries != 2 || History.Num()!=4 ||
                    History.Last().Chain != History[0].Chain || !History.Last().Description.Contains("2/2 delivered"))
                    UE_LOG(LogTemp, Error, TEXT("Resume did not deliver exactly once per door"));
                Workspace->ToggleBreakpoints();
            }
            if (Peer.IsValid()) Peer->SetTracing(false);
            if (bPIE) Workspace->SelectTrace(nullptr);
            Window->RequestDestroyWindow();
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOMissionOverview,"FlowIO.Mission.Overview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOMissionOverview::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"))) return true;
    if (!FEditorFileUtils::LoadMap(TEXT("/Game/FlowIOExamples/Mission_01"),false,true)) return false;
    auto* Asset=LoadObject<UFlowIOGraph>(nullptr,TEXT("/Game/FlowIOExamples/FG_Mission_01.FG_Mission_01"));
    if (!Asset) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOExamples::FCapture(Asset));
    auto* Draft=DuplicateObject<UFlowIOGraph>(Asset,GetTransientPackage(),"FG_Mission_Block");
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOExamples::FCapture(Draft));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOTraceTest, "FlowIO.Editor.PIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOTraceTest::RunTest(const FString& Parameters)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("FlowIOCapture"))) return true;
    auto* Asset = LoadObject<UFlowIOGraph>(nullptr, TEXT("/Game/FlowIOExamples/FG_Factory.FG_Factory"));
    if (!Asset) return false;
    FRequestPlaySessionParams Request;
    Request.EditorPlaySettings = NewObject<ULevelEditorPlaySettings>();
    Request.EditorPlaySettings->SetRunUnderOneProcess(true);
    Request.EditorPlaySettings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
    Request.EditorPlaySettings->SetPlayNumberOfClients(2);
    Request.bAllowOnlineSubsystem = false;
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOExamples::FCapture(Asset,true));
    auto* Guard = LoadObject<UFlowIOGraph>(nullptr, TEXT("/Game/FlowIOExamples/FG_Reinforcements.FG_Reinforcements"));
    if (Guard) { ADD_LATENT_AUTOMATION_COMMAND(FlowIOExamples::FCapture(Guard,true)); }
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOExamples::FCapture(Asset,true,false,true));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOTagPreview, "FlowIO.Integration.TagPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOTagPreview::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"))) return true;
    if (!FEditorFileUtils::LoadMap(TEXT("/Game/FlowIOExamples/Factory"),false,true)) return false;
    auto* Base=LoadObject<UFlowIOGraph>(nullptr,TEXT("/Game/FlowIOExamples/FG_Factory.FG_Factory"));
    if (!Base || Base->Nodes.Num()!=3) return false;
    auto* Draft=DuplicateObject<UFlowIOGraph>(Base,GetTransientPackage(),"FG_TaggedDoors");
    Draft->Nodes[2].Recipient=EFlowIORecipient::Tagged;
    Draft->Nodes[2].RequiredTag=FGameplayTag::RequestGameplayTag("FlowIO.Door.West");
    Draft->Nodes[2].Position.X+=140;
    FRequestPlaySessionParams Request;
    Request.EditorPlaySettings=NewObject<ULevelEditorPlaySettings>();
    Request.EditorPlaySettings->SetRunUnderOneProcess(true);
    Request.EditorPlaySettings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
    Request.EditorPlaySettings->SetPlayNumberOfClients(2);
    Request.bAllowOnlineSubsystem=false;
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOExamples::FCapture(Draft,true));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOAuthorityCapture, "FlowIO.Editor.ServerTrace",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOAuthorityCapture::RunTest(const FString& Parameters)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture"))) return true;
    auto* Asset=LoadObject<UFlowIOGraph>(nullptr,TEXT("/Game/FlowIOExamples/FG_Factory.FG_Factory"));
    if (!Asset) return false;
    FRequestPlaySessionParams Request;
    Request.EditorPlaySettings=NewObject<ULevelEditorPlaySettings>();
    Request.EditorPlaySettings->SetRunUnderOneProcess(true);
    Request.EditorPlaySettings->SetPlayNetMode(EPlayNetMode::PIE_ListenServer);
    Request.EditorPlaySettings->SetPlayNumberOfClients(2);
    Request.bAllowOnlineSubsystem=false;
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FlowIOExamples::FCapture(Asset,true,false,false,true));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOAuthoringTest, "FlowIO.Editor.Authoring",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOAuthoringTest::RunTest(const FString& Parameters)
{
    using namespace FlowIOExamples;
    const bool bCapture = FParse::Param(FCommandLine::Get(), TEXT("FlowIOCapture"));
    if (auto* State=MakeAccessGraph(TEXT("FG_DoorState"),nullptr))
    {
        FFlowIOPlan Plan;
        TestTrue(TEXT("Door state graph"),State->Compile(Plan));
        if (bCapture) { ADD_LATENT_AUTOMATION_COMMAND(FCapture(State)); }
    }
    if (auto* Doors=MakeAccessGraph(TEXT("FG_OpenGroup"),nullptr))
    {
        auto* Access=MakeAccessGraph(TEXT("FG_Access"),Doors);
        FFlowIOPlan Compiled;
        if (!TestTrue(TEXT("Access subgraph example"),Access && Access->Compile(Compiled))) return false;
        if (bCapture)
        {
            ADD_LATENT_AUTOMATION_COMMAND(FCapture(Doors));
            ADD_LATENT_AUTOMATION_COMMAND(FCapture(Access));
        }
    }
    for (bool bSquad : {false,true})
    {
        const FString Name = bSquad ? TEXT("FG_Squad") : TEXT("FG_Factory");
        const FString Path = TEXT("/Game/FlowIOExamples/") + Name;
        auto* Asset = Create(GetTransientPackage(), NAME_None, RF_Transient);
        Populate(*Asset, bSquad);
        FFlowIOPlan Plan;
        TestTrue(TEXT("Factory graph compiles"), Asset->Compile(Plan));
        TestEqual(TEXT("All edges stored"), Asset->Links.Num(), bSquad ? 9 : 2);
        auto* Copy = DuplicateObject<UFlowIOGraph>(Asset, GetTransientPackage());
        TestTrue(TEXT("Duplicate remapped"), Copy->Nodes[0].Id != Asset->Nodes[0].Id && Copy->Compile(Plan));
        auto* Canvas = NewObject<UFlowIOEdGraph>(Asset, NAME_None, RF_Transient);
        Canvas->Schema = UFlowIOSchema::StaticClass();
        Canvas->Rebuild();
        FGraphContextMenuBuilder Menu(Canvas);
        Canvas->GetSchema()->GetGraphContextActions(Menu);
        TMap<FString,int32> Categories;
        for (int32 I=0;I<Menu.GetNumActions();++I)
            ++Categories.FindOrAdd(Menu.GetSchemaAction(I)->GetCategory().ToString());
        TestEqual(TEXT("Variable actions"),Categories.FindRef(TEXT("Variables")),bSquad ? 2 : 0);
        TestEqual(TEXT("Mission events and controls for each listener"),Categories.FindRef(TEXT("Mission")),bSquad ? 5 : 3);
        TestEqual(TEXT("Built-in actions"),Menu.GetNumActions()-Categories.FindRef(TEXT("Variables"))-Categories.FindRef(TEXT("Mission")),16);
        Canvas->RefreshPins();
        TestEqual(TEXT("Reconstruct preserves wires"), Asset->Links.Num(), bSquad ? 9 : 2);
        auto* From = Canvas->Nodes[0]->FindPinChecked(FName("Out"));
        auto* To = Canvas->Nodes[1]->FindPinChecked(FName(bSquad ? "True" : "Out"));
        TestFalse(TEXT("Output to output rejected"), Canvas->GetSchema()->TryCreateConnection(From, To));
        if (bSquad)
        {
            Asset->Variables[0].Name = "Renamed";
            Canvas->RefreshPins();
            TestTrue(TEXT("Rename retains GUID"), Asset->Compile(Plan) && Asset->Links.Num() == 9);
            Asset->Variables[0].Name = "ReinforcementThreshold";
        }
        // Exercise the same context action and default pin edits as the Slate UI.
        auto* Added = Menu.GetSchemaAction(5)->PerformAction(Canvas, nullptr, FVector2f(123,456));
        if (!TestNotNull(TEXT("Add Branch from menu"), Added)) return false;
        auto* Condition = Added->FindPinChecked(FName("Condition"));
        Canvas->GetSchema()->TrySetDefaultValue(*Condition, TEXT("true"));
        TestTrue(TEXT("Inline default stored"), Asset->Nodes.Last().Defaults.FindRef("Condition").BoolValue);
        TestTrue(TEXT("Location stored"), Asset->Nodes.Last().Position == FIntPoint(123,456));
        const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
        if (IFileManager::Get().FileExists(*File))
        {
            Asset = LoadObject<UFlowIOGraph>(nullptr, *(Path + TEXT(".") + Name));
            if (!TestNotNull(TEXT("Load example"), Asset)) return false;
            TestTrue(TEXT("Saved routes compile"), Asset->Compile(Plan));
        }
        else if (FParse::Param(FCommandLine::Get(), TEXT("FlowIOCreateExamples")))
        {
            auto* Package = CreatePackage(*Path);
            Asset = Create(Package, FName(*Name), RF_Public | RF_Standalone);
            Populate(*Asset, bSquad);
            FSavePackageArgs Save;
            Save.TopLevelFlags = RF_Public | RF_Standalone;
            if (!TestTrue(TEXT("Save example"), UPackage::SavePackage(Package, Asset, *File, Save))) return false;
        }
        if (bCapture && !Asset->HasAnyFlags(RF_Transient))
        {
            auto* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
            if (!Editors->FindEditorForAsset(Asset, false))
            {
                const bool bDirty = Asset->GetPackage()->IsDirty();
                TestTrue(TEXT("Open through UE asset definition"), Editors->OpenEditorForAsset(Asset, EToolkitMode::Standalone, nullptr, false));
                if (auto* Instance = Editors->FindEditorForAsset(Asset, false))
                    TestTrue(TEXT("Custom toolkit"), Instance->GetEditorName() == FName("FlowIOEditor"));
                else AddError(TEXT("FlowIO editor not registered"));
                TestTrue(TEXT("Opening preserves package dirty state"), bDirty == Asset->GetPackage()->IsDirty());
                Editors->CloseAllEditorsForAsset(Asset);
            }
            ADD_LATENT_AUTOMATION_COMMAND(FCapture(Asset));
            if (bSquad)
            {
                auto* Example = DuplicateObject<UFlowIOGraph>(Asset, GetTransientPackage(), TEXT("Squad_Overview"));
                ADD_LATENT_AUTOMATION_COMMAND(FCapture(Example,false,true));
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOVariableTest, "FlowIO.Editor.VariableChanges",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOVariableTest::RunTest(const FString& Parameters)
{
    using namespace FlowIOExamples;
    auto* Asset = Create(GetTransientPackage(), NAME_None, RF_Transactional | RF_Transient);
    Populate(*Asset, true);
    const FGuid VariableId = Asset->Variables[0].Id;
    auto Workspace = SNew(SFlowIOWorkspace, Asset);
    FFlowIOPlan Plan;
    // Use the undo buffer only in the isolated command-line test process.
    const bool bIsolated = FParse::Param(FCommandLine::Get(), TEXT("FlowIOCheckUndo"));
    {
        FScopedTransaction Transaction(NSLOCTEXT("FlowIO","TestRemove","FlowIO test remove variable"), bIsolated);
        Asset->Modify();
        Asset->Variables.Reset();
        Workspace->Canvas->RefreshPins();
    }
    TestFalse(TEXT("Deleted variable invalidates Get"), Asset->Compile(Plan));
    TestTrue(TEXT("Error identifies Get"), Plan.ErrorNode == Asset->Nodes[3].Id);
    if (bIsolated)
    {
        GEditor->UndoTransaction();
        if (!TestTrue(TEXT("Variable restored"), Asset->FindVariable(VariableId) != nullptr)) return false;
        TestTrue(TEXT("Undo restores wiring"), Asset->Compile(Plan) && Asset->Links.Num() == 9);
        Asset->Variables[0].Initial.Type = EFlowIOType::Bool;
        Workspace->Canvas->RefreshPins();
        TestEqual(TEXT("Type change disconnects incompatible pins"), Asset->Links.Num(), 7);
    }
    return true;
}
#endif
