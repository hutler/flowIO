#pragma once

#include "CoreMinimal.h"
#include "FlowIOListener.h"
#include "FlowIOGraph.generated.h"

UENUM()
enum class EFlowIOOp : uint8
{
    OnOutput, Listener, CallInput, Sequence, Delay, Branch, Get, Set, Compare, And,
    Gate, Counter, DoOnce, Timer, WaitForOutput,
    Entry, Return, CallSubgraph,
    OnGraphStart, CustomEvent, CallEvent, OnStateChanged, SetMissionState, IsMissionState,
    EnableListener, DisableListener, Reroute
};

UENUM()
enum class EFlowIODeliveryMode : uint8 { Immediate, WaitForTarget, RememberState };

UENUM()
enum class EFlowIORecipient : uint8
{
    Group UMETA(DisplayName="Whole group"),
    Tagged UMETA(DisplayName="Exact tag"),
    Source UMETA(DisplayName="Event source"),
    Instigator UMETA(DisplayName="Event instigator")
};

UENUM()
enum class EFlowIOWait : uint8 { Any, All };

UENUM()
enum class EFlowIOCompare : uint8
{
    Equal, NotEqual, Greater, GreaterEqual, Less, LessEqual
};

USTRUCT()
struct FLOWIO_API FFlowIOVariable
{
    GENERATED_BODY()

    UPROPERTY(meta=(IgnoreForMemberInitializationTest))
    FGuid Id = FGuid::NewGuid();

    UPROPERTY(EditAnywhere, Category="Variable")
    FName Name;

    UPROPERTY(EditAnywhere, Category="Variable")
    FFlowIOValue Initial;

    UPROPERTY(EditAnywhere, Category="Variable")
    bool bSaveGame = false;
};

struct FLOWIO_API FFlowIOPin
{
    FName Name;
    bool bInput;
    bool bExec;
    EFlowIOType Type = EFlowIOType::Bool;
};

USTRUCT()
struct FLOWIO_API FFlowIONode
{
    GENERATED_BODY()

    UPROPERTY(meta=(IgnoreForMemberInitializationTest))
    FGuid Id = FGuid::NewGuid();

    UPROPERTY()
    EFlowIOOp Op = EFlowIOOp::OnOutput;

    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::OnOutput || Op == EFlowIOOp::Listener || Op == EFlowIOOp::CallInput || Op == EFlowIOOp::WaitForOutput", EditConditionHides))
    FName TargetName;

    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::OnOutput || Op == EFlowIOOp::Listener || Op == EFlowIOOp::CallInput || Op == EFlowIOOp::WaitForOutput", EditConditionHides))
    bool bGlobal = false;

    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::OnOutput || Op == EFlowIOOp::Listener || Op == EFlowIOOp::CallInput || Op == EFlowIOOp::WaitForOutput || Op == EFlowIOOp::Entry || Op == EFlowIOOp::Return || Op == EFlowIOOp::CustomEvent", EditConditionHides))
    FFlowIOPort Port;

    // Persistent link to a CustomEvent or Listener in the same graph.
    UPROPERTY()
    FGuid Reference;

    UPROPERTY(EditAnywhere, Category="Mission", meta=(EditCondition="Op == EFlowIOOp::SetMissionState || Op == EFlowIOOp::IsMissionState",EditConditionHides))
    FName Stage;

    // Legacy assets subscribe at startup. New editor-created listeners wait for Start.
    UPROPERTY(EditAnywhere, Category="Listener", meta=(EditCondition="Op == EFlowIOOp::Listener", EditConditionHides))
    bool bStartByPin = false;

    UPROPERTY(EditAnywhere, Category="Listener", meta=(EditCondition="Op == EFlowIOOp::Listener && !bStartByPin", EditConditionHides))
    bool bInitiallyEnabled = true;

    UPROPERTY(EditAnywhere, Category="Listener", meta=(EditCondition="Op == EFlowIOOp::Listener && bStartByPin", EditConditionHides, ClampMin="0", ClampMax="32"))
    int32 PassOutputs = 1;

    UPROPERTY(EditAnywhere, Category="Listener", meta=(EditCondition="Op == EFlowIOOp::Listener && bStartByPin", EditConditionHides, TitleProperty="Id"))
    TArray<FFlowIOPort> AdditionalEvents;

    bool PinListener() const { return Op==EFlowIOOp::Listener && bStartByPin; }
    static FName PassPin(int32 Index);
    FName EventPin(FName Output) const;
    FName FieldPin(FName Output,FName Field) const;
    const FFlowIOPort* EventPort(FName Output) const;
    bool IsEventPin(FName Pin) const;
    bool OwnsField(FName ExecPin,FName Field) const;

    UPROPERTY()
    bool bExecWire = true;
    UPROPERTY()
    EFlowIOType WireType = EFlowIOType::Bool;

    bool LocalRoot() const { return Op==EFlowIOOp::OnGraphStart || Op==EFlowIOOp::CustomEvent || Op==EFlowIOOp::OnStateChanged; }

    UPROPERTY(EditAnywhere, Category="Subgraph", meta=(EditCondition="Op == EFlowIOOp::CallSubgraph", EditConditionHides))
    TObjectPtr<class UFlowIOGraph> Subgraph;

    UPROPERTY(EditAnywhere, Category="Subgraph", meta=(EditCondition="Op == EFlowIOOp::CallSubgraph", EditConditionHides))
    TMap<FName,FName> Roles;

    UPROPERTY(EditAnywhere, Category="Subgraph", meta=(EditCondition="Op == EFlowIOOp::CallSubgraph", EditConditionHides, Units="s"))
    float CallTimeout = 30.f;

    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::Listener", EditConditionHides))
    TSubclassOf<UFlowIOListener> ListenerClass = UFlowIOListener::StaticClass();

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::Sequence", EditConditionHides, ClampMin="2", ClampMax="32"))
    int32 Branches = 2;

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::Delay || Op == EFlowIOOp::Timer || Op == EFlowIOOp::WaitForOutput", EditConditionHides, ClampMin="0", Units="s"))
    float Seconds = 1.f;

    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::CallInput", EditConditionHides))
    EFlowIODeliveryMode DeliveryMode = EFlowIODeliveryMode::Immediate;

    // Context modes only select actors already in the addressed group. Missing context selects nobody.
    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::CallInput", EditConditionHides))
    EFlowIORecipient Recipient = EFlowIORecipient::Group;

    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::CallInput && Recipient == EFlowIORecipient::Tagged", EditConditionHides))
    FGameplayTag RequiredTag;

    FString RecipientLabel() const;

    UPROPERTY(EditAnywhere, Category="Endpoint", meta=(EditCondition="Op == EFlowIOOp::CallInput && DeliveryMode != EFlowIODeliveryMode::Immediate", EditConditionHides, ClampMin="0.01", ClampMax="86400", Units="s"))
    float Lifetime = 30.f;

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::Counter", EditConditionHides, ClampMin="1"))
    int32 Threshold = 3;

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::Gate", EditConditionHides))
    bool bStartOpen = false;

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::WaitForOutput", EditConditionHides))
    EFlowIOWait WaitMode = EFlowIOWait::Any;

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::WaitForOutput", EditConditionHides))
    bool bOriginalSourceOnly = false;

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::Compare", EditConditionHides))
    EFlowIOCompare Comparison = EFlowIOCompare::Greater;

    UPROPERTY(EditAnywhere, Category="Logic", meta=(EditCondition="Op == EFlowIOOp::Compare", EditConditionHides))
    bool bUseFloat = false;

    UPROPERTY()
    FGuid Variable;

    UPROPERTY()
    TMap<FName, FFlowIOValue> Defaults;

#if WITH_EDITORONLY_DATA
    UPROPERTY()
    FIntPoint Position = FIntPoint::ZeroValue;
#endif

    bool IsEvent() const { return Op == EFlowIOOp::OnOutput || Op == EFlowIOOp::Listener; }
    TArray<FFlowIOPin> Pins(const class UFlowIOGraph& Asset) const;
    static FName SequencePin(int32 Index);
};

USTRUCT()
struct FLOWIO_API FFlowIOLink
{
    GENERATED_BODY()

    UPROPERTY()
    FGuid From;
    UPROPERTY()
    FName Output;
    UPROPERTY()
    FGuid To;
    UPROPERTY()
    FName Input;
};

// Generated on demand. Indices always refer to the same immutable graph snapshot.
struct FLOWIO_API FFlowIOPlan
{
    using FSocket = TPair<int32, FName>;
    TMap<FSocket, FSocket> Next;
    TMap<FSocket, FSocket> Sources;
    TArray<int32> Events;
    TMap<int32,int32> References;
    int32 StartNode = INDEX_NONE;
    TArray<int32> StateEvents;
    int32 Entry = INDEX_NONE;
    int32 Return = INDEX_NONE;
    FGuid ErrorNode;
    FString Error;
};

// Editor-only layout data. No dependency on UnrealEd in the game module.
USTRUCT()
struct FLOWIO_API FFlowIOComment
{
    GENERATED_BODY()
    UPROPERTY() FGuid Id;
    UPROPERTY() FString Text;
    UPROPERTY() FText Details;
    UPROPERTY() FIntPoint Position = FIntPoint::ZeroValue;
    UPROPERTY() FIntPoint Size = FIntPoint(440,240);
    UPROPERTY() FLinearColor Color = FLinearColor(.07f,.27f,.32f,1);
    UPROPERTY() int32 FontSize = 18;
    UPROPERTY() bool bMoveGroup = true;
    UPROPERTY() bool bShowBubble = false;
    UPROPERTY() bool bTintBubble = false;
};

USTRUCT()
struct FLOWIO_API FFlowIOBookmark
{
    GENERATED_BODY()
    UPROPERTY() FString Name;
    UPROPERTY() FVector2f Origin=FVector2f::ZeroVector;
    UPROPERTY() float Zoom=1;
};

USTRUCT()
struct FLOWIO_API FFlowIOBlock
{
    GENERATED_BODY()
    UPROPERTY() FGuid Id;
    UPROPERTY() FString Name;
    UPROPERTY() FIntPoint Position=FIntPoint::ZeroValue;
    UPROPERTY() TArray<FGuid> Members;
};

UCLASS(BlueprintType)
class FLOWIO_API UFlowIOGraph : public UObject
{
    GENERATED_BODY()

public:
    UPROPERTY()
    int32 FormatVersion = 1;

    UPROPERTY(EditAnywhere, Category="Variables", meta=(TitleProperty="Name"))
    TArray<FFlowIOVariable> Variables;

    // Ordered stage names. A fresh mission begins at the first one.
    UPROPERTY(EditAnywhere, Category="Mission")
    TArray<FName> MissionStates;

    const FFlowIONode* FindNode(FGuid Id) const
    {
        return Nodes.FindByPredicate([Id](const FFlowIONode& N){return N.Id==Id;});
    }

    UPROPERTY()
    TArray<FFlowIONode> Nodes;

    UPROPERTY()
    TArray<FFlowIOLink> Links;

#if WITH_EDITORONLY_DATA
    UPROPERTY()
    TArray<FFlowIOComment> Comments;

    UPROPERTY()
    TArray<FFlowIOBookmark> Bookmarks;

    UPROPERTY()
    TArray<FFlowIOBlock> Blocks;
#endif

    const FFlowIOVariable* FindVariable(FGuid Id) const;
    bool Compile(FFlowIOPlan& Plan, const FFlowIOLink* PreviewLink = nullptr) const;
    virtual void PostLoad() override;
private:
    bool CompileInternal(FFlowIOPlan& Plan, const FFlowIOLink* PreviewLink, TSet<const UFlowIOGraph*>& Visiting,
                         TSet<const UFlowIOGraph*>& Checked) const;
public:
    virtual void PostDuplicate(EDuplicateMode::Type Mode) override;
#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
};
