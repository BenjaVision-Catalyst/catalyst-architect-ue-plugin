#pragma once

#include "ArchitectBlockWorld.h"

struct FHitResult;

enum class EArchitectSurveyShape : uint8
{
    SinglePlane,
    Circle
};

/** Body-fixed guide geometry. Edge is the plane endpoint or the first point on the circle. */
struct CATALYSTARCHITECT_API FArchitectSurveyGuide
{
    EArchitectSurveyShape Shape;
    FVector Anchor;
    FVector Edge;
    FVector Normal;

    static TOptional<FArchitectSurveyGuide> FromAim(EArchitectSurveyShape Shape,
        const FArchitectCell& FootCell, const FVector& BodyAim, double CircleTiltDegrees,
        TOptional<FVector> BodyFoot = {});

    FVector TracePoint(double Fraction) const;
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
    FVector MountPoint;
    FVector MountNormal;
    TArray<FArchitectSurveySetGuide> Guides;
};

struct FArchitectSurveyCircleSnap
{
    FVector Point;
    FArchitectCircleGrid Grid;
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
    void SetAiming(bool bAim, const FArchitectCell& FootCell, TOptional<FVector> BodyFoot = {});
    void SelectShape(FVector2D Stick);
    void UpdatePreview(const FArchitectCell& FootCell, const FVector& BodyAim, TOptional<FVector> BodyFoot = {});
    void SetCircleTilt(double TiltDegrees) { CircleTiltDegrees = TiltDegrees; }
    EArchitectSurveyEdit UpdateSquare(bool bDown, double Now, const FGuid& PointedGuideId = {});
    void CancelSquare(bool bDown);
    int32 Deploy(const FHitResult& Mount, const FTransform& PlanetFrame);
    TOptional<double> GetClearHoldProgress(double Now) const;
    /** Finds the nearest point on a mounted level circle close to the terrain hit. */
    TOptional<FArchitectSurveyCircleSnap> SnapToMountedCircle(const FVector& BodySurfacePoint) const;

    bool IsAiming() const { return AimAnchor.IsSet(); }
    EArchitectSurveyShape GetShape() const { return Shape; }
    const TOptional<FArchitectSurveyGuide>& GetPreview() const { return Preview; }
    TConstArrayView<FArchitectSurveySetGuide> GetLockedGuides() const { return Locked; }
    TConstArrayView<FArchitectSurveyProjection> GetProjections() const { return Projections; }
    bool HasGuides() const { return !Locked.IsEmpty() || !Projections.IsEmpty(); }
    bool CanSetPreview() const;

private:
    bool RemoveGuide(const FGuid& Id);

    EArchitectSurveyShape Shape = EArchitectSurveyShape::SinglePlane;
    double CircleTiltDegrees = 0.;
    TOptional<FArchitectCell> AimAnchor;
    TOptional<FVector> AimFoot;
    TOptional<FArchitectSurveyGuide> Preview;
    TOptional<double> SquareStarted;
    TOptional<FArchitectSurveyGuide> SquareGuide;
    FGuid SquareTargetId;
    bool bSquareDown = false;
    TArray<FArchitectSurveySetGuide> Locked;
    TArray<FArchitectSurveyProjection> Projections;
};
