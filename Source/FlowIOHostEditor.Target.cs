using UnrealBuildTool;

public class FlowIOHostEditorTarget : TargetRules
{
    public FlowIOHostEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("FlowIOHost");
    }
}
