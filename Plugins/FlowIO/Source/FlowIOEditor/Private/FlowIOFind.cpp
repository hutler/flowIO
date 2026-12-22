// Adapted from FindInFlow.cpp and FlowSearch.cpp, FlowGraph v2.4-5.8.
// Copyright (c) https://github.com/MothCocoon/FlowGraph/graphs/contributors
// MIT license in ThirdParty/FlowGraph/LICENSE.txt.
#include "SFlowIOWorkspace.h"
#include "EdGraph/EdGraphPin.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> SFlowIOWorkspace::MakeFindBar()
{
    return SNew(SHorizontalBox)
        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
        [
            SNew(SBox).WidthOverride(208)
            [
                SAssignNew(FindBox,SSearchBox).HintText(INVTEXT("Find in graph    Ctrl+F"))
                .OnTextChanged_Lambda([this](const FText&){ RefreshMatches(); })
                .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type Kind)
                {
                    if (Kind == ETextCommit::OnEnter)
                        VisitMatch(CurrentMatch + (FSlateApplication::Get().GetModifierKeys().IsShiftDown() ? -1 : 1));
                })
            ]
        ]
        +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6,0)
        [
            SNew(STextBlock).ColorAndOpacity(FLinearColor(.25f,.9f,.8f)).Text_Lambda([this]
            {
                if (Matches.IsEmpty()) return FText();
                if (CurrentMatch == INDEX_NONE) return FText::AsNumber(Matches.Num());
                return FText::FromString(
                    FString::Printf(TEXT("%d / %d"),CurrentMatch+1,Matches.Num()));
            })
        ];
}

void SFlowIOWorkspace::FindInGraph(const FString& Query)
{
    FindBox->SetText(FText::FromString(Query));
    RefreshMatches();
}

void SFlowIOWorkspace::RefreshMatches()
{
    if (!FindBox || !ResultRows) return;
    Matches.Reset();
    CurrentMatch = INDEX_NONE;
    ResultRows->ClearChildren();
    ResultScroll->ScrollToStart();
    TArray<FString> Tokens;
    FindBox->GetText().ToString().ParseIntoArrayWS(Tokens);
    if (Tokens.IsEmpty()) return;
    for (auto& Token : Tokens) Token.ToUpperInline();
    for (UEdGraphNode* Node : Canvas->AllNodes())
    {
        FString Name = Node->GetNodeTitle(ENodeTitleType::ListView).ToString().Replace(TEXT("\n"),TEXT("    "));
        FString Info;
        if (auto* C = Cast<UFlowIOCommentNode>(Node))
        {
            Name = TEXT("Comment    ") + C->NodeComment;
            Info = C->NodeDetails.ToString();
        }
        else if (auto* Rule = Cast<UFlowIOEdNode>(Node))
        {
            if (Rule->Rule.Op == EFlowIOOp::Listener && Rule->Rule.ListenerClass)
                Info = Rule->Rule.ListenerClass->GetName() + TEXT("    ");
            for (const UEdGraphPin* Pin : Rule->Pins)
                if (Pin->PinType.PinCategory != "exec") Info += Pin->PinName.ToString() + TEXT("    ");
        }
        FString Index = (Name + TEXT(" ") + Info).ToUpper();
        for (const UEdGraphPin* Pin : Node->Pins) Index += TEXT(" ") + Pin->PinName.ToString().ToUpper();
        if (Tokens.ContainsByPredicate([&Index](const FString& T){return !Index.Contains(T,ESearchCase::CaseSensitive);})) continue;
        const int32 Row = Matches.Add(Node->NodeGuid);
        ResultRows->AddSlot().AutoHeight().Padding(2,1)
        [
            SNew(SButton).HAlign(HAlign_Left).ContentPadding(FMargin(12,5))
            .OnClicked_Lambda([this,Row]{ VisitMatch(Row); return FReply::Handled(); })
            [
                SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth()
                [SNew(STextBlock).Text(FText::FromString(Name)).Font(FCoreStyle::GetDefaultFontStyle("Bold",10))
                    .ColorAndOpacity_Lambda([this,Row]{ return FSlateColor(Row == CurrentMatch ?
                        FLinearColor(1.f,.72f,.22f) : FLinearColor(.25f,.9f,.78f)); })]
                +SHorizontalBox::Slot().Padding(16,0,0,0)
                [SNew(STextBlock).Text(FText::FromString(Info)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
            ]
        ];
    }
    if (Matches.IsEmpty()) ResultRows->AddSlot().AutoHeight().Padding(12,7)
        [SNew(STextBlock).Text(INVTEXT("No matching nodes or comments"))];
}

void SFlowIOWorkspace::VisitMatch(int32 Index)
{
    if (Matches.IsEmpty()) return;
    CurrentMatch = Index == -2 ? Matches.Num()-1 : (Index % Matches.Num() + Matches.Num()) % Matches.Num();
    ResultScroll->ScrollDescendantIntoView(ResultRows->GetChildren()->GetChildAt(CurrentMatch),false);
    FocusNode(Matches[CurrentMatch]);
}

FReply SFlowIOWorkspace::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Key)
{
    if (Key.IsControlDown() && Key.GetKey() == EKeys::F)
    {
        FSlateApplication::Get().SetKeyboardFocus(FindBox,EFocusCause::SetDirectly);
        FindBox->SelectAllText();
        return FReply::Handled();
    }
    if (Key.GetKey() == EKeys::Escape && !FindBox->GetText().IsEmpty())
    {
        FindInGraph(FString());
        return FReply::Handled();
    }
    if (Key.GetKey() == EKeys::F3 && Matches.Num())
    {
        VisitMatch(CurrentMatch + (Key.IsShiftDown() ? -1 : 1));
        return FReply::Handled();
    }
    return SCompoundWidget::OnKeyDown(Geometry,Key);
}
