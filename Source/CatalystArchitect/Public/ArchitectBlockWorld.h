#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "ArchitectCircleGrid.h"
#include "ArchitectCut.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "ArchitectBlockWorld.generated.h"

// Only moving or held-open leaves need state. Absence means closed.
USTRUCT()
struct CATALYSTARCHITECT_API FArchitectDoorPose
{
    GENERATED_BODY()
    UPROPERTY() FGuid Piece;
    UPROPERTY() int16 Position = 0; // signed fraction of a quarter turn or track
    bool operator==(const FArchitectDoorPose&) const = default;
    static int16 ForPiece(TConstArrayView<FArchitectDoorPose> Snapshot, FGuid Id)
    {
        const auto* Pose = Snapshot.FindByPredicate([Id](const auto& Entry){ return Entry.Piece==Id; });
        return Pose ? Pose->Position : 0;
    }
};

// Optional game renderer. The source remains authoritative through swaps.
struct FArchitectPresentation
{
    // Only for charts affine in altitude with a contiguous radial domain.
    TOptional<FVector> RadialCenter;
    TFunction<void(class UProceduralMeshComponent&)> OnUpload;
    // When every section has a compatible material the renderer projects
    // the immutable body-space vertices, including procedural staging.
    TFunction<UMaterialInterface*(UMaterialInterface*)> ProjectedMaterial;
    bool bNativeHierarchy = false;
};

enum class EArchitectPlotEdge : uint8 { PositiveU, NegativeU, PositiveV, NegativeV };

USTRUCT()
struct CATALYSTARCHITECT_API FArchitectCell
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Face = 0;
    UPROPERTY()
    int32 RadiusMeters = 0;
    UPROPERTY()
    int32 U = 0;
    UPROPERTY()
    int32 V = 0;

    static FArchitectCell At(const FVector& BodyPointCm);
    static int32 Resolution(int32 RadiusMeters);
    FVector Point(double UEdge, double VEdge, double RadiusCm) const;
    FVector Center() const;
    // Whole column steps on the same radial layer, with diagonal steps allowed.
    int32 ColumnStepsTo(const FArchitectCell& Other) const;

    // Canonical planet cells only. Accept any member, return the innermost low-U/V cell.
    FArchitectCell PlotAnchor() const;
    // Inner then outer, low/low through +U then +V in body cm. The spherical core has no corners.
    TOptional<TStaticArray<FVector, 8>> PlotCorners() const;
    TOptional<FArchitectCell> PlotNeighbour(EArchitectPlotEdge Edge) const;
    TOptional<FArchitectCell> PlotBelow() const;
    void PlotsAbove(TFunctionRef<void(const FArchitectCell&)> Visit) const;

    bool operator==(const FArchitectCell&) const = default;
    friend uint32 GetTypeHash(const FArchitectCell& Cell)
    {
        return HashCombineFast(GetTypeHash(FIntPoint(Cell.Face, Cell.RadiusMeters)),
            GetTypeHash(FIntPoint(Cell.U, Cell.V)));
    }
};

// Render-only consecutive U cells. Never used for stock, hits or collision.
struct FArchitectSurfaceRun
{
    FArchitectCell First;
    int32 Count;
    FName Material;
};

USTRUCT()
struct CATALYSTARCHITECT_API FArchitectSurveyCellGrid
{
    GENERATED_BODY()

    UPROPERTY()
    FGuid Id;
    UPROPERTY()
    FTransform BodyFromGrid;
    UPROPERTY()
    FIntPoint TiltDegrees = FIntPoint::ZeroValue;
    UPROPERTY()
    bool bSphere = false;
    UPROPERTY()
    FGuid MountPiece;

    FVector Point(const FVector& Source) const { return BodyFromGrid.TransformPositionNoScale(Source); }
    FVector SourcePoint(const FVector& Point) const { return BodyFromGrid.InverseTransformPositionNoScale(Point); }
    FArchitectCell At(const FVector& BodyPoint) const { return FArchitectCell::At(SourcePoint(BodyPoint)); }
    TOptional<FArchitectCell> AcrossFace(const FArchitectCell& From, const FVector& Hit, const FVector& Normal) const;
};

// The contact is used only to authorize placement. Geometry is resolved from
// the immutable parent cell and cut, even after the contact has been removed.
struct CATALYSTARCHITECT_API FArchitectParentFaces
{
    FGuid Contact;
    FPlane Near, Far;
    FArchitectCut Rim;
    FVector Project(const FVector& Point, const FVector& Axis, bool bFar) const;
};

struct CATALYSTARCHITECT_API FArchitectBlockTarget
{
    FArchitectCell Cell;
    TOptional<FArchitectCircleTarget> Circle;
    TOptional<FArchitectSurveyCellGrid> CellGrid;
    TSharedPtr<const FArchitectParentFaces> ParentFaces;
    TSharedPtr<const struct FArchitectVolumeFit> VolumeFit;

    // Same four slot coordinates as the stored placement row, including rings.
    FArchitectCell SlotAddress() const;
    FArchitectBlockTarget AtSlot(FArchitectCell Address) const;
    int32 PaneUnits() const;
    bool AlignToParent(const FArchitectBlockTarget& Parent, const FArchitectCut& LocalCut, FGuid Contact);
    TOptional<int32> ParentCourse(const FArchitectBlockTarget& Parent) const;

    FVector Center() const
    {
        return Circle ? Circle->Grid.Center(Circle->Slot) : (CellGrid ? CellGrid->Point(Cell.Center()) : Cell.Center());
    }
    FGuid GridId() const { return Circle ? Circle->Grid.Id : (CellGrid ? CellGrid->Id : FGuid()); }
    FGuid MountPiece() const { return Circle ? Circle->Grid.MountPiece : (CellGrid ? CellGrid->MountPiece : FGuid()); }
    FIntPoint GridTilt() const
    {
        return Circle ? Circle->Grid.TiltDegrees : (CellGrid ? CellGrid->TiltDegrees : FIntPoint::ZeroValue);
    }
    bool SharesGrid(const FArchitectBlockTarget& Other) const
    {
        return GridId() == Other.GridId() && GridTilt() == Other.GridTilt();
    }

    bool operator==(const FArchitectBlockTarget& Other) const
    {
        return SharesGrid(Other)
            && Circle.IsSet() == Other.Circle.IsSet()
            && (Circle ? Circle->Slot == Other.Circle->Slot : Cell == Other.Cell);
    }
    friend uint32 GetTypeHash(const FArchitectBlockTarget& Target)
    {
        const uint32 Slot = Target.Circle ? GetTypeHash(Target.Circle->Slot) : GetTypeHash(Target.Cell);
        return HashCombineFast(Slot, HashCombineFast(GetTypeHash(Target.GridId()), GetTypeHash(Target.GridTilt())));
    }
};

// An immutable recipe, independent of the continued presence of the source.
// The last stroke supplies the void. Earlier strokes restrict its parent.
// One thin fixture spans all contributing wall addresses. Axis and depth
// belong to the wall, so approaching from the opposite face cannot flip it.
struct CATALYSTARCHITECT_API FArchitectFixtureSection
{
    enum { MaxCells = 100 };
    int32 Axis = 0; // U, V or radial through the wall shell
    int32 Depth = 500; // per mille of travel between flush positions
    TArray<FArchitectCell> Cells;
    FPlane Boundary(bool bHigh) const;
    int32 AimDepth(FVector Point, int32 Previous = -1, const FArchitectBlockTarget* Wall = nullptr) const;
    bool ContainsSlot(const FArchitectBlockTarget& Wall, FArchitectCell Slot) const;
};

struct CATALYSTARCHITECT_API FArchitectPane : FArchitectFixtureSection
{
    FName FrameMaterial;
    // Opening-relative hinge or pocket end. INDEX_NONE is a fixed sheet.
    bool bPocket = false;
    int32 Hinge = INDEX_NONE;
};

struct FArchitectVolumeFit
{
    TOptional<FArchitectPane> Pane;
    struct FSource
    {
        FGuid Piece;
        FArchitectBlockTarget Parent;
        TArray<FArchitectCutVolume> Strokes;
        // The entire remaining parent, after all previous trims.
        bool bWhole = false;
        int32 Reference() const { return bWhole ? 0 : Strokes.Num(); }
    };
    TArray<FSource> Sources;
};

class UProceduralMeshComponent;
class AArchitectBuildRegion;
struct FArchitectPiece;
struct FArchitectBrickMesh;
struct FArchitectRegions;
using FArchitectBrickEdge = TPair<FVector, FVector>;

// Game-defined products retain their presentation on the actual placement.
// Resolve is a pure lookup. Configure runs only after a confirmed admission.
struct FArchitectProduct
{
    FSoftObjectPath Material;
    FSoftObjectPath Unit;
    // Optional native interaction interface on the placement itself.
    UClass* ActorClass = nullptr;
    bool bAllowSkew = false;
    // Fraction of a unit cell. Short fixtures rest on its lower face.
    FVector Size = FVector::OneVector;
    void (*Configure)(AActor&, FName, FGuid, const FArchitectBlockTarget&) = nullptr;
};
using FArchitectProductResolver = bool (*)(FName, FArchitectProduct&);

/** Native collision and presentation for accepted body-fixed construction. */
UCLASS(Config=Game)
class CATALYSTARCHITECT_API UArchitectBlockWorld final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    static void SetProductResolver(FArchitectProductResolver Resolver);
    static bool IsBlockDefinition(FName Definition);
    // Physics face indices span every section of a single placed piece.
    static const struct FProcMeshSection* CollisionSurface(UProceduralMeshComponent& Mesh, struct FProcMeshSection& Scratch);
    /** Game-defined inventory stock. An optional centred 1 m mesh renders rectangular cells. */
    static void RegisterSurface(FName Definition, FSoftObjectPath Material, FSoftObjectPath UnitMesh = {},
        bool bTranslucent = false, bool bPane = false);
    static bool IsTranslucentSurface(FName Definition);
    static FSoftObjectPath SurfacePath(FName Definition);
    static UMaterialInterface* SurfaceMaterial(FName Definition);
    static UStaticMesh* UnitMesh(FName Definition);
    bool IsPlacedBlock(const AActor* Actor, const AActor& Planet) const;
    bool IsOccupied(const AActor& Planet, const FArchitectCell& Cell) const;
    bool HasCourseNeighbor(const AActor& Planet, const FArchitectCircleTarget& Target) const;
    const FArchitectBlockTarget* GuideOf(const AActor& Planet, const AActor* Block) const;
    bool Prepare(const AActor& Planet, const FTransform& PlanetFrame, const FArchitectBlockTarget& Target);
    TConstArrayView<FArchitectBrickEdge> PreviewEdges() const;
    bool PreviewFitsAgainst(const AActor& Block, const FVector& Hit, const FVector& Normal) const;
    bool Reserve(AActor& Planet, const FTransform& PlanetFrame, const FArchitectCell& Cell,
        FName Definition, const FGuid& Request);
    bool Reserve(AActor& Planet, const FTransform& PlanetFrame, const FArchitectBlockTarget& Target,
        FName Definition, const FGuid& Request);
    void Finish(const FGuid& Request, bool bConfirmed);
    AActor* ReceivePiece(AActor& Planet, const FTransform& PlanetFrame, const FArchitectPiece& Piece);
    void RetirePiece(AActor& Planet, const FArchitectBlockTarget& Target, AActor& Block);

    /** Index accepted, ordinary cells independently of transient rendering and physics. */
    bool TrackCell(AActor& Planet, const FArchitectCell& Cell, FName Definition, const FGuid& Id);
    /** Called once per accepted record, in Fabric append order, including on checkout. */
    bool TrackPlacement(AActor& Planet, const FTransform& Frame, const FArchitectBlockTarget& Target,
        FName Definition, FGuid Id, TConstArrayView<FArchitectCutVolume> LocalCuts = {},
        TConstArrayView<FArchitectDoorPose> Received = {});
    // Preflight the exact solid before the authoritative edit. Install only after confirmation.
    TSharedPtr<FArchitectBrickMesh> PrepareTrim(const AActor& Planet, const FArchitectBlockTarget& Target,
        FGuid Id, const FArchitectCutVolume& LocalCut) const;
    bool InstallTrim(AActor& Planet, const FTransform& Frame, const FArchitectBlockTarget& Target,
        FName Definition, FGuid Id, const TSharedPtr<FArchitectBrickMesh>& Retained);
    FGuid IdentityOf(const AActor& Planet, const AActor* Block) const;
    FGuid PieceAt(const AActor& Planet, const FArchitectCell& Cell) const;
    bool UpdateResidency(AActor& Planet, const FTransform& PlanetFrame, TConstArrayView<FVector> BodyObservers,
        TConstArrayView<FArchitectDoorPose> Received = {}, TArray<FArchitectDoorPose>* Published = nullptr);
    bool FixtureClear(const FTransform& PlanetFrame) const;
    /** After authoritative checkout, opt into per-planet asynchronous render pages. */
    void EnableRegionStreaming(AActor& Planet);
    void SetSurfaceRuns(AActor& Planet, FIntVector Parent, TArray<FArchitectSurfaceRun> Runs);
    bool UnloadPlacement(AActor& Planet, const FArchitectBlockTarget& Target, FGuid Id);
    /** After a confirmed live edit, publish both sides of each affected seam together. */
    void SynchronizeEditedFaces(AActor& Planet, const FArchitectBlockTarget& Target);
    bool SetPlacementOrder(AActor& Planet, const FArchitectBlockTarget& Target, FGuid Id, int32 Order);
    FString RegionalStats(const AActor& Planet) const;
    /** Read-only diagnostics for editor verification, including cells without actors. */
    UFUNCTION(BlueprintCallable, Category="Architect")
    static TArray<FString> InspectRegions(AActor* Planet);

    /** Only opt into parallel projection for an immutable, thread-safe chart. */
    void PresentBlocks(const AActor& Planet, bool bChartChanged,
        TFunctionRef<bool(const FVector&, FVector&)> ProjectPosition, bool bParallelProjection = false,
        const FArchitectPresentation* Presentation = nullptr);
    void RestoreNativeBlocks(const AActor& Planet);

private:
    /** Projects can opt into their traversal profile without changing terrain collision. */
    UPROPERTY(Config)
    FName BlockCollisionProfile = TEXT("BlockAll");

    friend struct FArchitectRegions;
    UFUNCTION()
    void ReleasePlanetProxies(AActor* Planet);
    void ReleaseActor(AActor& Planet, const FArchitectBlockTarget& Target, AActor& Block);
    bool ActivateCell(AActor& Planet, const FTransform& Frame, const FArchitectCell& Cell, FName Definition, FGuid Id);
    struct FReservation
    {
        FObjectKey Planet;
        FArchitectBlockTarget Target;
        TWeakObjectPtr<AActor> Block;
        FBox Bounds;
        TSharedPtr<FArchitectPiece> Piece;
        FTransform PlanetFrame;
        FName Definition;
    };
    struct FPresentedBlock
    {
        TWeakObjectPtr<UProceduralMeshComponent> Native;
        TWeakObjectPtr<UProceduralMeshComponent> Visual;
        TWeakObjectPtr<UStaticMeshComponent> Unit;
        FTransform NativeUnit = FTransform::Identity;
        TSharedPtr<struct FArchitectDoor> Door;
        bool bMoved = false;
    };
    struct FPlanetBlocks
    {
        TSharedPtr<FArchitectRegions> Stored;
        bool bRegionalCheckout = false;
        struct FAccepted { FGuid Id; int32 Order; };
        TMap<FArchitectBlockTarget, FAccepted> Accepted;
        // Derived from resident door records. Never part of a player's cut history.
        TMap<FArchitectBlockTarget, TSharedPtr<struct FArchitectPocketWall>> PocketWalls;
        TMap<FObjectKey, FArchitectBlockTarget> ActorTargets;
        TMap<FArchitectBlockTarget, TWeakObjectPtr<AActor>> Exact;
        int32 NextOrder = 0;
        TArray<FPresentedBlock> Placed;
        int32 NumPresented = 0;
        TMap<FArchitectBlockTarget, TWeakObjectPtr<AActor>> Slots;
        TMap<FObjectKey, FArchitectBlockTarget> GuideActors;
        TMap<FObjectKey, FBox> BoundsByActor;
        TMap<FIntVector, TArray<TWeakObjectPtr<AActor>>> Nearby;
        TMap<FIntVector, TWeakObjectPtr<AArchitectBuildRegion>> Regions;

        // Only transient, standalone, unfitted cell colliders participate.
        // Accepted and Stored own identity independently of these handles.
        TSet<FObjectKey> ActiveProxies;
        TArray<TWeakObjectPtr<AActor>> IdleProxies;
        TArray<TWeakObjectPtr<AActor>> RetiringProxies;
        int32 IdleLimit = 0;
        int64 Spawned = 0, Reused = 0, Destroyed = 0;
    };

    void UpdatePocket(AActor& Planet, const FTransform& Frame, const FArchitectBlockTarget& Door, FGuid Id, bool bAdd);
    void RefitPocketWall(AActor& Planet, const FTransform& Frame, const FArchitectBlockTarget& Wall);
    AActor* SpawnPiece(AActor& Planet, const FTransform& PlanetFrame, const FArchitectBrickMesh& Brick,
        FName Definition, const FGuid& PieceId, bool bCollisionOnly = false) const;
    bool StagePiece(AActor& Planet, const FTransform& PlanetFrame, const FArchitectBlockTarget& Target,
        FName Definition, const FGuid& Request);
    void AdmitPiece(FPlanetBlocks& State, AActor& Block, const FArchitectBlockTarget& Target,
        const FBox& Bounds, bool bCollisionOnly = false);
    void PublishPiece(FPlanetBlocks& State, AActor& Planet, const FReservation& Reservation);

    TMap<FObjectKey, FPlanetBlocks> Planets;
    TMap<FGuid, FReservation> Pending;
    FObjectKey PreparedPlanet;
    TOptional<FArchitectBlockTarget> PreparedTarget;
    TSharedPtr<FArchitectBrickMesh> PreparedMesh;
};
