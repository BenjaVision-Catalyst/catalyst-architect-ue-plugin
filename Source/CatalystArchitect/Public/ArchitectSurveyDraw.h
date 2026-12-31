#pragma once

#include "ArchitectSurvey.h"

class UCanvas;
class FCanvasTriangleItem;
class AActor;
class UWorld;

namespace ArchitectSurveyDraw
{
struct FHaze
{
    TArray<FVector> Vertices;
    TArray<FLinearColor> Colors;
    TArray<int32> Indices;
};

struct FColors
{
    FLinearColor Cursor;
    FLinearColor Laser;
};

/** ToScreen projects a guide point, with positive reversed depth for points in front of the camera. */
CATALYSTARCHITECT_API const FArchitectSurveySetGuide* PickGuide(const FArchitectSurveySession& Survey,
    TFunctionRef<FVector(const FVector&)> ToScreen, FVector2D Reticle, double RadiusPixels);

/** Opacity multiplier in rendered world space, shared by plot faces and lines. */
CATALYSTARCHITECT_API float PlotFade(const FVector& Eye, const FVector& Point);
CATALYSTARCHITECT_API void PlotEdge(FCanvasTriangleItem& Lines, const FVector& A, const FVector& B,
    FLinearColor Start, FLinearColor End);
/** Tint only patches whose adjacent anchor is outside the area. */
CATALYSTARCHITECT_API void Plot(FHaze& Haze, const FArchitectCell& Cell,
    TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color, const FVector& Eye,
    TFunctionRef<void(const FVector&, const FVector&)> Outline,
    TFunctionRef<bool(const FArchitectCell&)> Exposed);
CATALYSTARCHITECT_API void Cursor(UCanvas& Canvas, FHaze& Haze, const FArchitectSurveyGuide& Guide,
    TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color);
CATALYSTARCHITECT_API void SetGuide(UCanvas& Canvas, FHaze& Haze, const FArchitectSurveySetGuide& Guide,
    TFunctionRef<FVector(const FVector&)> Project, const FColors& Colors, double Now, bool bCursorAligned,
    const FVector* MountPoint = nullptr, const FArchitectSurveyProjection* Tool = nullptr);
CATALYSTARCHITECT_API AActor* UpdateHaze(UWorld& World, AActor* Actor, FHaze& Guides, FHaze& Plots);

CATALYSTARCHITECT_API void PlaneSymbol(UCanvas& Canvas, FVector2D Centre, double Scale, FLinearColor Color);
CATALYSTARCHITECT_API void Reticle(UCanvas& Canvas, FVector2D Centre, const FArchitectSurveySession& Survey,
    FLinearColor Ink, FLinearColor Accent);
// Offset from the reticle centre as a fraction of the viewport size.
CATALYSTARCHITECT_API FVector2D MeasurementLabelOffset(const UCanvas& Canvas);
CATALYSTARCHITECT_API FVector2D RotationLabelOffset(const UCanvas& Canvas);
CATALYSTARCHITECT_API void Radial(UCanvas& Canvas, FVector2D Reticle, const FArchitectSurveySession& Survey,
    FLinearColor Laser);
}
