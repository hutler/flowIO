#include "SFlowIORoutes.h"
#include "FlowIOWorldSubsystem.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Editor.h"
#include "SceneView.h"
#include "SceneInterface.h"

namespace
{
    constexpr int32 MaxLines=32;
    constexpr double PulseSeconds=1.6;
}

void SFlowIORoutes::SetLines(bool Enabled)
{
    if (DrawHandle.IsValid()==Enabled) return;
    if (Enabled)
    {
        DrawHandle=UDebugDrawService::Register(TEXT("OnScreenDebug"),FDebugDrawDelegate::CreateSP(this,&SFlowIORoutes::Draw));
        DeliveryHandle=UFlowIOWorldSubsystem::OnDelivered.AddSP(this,&SFlowIORoutes::Delivered);
        Refresh();
    }
    else
    {
        UDebugDrawService::Unregister(DrawHandle);
        DrawHandle.Reset();
        UFlowIOWorldSubsystem::OnDelivered.Remove(DeliveryHandle);
        Lines.Reset();
        Pulses.Reset();
        DrawnCount=0;
        if (GEditor && !IsEngineExitRequested()) GEditor->RedrawLevelEditingViewports();
    }
}

void SFlowIORoutes::RebuildLines(const TSet<int32>& Visible)
{
    Lines.Reset();
    Overflow=0;
    for (int32 Id:Visible)
    {
        const auto& R=Index.Rows[Id];
        const auto Sources=Index.Actors(R.Source.TargetName,&R.Source,R.ScopeFor(R.Source));
        const auto Targets=Index.Actors(R.Target.TargetName,&R.Target,R.ScopeFor(R.Target));
        const int64 Count=int64(Sources.Num())*FMath::Max(1,Targets.Num());
        Overflow+=FMath::Max<int64>(0,Count-(MaxLines-Lines.Num()));
        for (auto* A:Sources)
        {
            if (Lines.Num()>=MaxLines) break;
            if (Targets.IsEmpty()) Lines.Add({A,nullptr,TEXT("No targets  /  ")+R.Target.TargetName.ToString(),FString()});
            for (auto* B:Targets)
            {
                if (Lines.Num()>=MaxLines) break;
                Lines.Add({A,B,R.Source.Port.Id.ToString()+TEXT("   /   ")+R.Description(),R.Target.Port.Id.ToString()});
            }
        }
    }
    GEditor->RedrawLevelEditingViewports();
}

void SFlowIORoutes::Delivered(AActor* From,AActor* To,FName Output,FName Target,FName Input)
{
    if (!IsValid(From) || !IsValid(To) || From->GetWorld()!=To->GetWorld()) return;
    const auto* Source=From->FindComponentByClass<UFlowIOComponent>();
    const FName Name=Source?Source->GetTargetName():NAME_None;
    if (!Filter.IsEmpty())
    {
        const FString Key=Name.ToString()+TEXT(" ")+Output.ToString()+TEXT(" ")+Target.ToString()+TEXT(" ")+Input.ToString();
        if (!Key.Contains(Filter) && !Index.Rows.ContainsByPredicate([&](const FFlowIORoute& R){
            return R.Source.TargetName==Name && R.Source.Port.Id==Output && R.Target.TargetName==Target &&
                R.Target.Port.Id==Input && GetNameSafe(R.Graph.Get()).Contains(Filter);
        })) return;
    }
    if (Pulses.Num()>=128) Pulses.RemoveAt(0,1,EAllowShrinking::No);
    Pulses.Add({From,To,Output.ToString(),TEXT("Delivered  /  ")+Input.ToString(),FPlatformTime::Seconds()});
}

void SFlowIORoutes::Draw(UCanvas* Canvas,APlayerController*)
{
    if (!Canvas || !Canvas->SceneView || !Canvas->SceneView->Family->Scene) return;
    const UWorld* World=Canvas->SceneView->Family->Scene->GetWorld();
    if (!World || (World->WorldType!=EWorldType::Editor && World->WorldType!=EWorldType::PIE)) return;
    const bool Live=World->WorldType==EWorldType::PIE;
    const double Now=FPlatformTime::Seconds();
    const auto Tint=Live?FLinearColor(1,.68f,.15f):FLinearColor(.07f,1,.81f);
    auto Label=[&](FVector2D Pos,const FString& Text)
    {
        Canvas->K2_DrawText(GEngine->GetSmallFont(),Text,Pos,FVector2D(1.15,1.15),FLinearColor::White,0,
            FLinearColor::Black,FVector2D(1,1),true,true,true,FLinearColor::Black);
    };
    auto Stroke=[&](FVector2D A,FVector2D B)
    {
        Canvas->K2_DrawLine(A,B,5,FLinearColor::Black);
        Canvas->K2_DrawLine(A,B,2.5f,Tint);
    };
    TMap<AActor*,TArray<FString>> Labels;
    auto Endpoint=[&](AActor* Actor,FVector2D Pos,const FString& Text,bool Source)
    {
        auto& Tags=Labels.FindOrAdd(Actor);
        if (Tags.Contains(Text)) return;
        const double Sign=Source?1.0:-1.0;
        if (Tags.IsEmpty())
        {
            Label(Pos+FVector2D(0,Sign*(Source?22:42)),Actor->GetActorLabel());
            Canvas->K2_DrawBox(Pos-FVector2D(4,4),FVector2D(8,8),2,Tint);
        }
        Tags.Add(Text);
        const int32 Offset=Source?22+Tags.Num()*20:Tags.Num()==1?-22:-42-(Tags.Num()-1)*20;
        Label(Pos+FVector2D(0,Offset),Text);
    };
    DrawnCount=0;
    int64 Hidden=Live?0:Overflow;
    for (const FLine& Line:Live?Pulses:Lines)
    {
        if (!Line.From.IsValid() || Line.From->GetWorld()!=World) continue;
        const double Age=(Now-Line.Time)/PulseSeconds;
        if (Live && Age>1) continue;
        if (DrawnCount>=MaxLines) { ++Hidden; continue; }
        FVector Start=Canvas->Project(Line.From->GetActorLocation(),false);
        if (Start.Z<=0) continue;
        FVector2D A(Start.X,Start.Y);
        if (!Line.To.IsValid())
        {
            if (!Live) Endpoint(Line.From.Get(),A,Line.Output,true);
            continue;
        }
        FVector End=Canvas->Project(Line.To->GetActorLocation(),false);
        if (End.Z<=0) continue;
        FVector2D B(End.X,End.Y);
        ++DrawnCount;
        const FVector2D Dir=(B-A).GetSafeNormal(), Side(-Dir.Y,Dir.X);
        const FVector2D Tip=B-Dir*10;
        Stroke(A,Tip);
        Stroke(Tip,Tip-Dir*15+Side*8);
        Stroke(Tip,Tip-Dir*15-Side*8);
        if (Live)
        {
            const FVector2D P=A+(B-A)*Age;
            Canvas->K2_DrawLine(P-Dir*4,P+Dir*4,10,FLinearColor::White);
        }
        Endpoint(Line.From.Get(),A,Line.Output,true);
        Endpoint(Line.To.Get(),B,Line.Input,false);
    }
    if (Hidden>0) Label(FVector2D(165,84),FString::Printf(TEXT("Flow IO    /    +%lld more routes"),Hidden));
}
