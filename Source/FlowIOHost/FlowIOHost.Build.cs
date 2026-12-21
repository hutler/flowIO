using UnrealBuildTool;

public class FlowIOHost : ModuleRules
{
    public FlowIOHost(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "FlowIO", "InputCore" });
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[] { "UnrealEd", "Kismet", "AssetRegistry", "LevelEditor" });
        }
    }
}
