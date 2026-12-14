#include "ArchitectSurvey.h"

#include "Engine/HitResult.h"

namespace
{
constexpr double CourseCm = 100.;
constexpr double StickDeadZone = .45;
constexpr double OverlapCm = 5.;
constexpr double ClearHoldSeconds = 2.;

bool HasMatchingGuide(TConstArrayView<FArchitectSurveySetGuide> Guides, const FArchitectSurveyGuide& Guide)
{
    return Guides.ContainsByPredicate([&](const FArchitectSurveySetGuide& Set) { return Set.Guide.Overlaps(Guide); });
}

FVector CellTop(const FArchitectCell& Cell)
{
    return Cell.Point(Cell.U + .5, Cell.V + .5, (Cell.RadiusMeters + 1.) * CourseCm);
}
}

TOptional<FArchitectSurveyGuide> FArchitectSurveyGuide::FromAim(EArchitectSurveyShape Shape,
    const FArchitectCell& FootCell, const FVector& BodyAim, double CircleTiltDegrees, EArchitectSurveyMeasure Measure)
{
    if (FootCell.RadiusMeters <= 0 || BodyAim.ContainsNaN() || BodyAim.IsNearlyZero()
        || !FMath::IsFinite(CircleTiltDegrees))
    {
        return {};
    }

    const FVector Anchor = CellTop(FootCell);
    const FVector Up = Anchor.GetSafeNormal();
    const FVector AimDirection = BodyAim.GetSafeNormal();
    if (AimDirection.IsNearlyZero())
    {
        return {};
    }
    const FArchitectCell AimCell = FArchitectCell::At(AimDirection * ((FootCell.RadiusMeters + .5) * CourseCm));
    if (Shape == EArchitectSurveyShape::Circle)
    {
        if (AimCell == FootCell)
        {
            return {};
        }
        const FVector RimDirection = AimCell.Center().GetSafeNormal();
        const FVector TiltAxis = FVector::CrossProduct(Up, RimDirection * Anchor.Length() - Anchor).GetSafeNormal();
        if (TiltAxis.IsNearlyZero())
        {
            return {};
        }
        // Intersect the aimed-at column's centreline with the guide plane.
        // This fixes the rim and the brick seam even when the terrain slopes.
        const FVector Normal = FQuat(TiltAxis, FMath::DegreesToRadians(CircleTiltDegrees)).RotateVector(Up);
        const double Alignment = FVector::DotProduct(RimDirection, Normal);
        const double Offset = FVector::DotProduct(Anchor, Normal);
        if (FMath::IsNearlyZero(Alignment) || FMath::IsNearlyZero(Offset) || Alignment * Offset < 0.)
        {
            return {};
        }
        const FVector Edge = RimDirection * (Offset / Alignment);
        const bool bAimAcrossDiameter = Measure == EArchitectSurveyMeasure::Diameter;
        const FVector Centre = bAimAcrossDiameter ? (Anchor + Edge) * .5 : Anchor;
        const int32 AimSteps = FootCell.ColumnStepsTo(AimCell);
        const int32 DiameterSteps = bAimAcrossDiameter ? AimSteps : 2 * AimSteps;
        return FArchitectSurveyGuide{Shape, Centre, Edge, Normal, DiameterSteps, Measure};
    }

    FArchitectCell RowEnd = AimCell;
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
        : TOptional<FArchitectSurveyGuide>(FArchitectSurveyGuide{Shape, Anchor, Edge, Normal, FootCell.ColumnStepsTo(RowEnd)});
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
    return Shape == EArchitectSurveyShape::Circle ? Normal : Point.GetSafeNormal();
}

int32 FArchitectSurveyGuide::TraceSegments() const
{
    return Shape == EArchitectSurveyShape::Circle ? 96 : FMath::Clamp(
        FMath::CeilToInt(FVector::Distance(Anchor, Edge) / CourseCm), 1, 96);
}

bool FArchitectSurveyGuide::Overlaps(const FArchitectSurveyGuide& Other) const
{
    if (Shape != Other.Shape || FVector::DistSquared(Anchor, Other.Anchor) > FMath::Square(OverlapCm))
    {
        return false;
    }
    if (Shape == EArchitectSurveyShape::SinglePlane)
    {
        return FVector::DistSquared(Edge, Other.Edge) <= FMath::Square(OverlapCm);
    }
    const double Radius = FVector::Distance(Anchor, Edge);
    const double OtherRadius = FVector::Distance(Other.Anchor, Other.Edge);
    return FMath::Abs(Radius - OtherRadius) <= OverlapCm
        && FVector::CrossProduct(Normal, Other.Normal).Size() * FMath::Max(Radius, OtherRadius) <= OverlapCm;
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
        const auto Choice = Stick.X < 0. ? EArchitectSurveyShape::SinglePlane : EArchitectSurveyShape::Circle;
        if (Choice != Shape)
        {
            ClearSelection();
            Shape = Choice;
        }
    }
}

const FArchitectSurveySetGuide* FArchitectSurveySession::FindGuide(const FGuid& Id) const
{
    const auto Matches = [&](const FArchitectSurveySetGuide& Guide) { return Guide.Id == Id; };
    if (const auto* Set = Locked.FindByPredicate(Matches))
    {
        return Set;
    }
    for (const auto& Projection : Projections)
    {
        if (const auto* Set = Projection.Guides.FindByPredicate(Matches))
        {
            return Set;
        }
    }
    return nullptr;
}

bool FArchitectSurveySession::SelectGuide(const FGuid& Id)
{
    if (!Id.IsValid() || Id == SelectedGuideId)
    {
        const bool bChanged = SelectedGuideId.IsValid();
        ClearSelection();
        return bChanged;
    }
    if (const auto* Set = FindGuide(Id))
    {
        SelectedGuideId = Id;
        Preview = Set->Guide;
        Shape = Set->Guide.Shape;
        if (Shape == EArchitectSurveyShape::Circle)
        {
            CircleMeasure = Set->Guide.Measure;
        }
        return true;
    }
    return false;
}

void FArchitectSurveySession::ClearSelection()
{
    if (SelectedGuideId.IsValid())
    {
        SelectedGuideId.Invalidate();
        Preview.Reset();
    }
}

void FArchitectSurveySession::ToggleCircleMeasure()
{
    if (IsAiming() && Shape == EArchitectSurveyShape::Circle)
    {
        ClearSelection();
        Preview.Reset();
        CircleMeasure = CircleMeasure == EArchitectSurveyMeasure::Radius
            ? EArchitectSurveyMeasure::Diameter : EArchitectSurveyMeasure::Radius;
    }
}

void FArchitectSurveySession::UpdatePreview(const FArchitectCell& FootCell, const FVector& BodyAim)
{
    if (!SelectedGuideId.IsValid())
    {
        Preview = FArchitectSurveyGuide::FromAim(Shape, AimAnchor ? *AimAnchor : FootCell, BodyAim,
            CircleTiltDegrees, CircleMeasure);
    }
}

void FArchitectSurveySession::UpdateCirclePreviewFromReticle(const FArchitectCell& FootCell,
    const FVector& BodySurfaceAim, TFunctionRef<FVector(double)> BodyPointAt, double RayLengthCm)
{
    if (SelectedGuideId.IsValid())
    {
        return;
    }
    const FArchitectCell& AnchorCell = AimAnchor ? *AimAnchor : FootCell;
    const FVector Anchor = CellTop(AnchorCell);
    FVector Normal = Anchor.GetSafeNormal();
    if (!FMath::IsNearlyZero(CircleTiltDegrees))
    {
        const auto Tilted = FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::Circle,
            AnchorCell, BodySurfaceAim, CircleTiltDegrees, CircleMeasure);
        if (!Tilted)
        {
            Preview.Reset();
            return;
        }
        Normal = Tilted->Normal;
    }
    const auto Height = [&](double Distance)
    {
        return FVector::DotProduct(BodyPointAt(Distance) - Anchor, Normal);
    };

    // A straight screen ray can bend in the body frame. Find its first
    // crossing along the inverse projection, then refine the bracket.
    constexpr int32 RaySegments = 8;
    double Near = 0.;
    double NearHeight = Height(Near);
    for (int32 Segment = 1; Segment <= RaySegments; ++Segment)
    {
        double Far = RayLengthCm * Segment / RaySegments;
        const double FarHeight = Height(Far);
        if (NearHeight * FarHeight <= 0. && !FMath::IsNearlyEqual(NearHeight, FarHeight))
        {
            if (NearHeight == 0.)
            {
                Far = Near;
            }
            while (Far - Near > .1)
            {
                const double Middle = (Near + Far) * .5;
                if ((Height(Middle) > 0.) == (NearHeight > 0.))
                {
                    Near = Middle;
                }
                else
                {
                    Far = Middle;
                }
            }
            const FVector Aim = BodyPointAt((Near + Far) * .5);
            const auto Candidate = FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::Circle,
                AnchorCell, Aim, CircleTiltDegrees, CircleMeasure);
            if (Candidate && Preview && Preview->Shape == EArchitectSurveyShape::Circle
                && Preview->Measure == CircleMeasure && Preview->AimOrigin().Equals(Anchor)
                && FVector::DotProduct(Preview->Normal, Normal) > .9998)
            {
                const double AimedSpan = FVector::VectorPlaneProject(Aim - Anchor, Normal).Length();
                const double CurrentError = FMath::Abs(Preview->AimSpanCm() - AimedSpan);
                const double CandidateError = FMath::Abs(Candidate->AimSpanCm() - AimedSpan);
                // Require a small improvement to avoid flicker at a grid boundary.
                constexpr double SpanSwitchMarginCm = 2.;
                if (CurrentError <= CandidateError + SpanSwitchMarginCm)
                {
                    return;
                }
            }
            Preview = Candidate;
            return;
        }
        Near = Far;
        NearHeight = FarHeight;
    }
    Preview.Reset();
}

void FArchitectSurveySession::CancelSquare(bool bDown)
{
    bSquareDown = bDown;
    SquareStarted.Reset();
    SquareGuide.Reset();
    SquareTargetId.Invalidate();
}

EArchitectSurveyEdit FArchitectSurveySession::UpdateSquare(bool bDown, double Now, const FGuid& PointedGuideId)
{
    const bool bPressed = bDown && !bSquareDown;
    bSquareDown = bDown;
    if (bPressed)
    {
        SquareStarted = Now;
        SquareTargetId = PointedGuideId.IsValid() ? PointedGuideId : SelectedGuideId;
        if (!SquareTargetId.IsValid() && CanSetPreview())
        {
            SquareGuide = Preview;
        }
    }
    if (!SquareStarted)
    {
        return EArchitectSurveyEdit::None;
    }
    if (Now - *SquareStarted >= ClearHoldSeconds)
    {
        CancelSquare(bDown);
        if (Locked.IsEmpty())
        {
            return EArchitectSurveyEdit::None;
        }
        if (Locked.ContainsByPredicate([&](const FArchitectSurveySetGuide& Guide) { return Guide.Id == SelectedGuideId; }))
        {
            ClearSelection();
        }
        Locked.Reset();
        return EArchitectSurveyEdit::Cleared;
    }
    if (bDown)
    {
        return EArchitectSurveyEdit::None;
    }
    const auto Target = SquareGuide;
    const FGuid RemovalId = SquareTargetId;
    CancelSquare(false);
    if (RemovalId.IsValid())
    {
        return RemoveGuide(RemovalId) ? EArchitectSurveyEdit::Removed : EArchitectSurveyEdit::None;
    }
    if (!Target)
    {
        return EArchitectSurveyEdit::None;
    }
    Locked.Add({*Target, Now, FGuid::NewGuid()});
    return EArchitectSurveyEdit::Added;
}

TOptional<double> FArchitectSurveySession::GetClearHoldProgress(double Now) const
{
    if (!Locked.IsEmpty() && SquareStarted)
    {
        return FMath::Clamp((Now - *SquareStarted) / ClearHoldSeconds, 0., 1.);
    }
    return {};
}

TOptional<FArchitectSurveyCircleSnap> FArchitectSurveySession::SnapToMountedCircle(const FVector& BodySurfacePoint) const
{
    constexpr double HalfBlockCm = CourseCm * .5;
    constexpr double MinimumLevelAlignment = .99985;
    TOptional<FArchitectSurveyCircleSnap> Best;
    double BestDistanceSquared = TNumericLimits<double>::Max();
    for (const auto& Projection : Projections)
    {
        for (const auto& Set : Projection.Guides)
        {
            const auto& Guide = Set.Guide;
            if (Guide.Shape != EArchitectSurveyShape::Circle
                || FVector::DotProduct(Guide.Normal, Guide.AimOrigin().GetSafeNormal()) < MinimumLevelAlignment)
            {
                continue;
            }
            const FVector Offset = BodySurfacePoint - Guide.Anchor;
            if (FMath::Abs(FVector::DotProduct(Offset, Guide.Normal)) > CourseCm)
            {
                continue;
            }
            const FVector OnPlane = FVector::VectorPlaneProject(Offset, Guide.Normal);
            const double Distance = OnPlane.Length();
            const double Radius = FVector::Distance(Guide.Anchor, Guide.Edge);
            if (Distance <= UE_DOUBLE_SMALL_NUMBER || FMath::Abs(Distance - Radius) > HalfBlockCm)
            {
                continue;
            }
            const FVector Point = Guide.Anchor + OnPlane * (Radius / Distance);
            const double DistanceSquared = FVector::DistSquared(Point, BodySurfacePoint);
            if (DistanceSquared < BestDistanceSquared)
            {
                Best = FArchitectSurveyCircleSnap{Point, {Set.Id,
                    Guide.Anchor - Guide.Normal * FArchitectCircleGrid::CourseCm,
                    Guide.Normal, (Guide.Edge - Guide.Anchor).GetSafeNormal(), Radius}};
                BestDistanceSquared = DistanceSquared;
            }
        }
    }
    return Best;
}

bool FArchitectSurveySession::CanSetPreview() const
{
    return !SelectedGuideId.IsValid() && Preview && !HasMatchingGuide(Locked, *Preview)
        && !Projections.ContainsByPredicate([&](const FArchitectSurveyProjection& Projection)
        {
            return HasMatchingGuide(Projection.Guides, *Preview);
        });
}

bool FArchitectSurveySession::RemoveGuide(const FGuid& Id)
{
    if (SelectedGuideId == Id)
    {
        ClearSelection();
    }
    const auto HasId = [&](const FArchitectSurveySetGuide& Guide) { return Guide.Id == Id; };
    const int32 LockedIndex = Locked.IndexOfByPredicate(HasId);
    if (LockedIndex != INDEX_NONE)
    {
        Locked.RemoveAt(LockedIndex);
        return true;
    }
    for (int32 Index = 0; Index < Projections.Num(); ++Index)
    {
        auto& Guides = Projections[Index].Guides;
        const int32 MountedIndex = Guides.IndexOfByPredicate(HasId);
        if (MountedIndex != INDEX_NONE)
        {
            Guides.RemoveAt(MountedIndex);
            if (Guides.IsEmpty())
            {
                Projections.RemoveAt(Index);
            }
            return true;
        }
    }
    return false;
}

TOptional<FArchitectSurveyShot> FArchitectSurveySession::BeginShot() const
{
    if (!IsAiming() || Locked.IsEmpty())
    {
        return {};
    }
    FArchitectSurveyShot Shot{FGuid::NewGuid(), {}};
    for (const auto& Set : Locked)
    {
        Shot.GuideIds.Add(Set.Id);
    }
    return Shot;
}

int32 FArchitectSurveySession::Deploy(const FArchitectSurveyShot& Shot, const FHitResult& Mount,
    const FTransform& PlanetFrame)
{
    if (!Mount.IsValidBlockingHit())
    {
        return 0;
    }
    FArchitectSurveyProjection Projection{Shot.Id, PlanetFrame.InverseTransformPosition(Mount.ImpactPoint),
        PlanetFrame.InverseTransformVectorNoScale(Mount.ImpactNormal).GetSafeNormal(), {}};
    const int32 Count = Locked.RemoveAll([&](const FArchitectSurveySetGuide& Guide)
    {
        if (!Shot.GuideIds.Contains(Guide.Id))
        {
            return false;
        }
        Projection.Guides.Add(Guide);
        return true;
    });
    if (Count > 0)
    {
        Projections.Add(MoveTemp(Projection));
    }
    return Count;
}
