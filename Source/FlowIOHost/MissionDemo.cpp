#include "MissionDemo.h"
#include "EngineUtils.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "Components/ShapeComponent.h"

AMissionMode::AMissionMode()
{
    HUDClass=AMissionHUD::StaticClass();
}

bool UMissionTriggerListener::AcceptEvent_Implementation(const FFlowIOEvent& Event) const
{
    return Event.Source.IsValid() && (Event.Output=="Entered" || Event.Output=="Exited");
}

AMissionExit::AMissionExit()
{
    IO=CreateDefaultSubobject<UFlowIOComponent>("FlowIO");
    IO->SetTargetName("EvacZone");
    IO->Outputs.AddDefaulted_GetRef().Id="Entered";
    IO->Outputs.AddDefaulted_GetRef().Id="Exited";
    GetCollisionComponent()->SetCollisionProfileName(TEXT("Trigger"));
}

void AMissionExit::NotifyActorBeginOverlap(AActor* Other)
{
    Super::NotifyActorBeginOverlap(Other);
    if (Other && Other->IsA<APawn>()) IO->EmitOutput("Entered",{},Other);
}

void AMissionExit::NotifyActorEndOverlap(AActor* Other)
{
    Super::NotifyActorEndOverlap(Other);
    if (Other && Other->IsA<APawn>()) IO->EmitOutput("Exited",{},Other);
}

void AMissionHUD::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* PC=GetOwningPlayerController();
    if (!PC || GetNetMode()!=NM_Standalone) return;
    if (PC->WasInputKeyJustPressed(EKeys::E))
        for (TActorIterator<AFactoryButton> It(GetWorld());It;++It) It->Press(PC);
    TActorIterator<AFlowIOGraphActor> Runner(GetWorld());
    if (Runner && Runner->MissionState=="Secure" && PC->WasInputKeyJustPressed(EKeys::K))
        for (TActorIterator<AFactorySquad> It(GetWorld());It;++It) It->SetCount(It->Count-1);
    if (PC->WasInputKeyJustPressed(EKeys::Z))
        for (TActorIterator<AMissionExit> It(GetWorld());It;++It) It->IO->EmitOutput("Exited",{},PC);
    if (PC->WasInputKeyJustPressed(EKeys::X))
        for (TActorIterator<AMissionExit> It(GetWorld());It;++It) It->IO->EmitOutput("Entered",{},PC);
}

void AMissionHUD::DrawHUD()
{
    Super::DrawHUD();
    TActorIterator<AFlowIOGraphActor> Runner(GetWorld());
    TActorIterator<AFactorySquad> Squad(GetWorld());
    if (!Runner || !Squad) return;
    const FLinearColor Ink(.009f,.018f,.032f,1),Mint(.11f,.88f,.76f,1);
    DrawRect(Ink,0,0,Canvas->SizeX,85);
    DrawText(FString::Printf(TEXT("MISSION  01      /      %s        ·        ALPHA    %d"),*Runner->MissionState.ToString().ToUpper(),Squad->Count),
        Mint,25,14,nullptr,1.55f);
    DrawText(TEXT("[E]   Enter factory          [K]   Remove squad member          [X]   Enter zone          [Z]   Leave zone"),
        FLinearColor::White,25,50,nullptr,1.18f);
}
