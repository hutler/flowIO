#include "SFlowIOWorkspace.h"
#include "FlowIOGraphActor.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

static const TCHAR* FlowIONetLabel(const UWorld* World)
{
    switch (World->GetNetMode())
    {
    case NM_DedicatedServer: return TEXT("Dedicated server");
    case NM_ListenServer: return TEXT("Listen server");
    case NM_Client: return TEXT("Client");
    default: return TEXT("Standalone");
    }
}

static FString FlowIODebugName(const AFlowIOGraphActor* Runner)
{
    const auto* World = Runner->GetWorld();
    return FString::Printf(TEXT("PIE %d   /   %s   /   %s   [%s]"), World->GetPackage()->GetPIEInstanceID(),
        FlowIONetLabel(World), *Runner->GetActorLabel(), *Runner->GetName());
}

FText SFlowIOWorkspace::DebugLabel() const
{
    if (!DebugActor.IsValid()) return INVTEXT("PIE trace   ·   Off");
    const FString State = DebugActor->GetPausedNode().IsValid() ? TEXT("PAUSED    ") : TEXT("LIVE    ");
    return FText::FromString(State + FString::Printf(TEXT("PIE %d   /   %s"),
        DebugActor->GetWorld()->GetPackage()->GetPIEInstanceID(), *DebugActor->GetActorLabel()));
}

TSharedRef<SWidget> SFlowIOWorkspace::MissionMonitor()
{
    return SNew(SBorder).Padding(FMargin(14,10))
        .BorderImage(FAppStyle::GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(.012f,.056f,.068f))
        .Visibility_Lambda([this]
        {
            return DebugActor.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
        })
        [
            SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()
            [SNew(STextBlock).ColorAndOpacity(FLinearColor(.34f,.85f,.78f))
                .OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this]
            {
                const auto* Runner=DebugActor.Get();
                if (!Runner || !Runner->GetWorld()) return FText::GetEmpty();
                return FText::FromString(FString::Printf(TEXT("%s    /    %s"),FlowIONetLabel(Runner->GetWorld()),
                    Runner->bAuthorityOnly ? TEXT("Authority only") : TEXT("Local execution")));
            })]
            +SVerticalBox::Slot().AutoHeight().Padding(0,3)
            [SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold",16)).Text_Lambda([this]
            {
                const auto* Runner=DebugActor.Get();
                if (!Runner) return FText::GetEmpty();
                return Runner->MissionState.IsNone() ? FText::FromString(Runner->GetActorLabel()) :
                    FText::Format(INVTEXT("Mission  /  {0}"),FText::FromName(Runner->MissionState));
            })]
            +SVerticalBox::Slot().AutoHeight()
            [SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Text_Lambda([this]
            {
                const auto* Runner=DebugActor.Get();
                if (!Runner || !Runner->Graph) return FText::GetEmpty();
                FString Line=FString::Printf(TEXT("Trace   %d / 128     ·     Pending   %d"),Runner->GetTrace().Num(),Runner->GetWaiting().Num());
                for (const auto& Var:Runner->Graph->Variables)
                {
                    FFlowIOValue Value;
                    if (Runner->ReadVariable(Var.Name,Value))
                        Line+=FString::Printf(TEXT("     /     %s   %s"),*Var.Name.ToString(),*Value.Display());
                    if (Line.Len()>80) break;
                }
                return FText::FromString(Line);
            })]
        ];
}

TSharedRef<SWidget> SFlowIOWorkspace::DebugMenu()
{
    FMenuBuilder Menu(true,nullptr);
    Menu.AddMenuEntry(INVTEXT("Stop tracing and clear"), FText(), FSlateIcon(),
        FUIAction(FExecuteAction::CreateSPLambda(this,[this] { SelectTrace(nullptr); })));
    bool bFound = false;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (Context.WorldType != EWorldType::PIE || !Context.World()) continue;
        for (TActorIterator<AFlowIOGraphActor> It(Context.World()); It; ++It)
        {
            if (It->Graph != Canvas->Asset() || !It->IsRunning()) continue;
            TWeakObjectPtr<AFlowIOGraphActor> Weak(*It);
            bFound = true;
            Menu.AddMenuEntry(FText::FromString(FlowIODebugName(*It)), FText(), FSlateIcon(),
                FUIAction(FExecuteAction::CreateSPLambda(this,[this,Weak]{ SelectTrace(Weak.Get()); })));
        }
    }
    if (!bFound) Menu.AddWidget(SNew(STextBlock).Text(INVTEXT("Start PIE with this graph on a Flow IO Graph Actor")),FText());
    return Menu.MakeWidget();
}

void SFlowIOWorkspace::SelectTrace(AFlowIOGraphActor* Runner)
{
    const bool bActive = DebugActor.IsValid();
    if (bActive) DebugActor->SetTracing(false);
    DebugActor = Runner;
    ShownSerial = 0;
    if (TraceRows) TraceRows->ClearChildren();
    if (Canvas.IsValid())
    {
        Canvas->HitNode.Invalidate();
        Canvas->HotOutputs.Reset();
        Canvas->bTracing = Runner != nullptr;
        Canvas->RecordedOutputs.Reset();
        Canvas->PendingNodes.Reset();
    }
    if (Canvas.IsValid() && Diagnostics) Validate();
    if (!Runner) return;
    Runner->SetTracing(true);
    if (!bActive) RegisterActiveTimer(.08f,FWidgetActiveTimerDelegate::CreateSP(this,&SFlowIOWorkspace::UpdateTrace));
}

EActiveTimerReturnType SFlowIOWorkspace::UpdateTrace(double Now, float Delta)
{
    auto* Runner = DebugActor.Get();
    if (!Runner || !Runner->IsRunning() || !Runner->IsTracing() || Runner->Graph != Canvas->Asset())
    {
        SelectTrace(nullptr);
        return EActiveTimerReturnType::Stop;
    }

    Canvas->HotOutputs.Reset();
    Canvas->RecordedOutputs.Reset();
    Canvas->PendingNodes.Reset();
    Canvas->HitNode = Runner->GetPausedNode();
    for (auto& Pair : Runner->GetWaiting()) Canvas->PendingNodes.Add(Pair.Value);
    auto& Entries = Runner->GetTrace();
    for (const auto& Entry : Entries)
    {
        if (Entry.Previous.IsValid()) Canvas->RecordedOutputs.Add({Entry.Previous,Entry.PreviousPin});
        if (Entry.Previous.IsValid() && Runner->GetWorld()->GetTimeSeconds() - Entry.Time <= 2.f)
            Canvas->HotOutputs.Add({Entry.Previous,Entry.PreviousPin});
    }
    // Reroutes are removed by the compiler. Highlight every visible wire segment.
    TSet<FGuid> Reroutes;
    for (const auto& Node:Canvas->Asset()->Nodes)
        if (Node.Op==EFlowIOOp::Reroute && Node.bExecWire) Reroutes.Add(Node.Id);
    if (!Reroutes.IsEmpty())
    {
        using FOutput=TPair<FGuid,FName>;
        TMap<FOutput,FGuid> Next;
        for (const auto& L:Canvas->Asset()->Links)
            if (Reroutes.Contains(L.To)) Next.Add({L.From,L.Output},L.To);
        auto Extend=[&](TSet<FOutput>& Outputs)
        {
            auto Pending=Outputs.Array();
            while (!Pending.IsEmpty())
                if (auto* Id=Next.Find(Pending.Pop()))
                {
                    FOutput Out(*Id,"Out");
                    if (Outputs.Contains(Out)) continue;
                    Outputs.Add(Out);
                    Pending.Add(Out);
                }
        };
        Extend(Canvas->RecordedOutputs);
        Extend(Canvas->HotOutputs);
    }
    GraphView->Invalidate(EInvalidateWidgetReason::Paint);
    const uint64 Last = Entries.IsEmpty() ? 0 : Entries.Last().Serial;
    if (ShownSerial == Last && TraceRows->GetChildren()->Num()) return EActiveTimerReturnType::Continue;
    ShownSerial = Last;
    TraceRows->ClearChildren();
    if (Entries.IsEmpty())
        TraceRows->AddSlot().AutoHeight().Padding(10)[SNew(STextBlock).Text(INVTEXT("Listening for events…"))];
    for (const auto& Entry : Entries)
    {
        const FText Prefix = FText::FromString(FString::Printf(TEXT("%8.2f s    %s"),Entry.Time,*Entry.Chain.ToString().Left(8)));
        const bool bFailed = Entry.Description.Contains("NoTargets") || Entry.Description.Contains("incompatible");
        const auto Color = Entry.Description.StartsWith("Breakpoint") ? FLinearColor(1.f,.42f,.26f) : bFailed ? FLinearColor(1,.4f,.12f) : FLinearColor(.26f,.9f,.76f);
        TraceRows->AddSlot().AutoHeight().Padding(0,1)
        [
            SNew(SButton).OnClicked_Lambda([this, Id=Entry.Node]{ FocusNode(Id); return FReply::Handled(); })
                .ToolTipText(FText::FromString(Entry.Description)).ContentPadding(FMargin(12,4))
                [
                    SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(182)[SNew(STextBlock).Text(Prefix).ColorAndOpacity(FLinearColor(.6f,.68f,.78f))]]
                    +SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(356)[SNew(STextBlock).Text(FText::FromString(Entry.Action)).ColorAndOpacity(Color)]]
                    +SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Text(FText::FromString(Entry.Description)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
                ]
        ];
    }
    TraceScroll->ScrollToEnd();
    return EActiveTimerReturnType::Continue;
}
