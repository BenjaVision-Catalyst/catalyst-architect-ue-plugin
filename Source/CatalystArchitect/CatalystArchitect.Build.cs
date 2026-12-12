using UnrealBuildTool;

public class CatalystArchitect : ModuleRules
{
    public CatalystArchitect(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "ProceduralMeshComponent", "RenderCore", "GeometryCore" });
    }
}
