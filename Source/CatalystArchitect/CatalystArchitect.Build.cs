using UnrealBuildTool;

public class CatalystArchitect : ModuleRules
{
    public CatalystArchitect(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "NetCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "ProceduralMeshComponent", "RenderCore", "GeometryCore", "DynamicMesh", "GeometryAlgorithms" });
    }
}
