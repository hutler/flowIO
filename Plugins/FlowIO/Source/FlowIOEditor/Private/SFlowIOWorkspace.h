#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "FlowIOEdGraph.h"
#include "FlowIOScene.h"
#include "GraphEditor.h"
#include "Widgets/SCompoundWidget.h"

class IDetailsView;

class SFlowIOWorkspace : public SCompoundWidget, public FEditorUndoClient
{
public:
    SLATE_BEGIN_ARGS(SFlowIOWorkspace) {} SLATE_END_ARGS()
    void Construct(const FArguments&, UFlowIOGraph* Asset);
    virtual ~SFlowIOWorkspace() override;
    virtual void PostUndo(bool bSuccess) override;
    virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

    TStrongObjectPtr<UFlowIOEdGraph> Canvas;
    TSharedPtr<SGraphEditor> GraphView;
    void DropActors(const TArray<TWeakObjectPtr<AActor>>& Actors, UEdGraph* Graph, const FVector2f& Position);
    void CreateComment();
    TSharedRef<SWidget> NavigationMenu();
    void AddBookmark(FString Name);
    void MoveToBookmark(int32 Index);
    void EditBookmark(int32 Index,FString Name);
    void CollapseSelection(FString Name);
    void ExpandBlock(FGuid Id);
    void RemoveSelected();
    void ToggleBreakpoints();
    FReply ContinuePIE();
    void CopySelection();
    void FindInGraph(const FString& Query);
    TArray<FGuid> Matches;
    virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Key) override;
    void PasteAt(FVector2f Position);
    void FocusNode(FGuid Id);
    void SelectTrace(class AFlowIOGraphActor* Runner);
    FReply SpawnShortcut(FInputChord Chord, const FVector2f& Location);
private:
    bool CanToggleBreakpoint() const;
    void BeforeNode(class AFlowIOGraphActor* Runner, FGuid Node, bool& bPause);
    void SetupBreakpoints(const TSharedRef<FUICommandList>& Commands);
    TSharedRef<SWidget> BreakpointControls();
    TSharedPtr<class SSearchBox> FindBox;
    TSharedPtr<SVerticalBox> ResultRows;
    TSharedPtr<class SScrollBox> ResultScroll;
    TSharedRef<SWidget> MakeFindBar();
    void RefreshMatches();
    void VisitMatch(int32 Index);
    int32 CurrentMatch = INDEX_NONE;
    TSharedPtr<class SGraphActionMenu> Palette;
    TSharedRef<SWidget> MakePalette();
    void RefreshPalette();
    void BindLayoutCommands(const TSharedRef<FUICommandList>& Commands);
    TSharedRef<SWidget> LayoutMenu();
    FActionMenuContent ActionMenu(UEdGraph* Graph, const FVector2f& Location, const TArray<UEdGraphPin*>& Pins, bool bExpand, SGraphEditor::FActionMenuClosed Closed);
    TWeakObjectPtr<AFlowIOGraphActor> DebugActor;
    TSharedPtr<SVerticalBox> TraceRows;
    TSharedPtr<class SScrollBox> TraceScroll;
    TSharedRef<SWidget> MissionMonitor();
    TSharedRef<SWidget> DebugMenu();
    FText DebugLabel() const;
    uint64 ShownSerial = 0;
    EActiveTimerReturnType UpdateTrace(double Now, float Delta);
    TStrongObjectPtr<UFlowIOGraph> Clipboard;
    TSharedPtr<class SVerticalBox> SceneRows;
    TSharedPtr<class SVerticalBox> Diagnostics;
    FFlowIOScene Scene;
    FString Search;
    TSharedRef<SWidget> MakeScenePanel();
    void Reindex();
    void RefreshRows();
    void UseEndpoint(FFlowIONode Rule, FVector2f Position, bool bReplace);
    void PasteSelection();
    void DuplicateSelection();
    TSharedPtr<IDetailsView> NodeDetails;
    TSharedPtr<IDetailsView> Variables;
    FText Status;
    FSlateColor StatusColor;
    void SelectionChanged(const FGraphPanelSelectionSet& Selection);
    FReply Validate();
};
