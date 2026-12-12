using UnrealBuildTool;

public class CatalystArchitect : ModuleRules
{
    public CatalystArchitect(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.Add("Core");
    }
}
