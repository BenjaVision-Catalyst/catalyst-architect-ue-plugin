#pragma once

#include "ArchitectBlockWorld.h"
#include "ProceduralMeshComponent.h"
#include "Hash/Blake3.h"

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
        TSharedPtr<const FProcMeshSection> Snapshot;
        int32 SectionIndex = 0;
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

        // UV1 in planet cell units, derived on upload even for cached or clipped faces.
        TArray<FVector2D> GridCoordinates(TConstArrayView<FVector> Positions) const;
    };
    struct FRegion
    {
        TSharedPtr<const TArray<FArchitectSurfaceRun>> Runs;
        TArray<FArchitectCell> Members;
        TArray<FVector> Centers;
        TArray<FShape> Shapes;
        FBox Bounds = FBox(ForceInit);
        EDetail Detail = EDetail::Distant;
        bool bDirty = true;
        bool bResidencyDirty = true;
        double DistanceSq = TNumericLimits<double>::Max();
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
        bool bRootOnly = false;
        // Logical counts survive release of the CPU mesh. The transform
        // anchor and material sections installed by the renderer stay live.
        int32 InstalledSections = 0, InstalledTriangles = 0;
        void ReleaseSource();
        bool bBodySpace = false;
        FVector BodyPivot = FVector::ZeroVector;
        FBlake3Hash SurfaceKey;
        void PresentBody(const FTransform& Frame, bool bRebuild);
        double MaxReuseErrorCm = 0.;
        void SetObserverDistance(double DistanceSq)
        {
            // Maintain the near fit. Beyond 25 m permit another 0.1 mrad
            // of angular error, capped at two centimetres even at the horizon.
            MaxReuseErrorCm = FMath::Clamp((FMath::Sqrt(DistanceSq)-2500.)*.0001,.05,2.);
        }
        FTransform Pose = FTransform::Identity;
        void ProjectVertices(const FTransform& Frame, TFunctionRef<bool(const FVector&, FVector&)> Project,
            bool bRebuild, bool bAllowReuse, bool bRadial = false);
        TWeakObjectPtr<UProceduralMeshComponent> Mesh;
        int32 Exposed = 0, Quads = 0;
        int32 Corners() const;
        int64 Bytes() const;
    };

    TMap<FArchitectCell, FRecord> Cells;
    TMap<FGuid, FArchitectCell> Addresses;
    TMap<FIntVector, FRegion> Regions;
    // An immutable worker snapshot can read the adjacent run lists at seams.
    TMap<FIntVector,TSharedPtr<const TArray<FArchitectSurfaceRun>>> Borders;
    struct FGlassBorder
    {
        TArray<FShape> Shapes;
        TArray<TPair<FArchitectCell,FName>> Cells;
    };
    TOptional<FGlassBorder> GlassBorder;
    bool CaptureGlassBorder(const TArray<FIntVector>& Children, FGlassBorder& Out) const;
    void DirtyGlassNeighbours(const FBox& Bounds);
    void ExpandRuns();
    TMap<FIntVector, FBatch> Batches;
    TSharedPtr<struct FArchitectPageStream> Stream;
    FTransform RelativeFrame = FTransform::Identity;
    bool bChart = false;
    bool bChanged = false;

    bool Add(const FArchitectCell& Cell, FName Definition, FGuid Id);
    void Remove(const FArchitectCell& Cell);
    void DirtyNeighbours(const FArchitectCell& Cell);
    void AddShape(const FArchitectBlockTarget& Target, FName Material, AActor& Actor, const FBox& Bounds);
    void DirtyShape(const FArchitectBlockTarget& Target);
    void RemoveShape(const FArchitectBlockTarget& Target, AActor& Actor);
    void Build(FBatch& Batch);
    // Copy only a page and the occupancy of its immediate face neighbours.
    bool Snapshot(const TArray<FIntVector>& Children, EDetail Detail, FArchitectRegions& Out) const;
    void Present(const AActor& Planet, bool bChartChanged, TFunctionRef<bool(const FVector&, FVector&)> Project,
        bool bParallelProjection = false, const FArchitectPresentation* Presentation = nullptr);
    void PresentNative(const AActor& Planet);
    FString Stats() const;
};
