#pragma once

#include "ArchitectBlockWorld.h"
#include "ArchitectSurvey.generated.h"

struct FHitResult;

// Plot actions are never serialized as guide shapes.
enum class EArchitectPlotAction : uint8 { None, Add, Remove };

UENUM()
enum class EArchitectSurveyShape : uint8
{
    SinglePlane,
    Circle,
    Sphere
};

UENUM()
enum class EArchitectSurveyMeasure : uint8
{
    Radius,
    Diameter
};

/** Body-fixed guide geometry. Anchor is the circle centre and Edge its first rim point. */
USTRUCT()
struct CATALYSTARCHITECT_API FArchitectSurveyGuide
{
    GENERATED_BODY()

    UPROPERTY()
    EArchitectSurveyShape Shape = EArchitectSurveyShape::SinglePlane;
    UPROPERTY()
    FVector Anchor = FVector::ZeroVector;
    UPROPERTY()
    FVector Edge = FVector::ZeroVector;
    UPROPERTY()
    FVector Normal = FVector::UpVector;
    // The full circle diameter or the length of a line guide.
    UPROPERTY()
    int32 GridUnits = 0;
    UPROPERTY()
    EArchitectSurveyMeasure Measure = EArchitectSurveyMeasure::Radius;
    UPROPERTY()
    FIntPoint TiltDegrees = FIntPoint::ZeroValue; // X is east/west, Y is north/south.
    UPROPERTY()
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

USTRUCT()
struct CATALYSTARCHITECT_API FArchitectSurveySetGuide
{
    GENERATED_BODY()

    UPROPERTY()
    FArchitectSurveyGuide Guide;
    UPROPERTY()
    double SetAtSeconds = 0.;
    UPROPERTY()
    FGuid Id;

    /** One body-fixed frame for both placement and cuts made with this guide. */
    FArchitectBlockTarget GridFrame(FGuid MountPiece) const;
};

USTRUCT()
struct CATALYSTARCHITECT_API FArchitectSurveyProjection
{
    GENERATED_BODY()

    UPROPERTY()
    FGuid Id;
    UPROPERTY()
    FVector MountPoint = FVector::ZeroVector;
    UPROPERTY()
    FVector MountNormal = FVector::UpVector;
    UPROPERTY()
    TArray<FArchitectSurveySetGuide> Guides;
    UPROPERTY()
    FGuid MountPiece;
    // In planet body units. A fired marker snapshots the item range on launch.
    UPROPERTY()
    double OptimalRangeCm = 0.;

    bool Reaches(const FVector& Point) const
    {
        return OptimalRangeCm > 0. && FVector::DistSquared(Point, MountPoint) <= FMath::Square(OptimalRangeCm);
    }
};

struct CATALYSTARCHITECT_API FArchitectSurveyShot
{
    FGuid Id;
    TSet<FGuid> GuideIds;
    double OptimalRangeCm = 0.;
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
    int32 Deploy(const FArchitectSurveyShot& Shot, const FHitResult& Mount, const FTransform& PlanetFrame,
        FGuid MountPiece = {});
    // The item projects in place until a marker takes ownership of the guides.
    void UpdateTool(FGuid Item, FVector BodyPosition, double OptimalRangeCm);
    void RestoreTool(const FArchitectSurveyProjection& Equipped, FVector BodyPosition)
    {
        Tool = Equipped;
        Tool.MountPoint = BodyPosition;
    }
    const FArchitectSurveyProjection* ToolProjection() const
    {
        return Tool.Id.IsValid() && Tool.OptimalRangeCm > 0. && !Tool.Guides.IsEmpty() ? &Tool : nullptr;
    }
    template<typename Visitor>
    void ForEachProjection(Visitor Visit) const
    {
        if (const auto* Active = ToolProjection()) Visit(*Active);
        for (const auto& Deployed : Projections) Visit(Deployed);
    }
    void SetMountedProjections(TArray<FArchitectSurveyProjection> InProjections);
    void RemoveLoadedGuides(const TSet<FGuid>& GuideIds);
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
    EArchitectPlotAction PlotAction() const { return Action; }
    bool HasDiameterControl() const { return Action == EArchitectPlotAction::None && Shape != EArchitectSurveyShape::SinglePlane; }
    EArchitectSurveyMeasure GetCircleMeasure() const { return CircleMeasure; }
    const FGuid& GetSelectedGuideId() const { return SelectedGuideId; }
    const TOptional<FArchitectSurveyGuide>& GetPreview() const { return Preview; }
    TConstArrayView<FArchitectSurveySetGuide> GetLockedGuides() const { return Tool.Guides; }
    TConstArrayView<FArchitectSurveyProjection> GetProjections() const { return Projections; }
    bool HasGuides() const { return !Tool.Guides.IsEmpty() || !Projections.IsEmpty(); }
    bool CanSetPreview() const;

private:
    bool RemoveGuide(const FGuid& Id);
    FArchitectSurveySetGuide* FindGuide(const FGuid& Id);
    EArchitectPlotAction Action = EArchitectPlotAction::None;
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
    FArchitectSurveyProjection Tool;
    TArray<FArchitectSurveyProjection> Projections;
};
