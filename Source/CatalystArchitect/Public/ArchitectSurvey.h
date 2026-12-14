#pragma once

#include "ArchitectBlockWorld.h"

struct FHitResult;

enum class EArchitectSurveyShape : uint8
{
    SinglePlane,
    Circle,
    Sphere
};

enum class EArchitectSurveyMeasure : uint8
{
    Radius,
    Diameter
};

/** Body-fixed guide geometry. Anchor is the circle centre and Edge its first rim point. */
struct CATALYSTARCHITECT_API FArchitectSurveyGuide
{
    EArchitectSurveyShape Shape;
    FVector Anchor;
    FVector Edge;
    FVector Normal;
    // The full circle diameter or the length of a line guide.
    int32 GridUnits = 0;
    EArchitectSurveyMeasure Measure = EArchitectSurveyMeasure::Radius;
    FIntPoint TiltDegrees = FIntPoint::ZeroValue; // X is east/west, Y is north/south.
    FQuat Tilt = FQuat::Identity;

    static TOptional<FArchitectSurveyGuide> FromAim(EArchitectSurveyShape Shape,
        const FArchitectCell& FootCell, const FVector& BodyAim, double CircleTiltDegrees,
        EArchitectSurveyMeasure Measure = EArchitectSurveyMeasure::Radius);

    FVector AimOrigin() const { return Measure == EArchitectSurveyMeasure::Diameter ? Anchor * 2. - Edge : Anchor; }
    double AimSpanCm() const { return FVector::Distance(AimOrigin(), Edge); }
    double RadiusCm() const { return FVector::Distance(Anchor, Edge); }
    void SetTilt(FIntPoint Degrees);
    FVector OrientedPoint(const FVector& Point) const;
    FVector OrientedNormal() const { return Tilt.RotateVector(Normal); }
    FVector TracePoint(double Fraction, int32 Trace = 0) const;
    int32 TraceCount() const { return Shape == EArchitectSurveyShape::Sphere ? 3 : 1; }
    FVector GlowDirection(const FVector& TracePoint) const;
    int32 TraceSegments() const;
    bool Overlaps(const FArchitectSurveyGuide& Other) const;
};

struct CATALYSTARCHITECT_API FArchitectSurveySetGuide
{
    FArchitectSurveyGuide Guide;
    double SetAtSeconds;
    FGuid Id;
};

struct CATALYSTARCHITECT_API FArchitectSurveyProjection
{
    FGuid Id;
    FVector MountPoint;
    FVector MountNormal;
    TArray<FArchitectSurveySetGuide> Guides;
};

struct CATALYSTARCHITECT_API FArchitectSurveyShot
{
    FGuid Id;
    TSet<FGuid> GuideIds;
};

struct FArchitectSurveyCircleSnap
{
    FVector Point;
    FArchitectCircleGrid Grid;
};

struct FArchitectSurveyCellSnap
{
    FVector Point;
    FArchitectSurveyCellGrid Grid;
};

enum class EArchitectSurveyEdit : uint8
{
    None,
    Added,
    Removed,
    Cleared
};

/** Holds the current preview and the set confirmed before firing a marker. */
class CATALYSTARCHITECT_API FArchitectSurveySession
{
public:
    void SetAiming(bool bAim, const FArchitectCell& FootCell);
    void SelectShape(FVector2D Stick);
    bool SelectGuide(const FGuid& Id);
    void ClearSelection();
    void ToggleCircleMeasure();
    bool ToggleRotation();
    void StopRotation();
    bool UpdateRotation(FVector2D Stick, double Now);
    void UpdatePreview(const FArchitectCell& FootCell, const FVector& BodyAim);
    /** Samples the reticle ray in the body frame after undoing the rendered chart. */
    void UpdateCirclePreviewFromReticle(const FArchitectCell& FootCell, const FVector& BodySurfaceAim,
        TFunctionRef<FVector(double)> BodyPointAt, double RayLengthCm);
    void SetCircleTilt(double TiltDegrees) { CircleTiltDegrees = TiltDegrees; }
    EArchitectSurveyEdit UpdateSquare(bool bDown, double Now, const FGuid& PointedGuideId = {});
    void CancelSquare(bool bDown);
    TOptional<FArchitectSurveyShot> BeginShot() const;
    int32 Deploy(const FArchitectSurveyShot& Shot, const FHitResult& Mount, const FTransform& PlanetFrame);
    TOptional<double> GetClearHoldProgress(double Now) const;
    TOptional<FArchitectSurveyCircleSnap> SnapToMountedCircle(const FVector& BodySurfacePoint,
        const FArchitectBlockTarget* ExcludedGrid = nullptr, bool bIncludeLevel = true) const;
    TOptional<FArchitectSurveyCellSnap> SnapToMountedPlane(const FVector& BodySurfacePoint,
        const FArchitectBlockTarget* ExcludedGrid = nullptr) const;
    TOptional<FArchitectSurveyCellSnap> SnapToMountedSphere(const FVector& BodySurfacePoint,
        const FArchitectBlockTarget* ExcludedGrid = nullptr) const;

    bool IsAiming() const { return AimAnchor.IsSet(); }
    bool IsRotating() const { return bRotating; }
    EArchitectSurveyShape GetShape() const { return Shape; }
    bool HasDiameterControl() const { return Shape != EArchitectSurveyShape::SinglePlane; }
    EArchitectSurveyMeasure GetCircleMeasure() const { return CircleMeasure; }
    const FGuid& GetSelectedGuideId() const { return SelectedGuideId; }
    const TOptional<FArchitectSurveyGuide>& GetPreview() const { return Preview; }
    TConstArrayView<FArchitectSurveySetGuide> GetLockedGuides() const { return Locked; }
    TConstArrayView<FArchitectSurveyProjection> GetProjections() const { return Projections; }
    bool HasGuides() const { return !Locked.IsEmpty() || !Projections.IsEmpty(); }
    bool CanSetPreview() const;

private:
    bool RemoveGuide(const FGuid& Id);
    FArchitectSurveySetGuide* FindGuide(const FGuid& Id);
    void SetPreview(TOptional<FArchitectSurveyGuide> Guide);

    EArchitectSurveyShape Shape = EArchitectSurveyShape::SinglePlane;
    EArchitectSurveyMeasure CircleMeasure = EArchitectSurveyMeasure::Radius;
    FGuid SelectedGuideId;
    double CircleTiltDegrees = 0.;
    FIntPoint DraftTilt = FIntPoint::ZeroValue;
    FIntPoint StickDirection = FIntPoint::ZeroValue;
    FVector2D NextRotationStep = FVector2D::ZeroVector;
    bool bRotating = false;
    TOptional<FArchitectCell> AimAnchor;
    TOptional<FArchitectSurveyGuide> Preview;
    TOptional<double> SquareStarted;
    TOptional<FArchitectSurveyGuide> SquareGuide;
    FGuid SquareTargetId;
    bool bSquareDown = false;
    TArray<FArchitectSurveySetGuide> Locked;
    TArray<FArchitectSurveyProjection> Projections;
};
