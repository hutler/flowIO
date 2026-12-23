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
    const auto& Ports = (Node.IsEvent() || Node.Op==EFlowIOOp::WaitForOutput) ? C.Outputs : C.Inputs;
    return Ports.ContainsByPredicate([&](const FFlowIOPort& Port)
    {
        return Port.Id == Node.Port.Id && ((Node.Op==EFlowIOOp::WaitForOutput && Node.Port.Fields.IsEmpty()) ||
            Port.Fields.OrderIndependentCompareEqual(Node.Port.Fields));
    });
}

TArray<FFlowIOIssue> FFlowIOScene::Check(const UFlowIOGraph* Graph) const
{
    TArray<FFlowIOIssue> Result;
    if (!Graph) return { {FGuid(),TEXT("No FlowIO graph assigned"),true} };
    FFlowIOPlan Plan;
    const bool bCompiled = Graph->Compile(Plan);
    if (!bCompiled) Result.Add({Plan.ErrorNode, Plan.Error, true});
    // A standalone subgraph has no caller to bind its roles. Check endpoints
    // in the parent and focus the call site for errors in a nested graph.
    if (Plan.Entry != INDEX_NONE) return Result;
    TMap<const UFlowIOGraph*,TArray<TMap<FName,FName>>> Checked;
    TFunction<void(const UFlowIOGraph*,const TMap<FName,FName>&,FGuid)> Visit;
    Visit = [&](const UFlowIOGraph* Asset, const TMap<FName,FName>& Roles, FGuid Call)
    {
        auto& Seen = Checked.FindOrAdd(Asset);
        if (Seen.ContainsByPredicate([&](const auto& Prior){ return Prior.OrderIndependentCompareEqual(Roles); })) return;
        Seen.Add(Roles);
        for (const auto& Rule : Asset->Nodes)
        {
            if (bCompiled && Rule.Op == EFlowIOOp::CallSubgraph)
            {
                auto Bindings = Rule.Roles;
                for (auto& Pair : Bindings)
                    if (auto* Bound = Roles.Find(Pair.Value)) Pair.Value = *Bound;
                Visit(Rule.Subgraph.Get(), Bindings, Call.IsValid() ? Call : Rule.Id);
                continue;
            }
            auto Node = Rule;
            if (auto* Target = Roles.Find(Node.TargetName)) Node.TargetName = *Target;
            if (Call.IsValid()) Node.Id = Call;
            if ((!Node.IsEvent() && Node.Op != EFlowIOOp::CallInput && Node.Op != EFlowIOOp::WaitForOutput) || Node.TargetName.IsNone() || Node.Port.Id.IsNone()) continue;
            auto CheckPort=[&](const FFlowIOPort& Port)
            {
                Node.Port=Port;
                const FGroup* Group = Groups.Find(Node.TargetName);
                const FString Endpoint = Node.TargetName.ToString() + TEXT(".") + Node.Port.Id.ToString();
                int32 Matched = 0;
                TArray<FString> Invalid;
                if (Group)
                {
                    for (const auto& Weak : *Group)
                        if (auto* C = Weak.Get())
                        {
                            if (Node.Op==EFlowIOOp::CallInput && Node.Recipient==EFlowIORecipient::Tagged &&
                                !C->RecipientTags.HasTagExact(Node.RequiredTag)) continue;
                            if (Matches(*C, Node)) ++Matched;
                            else Invalid.Add(C->GetOwner()->GetActorLabel());
                        }
                }
                if (!Matched && Invalid.IsEmpty())
                    Result.Add({Node.Id, Endpoint + (Node.Op==EFlowIOOp::CallInput && Node.Recipient==EFlowIORecipient::Tagged ?
                        TEXT(" — no loaded actors with tag ") + Node.RequiredTag.ToString() : FString(TEXT(" — no loaded actors. May be spawned later."))), false});
                if (Invalid.Num())
                    Result.Add({Node.Id, FString::Printf(TEXT("%s — %d/%d compatible. Check %s on %s"), *Endpoint, Matched,
                        Matched + Invalid.Num(), (Node.IsEvent() || Node.Op==EFlowIOOp::WaitForOutput) ? TEXT("output") : TEXT("input"), *FString::Join(Invalid, TEXT(", "))), !Matched});
            };
            CheckPort(Rule.Port);
            if (Rule.PinListener()) for (const auto& P:Rule.AdditionalEvents) CheckPort(P);
        }
    };
    Visit(Graph, {}, {});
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
