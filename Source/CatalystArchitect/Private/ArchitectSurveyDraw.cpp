#include "ArchitectSurveyDraw.h"

#include "Algo/Compare.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GlobalRenderResources.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

namespace
{
constexpr double FlashPauseSeconds = .035;
constexpr double FlashSeconds = .36;
constexpr double PulseSeconds = 2.4;

int32 AddHazeVertex(ArchitectSurveyDraw::FHaze& Haze, const FVector& Point, FLinearColor Color)
{
    Haze.Colors.Add(Color);
    return Haze.Vertices.Add(Point);
}

void AddTriangle(ArchitectSurveyDraw::FHaze& Haze, int32 A, int32 B, int32 C)
{
    Haze.Indices.Add(A);
    Haze.Indices.Add(B);
    Haze.Indices.Add(C);
}

constexpr double ReticleRadius = 41.;
constexpr double RadialRadius = 78.;

double SurveyScale(const UCanvas& Canvas)
{
    return FMath::Clamp(Canvas.ClipY / 1080., .75, 1.5);
}

void DrawEllipseArc(UCanvas& Canvas, FVector2D Centre, FVector2D Radii, double FirstAngle, double Sweep,
    FLinearColor Color, float Thickness = 1.5f)
{
    constexpr int32 Steps = 64;
    FVector2D Previous = Centre + Radii * FVector2D(FMath::Cos(FirstAngle), FMath::Sin(FirstAngle));
    for (int32 Step = 1; Step <= Steps; ++Step)
    {
        const double Angle = FirstAngle + Sweep * Step / Steps;
        const FVector2D Next = Centre + Radii * FVector2D(FMath::Cos(Angle), FMath::Sin(Angle));
        Canvas.K2_DrawLine(Previous, Next, Thickness, Color);
        Previous = Next;
    }
}

void DrawArc(UCanvas& Canvas, FVector2D Centre, double Radius, double FirstAngle, double Sweep,
    FLinearColor Color, float Thickness = 1.5f)
{
    DrawEllipseArc(Canvas, Centre, FVector2D(Radius, Radius), FirstAngle, Sweep, Color, Thickness);
}

bool IsVisibleSegment(const FVector& A, const FVector& B)
{
    return A.Z > 0. && B.Z > 0.;
}

void AddTraceSegment(TArray<FCanvasUVTri>& Triangles, const FVector& A, const FVector& B,
    FLinearColor StartColor, FLinearColor EndColor)
{
    const FVector2D Start(A);
    const FVector2D End(B);
    const FVector2D Direction = (End - Start).GetSafeNormal();
    if (!IsVisibleSegment(A, B) || Direction.IsNearlyZero())
    {
        return;
    }
    // Canvas lines force full opacity. A one-pixel strip preserves the palette alpha.
    const FVector2D Offset(-Direction.Y * .5, Direction.X * .5);
    auto& First = Triangles.AddDefaulted_GetRef();
    First.V0_Pos = Start - Offset;
    First.V1_Pos = End - Offset;
    First.V2_Pos = End + Offset;
    First.V0_Color = StartColor;
    First.V1_Color = First.V2_Color = EndColor;
    auto& Second = Triangles.AddDefaulted_GetRef();
    Second.V0_Pos = Start - Offset;
    Second.V1_Pos = End + Offset;
    Second.V2_Pos = Start + Offset;
    Second.V0_Color = Second.V2_Color = StartColor;
    Second.V1_Color = EndColor;
}

// A placed line measures a finite span on the plane. Carry its existing
// haze across the intersection with the projector's range sphere.
void PlaneHaze(ArchitectSurveyDraw::FHaze& Haze, const FArchitectSurveyGuide& Guide,
    const FArchitectSurveyProjection& Projection, TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color)
{
    const FVector Normal = Guide.OrientedNormal();
    const double Offset = Normal.Dot(Projection.MountPoint - Guide.OrientedPoint(Guide.Anchor));
    if (FMath::Abs(Offset) >= Projection.OptimalRangeCm) return;
    const FVector Centre = Projection.MountPoint - Normal*Offset;
    const double Radius = FMath::Sqrt(FMath::Square(Projection.OptimalRangeCm) - Offset*Offset);
    FVector X, Y;
    Normal.FindBestAxisVectors(X,Y);
    // Subdivide before planetary projection. Keep the topology stable as the tool moves.
    constexpr int32 Steps = 48;
    const int32 Rings = FMath::Clamp(FMath::CeilToInt(Projection.OptimalRangeCm/1000.), 2, 32);
    const int32 Root = AddHazeVertex(Haze, Project(Centre), Color);
    for (int32 Step=0; Step<Steps; ++Step)
    {
        const double Angle = (2.*UE_DOUBLE_PI/Steps)*Step;
        const FVector Ray = X*FMath::Cos(Angle) + Y*FMath::Sin(Angle);
        for (int32 Ring=1; Ring<=Rings; ++Ring)
        {
            const auto Tint = Ring==Rings ? Color.CopyWithNewOpacity(0.f) : Color;
            AddHazeVertex(Haze, Project(Centre + Ray*(Radius*Ring/Rings)), Tint);
        }
    }
    for (int32 Step=0; Step<Steps; ++Step)
    {
        const int32 A = Root+1+Step*Rings;
        const int32 B = Root+1+((Step+1)%Steps)*Rings;
        AddTriangle(Haze,Root,A,B);
        for (int32 I=1; I<Rings; ++I)
        {
            AddTriangle(Haze,A+I-1,A+I,B+I);
            AddTriangle(Haze,A+I-1,B+I,B+I-1);
        }
    }
}

void GuideStroke(UCanvas& Canvas, ArchitectSurveyDraw::FHaze& Haze, const FArchitectSurveyGuide& Guide, int32 Stroke,
    TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color, float Opacity, double GlowScale,
    const FVector* MountPoint, const FArchitectSurveyProjection* Tool)
{
    if (!Canvas.Canvas)
    {
        return;
    }
    const bool bClosed = Guide.Shape != EArchitectSurveyShape::SinglePlane;
    const double GuideSpanCm = FVector::Distance(Guide.Anchor, Guide.Edge);
    const double CoreCm = GlowScale * 18.;
    // Keep the soft outer edges in place during the brief flash at the trace.
    constexpr double HalfHeightCm = 95.;
    const float FillOpacity = FMath::Min(.24f * Opacity, .045f);
    const float EdgeOpacity = 1.55f * FillOpacity;
    const double Offsets[] = {-HalfHeightCm, -76., -49., -CoreCm, 0., CoreCm, 49., 76., HalfHeightCm};
    const float Intensities[] = {0.f, EdgeOpacity, FillOpacity, FillOpacity, Opacity,
        FillOpacity, FillOpacity, EdgeOpacity, 0.f};
    const FLinearColor ClearColor = Color.CopyWithNewOpacity(0.f);
    if (!bClosed && Tool)
        PlaneHaze(Haze, Guide, *Tool, Project, Color.CopyWithNewOpacity(FillOpacity * Color.A));
    // The mounting beam only hints at the emitter. The guide surface carries the shape.
    const int32 Emitter = MountPoint
        ? AddHazeVertex(Haze, Project(*MountPoint), Color.CopyWithNewOpacity(.012f * Color.A)) : INDEX_NONE;
    const int32 Segments = FMath::Max(4, Guide.TraceSegments());
    FCanvasTriangleItem Trace(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, GWhiteTexture);
    Trace.BlendMode = SE_BLEND_Translucent;
    Trace.TriangleList.Reset(2 * Segments);

    FVector PreviousScreen;
    int32 PreviousRow = INDEX_NONE;
    int32 PreviousBeamVertex = INDEX_NONE;
    for (int32 Index = 0; Index <= Segments; ++Index)
    {
        const double Fraction = double(Index) / Segments;
        const FVector Point = Guide.TracePoint(Fraction, Stroke);
        if (Tool && !Tool->Reaches(Point))
        {
            PreviousRow = PreviousBeamVertex = INDEX_NONE;
            continue;
        }
        const FVector Centre = Project(Point);
        const FVector Screen = Canvas.Project(Centre, true);
        const FVector Axial = Guide.GlowDirection(Point);
        const float EndFade = bClosed ? 1.f : FMath::Lerp(.25f, 1.f,
            FMath::SmoothStep(0., 50., GuideSpanCm * FMath::Min(Fraction, 1. - Fraction)));
        const int32 Row = Haze.Vertices.Num();
        for (int32 Band = 0; Band < UE_ARRAY_COUNT(Offsets); ++Band)
        {
            const FVector Projected = Offsets[Band] == 0. ? Centre : Project(Point + Axial * Offsets[Band]);
            AddHazeVertex(Haze, Projected, Color.CopyWithNewOpacity(Intensities[Band] * EndFade * Color.A));
        }
        if (PreviousRow != INDEX_NONE)
        {
            for (int32 Band = 1; Band < UE_ARRAY_COUNT(Offsets); ++Band)
            {
                AddTriangle(Haze, PreviousRow + Band - 1, Row + Band - 1, Row + Band);
                AddTriangle(Haze, PreviousRow + Band - 1, Row + Band, PreviousRow + Band);
            }
            AddTraceSegment(Trace.TriangleList, PreviousScreen, Screen, Color, Color);
        }
        if (Emitter != INDEX_NONE)
        {
            const int32 BeamVertex = AddHazeVertex(Haze, Centre, ClearColor);
            if (PreviousBeamVertex != INDEX_NONE)
            {
                AddTriangle(Haze, Emitter, PreviousBeamVertex, BeamVertex);
            }
            PreviousBeamVertex = BeamVertex;
        }
        PreviousRow = Row;
        PreviousScreen = Screen;
    }
    if (!Trace.TriangleList.IsEmpty())
    {
        Canvas.DrawItem(Trace);
    }
}

void Guide(UCanvas& Canvas, ArchitectSurveyDraw::FHaze& Haze, const FArchitectSurveyGuide& Survey,
    TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color, float Opacity, double GlowScale,
    const FVector* MountPoint, const FArchitectSurveyProjection* Tool)
{
    GuideStroke(Canvas, Haze, Survey, 0, Project, Color, Opacity, GlowScale, MountPoint, Tool);
    for (int32 Stroke = 1; Stroke < Survey.TraceCount(); ++Stroke)
    {
        GuideStroke(Canvas, Haze, Survey, Stroke, Project, Color.CopyWithNewOpacity(Color.A * .55f),
            Opacity, GlowScale, nullptr, Tool);
    }
}
}

const FArchitectSurveySetGuide* ArchitectSurveyDraw::PickGuide(const FArchitectSurveySession& Survey,
    TFunctionRef<FVector(const FVector&)> ToScreen, FVector2D Reticle, double RadiusPixels)
{
    const FArchitectSurveySetGuide* Pointed = nullptr;
    const double RadiusSquared = FMath::Square(RadiusPixels);
    double BestDistance = RadiusSquared;
    double BestDepth = 0.;
    const auto Consider = [&](const FArchitectSurveySetGuide& Set, const FArchitectSurveyProjection* Tool)
    {
        const auto& Guide = Set.Guide;
        const int32 Segments = Guide.TraceSegments();
        for (int32 Stroke = 0; Stroke < Guide.TraceCount(); ++Stroke)
        {
            const auto ScreenPoint = [&](double Fraction)
            {
                const FVector Point = Guide.TracePoint(Fraction, Stroke);
                return Tool && !Tool->Reaches(Point) ? FVector::ZeroVector : ToScreen(Point);
            };
            FVector Previous = ScreenPoint(0.);
            for (int32 Step = 1; Step <= Segments; ++Step)
            {
                const FVector Screen = ScreenPoint(double(Step) / Segments);
                if (IsVisibleSegment(Previous, Screen))
                {
                    const FVector2D Start(Previous);
                    const FVector2D Direction = FVector2D(Screen) - Start;
                    const double LengthSquared = Direction.SquaredLength();
                    const double Along = LengthSquared > UE_DOUBLE_SMALL_NUMBER
                        ? FMath::Clamp(FVector2D::DotProduct(Reticle - Start, Direction) / LengthSquared, 0., 1.) : 0.;
                    const double Distance = FVector2D::DistSquared(Reticle, Start + Direction * Along);
                    const double Depth = FMath::Lerp(Previous.Z, Screen.Z, Along);
                    if (Distance <= RadiusSquared && (!Pointed || Distance < BestDistance
                        || (FMath::IsNearlyEqual(Distance, BestDistance) && Depth > BestDepth)))
                    {
                        Pointed = &Set;
                        BestDistance = Distance;
                        BestDepth = Depth;
                    }
                }
                Previous = Screen;
            }
        }
    };
    for (const auto& Guide : Survey.GetLockedGuides())
    {
        Consider(Guide, Survey.ToolProjection());
    }
    for (const auto& Projection : Survey.GetProjections())
    {
        for (const auto& Guide : Projection.Guides)
        {
            Consider(Guide, Guide.Guide.Shape==EArchitectSurveyShape::SinglePlane && Projection.OptimalRangeCm>0. ? &Projection : nullptr);
        }
    }
    return Pointed;
}

void ArchitectSurveyDraw::Cursor(UCanvas& Canvas, FHaze& Haze, const FArchitectSurveyGuide& Survey,
    TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color)
{
    Guide(Canvas, Haze, Survey, Project, Color, .17f, 1., nullptr, nullptr);
}

void ArchitectSurveyDraw::SetGuide(UCanvas& Canvas, FHaze& Haze, const FArchitectSurveySetGuide& Survey,
    TFunctionRef<FVector(const FVector&)> Project, const FColors& Colors, double Now, bool bCursorAligned,
    const FVector* MountPoint, const FArchitectSurveyProjection* Tool)
{
    const double Elapsed = Now - Survey.SetAtSeconds;
    if (Elapsed < FlashSeconds)
    {
        const double Flash = 1. - FMath::SmoothStep(FlashPauseSeconds, FlashSeconds, Elapsed);
        const FLinearColor Color = FMath::Lerp(Colors.Laser, Colors.Cursor.CopyWithNewOpacity(1.f), Flash);
        Guide(Canvas, Haze, Survey.Guide, Project, Color,
            FMath::Lerp(.12f, .68f, Flash), FMath::Lerp(1., 2.6, Flash), MountPoint, Tool);
        return;
    }
    const double Phase = (Elapsed - FlashSeconds) * (2. * UE_DOUBLE_PI / PulseSeconds);
    const double Pulse = bCursorAligned ? .5 - .5 * FMath::Cos(Phase) : 0.;
    const FLinearColor Color = FMath::Lerp(Colors.Laser, Colors.Cursor, Pulse);
    Guide(Canvas, Haze, Survey.Guide, Project, Color, FMath::Lerp(.12f, .22f, Pulse), 1., MountPoint, Tool);
}

AActor* ArchitectSurveyDraw::UpdateHaze(UWorld& World, AActor* Actor, FHaze& Guides, FHaze& Plots)
{
    if (Guides.Vertices.IsEmpty() && Plots.Vertices.IsEmpty())
    {
        if (Actor && !Actor->IsHidden())
        {
            Actor->SetActorHiddenInGame(true);
        }
        return Actor;
    }

    auto* Mesh = Actor ? CastChecked<UProceduralMeshComponent>(Actor->GetRootComponent()) : nullptr;
    if (!Mesh)
    {
        static const TCHAR* HazeMaterial = TEXT("/CatalystArchitect/Survey/M_SurveyHaze.M_SurveyHaze");
        auto* Material = LoadObject<UMaterialInterface>(nullptr, HazeMaterial);
        auto* Boundary = LoadObject<UMaterialInterface>(nullptr, TEXT("/CatalystArchitect/Survey/MI_PlotBoundary.MI_PlotBoundary"));
        if (!ensureMsgf(Material && Boundary, TEXT("Catalyst Architect survey material is missing")))
        {
            return nullptr;
        }
        FActorSpawnParameters Params;
        Params.Name = TEXT("ArchitectSurveyHaze");
        Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
        Params.ObjectFlags = RF_Transient;
        Actor = World.SpawnActor<AActor>(Params);
        if (!Actor)
        {
            return nullptr;
        }
        Mesh = NewObject<UProceduralMeshComponent>(Actor, TEXT("SurveyHaze"), RF_Transient);
        Actor->SetRootComponent(Mesh);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(false);
        Mesh->SetReceivesDecals(false);
        Mesh->SetHiddenInSceneCapture(true);
        Mesh->SetMaterial(0, Material);
        Mesh->SetMaterial(1, Boundary);
        Mesh->RegisterComponent();
    }

    const FVector Origin = Guides.Vertices.IsEmpty() ? Plots.Vertices[0] : Guides.Vertices[0];
    Mesh->SetWorldLocation(Origin);
    const auto UpdateSection = [&](int32 Index, FHaze& Haze)
    {
        const auto* Section = Mesh->GetProcMeshSection(Index);
        if (Haze.Vertices.IsEmpty())
        {
            if (Section && !Section->ProcVertexBuffer.IsEmpty()) Mesh->ClearMeshSection(Index);
            return;
        }
        for (FVector& Vertex : Haze.Vertices) Vertex -= Origin;
        if (Section && Section->ProcVertexBuffer.Num() == Haze.Vertices.Num()
            && Algo::Compare(Section->ProcIndexBuffer, Haze.Indices))
        {
            Mesh->UpdateMeshSection_LinearColor(Index, Haze.Vertices, {}, {}, Haze.Colors, {}, false);
        }
        else
        {
            Mesh->CreateMeshSection_LinearColor(Index, Haze.Vertices, Haze.Indices, {}, {}, Haze.Colors, {}, false, false);
        }
    };
    UpdateSection(0, Guides);
    UpdateSection(1, Plots);
    if (Actor->IsHidden())
    {
        Actor->SetActorHiddenInGame(false);
    }
    return Actor;
}

void ArchitectSurveyDraw::Reticle(UCanvas& Canvas, FVector2D Centre, const FArchitectSurveySession& Survey,
    FLinearColor Ink, FLinearColor Accent)
{
    const double Scale = SurveyScale(Canvas);
    const FLinearColor Edge(.14f, .15f, .16f);
    const auto Line = [&](const FVector2D& A, const FVector2D& B, float Weight)
    {
        Canvas.K2_DrawLine(Centre + A * Scale, Centre + B * Scale, (Weight + 1.f) * Scale, Edge);
        Canvas.K2_DrawLine(Centre + A * Scale, Centre + B * Scale, Weight * Scale, Ink);
    };
    const auto Ring = [&](const FVector2D& Offset, double Radius, FLinearColor Color)
    {
        DrawArc(Canvas, Centre + Offset * Scale, Radius * Scale, 0., UE_DOUBLE_PI * 2., Edge, 2.15f * Scale);
        DrawArc(Canvas, Centre + Offset * Scale, Radius * Scale, 0., UE_DOUBLE_PI * 2., Color, 1.1f * Scale);
    };
    Ring(FVector2D::ZeroVector, ReticleRadius, Ink);
    for (const FVector2D Direction : {FVector2D(1., 0.), FVector2D(-1., 0.), FVector2D(0., 1.), FVector2D(0., -1.)})
    {
        const FVector2D AlongEdge(-Direction.Y, Direction.X);
        const FVector2D Rim = Direction * ReticleRadius;
        Line(Direction * 24., Rim, 1.f);
        Line(Rim - AlongEdge * 4.5, Rim + AlongEdge * 4.5, 2.8f);
        Line(Direction * (ReticleRadius - 4.), Rim, 2.8f);
    }
    if (Survey.PlotAction() != EArchitectPlotAction::None)
    {
        Line({-6.,0.}, {6.,0.}, 1.5f);
        if (Survey.PlotAction() == EArchitectPlotAction::Add) Line({0.,-6.}, {0.,6.}, 1.5f);
        return;
    }
    if (Survey.HasDiameterControl())
    {
        constexpr double MeasureRadius = 10.5;
        const double Y = Survey.GetCircleMeasure() == EArchitectSurveyMeasure::Diameter ? -MeasureRadius : 0.;
        Ring(FVector2D(0., Y), MeasureRadius, Accent);
        if (Survey.GetShape() == EArchitectSurveyShape::Sphere)
        {
            DrawEllipseArc(Canvas, Centre + FVector2D(0., Y) * Scale, FVector2D(MeasureRadius, 3.) * Scale,
                0., UE_DOUBLE_PI * 2., Accent, .9f * Scale);
        }
    }
    if (Survey.IsRotating() && Survey.GetPreview())
    {
        const FIntPoint Degrees = Survey.GetPreview()->TiltDegrees;
        for (int32 Axis = 0; Axis < 2; ++Axis)
        {
            const FVector2D Pivot(Axis == 0 ? 20. : -20., 17.);
            const double Angle = FMath::DegreesToRadians(double(Degrees[Axis]));
            const FVector2D Arm = FVector2D(FMath::Cos(Angle), -FMath::Sin(Angle)) * 8.;
            Line(Pivot - FVector2D(9., 0.), Pivot + FVector2D(9., 0.), .7f);
            const FVector2D Start = Centre + (Pivot - Arm) * Scale;
            const FVector2D End = Centre + (Pivot + Arm) * Scale;
            Canvas.K2_DrawLine(Start, End, 2.6f * Scale, Edge);
            Canvas.K2_DrawLine(Start, End, 1.25f * Scale, Accent);
        }
    }
    Ring(FVector2D::ZeroVector, 3.3, Ink);
}

FVector2D ArchitectSurveyDraw::MeasurementLabelOffset(const UCanvas& Canvas)
{
    return FVector2D(16., -12.) * SurveyScale(Canvas)
        / FVector2D(FMath::Max(Canvas.ClipX, 1.f), FMath::Max(Canvas.ClipY, 1.f));
}

FVector2D ArchitectSurveyDraw::RotationLabelOffset(const UCanvas& Canvas)
{
    return FVector2D(0., -101. * SurveyScale(Canvas) / FMath::Max(Canvas.ClipY, 1.f));
}

void ArchitectSurveyDraw::PlaneSymbol(UCanvas& Canvas, FVector2D Centre, double Scale, FLinearColor Color)
{
    const auto Line = [&](FVector2D A, FVector2D B, float Weight)
    {
        Canvas.K2_DrawLine(Centre + A * Scale, Centre + B * Scale, Weight * Scale, Color);
    };
    Line({-7., -8.}, {7., -12.}, 1.f);
    Line({7., -12.}, {7., 8.}, 1.f);
    Line({7., 8.}, {-7., 12.}, 1.f);
    Line({-7., 12.}, {-7., -8.}, 1.f);
    Line({-7., 2.}, {7., -2.}, 1.8f);
}

void ArchitectSurveyDraw::Radial(UCanvas& Canvas, FVector2D Reticle, const FArchitectSurveySession& Survey,
    FLinearColor Laser)
{
    if (!Survey.IsAiming())
    {
        return;
    }
    const double Scale = SurveyScale(Canvas);
    const auto Action = Survey.PlotAction();
    const bool bGuide = Action == EArchitectPlotAction::None;
    const bool bCircle = bGuide && Survey.GetShape() == EArchitectSurveyShape::Circle;
    const bool bSphere = bGuide && Survey.GetShape() == EArchitectSurveyShape::Sphere;
    const FLinearColor Dim(.38f, .46f, .48f);
    const FLinearColor Plane = bGuide && Survey.GetShape() == EArchitectSurveyShape::SinglePlane ? Laser : Dim;
    const FLinearColor Sphere = bSphere ? Laser : Dim;
    DrawArc(Canvas, Reticle, RadialRadius * Scale, UE_DOUBLE_PI * .85, UE_DOUBLE_PI * .39, Plane);
    DrawArc(Canvas, Reticle, RadialRadius * Scale, UE_DOUBLE_PI * -.24, UE_DOUBLE_PI * .39, bCircle ? Laser : Dim);
    DrawArc(Canvas, Reticle, RadialRadius * Scale, UE_DOUBLE_PI * -.74, UE_DOUBLE_PI * .48, Sphere);

    const FVector2D PlaneIcon = Reticle + FVector2D(-60. * Scale, 0.);
    const auto IconLine = [&](FVector2D Centre, FVector2D A, FVector2D B, float Weight, FLinearColor Color)
    {
        Canvas.K2_DrawLine(Centre + A * Scale, Centre + B * Scale, Weight * Scale, Color);
    };
    for (const bool Add : {false, true})
    {
        const auto Ink = Action == (Add ? EArchitectPlotAction::Add : EArchitectPlotAction::Remove) ? Laser : Dim;
        DrawArc(Canvas, Reticle, RadialRadius * Scale, UE_DOUBLE_PI * (Add ? .17 : .51), UE_DOUBLE_PI * .32, Ink);
        const FVector2D C = Reticle + FVector2D(Add ? 31. : -31., 51.) * Scale;
        const FVector2D Hex[] = {{0,-11},{10,-6},{10,5},{0,11},{-10,5},{-10,-6}};
        for (int32 I=0; I<6; ++I) IconLine(C, Hex[I], Hex[(I+1)%6], 1.f, Ink);
        for (int32 I : {1,3,5}) IconLine(C, Hex[I], {0,-1}, 1.f, Ink);
        IconLine(C, {9,-10}, {17,-10}, 2.f, Ink);
        if (Add) IconLine(C, {13,-14}, {13,-6}, 2.f, Ink);
    }
    PlaneSymbol(Canvas, PlaneIcon, Scale, Plane);

    const FVector2D CylinderIcon = Reticle + FVector2D(60. * Scale, 0.);
    const FLinearColor Cylinder = bCircle ? Laser : Dim;
    const FVector2D Radii = FVector2D(9., 3.6) * Scale;
    const FVector2D CapOffset(0., 8.5 * Scale);
    IconLine(CylinderIcon, {-9., -8.5}, {-9., 8.5}, 1.f, Cylinder);
    IconLine(CylinderIcon, {9., -8.5}, {9., 8.5}, 1.f, Cylinder);
    DrawEllipseArc(Canvas, CylinderIcon - CapOffset, Radii, 0., UE_DOUBLE_PI * 2., Cylinder, 1.f * Scale);
    DrawEllipseArc(Canvas, CylinderIcon + CapOffset, Radii, 0., UE_DOUBLE_PI, Cylinder, 1.f * Scale);
    DrawEllipseArc(Canvas, CylinderIcon, Radii, 0., UE_DOUBLE_PI * 2., Cylinder, 1.8f * Scale);

    const FVector2D SphereIcon = Reticle + FVector2D(0., -60. * Scale);
    DrawArc(Canvas, SphereIcon, 10.5 * Scale, 0., UE_DOUBLE_PI * 2., Sphere, 1.f * Scale);
    DrawEllipseArc(Canvas, SphereIcon, FVector2D(10.5, 3.4) * Scale, 0., UE_DOUBLE_PI * 2., Sphere, 1.f * Scale);
    DrawEllipseArc(Canvas, SphereIcon, FVector2D(4., 10.5) * Scale, 0., UE_DOUBLE_PI * 2., Sphere, .8f * Scale);
}

float ArchitectSurveyDraw::PlotFade(const FVector& Eye, const FVector& Point)
{
    constexpr double HalfOpacityCm = 4000.;
    return 1. / (1. + FVector::DistSquared(Eye, Point) / FMath::Square(HalfOpacityCm));
}

void ArchitectSurveyDraw::PlotEdge(FCanvasTriangleItem& Lines, const FVector& A, const FVector& B,
    FLinearColor Start, FLinearColor End)
{
    AddTraceSegment(Lines.TriangleList, A, B, Start, End);
}

void ArchitectSurveyDraw::Plot(FHaze& Haze, const FArchitectCell& Cell,
    TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color, const FVector& Eye,
    TFunctionRef<void(const FVector&, const FVector&)> Outline,
    TFunctionRef<bool(const FArchitectCell&)> Exposed)
{
    const FArchitectCell Anchor = Cell.PlotAnchor();
    // Sample the footprint on its own shell. Its outer descendants share these rays.
    const auto Shell = [&](const FArchitectCell& A, bool Core)
    {
        const auto Corners = A.PlotCorners();
        if (!Corners) return;
        const int32 N = A.RadiusMeters < 32 ? 16 : 4;
        const int32 W = N + 1;
        const int32 First = Haze.Vertices.Num();
        const int32 FirstIndex = Haze.Indices.Num();
        // PlotsAbove visits children in row order. A coarse upper face can
        // be partly covered at a resolution change. Each core patch faces A.
        TArray<bool, TInlineAllocator<16>> Top;
        if (!Core) A.PlotsAbove([&](const FArchitectCell& Above){ Top.Add(Exposed(Above)); });
        const int32 Across = FMath::RoundToInt(FMath::Sqrt(double(Top.Num())));
        const bool Base = Core ? Exposed(A) : Exposed(A.PlotBelow().GetValue());
        const auto Quad = [&](int32 P, int32 Q, int32 R, int32 S)
        {
            AddTriangle(Haze, P,Q,R);
            AddTriangle(Haze, P,R,S);
        };
        const auto Edge = [&](int32 P, int32 Q)
        {
            Outline(Haze.Vertices[P], Haze.Vertices[Q]);
        };
        for (int32 Side=0; Side<(Core ? 1 : 2); ++Side)
        {
            const double Radius = (*Corners)[Side*4].Size();
            for (int32 Y=0; Y<=N; ++Y)
                for (int32 X=0; X<=N; ++X)
                {
                    const FVector Body = A.Point(A.U + X*8./N, A.V + Y*8./N, Radius);
                    const FVector Point = Project(Body);
                    const int32 I = AddHazeVertex(Haze, Point, Color.CopyWithNewOpacity(.15f * PlotFade(Eye, Point)));
                    if (X && Y && (Side == 0 ? Base :
                        Top[((Y-1)*Across/N)*Across + (X-1)*Across/N]))
                        Quad(I-W-1,I-W,I,I-1);
                    if (X && (Y==0 || Y==N)) Edge(I-1,I);
                    if (Y && (X==0 || X==N)) Edge(I-W,I);
                }
        }
        if (!Core)
        {
            const int32 D = W*W;
            for (int32 Start : {First, First+N, First+N*W, First+D-1}) Edge(Start, Start+D);
            const auto Wall = [&](EArchitectPlotEdge Side, int32 Start, int32 Step)
            {
                if (!Exposed(A.PlotNeighbour(Side).GetValue())) return;
                for (int32 K=0; K<N; ++K)
                {
                    const int32 P = Start + K*Step;
                    Quad(P,P+Step,P+D+Step,P+D);
                }
            };
            Wall(EArchitectPlotEdge::NegativeV, First, 1);
            Wall(EArchitectPlotEdge::PositiveV, First+N*W, 1);
            Wall(EArchitectPlotEdge::NegativeU, First, W);
            Wall(EArchitectPlotEdge::PositiveU, First+N, W);
        }
        if (FirstIndex == Haze.Indices.Num())
        {
            Haze.Vertices.SetNum(First, EAllowShrinking::No);
            Haze.Colors.SetNum(First, EAllowShrinking::No);
        }
    };
    if (Anchor.RadiusMeters) Shell(Anchor, false);
    else Anchor.PlotsAbove([&](const FArchitectCell& A){ Shell(A, true); });
}
