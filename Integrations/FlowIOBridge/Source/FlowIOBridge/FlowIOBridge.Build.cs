using UnrealBuildTool;

public class FlowIOBridge : ModuleRules
{
    public FlowIOBridge(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[] { "FlowEditor", "UnrealEd", "GraphEditor", "Slate", "SlateCore", "PropertyEditor" });
        }
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Flow", "FlowIO", "GameplayTags" });
    }
}
