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
    FVector StandPoint;

    static TOptional<FArchitectSurveyGuide> FromAim(EArchitectSurveyShape Shape,
        const FArchitectCell& FootCell, const FVector& BodyAim, double CircleTiltDegrees);

    FVector TracePoint(double Fraction) const;
    FVector GlowDirection(const FVector& TracePoint) const;
    int32 TraceSegments() const;
    bool Overlaps(const FArchitectSurveyGuide& Other) const;
};

struct CATALYSTARCHITECT_API FArchitectSurveySetGuide
{
    FArchitectSurveyGuide Guide;
    double SetAtSeconds;
};

struct CATALYSTARCHITECT_API FArchitectSurveyProjection
{
    FVector MountPoint;
    FVector MountNormal;
    TArray<FArchitectSurveySetGuide> Guides;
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
    void SetAiming(bool bAim, const FArchitectCell& FootCell, TOptional<FVector> FootPosition = {});
    void SelectShape(FVector2D Stick);
    void UpdatePreview(const FArchitectCell& FootCell, const FVector& BodyAim, TOptional<FVector> FootPosition = {});
    void SetCircleTilt(double TiltDegrees) { CircleTiltDegrees = TiltDegrees; }
    EArchitectSurveyEdit UpdateSquare(bool bDown, double Now);
    void CancelSquare(bool bDown);
    int32 Deploy(const FHitResult& Mount, const FTransform& PlanetFrame);
    TOptional<double> GetClearHoldProgress(double Now) const;

    bool IsAiming() const { return AimAnchor.IsSet(); }
    EArchitectSurveyShape GetShape() const { return Shape; }
    const TOptional<FArchitectSurveyGuide>& GetPreview() const { return Preview; }
    TConstArrayView<FArchitectSurveySetGuide> GetLockedGuides() const { return Locked; }
    TConstArrayView<FArchitectSurveyProjection> GetProjections() const { return Projections; }
    bool HasGuides() const { return !Locked.IsEmpty() || !Projections.IsEmpty(); }
    const FArchitectSurveySetGuide* GetAlignedGuide() const;

private:
    bool RemoveMatchingGuide(const FArchitectSurveyGuide& Guide);

    EArchitectSurveyShape Shape = EArchitectSurveyShape::SinglePlane;
    double CircleTiltDegrees = 0.;
    TOptional<FArchitectCell> AimAnchor;
    TOptional<FVector> AimFootPosition;
    TOptional<FArchitectSurveyGuide> Preview;
    TOptional<double> SquareStarted;
    TOptional<FArchitectSurveyGuide> SquareGuide;
    bool bSquareDown = false;
    TArray<FArchitectSurveySetGuide> Locked;
    TArray<FArchitectSurveyProjection> Projections;
};
