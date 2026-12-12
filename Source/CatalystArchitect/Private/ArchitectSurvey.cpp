#include "ArchitectSurvey.h"

#include "Engine/HitResult.h"

namespace
{
constexpr double CourseCm = 100.;
constexpr double StickDeadZone = .45;

FVector CellTop(const FArchitectCell& Cell)
{
    return Cell.Point(Cell.U + .5, Cell.V + .5, (Cell.RadiusMeters + 1.) * CourseCm);
}
}

TOptional<FArchitectSurveyGuide> FArchitectSurveyGuide::FromAim(EArchitectSurveyShape Shape,
    const FArchitectCell& FootCell, const FVector& BodyAim, double CircleTiltDegrees)
{
    if (FootCell.RadiusMeters <= 0 || BodyAim.ContainsNaN() || BodyAim.IsNearlyZero()
        || !FMath::IsFinite(CircleTiltDegrees))
    {
        return {};
    }

    const FVector Anchor = CellTop(FootCell);
    const FVector Up = Anchor.GetSafeNormal();
    if (Shape == EArchitectSurveyShape::Circle)
    {
        const FVector Radius = FVector::VectorPlaneProject(BodyAim - Anchor, Up);
        if (Radius.IsNearlyZero())
        {
            return {};
        }
        const FVector TiltAxis = FVector::CrossProduct(Up, Radius).GetSafeNormal();
        // Positive tilt drops the rim on the side the player is aiming toward.
        const FQuat Tilt(TiltAxis, FMath::DegreesToRadians(CircleTiltDegrees));
        return FArchitectSurveyGuide{Shape, Anchor, Anchor + Tilt.RotateVector(Radius), Tilt.RotateVector(Up)};
    }

    const FVector AimDirection = BodyAim.GetSafeNormal();
    if (AimDirection.IsNearlyZero())
    {
        return {};
    }
    FArchitectCell RowEnd = FArchitectCell::At(AimDirection * ((FootCell.RadiusMeters + .5) * CourseCm));
    if (RowEnd.Face == FootCell.Face)
    {
        if (FMath::Abs(RowEnd.U - FootCell.U) >= FMath::Abs(RowEnd.V - FootCell.V))
        {
            RowEnd.V = FootCell.V;
        }
        else
        {
            RowEnd.U = FootCell.U;
        }
    }
    const FVector Edge = CellTop(RowEnd);
    const FVector Normal = FVector::CrossProduct(Up, Edge.GetSafeNormal()).GetSafeNormal();
    return Normal.IsNearlyZero() ? TOptional<FArchitectSurveyGuide>()
        : TOptional<FArchitectSurveyGuide>(FArchitectSurveyGuide{Shape, Anchor, Edge, Normal});
}

FVector FArchitectSurveyGuide::TracePoint(double Fraction) const
{
    if (Shape == EArchitectSurveyShape::Circle)
    {
        return Fraction == 1. ? Edge : Anchor + FQuat(Normal, Fraction * 2. * UE_DOUBLE_PI).RotateVector(Edge - Anchor);
    }
    if (Fraction == 1.)
    {
        return Edge;
    }
    const double Angle = FMath::Atan2(FVector::CrossProduct(Anchor, Edge).Length(), FVector::DotProduct(Anchor, Edge));
    return FQuat(Normal, Fraction * Angle).RotateVector(Anchor);
}

FVector FArchitectSurveyGuide::GlowDirection(const FVector& Point) const
{
    return Shape == EArchitectSurveyShape::Circle ? (Point - Anchor).GetSafeNormal() : Point.GetSafeNormal();
}

int32 FArchitectSurveyGuide::TraceSegments() const
{
    return Shape == EArchitectSurveyShape::Circle ? 96 : FMath::Clamp(
        FMath::CeilToInt(FVector::Distance(Anchor, Edge) / CourseCm), 1, 96);
}

void FArchitectSurveySession::SetAiming(bool bAim, const FArchitectCell& FootCell)
{
    if (bAim && !AimAnchor)
    {
        AimAnchor = FootCell;
    }
    else if (!bAim)
    {
        AimAnchor.Reset();
    }
}

void FArchitectSurveySession::SelectShape(FVector2D Stick)
{
    // The two radial options sit to the left and right of the reticle.
    if (IsAiming() && FMath::Abs(Stick.X) >= StickDeadZone && FMath::Abs(Stick.X) >= FMath::Abs(Stick.Y))
    {
        Shape = Stick.X < 0. ? EArchitectSurveyShape::SinglePlane : EArchitectSurveyShape::Circle;
    }
}

void FArchitectSurveySession::UpdatePreview(const FArchitectCell& FootCell, const FVector& BodyAim)
{
    Preview = FArchitectSurveyGuide::FromAim(Shape, AimAnchor ? *AimAnchor : FootCell, BodyAim, CircleTiltDegrees);
}

bool FArchitectSurveySession::LockPreview()
{
    if (!IsAiming() || !Preview)
    {
        return false;
    }
    Locked.Add(*Preview);
    return true;
}

TOptional<FArchitectSurveyProjection> FArchitectSurveySession::Deploy(const FHitResult& Mount,
    const FTransform& PlanetFrame)
{
    if (!IsAiming() || Locked.IsEmpty() || !Mount.IsValidBlockingHit())
    {
        return {};
    }
    FArchitectSurveyProjection Projection{PlanetFrame.InverseTransformPosition(Mount.ImpactPoint),
        PlanetFrame.InverseTransformVectorNoScale(Mount.ImpactNormal).GetSafeNormal(), MoveTemp(Locked)};
    Locked.Reset();
    return Projection;
}
