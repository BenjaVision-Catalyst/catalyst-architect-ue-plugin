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
    if (Shape == EArchitectSurveyShape::Sphere)
    {
        const FVector Span = FVector::VectorPlaneProject(BodyAim - Anchor, Up);
        const bool bDiameter = Measure == EArchitectSurveyMeasure::Diameter;
        const int32 Radius = FMath::RoundToInt(Span.Length() / (CourseCm * (bDiameter ? 2. : 1.)));
        if (Radius <= 0)
        {
            return {};
        }
        const FVector Rim = Span.GetSafeNormal() * (Radius * CourseCm);
        const FVector Centre = bDiameter ? Anchor + Rim : Anchor;
        return FArchitectSurveyGuide{Shape, Centre, Centre + Rim, Up, 2 * Radius, Measure};
    }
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

void FArchitectSurveyGuide::SetTilt(FIntPoint Degrees)
{
    TiltDegrees = Degrees;
    const FVector Up = AimOrigin().GetSafeNormal();
    FVector North = FVector::VectorPlaneProject(FVector::UpVector, Up).GetSafeNormal();
    if (North.IsNearlyZero())
    {
        North = FVector::VectorPlaneProject(FVector::ForwardVector, Up).GetSafeNormal();
    }
    const FVector East = FVector::CrossProduct(North, Up);
    Tilt = FQuat(North, FMath::DegreesToRadians(double(Degrees.X)))
        * FQuat(East, FMath::DegreesToRadians(-double(Degrees.Y)));
}

FVector FArchitectSurveyGuide::OrientedPoint(const FVector& Point) const
{
    if (TiltDegrees == FIntPoint::ZeroValue)
    {
        return Point;
    }
    const FVector Pivot = Shape == EArchitectSurveyShape::Sphere ? Anchor : AimOrigin();
    return Pivot + Tilt.RotateVector(Point - Pivot);
}

FVector FArchitectSurveyGuide::TracePoint(double Fraction, int32 Trace) const
{
    if (Shape == EArchitectSurveyShape::Sphere && Trace != 0)
    {
        const FVector Rim = Edge - Anchor;
        const FVector First = Rim.GetSafeNormal();
        const FVector Across = FVector::CrossProduct(Normal, First);
        const FVector Initial = Trace == 1 ? Rim : Across * RadiusCm();
        const FVector Axis = Trace == 1 ? Across : First;
        return OrientedPoint(Anchor + FQuat(Axis, (Fraction == 1. ? 0. : Fraction) * 2. * UE_DOUBLE_PI).RotateVector(Initial));
    }
    if (Fraction == 1.)
    {
        return OrientedPoint(Edge);
    }
    if (Shape != EArchitectSurveyShape::SinglePlane)
    {
        return OrientedPoint(Anchor + FQuat(Normal, Fraction * 2. * UE_DOUBLE_PI).RotateVector(Edge - Anchor));
    }
    const double Angle = FMath::Atan2(FVector::CrossProduct(Anchor, Edge).Length(), FVector::DotProduct(Anchor, Edge));
    return OrientedPoint(FQuat(Normal, Fraction * Angle).RotateVector(Anchor));
}

FVector FArchitectSurveyGuide::GlowDirection(const FVector& Point) const
{
    if (Shape == EArchitectSurveyShape::Sphere)
    {
        return (Point - Anchor).GetSafeNormal();
    }
    if (Shape == EArchitectSurveyShape::Circle)
    {
        return OrientedNormal();
    }
    if (TiltDegrees == FIntPoint::ZeroValue)
    {
        return Point.GetSafeNormal();
    }
    const FVector Pivot = AimOrigin();
    const FVector OriginalPoint = Pivot + Tilt.UnrotateVector(Point - Pivot);
    return Tilt.RotateVector(OriginalPoint.GetSafeNormal());
}

int32 FArchitectSurveyGuide::TraceSegments() const
{
    return Shape != EArchitectSurveyShape::SinglePlane ? 96 : FMath::Clamp(
        FMath::CeilToInt(FVector::Distance(Anchor, Edge) / CourseCm), 1, 96);
}

bool FArchitectSurveyGuide::Overlaps(const FArchitectSurveyGuide& Other) const
{
    if (Shape != Other.Shape || FVector::DistSquared(OrientedPoint(Anchor), Other.OrientedPoint(Other.Anchor)) > FMath::Square(OverlapCm))
    {
        return false;
    }
    if (Shape == EArchitectSurveyShape::SinglePlane)
    {
        return FVector::DistSquared(TracePoint(1.), Other.TracePoint(1.)) <= FMath::Square(OverlapCm)
            && FVector::CrossProduct(OrientedNormal(), Other.OrientedNormal()).Size() * AimSpanCm() <= OverlapCm;
    }
    const double Radius = FVector::Distance(Anchor, Edge);
    const double OtherRadius = FVector::Distance(Other.Anchor, Other.Edge);
    if (Shape == EArchitectSurveyShape::Sphere)
    {
        return FMath::Abs(Radius - OtherRadius) <= OverlapCm;
    }
    return FMath::Abs(Radius - OtherRadius) <= OverlapCm
        && FVector::CrossProduct(OrientedNormal(), Other.OrientedNormal()).Size() * FMath::Max(Radius, OtherRadius) <= OverlapCm;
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
    if (!IsAiming())
    {
        return;
    }
    if (Stick.SizeSquared() < StickDeadZone * StickDeadZone) return;
    auto Choice = Shape;
    auto Next = EArchitectPlotAction::None;
    const double X = FMath::Abs(Stick.X);
    if (Stick.Y < -X * .55)
    {
        Next = Stick.X < 0. ? EArchitectPlotAction::Remove : EArchitectPlotAction::Add;
    }
    else if (Stick.Y > X)
    {
        Choice = EArchitectSurveyShape::Sphere;
    }
    else
    {
        Choice = Stick.X < 0. ? EArchitectSurveyShape::SinglePlane : EArchitectSurveyShape::Circle;
    }
    if (Choice != Shape || Action != Next)
    {
        Action = Next;
        StopRotation();
        ClearSelection();
        Shape = Choice;
        DraftTilt = FIntPoint::ZeroValue;
        Preview.Reset();
    }
}

FArchitectSurveySetGuide* FArchitectSurveySession::FindGuide(const FGuid& Id)
{
    if (!Id.IsValid())
    {
        return nullptr;
    }
    const auto Matches = [&](const FArchitectSurveySetGuide& Guide) { return Guide.Id == Id; };
    if (auto* Set = Tool.Guides.FindByPredicate(Matches))
    {
        return Set;
    }
    for (auto& Projection : Projections)
    {
        if (auto* Set = Projection.Guides.FindByPredicate(Matches))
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
        StickDirection = FIntPoint::ZeroValue;
        Preview = Set->Guide;
        Shape = Set->Guide.Shape;
        if (HasDiameterControl())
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
        StopRotation();
        SelectedGuideId.Invalidate();
        Preview.Reset();
    }
}

void FArchitectSurveySession::ToggleCircleMeasure()
{
    if (IsAiming() && HasDiameterControl())
    {
        StopRotation();
        ClearSelection();
        Preview.Reset();
        CircleMeasure = CircleMeasure == EArchitectSurveyMeasure::Radius
            ? EArchitectSurveyMeasure::Diameter : EArchitectSurveyMeasure::Radius;
    }
}

bool FArchitectSurveySession::ToggleRotation()
{
    if (bRotating)
    {
        StopRotation();
    }
    else
    {
        bRotating = Preview.IsSet();
    }
    return bRotating;
}

void FArchitectSurveySession::StopRotation()
{
    bRotating = false;
    StickDirection = FIntPoint::ZeroValue;
    NextRotationStep = FVector2D::ZeroVector;
}

bool FArchitectSurveySession::UpdateRotation(FVector2D Stick, double Now)
{
    if (!bRotating || !Preview)
    {
        return false;
    }
    FIntPoint Degrees = Preview->TiltDegrees;
    for (int32 Axis = 0; Axis < 2; ++Axis)
    {
        const int32 Direction = FMath::Abs(Stick[Axis]) >= StickDeadZone ? (Stick[Axis] > 0. ? 1 : -1) : 0;
        if (Direction != 0 && (Direction != StickDirection[Axis] || Now >= NextRotationStep[Axis]))
        {
            Degrees[Axis] = FMath::Clamp(Degrees[Axis] + Direction * 5, -90, 90);
            NextRotationStep[Axis] = Now + (Direction == StickDirection[Axis] ? .15 : .30);
        }
        StickDirection[Axis] = Direction;
    }
    if (Degrees == Preview->TiltDegrees)
    {
        return false;
    }
    Preview->SetTilt(Degrees);
    if (auto* Selected = FindGuide(SelectedGuideId))
    {
        Selected->Guide = *Preview;
    }
    else
    {
        DraftTilt = Degrees;
    }
    return true;
}

void FArchitectSurveySession::SetPreview(TOptional<FArchitectSurveyGuide> Guide)
{
    if (Guide && DraftTilt != FIntPoint::ZeroValue)
    {
        Guide->SetTilt(DraftTilt);
    }
    Preview = MoveTemp(Guide);
}

void FArchitectSurveySession::UpdatePreview(const FArchitectCell& FootCell, const FVector& BodyAim)
{
    if (!bRotating && !SelectedGuideId.IsValid())
    {
        SetPreview(FArchitectSurveyGuide::FromAim(Shape, AimAnchor ? *AimAnchor : FootCell, BodyAim,
            CircleTiltDegrees, CircleMeasure));
    }
}

void FArchitectSurveySession::UpdateCirclePreviewFromReticle(const FArchitectCell& FootCell,
    const FVector& BodySurfaceAim, TFunctionRef<FVector(double)> BodyPointAt, double RayLengthCm)
{
    if (bRotating || SelectedGuideId.IsValid())
    {
        return;
    }
    const FArchitectCell& AnchorCell = AimAnchor ? *AimAnchor : FootCell;
    const FVector Anchor = CellTop(AnchorCell);
    FVector Normal = Anchor.GetSafeNormal();
    if (Shape == EArchitectSurveyShape::Circle && !FMath::IsNearlyZero(CircleTiltDegrees))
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
            const auto Candidate = FArchitectSurveyGuide::FromAim(Shape,
                AnchorCell, Aim, CircleTiltDegrees, CircleMeasure);
            if (Candidate && Preview && Shape == EArchitectSurveyShape::Circle && Preview->Shape == Shape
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
            SetPreview(Candidate);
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
        if (Tool.Guides.IsEmpty())
        {
            return EArchitectSurveyEdit::None;
        }
        if (Tool.Guides.ContainsByPredicate([&](const FArchitectSurveySetGuide& Guide) { return Guide.Id == SelectedGuideId; }))
        {
            ClearSelection();
        }
        Tool.Guides.Reset();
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
    Tool.Guides.Add({*Target, Now, FGuid::NewGuid()});
    return EArchitectSurveyEdit::Added;
}

TOptional<double> FArchitectSurveySession::GetClearHoldProgress(double Now) const
{
    if (!Tool.Guides.IsEmpty() && SquareStarted)
    {
        return FMath::Clamp((Now - *SquareStarted) / ClearHoldSeconds, 0., 1.);
    }
    return {};
}

FArchitectBlockTarget FArchitectSurveySetGuide::GridFrame(FGuid MountPiece) const
{
    FArchitectBlockTarget Target{};
    if (Guide.Shape == EArchitectSurveyShape::SinglePlane)
    {
        Target.Cell = FArchitectCell::At(Guide.Anchor);
        Target.CellGrid = FArchitectSurveyCellGrid{Id,
            FTransform(Guide.Tilt, Guide.Anchor - Guide.Tilt.RotateVector(Guide.Anchor)),
            Guide.TiltDegrees, false, MountPiece};
        return Target;
    }
    const FVector Axis = Guide.OrientedNormal();
    const bool bSphere = Guide.Shape == EArchitectSurveyShape::Sphere;
    const FVector Centre = bSphere ? Guide.Anchor : Guide.OrientedPoint(Guide.Anchor);
    const FVector FirstRay = (Guide.TracePoint(1.) - Centre).GetSafeNormal();
    if (bSphere)
        Target.CellGrid = FArchitectSurveyCellGrid{Id,
            FTransform(FRotationMatrix::MakeFromXZ(FirstRay, Axis).ToQuat(), Centre),
            Guide.TiltDegrees, true, MountPiece};
    else
        Target.Circle = FArchitectCircleTarget{{Id, Centre - Axis * FArchitectCircleGrid::CourseCm,
            Axis, FirstRay, Guide.RadiusCm(), Guide.TiltDegrees,
            Axis.Dot(Guide.AimOrigin().GetSafeNormal()) >= .99985, MountPiece}, {}};
    return Target;
}

TOptional<FArchitectSurveyCircleSnap> FArchitectSurveySession::SnapToMountedCircle(const FVector& BodySurfacePoint,
    const FArchitectBlockTarget* ExcludedGrid, bool bIncludeLevel) const
{
    constexpr double HalfBlockCm = CourseCm * .5;
    TOptional<FArchitectSurveyCircleSnap> Best;
    double BestDistanceSquared = TNumericLimits<double>::Max();
    ForEachProjection([&](const FArchitectSurveyProjection& Projection)
    {
        for (const auto& Set : Projection.Guides)
        {
            const auto& Guide = Set.Guide;
            if (Guide.Shape != EArchitectSurveyShape::Circle
                || (ExcludedGrid && ExcludedGrid->GridId() == Set.Id && ExcludedGrid->GridTilt() == Guide.TiltDegrees))
            {
                continue;
            }
            const FVector Normal = Guide.OrientedNormal();
            const auto Grid = Set.GridFrame(Projection.MountPiece).Circle->Grid;
            if (!bIncludeLevel && Grid.bPlanetFollowing)
            {
                continue;
            }
            const FVector Centre = Guide.OrientedPoint(Guide.Anchor);
            const FVector Offset = BodySurfacePoint - Centre;
            if (FMath::Abs(FVector::DotProduct(Offset, Normal)) > CourseCm)
            {
                continue;
            }
            const FVector OnPlane = FVector::VectorPlaneProject(Offset, Normal);
            const double Distance = OnPlane.Length();
            const double Radius = FVector::Distance(Guide.Anchor, Guide.Edge);
            if (Distance <= UE_DOUBLE_SMALL_NUMBER || FMath::Abs(Distance - Radius) > HalfBlockCm)
            {
                continue;
            }
            const FVector Point = Centre + OnPlane * (Radius / Distance);
            const double DistanceSquared = FVector::DistSquared(Point, BodySurfacePoint);
            if (DistanceSquared < BestDistanceSquared && (Projection.OptimalRangeCm == 0. || Projection.Reaches(Point)))
            {
                Best = FArchitectSurveyCircleSnap{Point, Grid};
                BestDistanceSquared = DistanceSquared;
            }
        }
    });
    return Best;
}

TOptional<FArchitectSurveyCellSnap> FArchitectSurveySession::SnapToMountedPlane(const FVector& BodySurfacePoint,
    const FArchitectBlockTarget* ExcludedGrid) const
{
    TOptional<FArchitectSurveyCellSnap> Best;
    double BestDistanceSquared = TNumericLimits<double>::Max();
    ForEachProjection([&](const FArchitectSurveyProjection& Projection)
    {
        for (const auto& Set : Projection.Guides)
        {
            const auto& Guide = Set.Guide;
            if (Guide.Shape != EArchitectSurveyShape::SinglePlane
                || (ExcludedGrid && ExcludedGrid->GridId() == Set.Id && ExcludedGrid->GridTilt() == Guide.TiltDegrees))
            {
                continue;
            }
            const auto Grid = *Set.GridFrame(Projection.MountPiece).CellGrid;
            const FVector At = Grid.SourcePoint(BodySurfacePoint);
            // Extend the same grid in both directions, even beyond the indicator.
            // Keep the snapped ray on the original course for grid addressing.
            const FVector OnPlane = FVector::VectorPlaneProject(At, Guide.Normal);
            const FVector Delta = At - OnPlane;
            if (Delta.SquaredLength() > FMath::Square(CourseCm * .5) || OnPlane.IsNearlyZero()) continue;
            if (Delta.SquaredLength() < BestDistanceSquared
                && (Projection.OptimalRangeCm == 0. || Projection.Reaches(Grid.Point(OnPlane))))
            {
                BestDistanceSquared = Delta.SquaredLength();
                Best = FArchitectSurveyCellSnap{Grid.Point(OnPlane.GetSafeNormal()*Guide.Anchor.Length()), Grid};
            }
        }
    });
    return Best;
}

TOptional<FArchitectSurveyCellSnap> FArchitectSurveySession::SnapToMountedSphere(const FVector& BodySurfacePoint,
    const FArchitectBlockTarget* ExcludedGrid) const
{
    TOptional<FArchitectSurveyCellSnap> Best;
    double BestDistance = CourseCm * .5;
    ForEachProjection([&](const FArchitectSurveyProjection& Projection)
    {
        for (const auto& Set : Projection.Guides)
        {
            const auto& Guide = Set.Guide;
            if (Guide.Shape != EArchitectSurveyShape::Sphere
                || (ExcludedGrid && ExcludedGrid->GridId() == Set.Id && ExcludedGrid->GridTilt() == Guide.TiltDegrees))
            {
                continue;
            }
            const FVector Offset = BodySurfacePoint - Guide.Anchor;
            const double Distance = Offset.Length();
            const double Radius = Guide.RadiusCm();
            const double Gap = FMath::Abs(Distance - Radius);
            if (Distance > UE_DOUBLE_SMALL_NUMBER && Gap < BestDistance)
            {
                const FVector Point = Guide.Anchor + Offset * (Radius / Distance);
                if (Projection.OptimalRangeCm != 0. && !Projection.Reaches(Point)) continue;
                Best = FArchitectSurveyCellSnap{Point, *Set.GridFrame(Projection.MountPiece).CellGrid};
                BestDistance = Gap;
            }
        }
    });
    return Best;
}

bool FArchitectSurveySession::CanSetPreview() const
{
    return !SelectedGuideId.IsValid() && Preview && !HasMatchingGuide(Tool.Guides, *Preview)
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
    const int32 LockedIndex = Tool.Guides.IndexOfByPredicate(HasId);
    if (LockedIndex != INDEX_NONE)
    {
        Tool.Guides.RemoveAt(LockedIndex);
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
    if (!IsAiming() || Tool.Guides.IsEmpty())
    {
        return {};
    }
    FArchitectSurveyShot Shot{FGuid::NewGuid(), {}};
    for (const auto& Set : Tool.Guides)
    {
        Shot.GuideIds.Add(Set.Id);
    }
    return Shot;
}

int32 FArchitectSurveySession::Deploy(const FArchitectSurveyShot& Shot, const FHitResult& Mount,
    const FTransform& PlanetFrame, FGuid MountPiece)
{
    if (!Mount.IsValidBlockingHit())
    {
        return 0;
    }
    FArchitectSurveyProjection Projection{Shot.Id, PlanetFrame.InverseTransformPosition(Mount.ImpactPoint),
        PlanetFrame.InverseTransformVectorNoScale(Mount.ImpactNormal).GetSafeNormal(), {}, MountPiece, Shot.OptimalRangeCm};
    const int32 Count = Tool.Guides.RemoveAll([&](const FArchitectSurveySetGuide& Guide)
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

void FArchitectSurveySession::UpdateTool(FGuid Item, FVector BodyPosition, double OptimalRangeCm)
{
    if (Tool.Id != Item)
    {
        if (Tool.Guides.ContainsByPredicate([&](const auto& Set) { return Set.Id == SelectedGuideId; }))
            ClearSelection();
        CancelSquare(bSquareDown);
        Tool.Guides.Reset();
        Tool.Id = Item;
    }
    Tool.MountPoint = BodyPosition;
    Tool.OptimalRangeCm = OptimalRangeCm;
}

void FArchitectSurveySession::SetMountedProjections(TArray<FArchitectSurveyProjection> InProjections)
{
    Projections = MoveTemp(InProjections);
    if (SelectedGuideId.IsValid())
    {
        if (const auto* Selected = FindGuide(SelectedGuideId))
        {
            if (!bRotating)
            {
                Preview = Selected->Guide;
            }
        }
        else
        {
            ClearSelection();
        }
    }
}

void FArchitectSurveySession::RemoveLoadedGuides(const TSet<FGuid>& GuideIds)
{
    if (GuideIds.Contains(SelectedGuideId))
    {
        ClearSelection();
    }
    Tool.Guides.RemoveAll([&](const FArchitectSurveySetGuide& Guide) { return GuideIds.Contains(Guide.Id); });
}
