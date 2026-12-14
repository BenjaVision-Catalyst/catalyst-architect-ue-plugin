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

double FArchitectCircleGrid::ScaleAt(double AxialCm) const
{
    if (!bPlanetFollowing)
    {
        return 1.;
    }
    const double BaseRimHeight = FVector::DotProduct(Origin, Axis) + CourseCm;
    return 1. + (AxialCm - CourseCm) / BaseRimHeight;
}

double FArchitectCircleGrid::AxialAt(const FVector& Point) const
{
    return FVector::DotProduct(Point - Origin, Axis);
}

bool FArchitectCircleGrid::IsValidLayer(int32 Layer) const
{
    // Planet-following rings converge at the core. The planet grid owns it.
    return !bPlanetFollowing || FVector::DotProduct(Origin, Axis) + Layer * CourseCm > UE_DOUBLE_KINDA_SMALL_NUMBER;
}

int32 FArchitectCircleGrid::Sectors(int32 Ring, int32 Layer) const
{
    const double Width = Tau * (Radius(Ring) + Radius(Ring + 1)) * .5 * ScaleAt((Layer + 1.) * CourseCm);
    return Ring == 0 ? 1 : FMath::Max(4, static_cast<int32>(FMath::RoundUpToPowerOfTwo(
        FMath::Max(1, FMath::CeilToInt(Width / MaxBrickWidthCm)))));
}

int32 FArchitectCircleGrid::FaceSectors(int32 Ring, int32 LayerBoundary) const
{
    return FMath::Max(Sectors(Ring, LayerBoundary - 1), Sectors(Ring, LayerBoundary));
}

int32 FArchitectCircleGrid::BoundarySteps(int32 RingBoundary, int32 LayerBoundary) const
{
    // Both radial neighbours and both layers use the finer boundary samples.
    return FaceSectors(RingBoundary, LayerBoundary) * 4;
}

FVector FArchitectCircleGrid::Point(double RadiusCm, double Turn, double AxialCm) const
{
    if (Turn == 1.)
    {
        Turn = 0.;
    }
    const FVector Rim = FQuat(Axis, Turn * Tau).RotateVector(FirstRay) * RadiusCm;
    return bPlanetFollowing ? (Origin + Axis * CourseCm + Rim) * ScaleAt(AxialCm) : Origin + Axis * AxialCm + Rim;
}

FVector FArchitectCircleGrid::Center(const FArchitectCircleSlot& Slot) const
{
    const double Height = (Slot.Layer + .5) * CourseCm;
    return Slot.Ring == 0 ? Point(0., 0., Height)
        : Point((Radius(Slot.Ring) + Radius(Slot.Ring + 1)) * .5,
            (Slot.Sector + .5) / Sectors(Slot.Ring, Slot.Layer), Height);
}

FArchitectCircleSlot FArchitectCircleGrid::At(const FVector& BodyPoint) const
{
    // A body-space round trip can put a point on an exact face a few ulps below it.
    return AtLayer(BodyPoint, FMath::FloorToInt((AxialAt(BodyPoint) + UE_DOUBLE_KINDA_SMALL_NUMBER) / CourseCm));
}

FArchitectCircleSlot FArchitectCircleGrid::AtLayer(const FVector& BodyPoint, int32 Layer) const
{
    const double AxialCm = AxialAt(BodyPoint);
    const double Scale = ScaleAt(AxialCm);
    if (Scale <= 0.)
    {
        return {0, 0, Layer};
    }
    const FVector Offset = BodyPoint - Point(0., 0., AxialCm);
    const FVector OnPlane = FVector::VectorPlaneProject(Offset, Axis);
    const double Distance = OnPlane.Length() / Scale;
    if (Distance < Radius(1))
    {
        return {0, 0, Layer};
    }
    const int32 Ring = 1 + FMath::FloorToInt((Distance - Radius(1)) / CourseCm);
    const double Angle = FMath::Atan2(FVector::DotProduct(OnPlane, FVector::CrossProduct(Axis, FirstRay)),
        FVector::DotProduct(OnPlane, FirstRay));
    const double Turn = Angle / Tau + (Angle < 0. ? 1. : 0.);
    const int32 Count = Sectors(Ring, Layer);
    return {Ring, FMath::FloorToInt(Turn * Count) % Count, Layer};
}

TOptional<FArchitectCircleSlot> FArchitectCircleGrid::AcrossFace(const FArchitectCircleSlot& From,
    const FVector& Hit, const FVector& Normal) const
{
    const double Alignment = FVector::DotProduct(Normal, Axis);
    const int32 FaceLayer = From.Layer + (Alignment > 0. ? 1 : 0);
    if (FMath::Abs(Alignment) >= .65 && FMath::IsNearlyEqual(AxialAt(Hit), FaceLayer * CourseCm, .5))
    {
        const int32 Layer = From.Layer + (Alignment > 0. ? 1 : -1);
        if (!IsValidLayer(Layer))
        {
            return {};
        }
        auto Next = AtLayer(Hit, Layer);
        if (Next.Ring != From.Ring)
        {
            // Curved faces are tessellated. Their radial edges can fall just
            // inside the analytic radius while still on the same ring face.
            const double AxialCm = AxialAt(Hit);
            const FVector Ray = (Hit - Point(0., 0., AxialCm)).GetSafeNormal();
            const double MidRadius = (Radius(From.Ring) + Radius(From.Ring + 1)) * .5;
            Next = AtLayer(Point(0., 0., AxialCm) + Ray * MidRadius * ScaleAt(AxialCm), Layer);
        }
        return Next;
    }
    // Normal is from a closed, tessellated brick. Probing across the face also
    // chooses the correct child at a split and wraps across the closing seam.
    const FArchitectCircleSlot Next = AtLayer(Hit + Normal * 3., From.Layer);
    return Next == From ? TOptional<FArchitectCircleSlot>() : Next;
}
