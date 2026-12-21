#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

#include "Engine/World.h"
#include "RoomCycle.h"

class FFlowIOHostModule final : public FDefaultGameModuleImpl
{
    TUniquePtr<FRoomCycle> Check;
    FDelegateHandle Handle;
public:
    void StartupModule() override
    {
        if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOStreamTest"))) return;
        Handle=FWorldDelegates::OnWorldPostActorTick.AddLambda([this](UWorld* W,ELevelTick,float)
        {
            if (!W || W->WorldType!=EWorldType::Game || IsEngineExitRequested()) return;
            if (!Check) Check=MakeUnique<FRoomCycle>();
            if (Check->Tick(W)) FPlatformMisc::RequestExit(false);
        });
    }
    void ShutdownModule() override
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(Handle);
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FFlowIOHostModule, FlowIOHost, "FlowIOHost");
