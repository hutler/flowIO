#include "RoomCycle.h"
#include "FactoryDemo.h"
#include "FlowIOWorldSubsystem.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "WorldPartition/WorldPartition.h"

bool FRoomCycle::Fail(const TCHAR* What)
{
    UE_LOG(LogTemp,Error,TEXT("FLOWIO_STREAM FAIL cycle=%d phase=%d %s"),Cycle,int(Phase),What);
    return true;
}

bool FRoomCycle::Tick(UWorld* W)
{
    if (FPlatformTime::Seconds()-Started>35) return Fail(TEXT("phase timed out"));
    if (!W || !W->HasBegunPlay()) return false;
    auto* PC=W->GetFirstPlayerController();
    if (!PC) return false;
    auto* IO=W->GetSubsystem<UFlowIOWorldSubsystem>();
    auto Load=[&](){return IO->RestoreSave(Cast<UFlowIOSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes)));};
    if (Phase==EPhase::Factory)
    {
        if (UGameplayStatics::GetCurrentLevelName(W,true)!=TEXT("Factory")) return false;
        if (Load() || !IO->FindTargets("FactoryDoors",West).IsEmpty()) return Fail(TEXT("cross-map state leak"));
        Phase=EPhase::TravelBack;
        UGameplayStatics::OpenLevel(W,"/Game/FlowIOExamples/StreamCampus");
        return false;
    }
    if (UGameplayStatics::GetCurrentLevelName(W,true)!=TEXT("StreamCampus")) return false;
    if (!W->GetWorldPartition() || !W->GetWorldPartition()->IsStreamingEnabled()) return Fail(TEXT("streaming disabled"));
    if (Phase==EPhase::Leaving)
    {
        for (auto Scope : {West,East})
            if (IO->FindTargets("FactoryDoors",Scope).Num() || IO->FindTargets("MainButton",Scope).Num()) return false;
        for (TActorIterator<AFlowIOGraphActor> It(W);It;++It) if (It->HasActorBegunPlay()) return false;
        FFlowIOEvent State;
        State.Data.Fields.Add("Open").BoolValue=true;
        if (!IO->Remember(East,"FactoryDoors","SetOpen",State,60)) return Fail(TEXT("retain state"));
        IO->Dispatch("FactoryDoors","Open",{},nullptr,East);
        auto* Save=IO->CaptureSave();
        if (!Save || Save->Graphs.Num()!=2 || Save->States.Num()!=1) return Fail(TEXT("missing dormant roots"));
        int32 Pending=0;
        for (const auto& Root : Save->Graphs) Pending+=Root.Frames[0].Pending.Num();
        if (Pending!=1) return Fail(TEXT("missing or duplicate delay"));
        Bytes.Reset();
        if (!UGameplayStatics::SaveGameToMemory(Save,Bytes) || !Load()) return Fail(TEXT("restore unloaded"));
        UE_LOG(LogTemp,Display,TEXT("FLOWIO_STREAM unloaded %d bytes=%d pending=%d"),Cycle+1,Bytes.Num(),Pending);
        PC->bEnableStreamingSource=true;
        Phase=EPhase::Returning;
        Started=FPlatformTime::Seconds();
        return false;
    }
    AFactoryButton* Switch=nullptr;
    AFactoryDoor *Left=nullptr,*Right=nullptr;
    for (TActorIterator<AFactoryButton> It(W);It;++It)
        if (It->HasActorBegunPlay() && It->GetActorLocation().Y<0) Switch=*It;
    for (TActorIterator<AFactoryDoor> It(W);It;++It)
        if (It->HasActorBegunPlay())
        {
            if (It->GetActorLocation().Y<0) Left=*It;
            else Right=*It;
        }
    if (!Switch || !Left || !Right) return false;
    if (Phase==EPhase::Start)
    {
        West=Left->IO->GetScope();
        East=Right->IO->GetScope();
        UE_LOG(LogTemp,Display,TEXT("FLOWIO_ROOMS %s / %s"),*West.ToString(),*East.ToString());
    }
    if (West==East || West.IsNone() || East.IsNone() || Left->IO->GetScope()!=West || Right->IO->GetScope()!=East ||
        Switch->IO->GetScope()!=West || IO->FindTargets("FactoryDoors",West).Num()!=1 ||
        IO->FindTargets("FactoryDoors",East).Num()!=1 || IO->FindTargets("FactoryDoors").Num())
        return Fail(TEXT("room address mismatch"));
    if (Phase==EPhase::TravelBack || Phase==EPhase::Returning)
    {
        if (Left->Opens || Right->Opens || (Phase==EPhase::TravelBack && Right->bOpen)) return Fail(TEXT("old actor or stale state"));
        if (!Load()) return Fail(TEXT("restore live"));
        Phase=Phase==EPhase::TravelBack ? EPhase::Final : EPhase::Checking;
        ReadyAt=W->GetTimeSeconds()+1.35;
        return false;
    }
    if (Phase==EPhase::Checking || Phase==EPhase::Final)
    {
        if (W->GetTimeSeconds()<ReadyAt) return false;
        UE_LOG(LogTemp,Display,TEXT("FLOWIO_STREAM inspect west=%d/%d east=%d/%d"),Left->Opens,int(Left->bOpen),Right->Opens,int(Right->bOpen));
        if (!Left->bOpen || Left->Opens!=1 || !Right->bOpen || Right->Opens!=0)
            return Fail(TEXT("expected one west Open and east SetOpen only"));
        auto* Current=IO->CaptureSave();
        if (!Current || Current->Graphs.Num()!=2) return Fail(TEXT("live roots"));
        for (const auto& Root : Current->Graphs)
            if (Root.Frames[0].Pending.Num()) return Fail(TEXT("pending timer"));
        if (Phase==EPhase::Final)
        {
            UE_LOG(LogTemp,Display,TEXT("FLOWIO_STREAM PASS cycles=3 travel=Factory+StreamCampus"));
            Passed=true;
            return true;
        }
        ++Cycle;
        UE_LOG(LogTemp,Display,TEXT("FLOWIO_STREAM restored %d west=%d east=%d"),Cycle,Left->Opens,Right->Opens);
        if (Cycle==3)
        {
            Phase=EPhase::Factory;
            UGameplayStatics::OpenLevel(W,"/Game/FlowIOExamples/Factory");
            return false;
        }
    }
    Switch->Press(Switch);
    PC->bEnableStreamingSource=false;
    Phase=EPhase::Leaving;
    Started=FPlatformTime::Seconds();
    return false;
}
