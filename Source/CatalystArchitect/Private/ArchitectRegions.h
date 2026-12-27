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
    enum class EDetail : uint8 { Full, Surface, Distant };
    struct FShape
    {
        TWeakObjectPtr<UProceduralMeshComponent> Native;
        FName Material;
        FBox Bounds;
        FVector Center;
        TOptional<FVector> SphereOrigin;
        TArray<int32> MiddleIndices, DistantIndices;
    };
    struct FSection
    {
        FName Material;
        TArray<int32> Corners;
        TArray<FVector2D> UV;
        TArray<int32> Indices;
        int32 QuadVertices = 0;
        // Only the triangle tail (attached or fitted geometry) needs source normals.
        TArray<FVector> SourceNormals;
        TArray<FVector> Points, Normals;
        TArray<FProcMeshTangent> Tangents;
    };
    struct FRegion
    {
        TArray<FArchitectCell> Members;
        TArray<FVector> Centers;
        TArray<FShape> Shapes;
        FBox Bounds = FBox(ForceInit);
        EDetail Detail = EDetail::Distant;
        bool bDirty = true;
        bool bResidencyDirty = true;
    };
    struct FBatch
    {
        TArray<FIntVector> Children;
        bool bDirty = true;
        TArray<FSection> Sections;
        TArray<FVector> Positions;
        TArray<FVector> Projected;
        struct FBetween { int32 Index, Low, High; double Alpha; };
        TArray<int32> Samples;
        TArray<FBetween> Between;
        void IndexRays();
        // Local vertices from the last upload, never from a previous approximation.
        TArray<FVector> Uploaded;
        FIntVector Basis = FIntVector(-1);
        bool bInChart = false;
        bool bDistant = false;
        bool bUpload = false;
        FTransform Pose = FTransform::Identity;
        void ProjectVertices(const FTransform& Frame, TFunctionRef<bool(const FVector&, FVector&)> Project,
            bool bRebuild, bool bAllowReuse, bool bRadial = false);
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        int32 Exposed = 0, Quads = 0;
    };

    TMap<FArchitectCell, FRecord> Cells;
    TMap<FGuid, FArchitectCell> Addresses;
    TMap<FIntVector, FRegion> Regions;
    TMap<FIntVector, FBatch> Batches;
    FTransform RelativeFrame = FTransform::Identity;
    bool bChart = false;
    bool bChanged = false;

    bool Add(const FArchitectCell& Cell, FName Definition, FGuid Id);
    void Remove(const FArchitectCell& Cell);
    void DirtyNeighbours(const FArchitectCell& Cell);
    void AddShape(const FArchitectBlockTarget& Target, FName Material, AActor& Actor, const FBox& Bounds);
    void RemoveShape(const FArchitectBlockTarget& Target, AActor& Actor);
    void Build(FBatch& Batch);
    void Present(const AActor& Planet, bool bChartChanged, TFunctionRef<bool(const FVector&, FVector&)> Project,
        bool bParallelProjection = false, const FArchitectPresentation* Presentation = nullptr);
    void PresentNative(const AActor& Planet);
    FString Stats() const;
};
