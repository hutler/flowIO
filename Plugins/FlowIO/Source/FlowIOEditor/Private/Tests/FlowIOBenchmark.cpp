#if WITH_DEV_AUTOMATION_TESTS
#include "FlowIOComponent.h"
#include "FlowIOGraphActor.h"
#include "FlowIOWorldSubsystem.h"
#include "SFlowIORoutes.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "TimerManager.h"

namespace FlowIOBenchmark
{
    // One world grows monotonically. Keep exactly eight recipients in Fixed.
    class FMeasure final : public IAutomationLatentCommand
    {
        FAutomationTestBase* Test;
        UWorld* World;
        UFlowIOWorldSubsystem* IO;
        UFlowIOComponent* Button=nullptr;
        AFlowIOGraphActor* Runner;
        TSharedPtr<SFlowIORoutes> Routes;
        int32 Size=0;
        uint64 Frame=GFrameCounter;
        int64 Total=0;
        TArray<double> Idle;
        FString Report=TEXT("components,case,group,batch,p50_us,p95_us,rss_mib,peak_mib\n");

        void Row(const TCHAR* Label,int32 Group,int32 Batch,TArray<double> Samples)
        {
            Samples.Sort();
            const auto Memory=FPlatformMemory::GetStats();
            Report+=FString::Printf(TEXT("%d,%s,%d,%d,%.5f,%.5f,%.2f,%.2f\n"),Size,Label,Group,Batch,
                Samples[15],Samples[29],Memory.UsedPhysical/1048576.,Memory.PeakUsedPhysical/1048576.);
            UE_LOG(LogTemp,Display,TEXT("FLOWIO_BENCH %d %s p95 %.5f us"),Size,Label,Samples[29]);
        }
        template<class F>
        void Measure(const TCHAR* Label,int32 Group,int32 Batch,F Action)
        {
            TArray<double> Samples;
            for (int32 I=-2;I<31;++I)
            {
                const double Start=FPlatformTime::Seconds();
                for (int32 J=0;J<Batch;++J) Action();
                const double Elapsed=(FPlatformTime::Seconds()-Start)*1e6/Batch;
                if (I>=0) Samples.Add(Elapsed);
            }
            Row(Label,Group,Batch,MoveTemp(Samples));
        }

        void Chain(bool Timed,bool bLocal=false)
        {
            Runner->Stop();
            auto* G=NewObject<UFlowIOGraph>(Runner);
            Runner->Graph=G;
            for (int32 I=0;I<(Timed?3:10);++I)
            {
                auto& N=G->Nodes.AddDefaulted_GetRef();
                N.Op=I==0?EFlowIOOp::OnOutput:Timed && I==1?EFlowIOOp::Delay:EFlowIOOp::CallInput;
                N.TargetName="Fixed";
                N.Port.Id=I?"Ping":"Start";
                N.Seconds=60;
                if (I) G->Links.Add({G->Nodes[I-1].Id,"Out",N.Id,"In"});
            }
            if (bLocal)
            {
                // Keep the same nine dispatches to eight recipients. Only the local handoff changes.
                auto& Def=G->Nodes.AddDefaulted_GetRef();
                Def.Op=EFlowIOOp::CustomEvent;
                Def.Port.Id="AreaClear";
                Def.Port.Fields.Add("Cleared",EFlowIOType::Bool);
                const FGuid Id=Def.Id;
                auto& Call=G->Nodes.AddDefaulted_GetRef();
                Call.Op=EFlowIOOp::CallEvent;
                Call.Reference=Id;
                Call.Defaults.Add("Cleared").BoolValue=true;
                G->Links[0].From=Id;
                G->Links.Add({G->Nodes[0].Id,"Out",Call.Id,"In"});
            }
            Test->TestTrue(TEXT("Start benchmark graph"),Runner->Start());
        }
        void Grow(int32 Limit)
        {
            while (Size<Limit)
            {
                auto* C=NewObject<UFlowIOComponent>(World->SpawnActor<AActor>());
                C->SetTargetName(Size<8?TEXT("Fixed"):TEXT("Wide"));
                C->Inputs.AddDefaulted_GetRef().Id="Ping";
                if (!Button)
                {
                    Button=C;
                    C->Outputs.AddDefaulted_GetRef().Id="Start";
                }
                C->RegisterComponent();
                ++Size;
            }
            const FName Fixed="Fixed", Wide="Wide", Ping="Ping";
            const FFlowIOEvent Event;
            Test->TestEqual(TEXT("Fixed size"),IO->FindTargets(Fixed).Num(),8);
            Test->TestEqual(TEXT("Wide size"),IO->FindTargets(Wide).Num(),Limit-8);
            Measure(TEXT("lookup"),8,1024,[&]{ Total+=IO->FindTargets(Fixed).Num(); });
            Measure(TEXT("dispatch"),8,128,[&]{ Total+=IO->Dispatch(Fixed,Ping,Event).Delivered; });
            Measure(TEXT("wide"),Size-8,3,[&]{ Total+=IO->Dispatch(Wide,Ping,Event).Delivered; });
            Chain(false);
            auto Fire=[this]{Button->EmitOutput("Start",{});};
            Measure(TEXT("chain"),8,16,Fire);
            Runner->SetTracing(true);
            Measure(TEXT("trace"),8,16,Fire);
            Test->TestEqual(TEXT("Bounded trace"),Runner->GetTrace().Num(),128);
            Runner->Stop();
            Test->TestTrue(TEXT("No retained trace"),Runner->GetTrace().IsEmpty());
            Runner->SetTracing(false);
            Chain(false,true);
            Measure(TEXT("mission_event"),8,16,Fire);
            Runner->Stop();
            auto Pulse=[&]{UFlowIOWorldSubsystem::OnDelivered.Broadcast(Button->GetOwner(),Button->GetOwner(),"Start",Fixed,Ping);};
            Measure(TEXT("lines_off"),1,128,Pulse);
            Routes->SetLines(true);
            Measure(TEXT("lines_on"),1,128,Pulse);
            Test->TestEqual(TEXT("Bounded pulses"),Routes->PulseCount(),128);
            Routes->SetLines(false);
            Test->TestEqual(TEXT("No retained pulses"),Routes->PulseCount(),0);
            Chain(true);
            Runner->SetTracing(true);
            Measure(TEXT("schedule"),1,3,Fire);
            for (int32 I=99;I<Size;++I) Fire();
            Test->TestEqual(TEXT("Suspended steps"),Runner->GetWaiting().Num(),Size);
        }
    public:
        explicit FMeasure(FAutomationTestBase* T):Test(T)
        {
            World=UWorld::CreateWorld(EWorldType::Game,false);
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            World->InitializeActorsForPlay(FURL());
            World->GetWorldSettings()->NotifyBeginPlay();
            IO=World->GetSubsystem<UFlowIOWorldSubsystem>();
            Runner=World->SpawnActor<AFlowIOGraphActor>();
            World->GetTimerManager().Tick(0);
            Routes=SNew(SFlowIORoutes);
            Grow(100);
        }
        bool Update() override
        {
            if (Frame==GFrameCounter) return false;
            Frame=GFrameCounter;
            const double Start=FPlatformTime::Seconds();
            World->GetTimerManager().Tick(.016f);
            Idle.Add((FPlatformTime::Seconds()-Start)*1e6);
            if (Idle.Num()<31) return false;
            Row(TEXT("idle_timers"),Size,1,MoveTemp(Idle));
            Idle.Reset();
            Runner->Stop();
            Runner->SetTracing(false);
            Test->TestTrue(TEXT("No suspended steps after Stop"),Runner->GetWaiting().IsEmpty());
            if (Size<10000) { Grow(Size*10); return false; }
            Test->TestTrue(TEXT("Delivered work"),Total>0);
            Test->TestTrue(TEXT("Write benchmark CSV"),FFileHelper::SaveStringToFile(Report,*(FPaths::ProjectSavedDir()/TEXT("FlowIO-Benchmark.csv"))));
            Routes.Reset();
            World->EndPlay(EEndPlayReason::Quit);
            GEngine->DestroyWorldContext(World);
            World->DestroyWorld(false);
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOBenchmarkTest,"FlowIO.Performance.Registry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIOBenchmarkTest::RunTest(const FString&)
{
    if (FParse::Param(FCommandLine::Get(),TEXT("FlowIOBenchmark")))
    {
        ADD_LATENT_AUTOMATION_COMMAND(FlowIOBenchmark::FMeasure(this));
    }
    return true;
}
#endif
