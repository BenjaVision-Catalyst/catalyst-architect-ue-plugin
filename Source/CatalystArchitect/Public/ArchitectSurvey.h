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
        const FArchitectCell& FootCell, const FVector& BodyAim, double CircleTiltDegrees);

    FVector TracePoint(double Fraction) const;
    FVector GlowDirection(const FVector& TracePoint) const;
    int32 TraceSegments() const;
};

struct CATALYSTARCHITECT_API FArchitectSurveyProjection
{
    FVector MountPoint;
    FVector MountNormal;
    TArray<FArchitectSurveyGuide> Guides;
};

/** Holds the current preview and the set confirmed before firing a marker. */
class CATALYSTARCHITECT_API FArchitectSurveySession
{
public:
    void SetAiming(bool bAim, const FArchitectCell& FootCell);
    void SelectShape(FVector2D Stick);
    void UpdatePreview(const FArchitectCell& FootCell, const FVector& BodyAim);
    void SetCircleTilt(double TiltDegrees) { CircleTiltDegrees = TiltDegrees; }
    bool LockPreview();
    TOptional<FArchitectSurveyProjection> Deploy(const FHitResult& Mount, const FTransform& PlanetFrame);

    bool IsAiming() const { return AimAnchor.IsSet(); }
    EArchitectSurveyShape GetShape() const { return Shape; }
    const TOptional<FArchitectSurveyGuide>& GetPreview() const { return Preview; }
    TConstArrayView<FArchitectSurveyGuide> GetLockedGuides() const { return Locked; }

private:
    EArchitectSurveyShape Shape = EArchitectSurveyShape::SinglePlane;
    double CircleTiltDegrees = 0.;
    TOptional<FArchitectCell> AimAnchor;
    TOptional<FArchitectSurveyGuide> Preview;
    TArray<FArchitectSurveyGuide> Locked;
};
