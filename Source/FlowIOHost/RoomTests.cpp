#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "RoomCycle.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

class FCheckRooms final : public IAutomationLatentCommand
{
    FRoomCycle Check;
public:
    bool Update() override { return Check.Tick(GEditor->PlayWorld); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIORoomMapTest,"FlowIO.Streaming.Rooms",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFlowIORoomMapTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("FlowIOCheckUndo"))) return true;
    if (!FEditorFileUtils::LoadMap(TEXT("/Game/FlowIOExamples/StreamCampus"),false,true)) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FCheckRooms());
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
