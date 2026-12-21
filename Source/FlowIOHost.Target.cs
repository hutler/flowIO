using UnrealBuildTool;

public class FlowIOHostTarget : TargetRules
{
    public FlowIOHostTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("FlowIOHost");
    }
}
