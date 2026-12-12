#pragma once

#include "CoreMinimal.h"

struct FArchitectCircleSlot
{
    int32 Ring = 0;
    int32 Sector = 0;

    bool operator==(const FArchitectCircleSlot&) const = default;
    friend uint32 GetTypeHash(const FArchitectCircleSlot& Slot)
    {
        return GetTypeHash(FIntPoint(Slot.Ring, Slot.Sector));
    }
};

/** One course thick in the guide's axial direction. All lengths are body-fixed cm. */
struct CATALYSTARCHITECT_API FArchitectCircleGrid
{
    FGuid Id;
    FVector Origin;
    FVector Axis;
    FVector FirstRay;
    double GuideRadius = 0.;

    static constexpr double CourseCm = 100.;
    static constexpr double BaseBelowGuideCm = 40.;

    double Radius(int32 Boundary) const;
    int32 Sectors(int32 Ring) const;
    int32 BoundarySteps(int32 Boundary) const;
    FVector Point(double RadiusCm, double Turn, double AxialCm = 0.) const;
    FVector Center(const FArchitectCircleSlot& Slot) const;
    FArchitectCircleSlot At(const FVector& Point) const;
    TOptional<FArchitectCircleSlot> AcrossSide(const FArchitectCircleSlot& From,
        const FVector& Hit, const FVector& Normal) const;
};

struct FArchitectCircleTarget
{
    FArchitectCircleGrid Grid;
    FArchitectCircleSlot Slot;
};
