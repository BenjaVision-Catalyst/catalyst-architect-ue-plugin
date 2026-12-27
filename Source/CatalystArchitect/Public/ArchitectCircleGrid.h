#pragma once

#include "CoreMinimal.h"
#include "ArchitectCircleGrid.generated.h"

USTRUCT()
struct FArchitectCircleSlot
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Ring = 0;
    UPROPERTY()
    int32 Sector = 0;
    UPROPERTY()
    int32 Layer = 0;

    bool operator==(const FArchitectCircleSlot&) const = default;
    friend uint32 GetTypeHash(const FArchitectCircleSlot& Slot)
    {
        return GetTypeHash(FIntVector(Slot.Ring, Slot.Sector, Slot.Layer));
    }
};

/** Body-fixed grid with one metre courses measured along the guide axis. */
USTRUCT()
struct CATALYSTARCHITECT_API FArchitectCircleGrid
{
    GENERATED_BODY()

    UPROPERTY()
    FGuid Id;
    UPROPERTY()
    FVector Origin = FVector::ZeroVector;
    UPROPERTY()
    FVector Axis = FVector::UpVector;
    UPROPERTY()
    FVector FirstRay = FVector::ForwardVector;
    UPROPERTY()
    double GuideRadius = 0.;
    UPROPERTY()
    FIntPoint TiltDegrees = FIntPoint::ZeroValue;
    UPROPERTY()
    bool bPlanetFollowing = false;
    UPROPERTY()
    FGuid MountPiece;

    static constexpr double CourseCm = 100.;

    double Radius(int32 Boundary) const;
    int32 Sectors(int32 Ring, int32 Layer = 0) const;
    int32 FaceSectors(int32 Ring, int32 LayerBoundary) const;
    int32 BoundarySteps(int32 RingBoundary, int32 LayerBoundary) const;
    bool IsValidLayer(int32 Layer) const;
    FVector Point(double RadiusCm, double Turn, double AxialCm = 0.) const;
    FVector Center(const FArchitectCircleSlot& Slot) const;
    FArchitectCircleSlot At(const FVector& Point) const;
    FArchitectCircleSlot AtLayer(const FVector& Point, int32 Layer) const;
    TOptional<FArchitectCircleSlot> AcrossFace(const FArchitectCircleSlot& From,
        const FVector& Hit, const FVector& Normal) const;

private:
    double ScaleAt(double AxialCm) const;
    double AxialAt(const FVector& Point) const;
};

USTRUCT()
struct FArchitectCircleTarget
{
    GENERATED_BODY()

    UPROPERTY()
    FArchitectCircleGrid Grid;
    UPROPERTY()
    FArchitectCircleSlot Slot;
};
