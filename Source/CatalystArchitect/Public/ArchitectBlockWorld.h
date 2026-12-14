#pragma once

#include "CoreMinimal.h"
#include "ArchitectCircleGrid.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "ArchitectBlockWorld.generated.h"

struct CATALYSTARCHITECT_API FArchitectCell
{
    int32 Face = 0;
    int32 RadiusMeters = 0;
    int32 U = 0;
    int32 V = 0;

    static FArchitectCell At(const FVector& BodyPointCm);
    static int32 Resolution(int32 RadiusMeters);
    FVector Point(double UEdge, double VEdge, double RadiusCm) const;
    FVector Center() const;
    // Whole column steps on the same radial layer, with diagonal steps allowed.
    int32 ColumnStepsTo(const FArchitectCell& Other) const;

    bool operator==(const FArchitectCell&) const = default;
    friend uint32 GetTypeHash(const FArchitectCell& Cell)
    {
        return HashCombineFast(GetTypeHash(FIntPoint(Cell.Face, Cell.RadiusMeters)),
            GetTypeHash(FIntPoint(Cell.U, Cell.V)));
    }
};

struct FArchitectBlockTarget
{
    FArchitectCell Cell;
    TOptional<FArchitectCircleTarget> Circle;

    FVector Center() const { return Circle ? Circle->Grid.Center(Circle->Slot) : Cell.Center(); }
    FGuid GridId() const { return Circle ? Circle->Grid.Id : FGuid(); }

    bool operator==(const FArchitectBlockTarget& Other) const
    {
        return Circle.IsSet() == Other.Circle.IsSet() && GridId() == Other.GridId()
            && (Circle ? Circle->Slot == Other.Circle->Slot : Cell == Other.Cell);
    }
    friend uint32 GetTypeHash(const FArchitectBlockTarget& Target)
    {
        return Target.Circle ? HashCombineFast(GetTypeHash(Target.GridId()), GetTypeHash(Target.Circle->Slot))
            : GetTypeHash(Target.Cell);
    }
};

class UProceduralMeshComponent;
struct FArchitectBrickMesh;
using FArchitectBrickEdge = TPair<FVector, FVector>;

/** World-local blocks for the standalone playtest. Addresses are in the planet's body frame. */
UCLASS()
class CATALYSTARCHITECT_API UArchitectBlockWorld final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    static bool IsBlockDefinition(FName Definition);
    bool IsPlacedBlock(const AActor* Actor, const AActor& Planet) const;
    bool IsOccupied(const AActor& Planet, const FArchitectCell& Cell) const;
    bool HasCourseNeighbor(const AActor& Planet, const FArchitectCircleTarget& Target) const;
    TOptional<FArchitectCircleTarget> CircleOf(const AActor& Planet, const AActor* Block) const;
    bool Prepare(const AActor& Planet, const FTransform& PlanetFrame, const FArchitectBlockTarget& Target);
    TConstArrayView<FArchitectBrickEdge> PreviewEdges() const;
    bool Reserve(AActor& Planet, const FTransform& PlanetFrame, const FArchitectCell& Cell,
        FName Definition, const FGuid& Request);
    bool Reserve(AActor& Planet, const FTransform& PlanetFrame, const FArchitectBlockTarget& Target,
        FName Definition, const FGuid& Request);
    void Finish(const FGuid& Request, bool bConfirmed);

    /** Project render vertices in the active terrain chart. Collision stays in native space. */
    void PresentBlocks(const AActor& Planet, bool bChartChanged,
        TFunctionRef<bool(const FVector&, FVector&)> ProjectPosition);
    void RestoreNativeBlocks(const AActor& Planet);

private:
    struct FReservation
    {
        FObjectKey Planet;
        FArchitectBlockTarget Target;
        TWeakObjectPtr<AActor> Block;
        FBox Bounds;
    };
    struct FPresentedBlock
    {
        TWeakObjectPtr<UProceduralMeshComponent> Native;
        TWeakObjectPtr<UProceduralMeshComponent> Visual;
    };
    struct FPlanetBlocks
    {
        TArray<FPresentedBlock> Placed;
        int32 NumPresented = 0;
        TMap<FArchitectBlockTarget, TWeakObjectPtr<AActor>> Slots;
        TMap<FObjectKey, FArchitectCircleTarget> CircleActors;
        TMap<FIntVector, TArray<TWeakObjectPtr<AActor>>> Nearby;
    };

    TMap<FObjectKey, FPlanetBlocks> Planets;
    TMap<FGuid, FReservation> Pending;
    FObjectKey PreparedPlanet;
    TOptional<FArchitectBlockTarget> PreparedTarget;
    TSharedPtr<FArchitectBrickMesh> PreparedMesh;
};
