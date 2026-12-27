#pragma once

#include "ArchitectBlockWorld.h"
#include "ProceduralMeshComponent.h"

// Owned by the planet entry in UArchitectBlockWorld. Geometry is a disposable
// cache. The identity and occupancy maps survive every distance transition.
struct FArchitectRegions
{
    struct FRecord
    {
        FGuid Id;
        FName Material;
        FIntVector Key;
    };
    enum class EDetail : uint8 { Individual, Surface, Distant };
    struct FSection
    {
        FName Material;
        TArray<int32> Corners;
        TArray<FVector2D> UV;
        TArray<int32> Indices;
        TArray<FVector> Points, Normals;
        TArray<FProcMeshTangent> Tangents;
    };
    struct FRegion
    {
        TArray<FArchitectCell> Members;
        FBox Bounds = FBox(ForceInit);
        EDetail Detail = EDetail::Distant;
        bool bDirty = true;
        bool bResidencyDirty = true;
        TArray<FSection> Sections;
        TArray<FVector> Positions;
        TArray<FVector> Projected;
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        int32 Exposed = 0, Quads = 0;
    };

    TMap<FArchitectCell, FRecord> Cells;
    TMap<FGuid, FArchitectCell> Addresses;
    TMap<FIntVector, FRegion> Regions;
    FTransform RelativeFrame = FTransform::Identity;
    bool bChart = false;
    bool bChanged = false;

    bool Add(const FArchitectCell& Cell, FName Definition, FGuid Id);
    void Remove(const FArchitectCell& Cell);
    void DirtyNeighbours(const FArchitectCell& Cell);
    void Build(FRegion& Region);
    void Present(const AActor& Planet, bool bChartChanged, TFunctionRef<bool(const FVector&, FVector&)> Project);
    void PresentNative(const AActor& Planet);
    FString Stats() const;
};
