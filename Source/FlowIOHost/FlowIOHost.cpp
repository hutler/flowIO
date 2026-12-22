#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

#include "Engine/World.h"
#include "RoomCycle.h"
#include "FlowIOAcceptance.h"
#include "MissionDemo.h"
#include "GameFramework/PlayerController.h"
#include "EngineUtils.h"
#include "FlowIOWorldSubsystem.h"
#include "Kismet/GameplayStatics.h"

class FFlowIOHostModule final : public FDefaultGameModuleImpl
{
    TUniquePtr<FRoomCycle> Check;
    FDelegateHandle Handle;
    bool bTravelRequested=false;
    bool bRestored=false;

    bool CheckMission(UWorld* W)
    {
        TActorIterator<AFlowIOGraphActor> Runner(W);
        TActorIterator<AFactoryDoor> Door(W);
        TActorIterator<AFactoryButton> Button(W);
        TActorIterator<AFactorySquad> Squad(W);
        TActorIterator<AMissionExit> Zone(W);
        if (!Runner || !Door || !Button || !Squad || !Zone || !Runner->IsRunning())
        {
            UE_LOG(LogTemp,Error,TEXT("Mission actors graph=%d door=%d button=%d squad=%d zone=%d error=%s"),
                int(bool(Runner)),int(bool(Door)),int(bool(Button)),int(bool(Squad)),int(bool(Zone)),
                Runner ? *Runner->LastError : TEXT("missing runner"));
            return false;
        }
        auto Fail=[&](const TCHAR* Step)
        {
            UE_LOG(LogTemp,Error,TEXT("Mission check %s stage=%s count=%d opens=%d error=%s"),
                Step,*Runner->MissionState.ToString(),Squad->Count,Door->Opens,*Runner->LastError);
            return false;
        };
        auto HasZoneEvent=[&](FName Expected)
        {
            FFlowIOValue Signal;
            return Runner->ReadVariable("LastZoneEvent",Signal) &&
                Signal.Type==EFlowIOType::Name && Signal.NameValue==Expected;
        };
        if (!bRestored)
        {
            if (Runner->MissionState=="Standby") return W->GetTimeSeconds()<20.f || Fail(TEXT("startup"));
            Zone->IO->EmitOutput("Entered",{});
            Zone->IO->EmitOutput("Exited",{});
            if (Runner->MissionState!="Infiltration" || !HasZoneEvent(NAME_None)) return Fail(TEXT("early trigger"));
            Button->Press(W->GetFirstPlayerController());
            if (Runner->MissionState!="Secure" || Squad->Count!=4) return Fail(TEXT("button"));
            for (int32 I=3;I>=0;--I) Squad->SetCount(I);
            if (Door->Opens!=1) return Fail(TEXT("squad"));
            auto* IO=W->GetSubsystem<UFlowIOWorldSubsystem>();
            auto HasTimer=[](const UFlowIOSaveGame* Save)
            {
                if (!Save || Save->Graphs.Num()!=1 || Save->Graphs[0].Frames.Num()!=1) return false;
                const auto& Pending=Save->Graphs[0].Frames[0].Pending;
                // EvacDelay supplies two seconds. The disconnected timer would wait ten.
                return Pending.Num()==1 && Pending[0].Op==EFlowIOOp::Timer &&
                    FMath::IsNearlyEqual(Pending[0].Seconds,2.f,.01f);
            };
            auto* Save=IO->CaptureSave();
            if (!HasTimer(Save)) return Fail(TEXT("timer"));
            TArray<uint8> Bytes;
            if (!UGameplayStatics::SaveGameToMemory(Save,Bytes) ||
                !IO->RestoreSave(Cast<UFlowIOSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes)))) return Fail(TEXT("load"));
            bRestored=true;
            return (Runner->MissionState=="Secure" && HasTimer(IO->CaptureSave())) || Fail(TEXT("restore"));
        }
        if (Runner->MissionState=="Secure") return W->GetTimeSeconds()<20.f;
        if (Runner->MissionState!="Extraction" || Door->Opens!=1 || !HasZoneEvent(NAME_None))
            return Fail(TEXT("extraction"));
        Zone->IO->EmitOutput("Exited",{});
        if (Runner->MissionState!="Extraction" || !HasZoneEvent("Exited")) return Fail(TEXT("exit pin"));
        Zone->IO->EmitOutput("Entered",{});
        if (Runner->MissionState!="Complete" || Door->Opens!=1 || !HasZoneEvent("Exited"))
            return Fail(TEXT("enter pin"));
        UE_LOG(LogTemp,Display,TEXT("FLOWIO_MISSION PASS restored=1 opens=1 state=Complete seconds=2 zone=Exited,Entered"));
        FinishFlowIOAcceptance(TEXT("Mission_01"),true);
        return true;
    }
public:
    void StartupModule() override
    {
        const bool bMission=FParse::Param(FCommandLine::Get(),TEXT("FlowIOMissionTest"));
        if (!bMission && !FParse::Param(FCommandLine::Get(),TEXT("FlowIOStreamTest"))) return;
        Handle=FWorldDelegates::OnWorldPostActorTick.AddLambda([this,bMission](UWorld* W,ELevelTick,float)
        {
            if (!W || W->WorldType!=EWorldType::Game || IsEngineExitRequested()) return;
            if (!W->HasBegunPlay()) return;
            // Shipping may start on the default map despite the command-line URL.
            if (!bTravelRequested)
            {
                bTravelRequested=true;
                const FString Level=bMission ? TEXT("Mission_01") : TEXT("StreamCampus");
                if (UGameplayStatics::GetCurrentLevelName(W,true)!=Level)
                {
                    UGameplayStatics::OpenLevel(W,FName(*(FString(TEXT("/Game/FlowIOExamples/"))+Level)));
                    return;
                }
            }
            if (bMission)
            {
                if (UGameplayStatics::GetCurrentLevelName(W,true)!=TEXT("Mission_01")) return;
                if (!CheckMission(W))
                {
                    UE_LOG(LogTemp,Error,TEXT("FLOWIO_MISSION FAIL"));
                    FPlatformMisc::RequestExitWithStatus(false,1);
                }
                return;
            }
            if (!Check) Check=MakeUnique<FRoomCycle>();
            if (Check->Tick(W))
                FinishFlowIOAcceptance(TEXT("StreamCampus"),Check->Passed);
        });
    }
    void ShutdownModule() override
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(Handle);
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FFlowIOHostModule, FlowIOHost, "FlowIOHost");
