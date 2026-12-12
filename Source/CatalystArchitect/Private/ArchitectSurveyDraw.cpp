#include "ArchitectSurveyDraw.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "GlobalRenderResources.h"

namespace
{
const FLinearColor Laser(.2f, .85f, 1.f);

void AddTriangle(TArray<FCanvasUVTri>& Triangles, FVector2D A, FVector2D B, FVector2D C,
    FLinearColor ColorA, FLinearColor ColorB, FLinearColor ColorC)
{
    auto& Triangle = Triangles.AddDefaulted_GetRef();
    Triangle.V0_Pos = A;
    Triangle.V1_Pos = B;
    Triangle.V2_Pos = C;
    Triangle.V0_Color = ColorA;
    Triangle.V1_Color = ColorB;
    Triangle.V2_Color = ColorC;
}

void DrawArc(UCanvas& Canvas, FVector2D Centre, double Radius, double FirstAngle, double Sweep, FLinearColor Color)
{
    FVector2D Previous = Centre + Radius * FVector2D(FMath::Cos(FirstAngle), FMath::Sin(FirstAngle));
    for (int32 Step = 1; Step <= 24; ++Step)
    {
        const double Angle = FirstAngle + Sweep * Step / 24.;
        const FVector2D Next = Centre + Radius * FVector2D(FMath::Cos(Angle), FMath::Sin(Angle));
        Canvas.K2_DrawLine(Previous, Next, 1.5f, Color);
        Previous = Next;
    }
}
}

void ArchitectSurveyDraw::Guide(UCanvas& Canvas, const FArchitectSurveyGuide& Survey,
    TFunctionRef<FVector(const FVector&)> Project, bool bLive, const FVector* MountPoint)
{
    if (!Canvas.Canvas)
    {
        return;
    }
    const auto ToScreen = [&](const FVector& Point) { return Canvas.Project(Project(Point)); };
    const double GlowCm = Survey.Shape == EArchitectSurveyShape::Circle
        ? FMath::Min(18., FVector::Distance(Survey.Anchor, Survey.Edge) * .25) : 18.;
    const FLinearColor Glow = Laser.CopyWithNewOpacity(bLive ? .17f : .10f);
    const FLinearColor ClearGlow = Laser.CopyWithNewOpacity(0.f);
    const FVector Emitter = MountPoint ? ToScreen(*MountPoint) : FVector::ZeroVector;
    const int32 Segments = Survey.TraceSegments();
    TArray<FCanvasUVTri> Haze;
    Haze.Reserve(Segments * (MountPoint ? 5 : 4));
    TArray<FVector> Trace;
    Trace.Reserve(Segments + 1);
    FVector Previous;
    FVector PreviousEdges[2];
    for (int32 Index = 0; Index <= Segments; ++Index)
    {
        const FVector Point = Survey.TracePoint(double(Index) / Segments);
        const FVector Screen = ToScreen(Point);
        const FVector GlowOffset = Survey.GlowDirection(Point) * GlowCm;
        const FVector Edges[] = {ToScreen(Point + GlowOffset), ToScreen(Point - GlowOffset)};
        if (Index > 0 && Previous.Z > 0. && Screen.Z > 0.)
        {
            if (Emitter.Z > 0.)
            {
                AddTriangle(Haze, FVector2D(Emitter), FVector2D(Previous), FVector2D(Screen),
                    Laser.CopyWithNewOpacity(.04f), ClearGlow, ClearGlow);
            }
            for (int32 Side = 0; Side < UE_ARRAY_COUNT(Edges); ++Side)
            {
                if (Edges[Side].Z > 0. && PreviousEdges[Side].Z > 0.)
                {
                    AddTriangle(Haze, FVector2D(Previous), FVector2D(Screen), FVector2D(Edges[Side]), Glow, Glow, ClearGlow);
                    AddTriangle(Haze, FVector2D(Previous), FVector2D(Edges[Side]), FVector2D(PreviousEdges[Side]), Glow, ClearGlow, ClearGlow);
                }
            }
        }
        Trace.Add(Screen);
        Previous = Screen;
        PreviousEdges[0] = Edges[0];
        PreviousEdges[1] = Edges[1];
    }
    if (!Haze.IsEmpty())
    {
        FCanvasTriangleItem Ribbon(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, GWhiteTexture);
        Ribbon.BlendMode = SE_BLEND_Translucent;
        Ribbon.TriangleList = MoveTemp(Haze);
        Canvas.DrawItem(Ribbon);
    }
    for (int32 Index = 1; Index < Trace.Num(); ++Index)
    {
        if (Trace[Index - 1].Z > 0. && Trace[Index].Z > 0.)
        {
            Canvas.K2_DrawLine(FVector2D(Trace[Index - 1]), FVector2D(Trace[Index]), bLive ? 1.8f : 1.3f, Laser);
        }
    }
}

void ArchitectSurveyDraw::Radial(UCanvas& Canvas, FVector2D Reticle, const FArchitectSurveySession& Survey)
{
    if (!Survey.IsAiming() || !GEngine || !GEngine->GetSmallFont())
    {
        return;
    }
    const bool bCircle = Survey.GetShape() == EArchitectSurveyShape::Circle;
    const FLinearColor Dim(.38f, .46f, .48f);
    DrawArc(Canvas, Reticle, 49., UE_DOUBLE_PI * .60, UE_DOUBLE_PI * .80, bCircle ? Dim : Laser);
    DrawArc(Canvas, Reticle, 49., UE_DOUBLE_PI * -.40, UE_DOUBLE_PI * .80, bCircle ? Laser : Dim);

    const FVector2D PlaneIcon = Reticle + FVector2D(-32., 0.);
    const FLinearColor Plane = bCircle ? Dim : Laser;
    Canvas.K2_DrawLine(PlaneIcon + FVector2D(-7., -8.), PlaneIcon + FVector2D(7., -12.), 1.f, Plane);
    Canvas.K2_DrawLine(PlaneIcon + FVector2D(7., -12.), PlaneIcon + FVector2D(7., 8.), 1.f, Plane);
    Canvas.K2_DrawLine(PlaneIcon + FVector2D(7., 8.), PlaneIcon + FVector2D(-7., 12.), 1.f, Plane);
    Canvas.K2_DrawLine(PlaneIcon + FVector2D(-7., 12.), PlaneIcon + FVector2D(-7., -8.), 1.f, Plane);
    Canvas.K2_DrawLine(PlaneIcon + FVector2D(-7., 2.), PlaneIcon + FVector2D(7., -2.), 1.8f, Plane);
    DrawArc(Canvas, Reticle + FVector2D(32., 0.), 9., 0., UE_DOUBLE_PI * 2., bCircle ? Laser : Dim);

    const auto WriteLabel = [&](double Offset, const FText& Text)
    {
        FCanvasTextItem Label(Reticle + FVector2D(0., Offset), Text, GEngine->GetSmallFont(), FLinearColor::White);
        Label.bCentreX = true;
        Label.EnableShadow(FLinearColor::Black);
        Canvas.DrawItem(Label);
    };
    const auto& Preview = Survey.GetPreview();
    if (bCircle && Preview)
    {
        FNumberFormattingOptions Format;
        Format.MaximumFractionalDigits = 2;
        WriteLabel(54., FText::Format(NSLOCTEXT("ArchitectSurvey", "CircleRadius", "Circle · Radius {0} m"),
            FText::AsNumber(FVector::Distance(Preview->Anchor, Preview->Edge) / 100., &Format)));
    }
    else
    {
        WriteLabel(54., bCircle ? NSLOCTEXT("ArchitectSurvey", "Circle", "Circle")
            : NSLOCTEXT("ArchitectSurvey", "Plane", "Single Plane"));
    }
    if (!Survey.GetLockedGuides().IsEmpty())
    {
        WriteLabel(72., FText::Format(NSLOCTEXT("ArchitectSurvey", "LockCount", "{0} locked · Square Add · R2 Mount"),
            FText::AsNumber(Survey.GetLockedGuides().Num())));
    }
    else if (Preview)
    {
        WriteLabel(72., NSLOCTEXT("ArchitectSurvey", "Lock", "Square Lock"));
    }
}
