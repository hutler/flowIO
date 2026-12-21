using UnrealBuildTool;

public class FlowIOEditor : ModuleRules
{
    public FlowIOEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        RuntimeDependencies.Add("$(PluginDir)/ThirdParty/FlowGraph/LICENSE.txt", StagedFileType.NonUFS);
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "GameplayTags", "FlowIO",
            "UnrealEd", "GraphEditor", "Slate", "SlateCore", "InputCore", "PropertyEditor",
            "AssetDefinition", "AssetTools", "ToolMenus", "EditorFramework", "ApplicationCore", "Projects", "WorkspaceMenuStructure", "LevelEditor" });
    }
}
