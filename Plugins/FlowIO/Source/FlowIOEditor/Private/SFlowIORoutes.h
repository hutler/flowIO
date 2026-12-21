#pragma once
#include "FlowIORoutes.h"
#include "Widgets/SCompoundWidget.h"
#include "EditorUndoClient.h"

class SFlowIORoutes : public SCompoundWidget, public FEditorUndoClient
{
public:
    SLATE_BEGIN_ARGS(SFlowIORoutes) {} SLATE_END_ARGS()
    void Construct(const FArguments&);
    virtual ~SFlowIORoutes() override;
    virtual void PostUndo(bool bOK) override { bDirty = true; }
    virtual void PostRedo(bool bOK) override { bDirty = true; }
    void Refresh();
    void SetLines(bool Enabled);
    int32 PulseCount() const { return Pulses.Num(); }
    int32 DrawnCount = 0;
    void GroupForm(FFlowIOGroupPlan::EMode Mode, FString Value=FString());
    void Edit(FFlowIORoute Row, FFlowIORoute::EChange Change);
    FFlowIORouteIndex Index;
    TArray<TWeakObjectPtr<AActor>> Selection;
private:
    struct FLine
    {
        TWeakObjectPtr<AActor> From, To;
        FString Output, Input;
        double Time = 0;
    };
    TArray<FLine> Lines, Pulses;
    int64 Overflow = 0;
    FDelegateHandle DrawHandle, DeliveryHandle;
    void RebuildLines(const TSet<int32>& Visible);
    void Draw(class UCanvas* Canvas, APlayerController*);
    void Delivered(AActor* From,AActor* To,FName Output,FName Target,FName Input);
    TSharedPtr<SVerticalBox> Body;
    TSharedPtr<SVerticalBox> Form;
    void NewRoute(AFlowIOGraphActor* Runner);
    TSharedRef<SWidget> AddMenu();
    FString Filter;
    bool bDirty = true;
    bool bAll = false;
    EActiveTimerReturnType Update(double,float);
    void Render();
    TSharedRef<SWidget> Route(const FFlowIORoute& Row,bool bInput);
    void Select(FName Name,TOptional<FName> Scope={});
};
