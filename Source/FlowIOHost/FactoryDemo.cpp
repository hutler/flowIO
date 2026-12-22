#include "FactoryDemo.h"
#include "FlowIOAcceptance.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Net/UnrealNetwork.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "UObject/ConstructorHelpers.h"

bool UInteractiveObjectListener::AcceptEvent_Implementation(const FFlowIOEvent& Event) const
{
    return Event.Output == "OnInteracted" && Event.Source.IsValid() && Event.Instigator.IsValid();
}

bool USquadListener::AcceptEvent_Implementation(const FFlowIOEvent& Event) const
{
    return Event.Output == "OnMemberCountChanged" && Event.Data.Fields.Contains("PreviousCount")
        && Event.Data.Fields.Contains("CurrentCount");
}

AFactoryDevice::AFactoryDevice()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>("Root"));
    IO = CreateDefaultSubobject<UFlowIOComponent>("FlowIO");
}

AFactoryButton::AFactoryButton()
{
    IO->SetTargetName("MainButton");
    IO->Outputs.AddDefaulted_GetRef().Id = "OnPressed";
    IO->Outputs.AddDefaulted_GetRef().Id = "OnInteracted";
}

void AFactoryButton::Press(AActor* Initiator)
{
    IO->EmitOutput("OnPressed", {}, Initiator);
    IO->EmitOutput("OnInteracted", {}, Initiator);
}

AFactoryDoor::AFactoryDoor()
{
    bReplicates=true;
    bAlwaysRelevant=true;
    IO->SetTargetName("FactoryDoors");
    IO->Inputs.AddDefaulted_GetRef().Id = "Open";
    auto& SetOpen = IO->Inputs.AddDefaulted_GetRef();
    SetOpen.Id = "SetOpen";
    SetOpen.bIdempotent = true;
    SetOpen.Fields.Add("Open",EFlowIOType::Bool);
    IO->Outputs.AddDefaulted_GetRef().Id = "OnOpened";
    auto* Panel = CreateDefaultSubobject<UStaticMeshComponent>("Panel");
    Panel->SetupAttachment(RootComponent);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    Panel->SetStaticMesh(Cube.Object);
    Panel->SetRelativeScale3D(FVector(0.18, 2.2, 2.8));
}

void AFactoryDoor::BeginPlay()
{
    Super::BeginPlay();
    // A streamed level can become visible again before GC destroys its actors.
    IO->InputReceived.RemoveAll(this);
    if (GetNetMode()==NM_Client)
    {
        ClosedPosition=GetActorLocation();
        OnRep_Open();
        return;
    }
    if (bOpen) Close();
    Opens = 0;
    ClosedPosition = GetActorLocation();
    IO->InputReceived.AddUObject(this, &AFactoryDoor::Receive);
}

void AFactoryDoor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AFactoryDoor,bOpen);
    DOREPLIFETIME(AFactoryDoor,Opens);
}

void AFactoryDoor::OnRep_Open()
{
    if (HasActorBegunPlay() || IsActorBeginningPlay())
        SetActorLocation(ClosedPosition + FVector(0,0,bOpen ? 320 : 0));
}

void AFactoryDoor::Receive(FName Port, const FFlowIOEvent& Event)
{
    if (Port == "SetOpen")
    {
        bOpen = Event.Data.Fields.FindChecked("Open").BoolValue;
        SetActorLocation(ClosedPosition + FVector(0,0,bOpen ? 320 : 0));
        return;
    }
    if (Port != "Open") return;
    ++Opens;
    bOpen = true;
    SetActorLocation(ClosedPosition + FVector(0,0,320));
    IO->EmitOutput("OnOpened", {}, Event.Instigator.Get());
}

void AFactoryDoor::Close()
{
    bOpen = false;
    SetActorLocation(ClosedPosition);
}

AFactorySquad::AFactorySquad()
{
    IO->SetTargetName("Alpha");
    auto& Port = IO->Outputs.AddDefaulted_GetRef();
    Port.Id = "OnMemberCountChanged";
    Port.Fields.Add("PreviousCount", EFlowIOType::Integer);
    Port.Fields.Add("CurrentCount", EFlowIOType::Integer);
}

void AFactorySquad::BeginPlay()
{
    Super::BeginPlay();
    OnMemberCountChanged.AddUObject(this, &AFactorySquad::Publish);
}

void AFactorySquad::SetCount(int32 Value)
{
    Value = FMath::Max(0, Value);
    if (Count == Value) return;
    const int32 Before = Count;
    Count = Value;
    OnMemberCountChanged.Broadcast(Before, Count);
}

void AFactorySquad::Publish(int32 Before, int32 After)
{
    FFlowIOPayload Data;
    FFlowIOValue Number;
    Number.Type = EFlowIOType::Integer;
    Number.IntValue = Before;
    Data.Fields.Add("PreviousCount", Number);
    Number.IntValue = After;
    Data.Fields.Add("CurrentCount", Number);
    IO->EmitOutput("OnMemberCountChanged", Data);
}

AFactoryBackup::AFactoryBackup()
{
    IO->SetTargetName("Backup");
    IO->Inputs.AddDefaulted_GetRef().Id = "Spawn";
    IO->Inputs.AddDefaulted_GetRef().Id = "Record";
}

void AFactoryBackup::BeginPlay()
{
    Super::BeginPlay();
    IO->InputReceived.AddUObject(this, &AFactoryBackup::Receive);
}

void AFactoryBackup::Receive(FName Port, const FFlowIOEvent& Event)
{
    if (Port == "Spawn") ++Calls;
    if (Port == "Record")
    {
        if (Interactions.Num() == 32) Interactions.RemoveAt(0);
        Interactions.Add(Event);
    }
}

AFactoryDirector::AFactoryDirector()
{
    PrimaryActorTick.bCanEverTick = true;
    SetRootComponent(CreateDefaultSubobject<UCameraComponent>("FactoryView"));
}

void AFactoryDirector::BeginPlay()
{
    Super::BeginPlay();
    if (auto* PC = GetWorld()->GetFirstPlayerController())
    {
        PC->bAutoManageActiveCameraTarget = false;
        PC->SetViewTarget(this);
    }
}

void AFactoryDirector::AddDoor()
{
    if (Doors.Num() == 3)
        Doors.Add(GetWorld()->SpawnActor<AFactoryDoor>(FVector(0, 420, 140), FRotator::ZeroRotator));
}

void AFactoryDirector::ToggleGuard()
{
    SquadRunner->Stop();
    SquadRunner->Graph = SquadRunner->Graph == Guarded ? Repeatable : Guarded;
    SquadRunner->Start();
}

void AFactoryDirector::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!Button || !Backup || !Squad || !SquadRunner || Doors.Num() < 3) return;
    if (GetNetMode()!=NM_Standalone)
    {
        if (FParse::Param(FCommandLine::Get(),TEXT("FlowIONetTest"))) CheckNetwork();
        auto* Local=Cast<AFactoryController>(GetWorld()->GetFirstPlayerController());
        if (Local && Local->IsLocalController() && Local->WasInputKeyJustPressed(EKeys::E)) Local->ServerPressButton();
        return;
    }
    if (bExercisePIE || (!GIsEditor && FParse::Param(FCommandLine::Get(), TEXT("FlowIOAcceptance"))))
    {
        Elapsed += DeltaSeconds;
        if (Elapsed > (Phase ? 1.6f : 0.8f) && Phase < 3)
        {
            Elapsed = 0;
            Exercise();
        }
        return;
    }
    auto* PC = GetWorld()->GetFirstPlayerController();
    if (!PC) return;
    if (PC->WasInputKeyJustPressed(EKeys::E)) Button->Press(PC);
    if (PC->WasInputKeyJustPressed(EKeys::T)) AddDoor();
    if (PC->WasInputKeyJustPressed(EKeys::R) && IsValid(Doors[1]))
    {
        auto* IO = Doors[1]->IO.Get();
        IO->SetTargetName(IO->GetTargetName() == "FactoryDoors" ? "Maintenance" : "FactoryDoors");
    }
    if (PC->WasInputKeyJustPressed(EKeys::C)) for (AFactoryDoor* Door : Doors) if (IsValid(Door)) Door->Close();
    if (PC->WasInputKeyJustPressed(EKeys::K)) Squad->SetCount(Squad->Count - 1);
    if (PC->WasInputKeyJustPressed(EKeys::J)) Squad->SetCount(1);
    if (PC->WasInputKeyJustPressed(EKeys::F)) Squad->SetCount(4);
    if (PC->WasInputKeyJustPressed(EKeys::G)) ToggleGuard();
}

void AFactoryDirector::Exercise()
{
    auto Verify = [this](bool bOK, const TCHAR* Name)
    {
        UE_LOG(LogTemp, Display, TEXT("FLOWIO_CHECK %s %s"), bOK ? TEXT("PASS") : TEXT("FAIL"), Name);
        bPassed &= bOK;
    };
    ++Phase;
    if (Phase == 1)
    {
        Verify(!Backup->Calls && !Backup->Interactions.Num(), TEXT("initial subscription is silent"));
        Button->IO->OutputEmitted.AddWeakLambda(this, [this](const FFlowIOEvent& Event)
        {
            if (Event.Output == "OnInteracted") ExpectedInitiators.Add(Event.ChainId, Event.Instigator);
        });
        Button->Press(this);
        AddDoor();
        Verify(Doors.Num() == 4 && IsValid(Doors.Last()) && !Doors[0]->Opens, TEXT("spawn inside delay"));
        Squad->SetCount(3);
        Verify(!Backup->Calls, TEXT("4 to 3"));
        Squad->SetCount(2);
        Squad->SetCount(1);
        Verify(Backup->Calls == 1, TEXT("3 to 2 to 1"));
        Squad->SetCount(4);
        Squad->SetCount(1);
        Verify(Backup->Calls == 1, TEXT("guarded 4 to 1"));
        ToggleGuard();
        for (int32 I = 0; I < 2; ++I)
        {
            Squad->SetCount(4);
            Squad->SetCount(1);
        }
        Verify(Backup->Calls == 3, TEXT("repeatable 4 to 1 twice"));
    }
    else if (Phase == 2)
    {
        Verify(Doors[0]->Opens == 1 && Doors[1]->Opens == 1 && !Doors[2]->Opens &&
            IsValid(Doors.Last()) && Doors.Last()->Opens == 1, TEXT("three factory doors, office untouched"));
        Button->Press(Squad);
        Button->Press(Backup);
        Doors[1]->IO->SetTargetName("Maintenance");
        if (IsValid(Doors.Last())) Doors.Last()->Destroy();
    }
    else
    {
        Verify(Doors[0]->Opens == 3 && Doors[1]->Opens == 1 && !Doors[2]->Opens,
            TEXT("rename and removal during two delays"));
        const auto& History = Backup->Interactions;
        for (const auto& E : History)
            UE_LOG(LogTemp, Display, TEXT("FLOWIO_RECORD %s %s %s"), *E.ChainId.ToString(),
                *GetNameSafe(E.Source.Get()), *GetNameSafe(E.Instigator.Get()));
        // Equal-deadline timers can fire in either order. Match deliveries to their original chain.
        bool bExact = ExpectedInitiators.Num() == 3 && History.Num() == 3;
        for (const auto& E : History)
        {
            TWeakObjectPtr<AActor> Expected;
            bExact &= ExpectedInitiators.RemoveAndCopyValue(E.ChainId, Expected)
                && Expected.IsValid() && Expected == E.Instigator && E.Source == Button;
        }
        Verify(bExact && ExpectedInitiators.IsEmpty(), TEXT("distinct interaction snapshots"));
        UE_LOG(LogTemp, Display, TEXT("FLOWIO_ACCEPTANCE %s"), bPassed ? TEXT("PASS") : TEXT("FAIL"));
        if (!GIsEditor) FinishFlowIOAcceptance(TEXT("Factory"),bPassed);
    }
}

void AFactoryController::ServerPressButton_Implementation()
{
    UWorld* W=GetWorld();
    if (!W || !PlayerState || !HasAuthority() || W->GetTimeSeconds()<NextPress) return;
    TActorIterator<AFactoryDirector> Director(W);
    if (!Director || !Director->HasActorBegunPlay() || !IsValid(Director->Button) ||
        Director->Button->GetWorld()!=W || !Director->Button->HasActorBegunPlay()) return;
    NextPress=W->GetTimeSeconds()+.5;
    Director->Button->Press(this);
}

void AFactoryDirector::CheckNetwork()
{
    if (bNetChecked || !IsValid(Doors[0]) || !IsValid(Doors[1]) || !IsValid(Doors[2])) return;
    auto* W=GetWorld();
    const bool Client=GetNetMode()==NM_Client;
    auto* PC=Cast<AFactoryController>(W->GetFirstPlayerController());
    if (Client && (!PC || !PC->IsLocalController() || !PC->PlayerState)) return;
    if (!bNetReady)
    {
        int32 Graphs=0;
        for (TActorIterator<AFlowIOGraphActor> It(W);It;++It)
        {
            if (!It->Graph || !It->HasActorBegunPlay()) continue;
            if (It->IsRunning()==Client || (Client && It->Start()))
            {
                UE_LOG(LogTemp,Error,TEXT("FLOWIO_NET FAIL authority"));
                bNetChecked=true;
                return;
            }
            It->SetTracing(true);
            ++Graphs;
        }
        if (!Graphs) return;
        UE_LOG(LogTemp,Display,TEXT("FLOWIO_NET READY mode=%d graphs=%d active=%d"),int(GetNetMode()),Graphs,!Client);
        bNetReady=true;
        if (Client && FParse::Param(FCommandLine::Get(),TEXT("FlowIOPress")))
        {
            PC->ServerPressButton();
            UE_LOG(LogTemp,Display,TEXT("FLOWIO_NET PRESS"));
        }
    }
    if (Doors[0]->Opens>1 || Doors[1]->Opens>1 || Doors[2]->Opens || Doors[2]->bOpen)
    {
        UE_LOG(LogTemp,Error,TEXT("FLOWIO_NET FAIL duplicate or unrelated door"));
        bNetChecked=true;
        return;
    }
    if (!Doors[0]->bOpen || !Doors[1]->bOpen || Doors[0]->Opens!=1 || Doors[1]->Opens!=1) return;
    int32 Commands=0;
    for (TActorIterator<AFlowIOGraphActor> It(W);It;++It)
        for (const auto& Entry : It->GetTrace())
            if (Entry.Action.StartsWith(TEXT("CallInput")) && Entry.Description.Contains(TEXT("2/2 delivered"))) ++Commands;
    if (Commands!=(Client?0:1)) { UE_LOG(LogTemp,Error,TEXT("FLOWIO_NET FAIL command count %d"),Commands); }
    else UE_LOG(LogTemp,Display,TEXT("FLOWIO_NET PASS mode=%d opens=1,1,0 commands=%d"),int(GetNetMode()),Commands);
    bNetChecked=true;
}

AFactoryMode::AFactoryMode()
{
    DefaultPawnClass = nullptr;
    HUDClass = AFactoryHUD::StaticClass();
    PlayerControllerClass=AFactoryController::StaticClass();
}

void AFactoryHUD::DrawHUD()
{
    Super::DrawHUD();
    TActorIterator<AFactoryDirector> It(GetWorld());
    if (!It || !It->Squad || !It->Backup || !It->SquadRunner) return;
    const float W = Canvas->SizeX, H = Canvas->SizeY;
    const float S = FMath::Min(W / 1050.f, H / 590.f);
    const FLinearColor Ink(.009f,.018f,.032f,1), Teal(.11f,.88f,.76f,1);
    DrawRect(Ink, 0,0,W,78*S);
    DrawText(TEXT("FLOW IO     /     FACTORY"), Teal, 22*S, 14*S, nullptr, 1.6f*S);
    DrawText(FString::Printf(TEXT("ALPHA   %d / 4       BACKUP   %d       GUARD   %s       RECENT INTERACTIONS   %d"),
        It->Squad->Count, It->Backup->Calls, It->SquadRunner->Graph == It->Guarded ? TEXT("ON") : TEXT("OFF"),
        It->Backup->Interactions.Num()), FLinearColor::White, 22*S, 46*S, nullptr, 1.2f*S);
    for (int32 I=0; I<It->Doors.Num(); ++I)
    {
        auto* Door = It->Doors[I].Get();
        if (!IsValid(Door)) continue;
        const float X = W * (.2f + .2f*I);
        DrawRect(Ink, X-86*S,H*.5f-31*S,172*S,62*S);
        DrawText(Door->IO->GetTargetName().ToString(), FLinearColor::White, X-72*S,H*.5f-23*S,nullptr,1.3f*S);
        DrawText(FString::Printf(TEXT("%s    /    %02d"), Door->bOpen ? TEXT("OPEN") : TEXT("CLOSED"), Door->Opens),
            Door->bOpen ? Teal : FLinearColor(.99f,.52f,.14f,1), X-72*S,H*.5f+3*S,nullptr,1.2f*S);
    }
    DrawRect(Ink, 0,H-80*S,W,80*S);
    if (GetNetMode()!=NM_Standalone)
    {
        DrawText(TEXT("[E]  Press button     /     Server controls the doors"),Teal,22*S,H-64*S,nullptr,1.3f*S);
        return;
    }
    DrawText(TEXT("[E]  Press button      [T]  Add door      [R]  Rename second door      [C]  Close doors"), Teal,
        22*S, H-64*S, nullptr, 1.3f*S);
    DrawText(TEXT("[K]  Lose member      [J]  Drop to one      [F]  Refill squad      [G]  Toggle guard"), FLinearColor::White,
        22*S, H-36*S, nullptr, 1.3f*S);
}
