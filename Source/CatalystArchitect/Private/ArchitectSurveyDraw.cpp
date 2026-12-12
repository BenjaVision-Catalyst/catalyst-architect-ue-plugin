#include "ArchitectSurveyDraw.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

namespace
{
const FLinearColor Laser(.2f, .85f, 1.f);

const FLinearColor SetBlue(.025f, .16f, .72f);
const FLinearColor SetFlash(.38f, .83f, 1.f);
constexpr double FlashSeconds = .65;

void AddTriangle(ArchitectSurveyDraw::FHaze& Haze, const FVector& A, const FVector& B, const FVector& C,
    FLinearColor ColorA, FLinearColor ColorB, FLinearColor ColorC)
{
    Haze.Vertices.Add(A);
    Haze.Vertices.Add(B);
    Haze.Vertices.Add(C);
    Haze.Colors.Add(ColorA);
    Haze.Colors.Add(ColorB);
    Haze.Colors.Add(ColorC);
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

void Guide(UCanvas& Canvas, ArchitectSurveyDraw::FHaze& Haze, const FArchitectSurveyGuide& Guide,
    TFunctionRef<FVector(const FVector&)> Project, FLinearColor Color, float Opacity, double GlowScale,
    const FVector* MountPoint)
{
    if (!Canvas.Canvas)
    {
        return;
    }
    const double GlowCm = GlowScale * (Guide.Shape == EArchitectSurveyShape::Circle
        ? FMath::Min(18., FVector::Distance(Guide.Anchor, Guide.Edge) * .25) : 18.);
    const FLinearColor NearColor = Color.CopyWithNewOpacity(Opacity);
    const FLinearColor ClearColor = Color.CopyWithNewOpacity(0.f);
    const FVector Mount = MountPoint ? Project(*MountPoint) : FVector::ZeroVector;
    const int32 Segments = Guide.TraceSegments();

    FVector Previous;
    FVector PreviousScreen;
    FVector PreviousEdges[2];
    for (int32 Index = 0; Index <= Segments; ++Index)
    {
        const FVector Point = Guide.TracePoint(double(Index) / Segments);
        const FVector Centre = Project(Point);
        const FVector Screen = Canvas.Project(Centre, true);
        if (Opacity > 0.f)
        {
            const FVector GlowOffset = Guide.GlowDirection(Point) * GlowCm;
            const FVector Edges[] = {Project(Point + GlowOffset), Project(Point - GlowOffset)};
            if (Index > 0)
            {
                for (int32 Side = 0; Side < UE_ARRAY_COUNT(Edges); ++Side)
                {
                    AddTriangle(Haze, Previous, Centre, Edges[Side], NearColor, NearColor, ClearColor);
                    AddTriangle(Haze, Previous, Edges[Side], PreviousEdges[Side], NearColor, ClearColor, ClearColor);
                }
                if (MountPoint)
                {
                    AddTriangle(Haze, Mount, Previous, Centre, Color.CopyWithNewOpacity(.04f), ClearColor, ClearColor);
                }
            }
            PreviousEdges[0] = Edges[0];
            PreviousEdges[1] = Edges[1];
        }
        if (Index > 0 && PreviousScreen.Z > 0. && Screen.Z > 0.)
        {
            Canvas.K2_DrawLine(FVector2D(PreviousScreen), FVector2D(Screen), 1.f, Color);
        }
        Previous = Centre;
        PreviousScreen = Screen;
    }
}
}

void ArchitectSurveyDraw::Cursor(UCanvas& Canvas, FHaze& Haze, const FArchitectSurveyGuide& Survey,
    TFunctionRef<FVector(const FVector&)> Project, bool bCoincident)
{
    Guide(Canvas, Haze, Survey, Project, Laser, bCoincident ? 0.f : .17f, 1., nullptr);
}

void ArchitectSurveyDraw::SetGuide(UCanvas& Canvas, FHaze& Haze, const FArchitectSurveySetGuide& Survey,
    TFunctionRef<FVector(const FVector&)> Project, double Now, const FVector* MountPoint)
{
    const double Elapsed = FMath::Clamp((Now - Survey.SetAtSeconds) / FlashSeconds, 0., 1.);
    const double Flash = 1. - FMath::InterpEaseOut(0., 1., Elapsed, 2.0);
    Guide(Canvas, Haze, Survey.Guide, Project, FMath::Lerp(SetBlue, SetFlash, Flash),
        FMath::Lerp(.12f, .32f, Flash), FMath::Lerp(1., 1.55, Flash), MountPoint);
}

AActor* ArchitectSurveyDraw::UpdateHaze(UWorld& World, AActor* Actor, FHaze& Haze)
{
    if (Haze.Vertices.IsEmpty())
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
        if (!ensureMsgf(Material, TEXT("Catalyst Architect survey haze material is missing")))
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
        Mesh->RegisterComponent();
    }

    const FVector Origin = Haze.Vertices[0];
    for (FVector& Vertex : Haze.Vertices)
    {
        Vertex -= Origin;
    }
    Mesh->SetWorldLocation(Origin);
    const auto* Section = Mesh->GetProcMeshSection(0);
    if (Section && Section->ProcVertexBuffer.Num() == Haze.Vertices.Num())
    {
        Mesh->UpdateMeshSection_LinearColor(0, Haze.Vertices, {}, {}, Haze.Colors, {}, false);
    }
    else
    {
        TArray<int32> Indices;
        Indices.Reserve(Haze.Vertices.Num());
        for (int32 Index = 0; Index < Haze.Vertices.Num(); ++Index)
        {
            Indices.Add(Index);
        }
        Mesh->CreateMeshSection_LinearColor(0, Haze.Vertices, Indices, {}, {}, Haze.Colors, {}, false, false);
    }
    if (Actor->IsHidden())
    {
        Actor->SetActorHiddenInGame(false);
    }
    return Actor;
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
    if (Preview)
    {
        WriteLabel(72., Survey.PreviewOverlapsSetGuide()
            ? NSLOCTEXT("ArchitectSurvey", "Remove", "Square Remove")
            : NSLOCTEXT("ArchitectSurvey", "Add", "Square Add"));
    }
    if (!Survey.GetLockedGuides().IsEmpty())
    {
        WriteLabel(90., FText::Format(NSLOCTEXT("ArchitectSurvey", "LockCount", "{0} locked · R2 Mount"),
            FText::AsNumber(Survey.GetLockedGuides().Num())));
    }
    if (!Survey.GetLockedGuides().IsEmpty() || !Survey.GetProjections().IsEmpty())
    {
        WriteLabel(Survey.GetLockedGuides().IsEmpty() ? 90. : 108.,
            NSLOCTEXT("ArchitectSurvey", "Clear", "Hold Square 2 s to clear"));
    }
}
