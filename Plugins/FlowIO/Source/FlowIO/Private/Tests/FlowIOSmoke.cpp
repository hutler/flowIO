#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFlowIOSmoke, "FlowIO.Smoke.Module",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFlowIOSmoke::RunTest(const FString& Parameters)
{
    TestTrue(TEXT("Runtime loaded"), FModuleManager::Get().IsModuleLoaded("FlowIO"));
    TestTrue(TEXT("Editor loaded"), FModuleManager::Get().IsModuleLoaded("FlowIOEditor"));
    return true;
}
#endif
