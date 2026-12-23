#if WITH_DEV_AUTOMATION_TESTS
#include "SFlowIOWorkspace.h"
#include "FlowIOComponent.h"
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Engine/World.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOSceneTest, "FlowIO.Editor.Scene",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOSceneTest::RunTest(const FString& Parameters)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("FlowIOCheckUndo"))) return true;
    const FString Root = TEXT("/Temp/FlowIO_") + FGuid::NewGuid().ToString();
    auto* Package = CreatePackage(*Root);
    auto* Graph = NewObject<UFlowIOGraph>(Package, TEXT("TestGraph"), RF_Public | RF_Standalone | RF_Transactional);
    auto Workspace = SNew(SFlowIOWorkspace, Graph);
    auto* Canvas = Workspace->Canvas.Get();
    auto* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
    auto Spawn = [World](FName Name, FName Port, bool bOutput)
    {
        auto* Actor = World->SpawnActor<AActor>();
        auto* C = NewObject<UFlowIOComponent>(Actor);
        C->SetTargetName(Name);
        (bOutput ? C->Outputs : C->Inputs).AddDefaulted_GetRef().Id = Port;
        C->RegisterComponent();
        return Actor;
    };
    auto* Source = Spawn("Button","Press",true);
    auto* Door = Spawn("Doors","Open",false);
    auto* Wrong = Spawn("Doors","Close",false);
    Wrong->SetActorLabel(TEXT("Wrong door"));
    Workspace->DropActors({Source}, Canvas, FVector2f(0,0));
    Workspace->DropActors({Door}, Canvas, FVector2f(500,0));
    Door->SetActorLabel(TEXT("Renamed door"));
    FFlowIOScene Scene;
    Scene.Index(World);
    const auto Issues = Scene.Check(Graph);
    TestTrue(TEXT("Incompatible actor identified"), Issues.Num() == 1 && !Issues[0].bError &&
        Issues[0].Message.Contains("Wrong door") && Issues[0].Message.Contains("Doors.Open"));
    auto* West=Door->FindComponentByClass<UFlowIOComponent>();
    auto& Call=Graph->Nodes[1];
    Call.Recipient=EFlowIORecipient::Tagged;
    Call.RequiredTag=FGameplayTag::RequestGameplayTag("FlowIO.Tests.Alarm");
    TestTrue(TEXT("Missing tag is reported"),Scene.Check(Graph).ContainsByPredicate(
        [](const auto& Item){return Item.Message.Contains(TEXT("FlowIO.Tests.Alarm"));}));
    West->RecipientTags.AddTag(Call.RequiredTag);
    TestTrue(TEXT("Ignore incompatible actors outside the filter"),Scene.Check(Graph).IsEmpty());
    Call.Recipient=EFlowIORecipient::Group;
    World->DestroyWorld(false);
    if (!TestEqual(TEXT("Two endpoints"), Graph->Nodes.Num(), 2)) return false;
    TestTrue(TEXT("Addresses survive world destruction"), Graph->Nodes[0].Op == EFlowIOOp::OnOutput &&
        Graph->Nodes[0].TargetName == "Button" && Graph->Nodes[1].Op == EFlowIOOp::CallInput &&
        Graph->Nodes[1].TargetName == "Doors");
    Scene.Index(nullptr);
    auto Missing = Scene.Check(Graph);
    TestTrue(TEXT("Dynamic binding warnings"), Missing.Num() == 2 && !Missing[0].bError && !Missing[1].bError);
    TestTrue(TEXT("Shortcut D"), Workspace->SpawnShortcut(FInputChord(EKeys::D),FVector2f(300,0)).IsEventHandled());
    if (!TestEqual(TEXT("Delay added"), Canvas->Nodes.Num(), 3)) return false;
    auto Wire = [Canvas](int A,int B)
    {
        return Canvas->GetSchema()->TryCreateConnection(Canvas->Nodes[A]->FindPinChecked(FName("Out")),
            Canvas->Nodes[B]->FindPinChecked(FName("In")));
    };
    TestTrue(TEXT("Source, delay, door"), Wire(0,2) && Wire(2,1));
    Workspace->GraphView->ClearSelectionSet();
    Workspace->GraphView->SetNodeSelection(Canvas->Nodes[1],true);
    Workspace->GraphView->SetNodeSelection(Canvas->Nodes[2],true);
    Workspace->CopySelection();
    Workspace->PasteAt(FVector2f(300,350));
    if (!TestTrue(TEXT("Only internal links copied"), Graph->Nodes.Num() == 5 && Graph->Links.Num() == 3)) return false;
    const FGuid Copied = Graph->Nodes[3].Id;
    TestTrue(TEXT("New identities"), Copied != Graph->Nodes[1].Id && Graph->Nodes[3].TargetName == "Doors"
        && Graph->Links.Last().To == Copied && Graph->Links.Last().From == Graph->Nodes[4].Id);
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo paste"), Graph->Nodes.Num() == 3 && Graph->Links.Num() == 2);
    GEditor->RedoTransaction();
    AddInfo(FString::Printf(TEXT("Redo: %d nodes, %d links, expected %s, got %s"), Graph->Nodes.Num(), Graph->Links.Num(),
        *Copied.ToString(), Graph->Nodes.IsValidIndex(3) ? *Graph->Nodes[3].Id.ToString() : TEXT("missing")));
    if (!TestTrue(TEXT("Redo paste"), Graph->Nodes.Num() == 5 && Graph->Nodes[3].Id == Copied && Graph->Links.Num() == 3)) return false;
    Workspace->GraphView->ClearSelectionSet();
    Workspace->CreateComment();
    auto* Box = Cast<UFlowIOCommentNode>(Canvas->Nodes.Last());
    if (!TestNotNull(TEXT("Comment created"), Box)) return false;
    Box->OnRenameNode(TEXT("Factory access"));
    Box->ResizeNode(FVector2f(615,345));
    Workspace->FindInGraph(TEXT("ACCESS fac"));
    TestTrue(TEXT("Comment token search"), Workspace->Matches.Num()==1 && Workspace->Matches[0]==Box->NodeGuid);
    Workspace->FindInGraph(TEXT("doors open"));
    TestEqual(TEXT("Search both door nodes"), Workspace->Matches.Num(),2);
    const FKeyEvent Next(EKeys::F3, FModifierKeysState(),0,false,0,0);
    TestTrue(TEXT("Navigate matches"), Workspace->OnKeyDown(FGeometry(),Next).IsEventHandled());
    TestTrue(TEXT("First match focused"), Workspace->GraphView->GetSelectedNodes().Contains(Canvas->Nodes[1]));
    Workspace->OnKeyDown(FGeometry(),Next);
    TestTrue(TEXT("Second match focused"), Workspace->GraphView->GetSelectedNodes().Contains(Canvas->Nodes[3]));
    Workspace->FindInGraph(TEXT("NoSuchPort"));
    TestTrue(TEXT("Empty results"),Workspace->Matches.IsEmpty());
    Workspace->GraphView->ClearSelectionSet();
    Workspace->GraphView->SetNodeSelection(Box,true);
    Workspace->CopySelection();
    Workspace->PasteAt(FVector2f(300,600));
    if (!TestEqual(TEXT("Paste comment"),Graph->Comments.Num(),2)) return false;
    TestTrue(TEXT("Independent comments"),Graph->Comments[0].Id != Graph->Comments[1].Id);
    GEditor->UndoTransaction();
    TestEqual(TEXT("Undo comment"),Graph->Comments.Num(),1);
    GEditor->RedoTransaction();
    Canvas->RefreshPins();
    TestTrue(TEXT("Redo comment"),Graph->Comments.Num()==2 && Graph->Links.Num()==3);
    const FString File = FPackageName::LongPackageNameToFilename(Root + TEXT("_Reload"), FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Save;
    Save.TopLevelFlags = RF_Public | RF_Standalone;
    if (!TestTrue(TEXT("Save after redo"), UPackage::SavePackage(Package, Graph, *File, Save))) return false;
    auto* Loaded = LoadPackage(nullptr, *(Root + TEXT("_Reload")), LOAD_None);
    auto* Restored = Loaded ? FindObject<UFlowIOGraph>(Loaded, TEXT("TestGraph")) : nullptr;
    FFlowIOPlan Plan;
    TestTrue(TEXT("Reopened graph"), Restored && Restored != Graph && Restored->Compile(Plan) &&
        Restored->Nodes.Num() == 5 && Restored->Nodes[3].Id == Copied && Restored->Links.Num() == 3);
    TestTrue(TEXT("Reload layout and text"), Restored && Restored->Comments.Num() == 2 &&
        Restored->Comments[0].Size == FIntPoint(615,345) && Restored->Comments[1].Text == TEXT("Factory access") &&
        Restored->Comments[1].Position == FIntPoint(300,600));
    if (Loaded) ResetLoaders(Loaded);
    IFileManager::Get().Delete(*File);
    Package->SetDirtyFlag(false);
    return true;
}
#endif
