#pragma once

#include "CoreMinimal.h"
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

    bool operator==(const FArchitectCell&) const = default;
    friend uint32 GetTypeHash(const FArchitectCell& Cell)
    {
        return HashCombineFast(GetTypeHash(FIntPoint(Cell.Face, Cell.RadiusMeters)),
            GetTypeHash(FIntPoint(Cell.U, Cell.V)));
    }
};

/** World-local blocks for the standalone playtest. Addresses are in the planet's body frame. */
UCLASS()
class CATALYSTARCHITECT_API UArchitectBlockWorld final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    static bool IsBlockDefinition(FName Definition);
    bool IsPlacedBlock(const AActor* Actor, const AActor& Planet) const;
    bool IsOccupied(const AActor& Planet, const FArchitectCell& Cell) const;
    bool Reserve(AActor& Planet, const FTransform& PlanetFrame, const FArchitectCell& Cell,
        FName Definition, const FGuid& Request);
    void Finish(const FGuid& Request, bool bConfirmed);

private:
    struct FReservation
    {
        FObjectKey Planet;
        FArchitectCell Cell;
        TWeakObjectPtr<AActor> Block;
    };
    TMap<FObjectKey, TMap<FArchitectCell, TWeakObjectPtr<AActor>>> Cells;
    TMap<FGuid, FReservation> Pending;
};
