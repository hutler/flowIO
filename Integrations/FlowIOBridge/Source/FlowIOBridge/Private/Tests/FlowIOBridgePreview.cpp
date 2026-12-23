#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "FlowIOBridgeNodes.h"
#include "FlowAsset.h"
#include "Nodes/Graph/FlowNode_Start.h"
#include "Nodes/Graph/FlowNode_Finish.h"
#include "Graph/FlowGraph.h"
#include "Graph/FlowGraphSchema.h"
#include "Graph/Nodes/FlowGraphNode.h"
#include "GraphEditor.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SBoxPanel.h"
#include "ImageUtils.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"

namespace FlowIOBridgePreview
{
    class FCapture : public IAutomationLatentCommand
    {
        TStrongObjectPtr<UFlowAsset> Asset;
        TSharedPtr<SWindow> Window;
        TSharedPtr<SWidget> View;
        double StartTime=0;
    public:
        explicit FCapture(UFlowAsset* InAsset) : Asset(InAsset) {}
        virtual bool Update() override
        {
            if (!Window)
            {
                auto* Graph=Asset->GetGraph();
                auto Canvas=SNew(SGraphEditor).GraphToEdit(Graph);
                FDetailsViewArgs Args;
                Args.bAllowSearch=false;
                Args.bHideSelectionTip=true;
                auto Details=FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(Args);
                View=SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().FillWidth(.74f)[Canvas]
                    +SHorizontalBox::Slot().FillWidth(.26f)[Details];
                Window=SNew(SWindow).ClientSize(FVector2f(1520,610)).AdjustInitialSizeAndPositionForDPIScale(false)
                    .AutoCenter(EAutoCenter::None).SaneWindowPlacement(false).CreateTitleBar(false)
                    .UseOSWindowBorder(false).SizingRule(ESizingRule::FixedSize)[View.ToSharedRef()];
                FSlateApplication::Get().AddWindow(Window.ToSharedRef());
                for (UEdGraphNode* Node : Graph->Nodes)
                    if (auto* Wait=Cast<UFlowNode_WaitFlowIO>(Asset->GetNode(Node->NodeGuid)))
                    {
                        Details->SetObject(Wait);
                        Canvas->SetNodeSelection(Node,true);
                    }
                Canvas->SetViewLocation(FVector2f(-80,-65),1.f);
                StartTime=FPlatformTime::Seconds();
                return false;
            }
            if (FPlatformTime::Seconds()-StartTime<1.2) return false;
            TArray<FColor> Pixels;
            FIntVector Size;
            bool Saved=false;
            if (FSlateApplication::Get().TakeScreenshot(View.ToSharedRef(),Pixels,Size))
            {
                for (auto& Pixel:Pixels) Pixel.A=255;
                TArray64<uint8> Encoded;
                FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,Encoded);
                Saved=FFileHelper::SaveArrayToFile(Encoded,*(FPaths::ProjectSavedDir()/TEXT("FlowIOCaptures/FlowIOBridge.png")));
            }
            Window->RequestDestroyWindow();
            if (!Saved) UE_LOG(LogTemp,Error,TEXT("FlowIOBridge capture failed"));
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOBridgePreview,"FlowIO.Integration.FlowGraph.Editor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOBridgePreview::RunTest(const FString&)
{
    const FString Path=TEXT("/FlowIOBridge/Examples/FG_FactoryBridge");
    const bool Create=FParse::Param(FCommandLine::Get(),TEXT("FlowIOCreateBridgeExample")) && !FPackageName::DoesPackageExist(Path);
    auto* Package=Create ? CreatePackage(*Path) : GetTransientPackage();
    auto* Asset=Create ? NewObject<UFlowAsset>(Package,TEXT("FG_FactoryBridge"),RF_Public|RF_Standalone|RF_Transactional)
        : NewObject<UFlowAsset>(Package,NAME_None,RF_Transactional);
    UFlowGraph::CreateGraph(Asset,UFlowGraphSchema::StaticClass(),false);
    auto* Graph=CastChecked<UFlowGraph>(Asset->GetGraph());
    auto Add=[&](UClass* Class,int X,int Y)
    {
        auto* Node=NewObject<UFlowGraphNode>(Graph);
        Node->CreateNewGuid();
        Node->NodePosX=X;
        Node->NodePosY=Y;
        Graph->AddNode(Node,false,false);
        auto* Rule=Asset->CreateNode(Class,Node);
        Node->SetNodeTemplate(Rule);
        Node->MarkNeedsFullReconstruction();
        Node->ReconstructNode();
        return Node;
    };
    auto* Start=Add(UFlowNode_Start::StaticClass(),0,180);
    auto* Wait=Add(UFlowNode_WaitFlowIO::StaticClass(),235,180);
    auto* Send=Add(UFlowNode_SendFlowIO::StaticClass(),615,30);
    auto* Done=Add(UFlowNode_Finish::StaticClass(),615,325);
    auto* Failed=Add(UFlowNode_Finish::StaticClass(),920,65);
    auto* Subscription=CastChecked<UFlowNode_WaitFlowIO>(Asset->GetNode(Wait->NodeGuid));
    auto* Command=CastChecked<UFlowNode_SendFlowIO>(Asset->GetNode(Send->NodeGuid));
    Subscription->TargetName=Command->TargetName="FactoryDoors";
    Subscription->Output="OnOpened";
    Command->Input="Open";
    auto Wire=[](UFlowGraphNode* A,FName Out,UFlowGraphNode* B,FName In)
    {
        auto* Output=A->FindPin(Out,EGPD_Output);
        auto* Input=B->FindPin(In,EGPD_Input);
        if (!Output || !Input) return false;
        Output->MakeLinkTo(Input);
        return true;
    };
    if (!TestTrue(TEXT("Connect bridge pins"), Wire(Start,"Out",Wait,"Start") &&
        Wire(Wait,"Armed",Send,"In") && Wire(Wait,"Received",Done,"In") && Wire(Send,"Failed",Failed,"In"))) return false;
    Asset->HarvestNodeConnections();
    TestTrue(TEXT("FlowGraph keeps both connections"),Subscription->GetConnection("Armed").NodeGuid==Send->NodeGuid &&
        Subscription->GetConnection("Received").NodeGuid==Done->NodeGuid);
    if (Create)
    {
        FSavePackageArgs Save;
        Save.TopLevelFlags=RF_Public|RF_Standalone;
        const FString File=FPackageName::LongPackageNameToFilename(Path,FPackageName::GetAssetPackageExtension());
        if (!UPackage::SavePackage(Package,Asset,*File,Save)) return false;
    }
    if (FParse::Param(FCommandLine::Get(),TEXT("FlowIOCapture")))
    {
        ADD_LATENT_AUTOMATION_COMMAND(FlowIOBridgePreview::FCapture(Asset));
    }
    return true;
}
#endif
