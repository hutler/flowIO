#include "FlowIOScene.h"
#include "FlowIOGraphActor.h"
#include "FlowIOComponent.h"
#include "EngineUtils.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Logging/MessageLog.h"
#include "Misc/UObjectToken.h"

FFlowIOScene::FFocus FFlowIOScene::OnFocus;

void FFlowIOScene::Index(UWorld* World)
{
    Groups.Reset();
    if (!World) return;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (auto* C = It->FindComponentByClass<UFlowIOComponent>())
            if (!C->GetTargetName().IsNone()) Groups.FindOrAdd(C->GetTargetName()).Add(C);
    }
    Groups.KeySort(FNameLexicalLess());
}

TArray<FFlowIONode> FFlowIOScene::Endpoints(const AActor& Actor)
{
    TArray<FFlowIONode> Result;
    auto* C = Actor.FindComponentByClass<UFlowIOComponent>();
    if (!C || C->GetTargetName().IsNone() || !C->HasValidPorts()) return Result;
    auto Collect = [&](const TArray<FFlowIOPort>& Ports, EFlowIOOp Op)
    {
        for (const auto& Port : Ports)
        {
            auto& Rule = Result.AddDefaulted_GetRef();
            Rule.TargetName = C->GetTargetName();
            Rule.Port = Port;
            Rule.Op = Op;
        }
    };
    Collect(C->Outputs, EFlowIOOp::OnOutput);
    Collect(C->Inputs, EFlowIOOp::CallInput);
    return Result;
}

bool FFlowIOScene::Matches(const UFlowIOComponent& C, const FFlowIONode& Node)
{
    if (Node.TargetName != C.GetTargetName() || !C.HasValidPorts()) return false;
    const auto& Ports = Node.IsEvent() ? C.Outputs : C.Inputs;
    return Ports.ContainsByPredicate([&](const FFlowIOPort& Port)
    {
        return Port.Id == Node.Port.Id && Port.Fields.OrderIndependentCompareEqual(Node.Port.Fields);
    });
}

TArray<FFlowIOIssue> FFlowIOScene::Check(const UFlowIOGraph* Graph) const
{
    TArray<FFlowIOIssue> Result;
    if (!Graph) return { {FGuid(),TEXT("No FlowIO graph assigned"),true} };
    FFlowIOPlan Plan;
    if (!Graph->Compile(Plan)) Result.Add({Plan.ErrorNode, Plan.Error, true});
    for (const auto& Node : Graph->Nodes)
    {
        if ((!Node.IsEvent() && Node.Op != EFlowIOOp::CallInput) || Node.TargetName.IsNone() || Node.Port.Id.IsNone()) continue;
        const FGroup* Group = Groups.Find(Node.TargetName);
        const FString Endpoint = Node.TargetName.ToString() + TEXT(".") + Node.Port.Id.ToString();
        int32 Matched = 0;
        TArray<FString> Invalid;
        if (Group)
        {
            for (const auto& Weak : *Group)
                if (auto* C = Weak.Get())
                {
                    if (Matches(*C, Node)) ++Matched;
                    else Invalid.Add(C->GetOwner()->GetActorLabel());
                }
        }
        if (!Matched && Invalid.IsEmpty())
            Result.Add({Node.Id, Endpoint + TEXT(" — no loaded actors. May be spawned later."), false});
        if (Invalid.Num())
            Result.Add({Node.Id, FString::Printf(TEXT("%s — %d/%d compatible. Check %s on %s"), *Endpoint, Matched,
                Matched + Invalid.Num(), Node.IsEvent() ? TEXT("output") : TEXT("input"), *FString::Join(Invalid, TEXT(", "))), !Matched});
    }
    return Result;
}

void FFlowIOScene::CheckMap(AFlowIOGraphActor* Owner)
{
    FFlowIOScene Scene;
    Scene.Index(Owner->GetWorld());
    FMessageLog Log("MapCheck");
    for (const auto& Issue : Scene.Check(Owner->Graph))
    {
        auto Line = Log.Message(Issue.bError ? EMessageSeverity::Error : EMessageSeverity::Warning);
        Line->AddToken(FUObjectToken::Create(Owner));
        Line->AddToken(FTextToken::Create(FText::FromString(Issue.Message)));
        if (Owner->Graph)
        {
            TWeakObjectPtr<UFlowIOGraph> Graph(Owner->Graph);
            Line->AddToken(FActionToken::Create(INVTEXT("Open node"), INVTEXT("Focus this rule in FlowIO"),
                FOnActionTokenExecuted::CreateLambda([Graph, Id=Issue.Node]
                {
                    if (!Graph.IsValid() || !GEditor) return;
                    GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Graph.Get());
                    OnFocus.Broadcast(Graph.Get(), Id);
                })));
        }
    }
}
