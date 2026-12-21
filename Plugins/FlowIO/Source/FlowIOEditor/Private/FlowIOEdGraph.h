#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphSchema.h"
#include "FlowIOGraph.h"
#include "EdGraphNode_Comment.h"
#include "FlowIOEdGraph.generated.h"

UCLASS()
class UFlowIOEdGraph : public UEdGraph
{
    GENERATED_BODY()

public:
    UFlowIOGraph* Asset() const { return GetTypedOuter<UFlowIOGraph>(); }
    bool bUpdating = false;
    FSimpleDelegate OnStored;
    TSet<TPair<FGuid,FName>> HotOutputs;
    TSet<TPair<FGuid,FName>> RecordedOutputs;
    bool bTracing = false;
    TSet<FGuid> PendingNodes;
    TSet<FGuid> Breakpoints;
    FGuid HitNode;
    class UFlowIOCommentNode* AddComment(const FFlowIOComment& Data);
    void Rebuild();
    void Store();
    void RefreshPins();
    class UFlowIOEdNode* AddRule(FFlowIONode Rule, FVector2f Position);
};

UCLASS()
class UFlowIOEdNode : public UEdGraphNode
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, Category="Node", meta=(ShowOnlyInnerProperties))
    FFlowIONode Rule;

    UFlowIOEdGraph* Canvas() const { return CastChecked<UFlowIOEdGraph>(GetGraph()); }
    virtual void AllocateDefaultPins() override;
    virtual void NodeConnectionListChanged() override;
    virtual void PinConnectionListChanged(UEdGraphPin*) override { NodeConnectionListChanged(); }
    virtual void PinDefaultValueChanged(UEdGraphPin* Pin) override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
    virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
    virtual FLinearColor GetNodeTitleColor() const override;
    virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;
};

UCLASS()
class UFlowIOCommentNode : public UEdGraphNode_Comment
{
    GENERATED_BODY()
public:
    FFlowIOComment Snapshot() const;
    virtual void ResizeNode(const FVector2f& Size) override;
    virtual void OnRenameNode(const FString& NewName) override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
    virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;
};

UCLASS()
class UFlowIOSchema : public UEdGraphSchema
{
    GENERATED_BODY()

public:
    virtual void GetGraphContextActions(FGraphContextMenuBuilder& Builder) const override;
    virtual const FPinConnectionResponse CanCreateConnection(const UEdGraphPin* A, const UEdGraphPin* B) const override;
    virtual FLinearColor GetPinTypeColor(const FEdGraphPinType& Type) const override;
    virtual void TrySetDefaultValue(UEdGraphPin& Pin, const FString& Value, bool bMarkAsModified = true) const override;
    virtual FConnectionDrawingPolicy* CreateConnectionDrawingPolicy(int32 Back, int32 Front, float Zoom,
        const FSlateRect& Clip, FSlateWindowElementList& Draw, UEdGraph* Graph) const override;
};
