#include "ArchitectCircleGrid.h"

namespace
{
constexpr double Tau = 2. * UE_DOUBLE_PI;
constexpr double MaxBrickWidthCm = 130.;
}

double FArchitectCircleGrid::Radius(int32 Boundary) const
{
    if (Boundary == 0)
    {
        return 0.;
    }
    const double Remainder = FMath::Fmod(GuideRadius + CourseCm * .5, CourseCm);
    const double Cap = Remainder > .01 ? Remainder : CourseCm;
    return Cap + (Boundary - 1) * CourseCm;
}

int32 FArchitectCircleGrid::Sectors(int32 Ring) const
{
    return Ring == 0 ? 1 : FMath::Max(4, static_cast<int32>(FMath::RoundUpToPowerOfTwo(
        FMath::CeilToInt(Tau * (Radius(Ring) + Radius(Ring + 1)) * .5 / MaxBrickWidthCm))));
}

int32 FArchitectCircleGrid::BoundarySteps(int32 Boundary) const
{
    // Both courses sample a shared boundary at the finer resolution.
    return Sectors(Boundary) * 4;
}

FVector FArchitectCircleGrid::Point(double RadiusCm, double Turn, double AxialCm) const
{
    if (Turn == 1.)
    {
        Turn = 0.;
    }
    return Origin + Axis * AxialCm + FQuat(Axis, Turn * Tau).RotateVector(FirstRay) * RadiusCm;
}

FVector FArchitectCircleGrid::Center(const FArchitectCircleSlot& Slot) const
{
    return Slot.Ring == 0 ? Origin + Axis * (CourseCm * .5)
        : Point((Radius(Slot.Ring) + Radius(Slot.Ring + 1)) * .5,
            (Slot.Sector + .5) / Sectors(Slot.Ring), CourseCm * .5);
}

FArchitectCircleSlot FArchitectCircleGrid::At(const FVector& BodyPoint) const
{
    const FVector Offset = BodyPoint - Origin;
    const FVector OnPlane = FVector::VectorPlaneProject(Offset, Axis);
    const double Distance = OnPlane.Length();
    if (Distance < Radius(1))
    {
        return {};
    }
    const int32 Ring = 1 + FMath::FloorToInt((Distance - Radius(1)) / CourseCm);
    const double Angle = FMath::Atan2(FVector::DotProduct(OnPlane, FVector::CrossProduct(Axis, FirstRay)),
        FVector::DotProduct(OnPlane, FirstRay));
    const double Turn = Angle / Tau + (Angle < 0. ? 1. : 0.);
    const int32 Count = Sectors(Ring);
    return {Ring, FMath::FloorToInt(Turn * Count) % Count};
}

TOptional<FArchitectCircleSlot> FArchitectCircleGrid::AcrossSide(const FArchitectCircleSlot& From,
    const FVector& Hit, const FVector& Normal) const
{
    if (FMath::Abs(FVector::DotProduct(Normal, Axis)) >= .65)
    {
        return {};
    }
    // Normal is from a closed, tessellated brick. Probing across the face also
    // chooses the correct child at a split and wraps across the closing seam.
    const FArchitectCircleSlot Next = At(Hit + Normal * 3.);
    return Next == From ? TOptional<FArchitectCircleSlot>() : Next;
}
