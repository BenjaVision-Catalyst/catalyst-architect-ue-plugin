#include "ArchitectBlockWorld.h"

#include "ArchitectBuildRegion.h"
#include "ArchitectRegions.h"
#include "ArchitectDoor.h"

#include "BoxTypes.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMeshEditor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Components/CapsuleComponent.h"
#include "Materials/MaterialInterface.h"
#include "MeshQueries.h"
#include "Operations/MeshBoolean.h"
#include "Operations/InsetMeshRegion.h"
#include "Operations/MeshPlaneCut.h"
#include "Generators/SphereGenerator.h"
#include "Generators/MinimalBoxMeshGenerator.h"
#include "Generators/SweepGenerator.h"
#include "MeshBoundaryLoops.h"
#include "ConstrainedDelaunay2.h"
#include "ProceduralMeshComponent.h"
#include "Selections/MeshConnectedComponents.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

using namespace UE::Geometry;

// A closed boolean cut can contain very thin triangles. The default vector
// threshold rejects valid cross products below 1e-4 cm² and opens the solid.
static FVector BrickNormal(const FVector& A, const FVector& B, const FVector& C)
{
    return FVector::CrossProduct(C - A, B - A).GetSafeNormal(TNumericLimits<double>::Min());
}

struct FArchitectBrickMesh
{
    FVector Center;
    FBox Bounds = FBox(ForceInit);
    TArray<FVector> Vertices, Normals;
    TArray<int32> Indices;
    TArray<FVector2D> UV;
    TArray<FProcMeshTangent> Tangents;
    TArray<FArchitectBrickEdge> Edges;
    TSet<FObjectKey> FittedAgainst;
    bool bFitted = false;
    // Curved faces precede the flat walls in a freshly generated sphere cell.
    int32 SkinTriangles = 0;
    int32 GlassCorners = 0;
    bool bDoor = false;
    FName FrameMaterial;

    void Triangle(FVector A, FVector B, FVector C, const FVector& UAxis, const FVector& VAxis,
        const TOptional<FVector>& TextureOrigin = {}, const FVector* SphereOrigin = nullptr)
    {
        const FVector Out = BrickNormal(A, B, C);
        if (Out.IsNearlyZero())
        {
            return;
        }
        const FVector Origin = TextureOrigin.Get(A);
        for (const FVector& Point : {A, B, C})
        {
            Bounds += Point;
            Indices.Add(Vertices.Num());
            Vertices.Add(Point - Center);
            FVector Normal = Out;
            if (SphereOrigin)
            {
                Normal = (Point - *SphereOrigin).GetSafeNormal();
                if ((Normal | Out) < 0.) Normal = -Normal;
            }
            Normals.Add(Normal);
            UV.Emplace(FVector::DotProduct(Point - Origin, UAxis) / 100.,
                FVector::DotProduct(Point - Origin, VAxis) / 100.);
            Tangents.Emplace(FVector::VectorPlaneProject(UAxis, Normal).GetSafeNormal(), false);
        }
    }

    // Contact and separation use the triangle plane, even when its corners
    // carry different lighting normals.
    FVector FaceNormal(int32 I) const
    {
        const int32 A = Indices[I], B = Indices[I+1], C = Indices[I+2];
        if (Normals[A]==Normals[B] && Normals[A]==Normals[C]) return Normals[A];
        return BrickNormal(Vertices[A],Vertices[B],Vertices[C]);
    }

    void ShadeCorner(int32 I, const FVector& N)
    {
        Normals[I] = N;
        auto& X = Tangents[I].TangentX;
        X = FVector::VectorPlaneProject(X,N).GetSafeNormal();
    }

    void Write(UProceduralMeshComponent& Mesh) const
    {
        if (FrameMaterial.IsNone())
        {
            Mesh.CreateMeshSection(0, Vertices, Indices, Normals, UV, TArray<FColor>(), Tangents, true);
            return;
        }
        // Fitted solids have independent corners. Keep section buffers compact
        // and retain the glass-first triangle order used by physics.
        for (int32 I=0; I<2; ++I)
        {
            const int32 Start = I ? GlassCorners : 0;
            const int32 Count = I ? Vertices.Num()-Start : GlassCorners;
            TArray<int32> Local;
            Local.Reserve(Count);
            for (int32 K=0; K<Count; ++K) Local.Add(K);
            Mesh.CreateMeshSection(I, TArray<FVector>(Vertices.GetData()+Start,Count), Local,
                TArray<FVector>(Normals.GetData()+Start,Count), TArray<FVector2D>(UV.GetData()+Start,Count),
                TArray<FColor>(), TArray<FProcMeshTangent>(Tangents.GetData()+Start,Count), true);
        }
    }
};

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectThinCutTest, "Catalyst.Architect.Blocks.ThinCut",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectThinCutTest::RunTest(const FString&)
{
    FArchitectBrickMesh Mesh;
    Mesh.Center = FVector::ZeroVector;
    const FVector A(42.6, -71.28239035, -55.46995288);
    const FVector B(42.62803365, -71.26977325, -55.46265762);
    const FVector C(42.60051218, -71.28222147, -55.46989355);
    Mesh.Triangle(A, B, C, FVector::ForwardVector, FVector::UpVector);
    if (!TestEqual(TEXT("A narrow sphere-mount cut keeps all edges"), Mesh.Indices.Num(), 3)) return false;
    TestTrue(TEXT("The normal is finite and unit length"), Mesh.Normals[0].IsUnit());
    Mesh.Triangle(A, B, A, FVector::ForwardVector, FVector::UpVector);
    TestEqual(TEXT("Degenerate input is still rejected"), Mesh.Indices.Num(), 3);
    return true;
}
#endif

namespace
{
const FIntVector FaceAxes[] = {{1, 2, 3}, {-1, -2, 3}, {2, -1, 3}, {-2, 1, 3}, {3, 1, 2}, {-3, 1, -2}};
const FName Sandstone(TEXT("SandstoneBlock"));
const FName Granite(TEXT("GraniteBlock"));
constexpr double CourseCm = 100.;

double ReadAxis(const FVector& Point, int32 Axis)
{
    return Point[FMath::Abs(Axis) - 1] * FMath::Sign(Axis);
}

struct FBlockSurface
{
    FSoftObjectPath Material;
    FSoftObjectPath Unit;
    bool bTranslucent;
    bool bPane;
};
TMap<FName,FBlockSurface> Surfaces;
FArchitectProductResolver ResolveProduct = nullptr;

bool ProductFor(FName Definition, FArchitectProduct& Out)
{
    return ResolveProduct && !Surfaces.Contains(Definition) && ResolveProduct(Definition, Out);
}

void ConfigureProduct(AActor& Block, FName Definition, FGuid Id, const FArchitectBlockTarget& Target)
{
    FArchitectProduct Product;
    if (ProductFor(Definition, Product) && Product.Configure)
        Product.Configure(Block, Definition, Id, Target);
}

const TCHAR* MaterialPath(FName Definition)
{
    return Definition == Sandstone
        ? TEXT("/Game/Catalyst/MaterialsTextures/Surfaces/Rock/Sandstone/ErodedSandstoneCliff_vdygdim/Materials/MI_Eroded_Sandstone_Cliff_vdygdim_4K.MI_Eroded_Sandstone_Cliff_vdygdim_4K")
        : TEXT("/Game/Catalyst/MaterialsTextures/Surfaces/Rock/Granite/GraniteRock_visscjf/Materials/MI_Granite_Rock_visscjf_4K.MI_Granite_Rock_visscjf_4K");
}

void BuildSphere(FArchitectBrickMesh& Brick, const FArchitectCell& Cell, const FArchitectSurveyCellGrid& Grid);

void BuildCell(FArchitectBrickMesh& Brick, const FArchitectCell& Cell, const FArchitectSurveyCellGrid* Grid,
    const TSet<FArchitectCell>* Course = nullptr)
{
    if (Grid && Grid->bSphere)
    {
        BuildSphere(Brick, Cell, *Grid);
        return;
    }
    // A course shares the incoming brick's coordinate origin. Orient each
    // boundary triangle from inside the cell that contributes it.
    const FVector Interior = Course ? (Grid ? Grid->Point(Cell.Center()) : Cell.Center()) : Brick.Center;
    const auto Triangle = [&](FVector A, FVector B, FVector C, const FVector& UAxis, const FVector& VAxis)
    {
        if (Grid)
        {
            A = Grid->Point(A);
            B = Grid->Point(B);
            C = Grid->Point(C);
        }
        if (FVector::DotProduct(FVector::CrossProduct(C - A, B - A), (A + B + C) / 3. - Interior) < 0.)
        {
            Swap(B, C);
        }
        Brick.Triangle(A, B, C, Grid ? Grid->BodyFromGrid.TransformVectorNoScale(UAxis) : UAxis,
            Grid ? Grid->BodyFromGrid.TransformVectorNoScale(VAxis) : VAxis);
    };
    if (Cell.RadiusMeters == 0)
    {
        // The core has one address. Use the same six projections to close its entire boundary.
        for (int32 Face = 0; Face < UE_ARRAY_COUNT(FaceAxes); ++Face)
        {
            const FArchitectCell Patch{Face, 1, 0, 0};
            const int32 Resolution = FArchitectCell::Resolution(1);
            for (int32 U = 0; U < Resolution; ++U)
            {
                for (int32 V = 0; V < Resolution; ++V)
                {
                    const FVector A = Patch.Point(U, V, CourseCm);
                    const FVector B = Patch.Point(U + 1, V, CourseCm);
                    const FVector C = Patch.Point(U + 1, V + 1, CourseCm);
                    const FVector D = Patch.Point(U, V + 1, CourseCm);
                    const FVector UAxis = (B - A).GetSafeNormal();
                    const FVector VAxis = (D - A).GetSafeNormal();
                    Triangle(A, B, C, UAxis, VAxis);
                    Triangle(A, C, D, UAxis, VAxis);
                }
            }
        }
    }
    else
    {
        const double Lower = Cell.RadiusMeters * CourseCm;
        const double Upper = Lower + CourseCm;
        const int32 Split = FArchitectCell::Resolution(Cell.RadiusMeters + 1) /
            FArchitectCell::Resolution(Cell.RadiusMeters);
        const FVector2D Corners[] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        const auto Point = [&](const FVector2D& Edge, double Radius)
        {
            return Cell.Point(Cell.U + Edge.X, Cell.V + Edge.Y, Radius);
        };
        const FVector UAxis = (Point(Corners[1], Lower) - Point(Corners[0], Lower)).GetSafeNormal();
        const FVector VAxis = (Point(Corners[3], Lower) - Point(Corners[0], Lower)).GetSafeNormal();
        const auto HasLayer = [&](int32 Step)
        {
            auto Adjacent = Cell;
            Adjacent.RadiusMeters += Step;
            return Course && Course->Contains(Adjacent);
        };
        if (!HasLayer(-1))
        {
            Triangle(Point(Corners[0], Lower), Point(Corners[1], Lower), Point(Corners[2], Lower), UAxis, VAxis);
            Triangle(Point(Corners[0], Lower), Point(Corners[2], Lower), Point(Corners[3], Lower), UAxis, VAxis);
        }
        const int32 TopSteps = HasLayer(1) ? 0 : Split;
        for (int32 U = 0; U < TopSteps; ++U)
        {
            for (int32 V = 0; V < Split; ++V)
            {
                const FVector A = Point(FVector2D(U, V) / Split, Upper);
                const FVector B = Point(FVector2D(U + 1, V) / Split, Upper);
                const FVector C = Point(FVector2D(U + 1, V + 1) / Split, Upper);
                const FVector D = Point(FVector2D(U, V + 1) / Split, Upper);
                Triangle(A, B, C, UAxis, VAxis);
                Triangle(A, C, D, UAxis, VAxis);
            }
        }
        for (int32 Edge = 0; Edge < 4; ++Edge)
        {
            if (Course)
            {
                const FIntPoint Step[] = {{0,-1},{1,0},{0,1},{-1,0}};
                auto Adjacent = Cell;
                Adjacent.U += Step[Edge].X;
                Adjacent.V += Step[Edge].Y;
                if (Course->Contains(Adjacent)) continue;
            }
            const FVector2D A = Corners[Edge];
            const FVector2D B = Corners[(Edge + 1) % 4];
            const FVector Base = Point(A, Lower);
            const FVector Across = (Point(B, Lower) - Base).GetSafeNormal();
            const FVector Up = Base.GetSafeNormal();
            for (int32 Part = 0; Part < Split; ++Part)
            {
                Triangle(Base, Point(FMath::Lerp(A, B, double(Part) / Split), Upper),
                    Point(FMath::Lerp(A, B, double(Part + 1) / Split), Upper), Across, Up);
            }
            Triangle(Base, Point(B, Upper), Point(B, Lower), Across, Up);
        }
    }
}

// At high latitude a cell's axis-aligned bounds can span several neighbours.
// Test actual support intervals before including an intact planet cell in a
// cut. A separating projection proves there is no shared volume, even if the
// other shape is concave. Touching faces are left intact.
bool Separated(const FArchitectBrickMesh& A, const FArchitectBrickMesh& B)
{
    const FVector Delta = B.Center - A.Center;
    const auto Separates = [&](const FVector& Axis)
    {
        double MinA = DBL_MAX, MaxA = -DBL_MAX, MinB = DBL_MAX, MaxB = -DBL_MAX;
        for (const FVector& P : A.Vertices)
        {
            const double D = FVector::DotProduct(Axis,P);
            MinA = FMath::Min(MinA,D);
            MaxA = FMath::Max(MaxA,D);
        }
        for (const FVector& P : B.Vertices)
        {
            const double D = FVector::DotProduct(Axis,P+Delta);
            MinB = FMath::Min(MinB,D);
            MaxB = FMath::Max(MaxB,D);
        }
        return MaxA <= MinB || MaxB <= MinA;
    };
    for (const auto* Mesh : {&B,&A})
        for (int32 I=0; I<Mesh->Indices.Num(); I+=3)
            if (Separates(Mesh->FaceNormal(I))) return true;
    return false;
}

template <typename FirstPoint, typename SecondPoint, typename Triangle>
void JoinStrips(int32 FirstSteps, int32 SecondSteps, FirstPoint First, SecondPoint Second, Triangle AddTriangle)
{
    int32 A = 0;
    int32 B = 0;
    while (A < FirstSteps || B < SecondSteps)
    {
        if (A == FirstSteps || (B < SecondSteps && (B + 1) * FirstSteps <= (A + 1) * SecondSteps))
        {
            AddTriangle(First(A), Second(B), Second(B + 1));
            ++B;
        }
        else
        {
            AddTriangle(First(A), Second(B), First(A + 1));
            ++A;
        }
    }
}

// N subdivisions per cube face. Normalizing the plane at unit distance is
// 1-Lipschitz. The four unit rays lie within sqrt(2)/N of the centre ray,
// so even the triangle interiors fall short of the radius by at most R/N^2.
// Round up to a multiple of the finer layer's address count. Both neighbours
// therefore compute the very same boundary, independently of residency.
constexpr double SphereToleranceCm = .3;

int32 SphereSteps(int32 Boundary, int32 Cells)
{
    const int32 Fine = FArchitectCell::Resolution(Boundary);
    const int32 Needed = FMath::CeilToInt(FMath::Sqrt(Boundary * CourseCm / SphereToleranceCm));
    return FMath::DivideAndRoundUp(Needed, Fine) * (Fine / Cells);
}

FVector CubeRay(int32 Face, double U, double V)
{
    const FIntVector Axes = FaceAxes[Face];
    FVector Cube;
    Cube[FMath::Abs(Axes.X) - 1] = FMath::Sign(Axes.X);
    Cube[FMath::Abs(Axes.Y) - 1] = FMath::Sign(Axes.Y) * U;
    Cube[FMath::Abs(Axes.Z) - 1] = FMath::Sign(Axes.Z) * V;
    return Cube.GetSafeNormal();
}

void BuildSphere(FArchitectBrickMesh& Brick, const FArchitectCell& Cell, const FArchitectSurveyCellGrid& Grid)
{
    const FVector Origin = Grid.Point(FVector::ZeroVector);
    const int32 Layer = Cell.RadiusMeters;
    const int32 Cells = FArchitectCell::Resolution(Layer);
    const int32 Lower = Layer ? SphereSteps(Layer, Cells) : 0;
    const int32 Upper = SphereSteps(Layer + 1, Cells);
    // Form the signed integer numerator first, including on reversed cube seams.
    const auto Point = [&](int32 Face, int32 Boundary, int32 Steps, int32 U, int32 V)
    {
        const int32 N = Steps * Cells;
        const double X = double(2 * (Cell.U * Steps + U) - N) / N;
        const double Y = double(2 * (Cell.V * Steps + V) - N) / N;
        return Grid.Point(CubeRay(Face, X, Y) * (Boundary * CourseCm));
    };
    const auto Skin = [&](int32 Face, int32 Boundary, int32 Steps, bool bOuter)
    {
        const auto At = [&](int32 U, int32 V) { return Point(Face, Boundary, Steps, U, V); };
        const FVector Base = At(0, 0);
        const FVector Across = (At(Steps, 0) - Base).GetSafeNormal();
        const FVector Along = (At(0, Steps) - Base).GetSafeNormal();
        for (int32 U = 0; U < Steps; ++U)
        {
            for (int32 V = 0; V < Steps; ++V)
            {
                const FVector A = At(U, V), B = At(U + 1, V);
                const FVector C = At(U + 1, V + 1), D = At(U, V + 1);
                // FaceAxes is right-handed. Unreal uses the reverse winding.
                Brick.Triangle(A, bOuter ? C : B, bOuter ? B : C, Across, Along, Base, &Origin);
                Brick.Triangle(A, bOuter ? D : C, bOuter ? C : D, Across, Along, Base, &Origin);
            }
        }
    };
    if (Layer == 0)
    {
        for (int32 Face = 0; Face < UE_ARRAY_COUNT(FaceAxes); ++Face) Skin(Face, 1, Upper, true);
        Brick.SkinTriangles = Brick.Indices.Num() / 3;
        return;
    }
    Skin(Cell.Face, Layer, Lower, false);
    Skin(Cell.Face, Layer + 1, Upper, true);
    Brick.SkinTriangles = Brick.Indices.Num() / 3;

    // Use a canonical strip direction so opposing walls share every diagonal.
    for (int32 Edge = 0; Edge < 4; ++Edge)
    {
        const auto At = [&](int32 Boundary, int32 Steps, int32 I)
        {
            const int32 Fixed = (Edge & 1) ? Steps : 0;
            return Point(Cell.Face, Boundary, Steps, Edge < 2 ? I : Fixed, Edge < 2 ? Fixed : I);
        };
        const FVector Base = At(Layer, Lower, 0);
        const FVector End = At(Layer, Lower, Lower);
        const FVector Across = (End - Base).GetSafeNormal();
        const FVector Up = (Base - Origin).GetSafeNormal();
        const bool bReverse = (End.X != Base.X) ? End.X < Base.X
            : (End.Y != Base.Y ? End.Y < Base.Y : End.Z < Base.Z);
        JoinStrips(Lower, Upper,
            [&](int32 I) { return At(Layer, Lower, bReverse ? Lower - I : I); },
            [&](int32 I) { return At(Layer + 1, Upper, bReverse ? Upper - I : I); },
            [&](FVector A, FVector B, FVector C)
            {
                if ((FVector::CrossProduct(C - A, B - A) | (A - Brick.Center)) < 0.) Swap(B, C);
                Brick.Triangle(A, B, C, Across, Up, Base);
            });
    }
}

// Continuous across sector and course boundaries. The grid axis can be
// tilted or offset from the planet centre.
FVector CylinderNormal(const FArchitectCircleGrid& G, const FVector& P)
{
    const double Height = (P-G.Origin).Dot(G.Axis);
    const FVector Radial = (P-G.Point(0.,0.,Height)).GetSafeNormal();
    if (!G.bPlanetFollowing) return Radial;
    // A spreading course follows a ray from the planet centre. Its
    // normal is perpendicular both to that ray and to the ring tangent.
    return (Radial-G.Axis*(Radial.Dot(P)/G.Axis.Dot(P))).GetSafeNormal();
}

void BuildWedge(FArchitectBrickMesh& Brick, const FArchitectCircleTarget& Target)
{
    const auto& Grid = Target.Grid;
    const auto& Slot = Target.Slot;
    const int32 Count = Grid.Sectors(Slot.Ring, Slot.Layer);
    const double Inner = Grid.Radius(Slot.Ring);
    const double Outer = Grid.Radius(Slot.Ring + 1);
    const bool bCap = Slot.Ring == 0;
    constexpr double Course = FArchitectCircleGrid::CourseCm;
    const double Lower = Slot.Layer * Course;
    const double Upper = (Slot.Layer + 1.) * Course;
    const FVector Across = FVector::CrossProduct(Grid.Axis, Grid.FirstRay);
    const auto Triangle = [&](FVector A, FVector B, FVector C, const FVector& Normal, const FVector& U, const FVector& V)
    {
        if (FVector::DotProduct(FVector::CrossProduct(C - A, B - A), Normal) < 0.)
        {
            Swap(B, C);
        }
        Brick.Triangle(A, B, C, U, V, Brick.Center);
    };

    for (int32 Face : {0, 1})
    {
        const int32 LayerBoundary = Slot.Layer + Face;
        const double Height = LayerBoundary * Course;
        const int32 FaceCount = Grid.FaceSectors(Slot.Ring, LayerBoundary);
        const int32 Children = FaceCount / Count;
        const int32 InnerSteps = bCap ? 0 : Grid.BoundarySteps(Slot.Ring, LayerBoundary) / FaceCount;
        const int32 OuterSteps = Grid.BoundarySteps(Slot.Ring + 1, LayerBoundary) / FaceCount;
        const FVector Normal = Face == 0 ? -Grid.Axis : Grid.Axis;
        // Tessellate the coarse cap as the same faces its finer neighbours use.
        for (int32 Child = Slot.Sector * Children; Child < (Slot.Sector + 1) * Children; ++Child)
        {
            JoinStrips(InnerSteps, OuterSteps, [&](int32 Step)
            {
                const double Turn = bCap ? 0. : (Child * InnerSteps + Step) / double(FaceCount * InnerSteps);
                return Grid.Point(Inner, Turn, Height);
            }, [&](int32 Step)
            {
                return Grid.Point(Outer, (Child * OuterSteps + Step) / double(FaceCount * OuterSteps), Height);
            }, [&](const FVector& A, const FVector& B, const FVector& C)
            {
                Triangle(A, B, C, Normal, Grid.FirstRay, Across);
            });
        }
    }

    const auto WallQuad = [&](const FVector& A, const FVector& B, const FVector& TopA, const FVector& TopB)
    {
        const FVector Tangent = (B - A).GetSafeNormal();
        Brick.Triangle(A, TopA, TopB, Tangent, Grid.Axis, Brick.Center);
        Brick.Triangle(A, TopB, B, Tangent, Grid.Axis, Brick.Center);
    };
    const auto CurvedFace = [&](int32 RingBoundary, double Radius, double Sign)
    {
        const int32 LowerSteps = Grid.BoundarySteps(RingBoundary, Slot.Layer) / Count;
        const int32 UpperSteps = Grid.BoundarySteps(RingBoundary, Slot.Layer + 1) / Count;
        const auto AtLower = [&](int32 Step)
        {
            return Grid.Point(Radius, (Slot.Sector * LowerSteps + Step) / double(Count * LowerSteps), Lower);
        };
        const auto AtUpper = [&](int32 Step)
        {
            return Grid.Point(Radius, (Slot.Sector * UpperSteps + Step) / double(Count * UpperSteps), Upper);
        };
        if (LowerSteps == UpperSteps)
        {
            // Keep the established quad diagonals on regular course walls.
            for (int32 Step = 0; Step < LowerSteps; ++Step)
            {
                const int32 A = Step + (Sign < 0. ? 1 : 0);
                const int32 B = Step + (Sign > 0. ? 1 : 0);
                WallQuad(AtLower(A), AtLower(B), AtUpper(A), AtUpper(B));
            }
            return;
        }
        JoinStrips(LowerSteps, UpperSteps, AtLower, AtUpper, [&](const FVector& A, const FVector& B, const FVector& C)
        {
            // The orientation also works for a circle whose centre is offset
            // from the planet axis, such as a circle set in Diameter mode.
            const FVector Centre = Grid.Point(0., 0., FVector::DotProduct(A - Grid.Origin, Grid.Axis));
            const FVector Out = (A - Centre).GetSafeNormal();
            Triangle(A, B, C, Out * Sign, FVector::CrossProduct(Grid.Axis, Out).GetSafeNormal(), Grid.Axis);
        });
    };
    // Smooth just the curved strips, including the unequal-step joins.
    // The flat caps and radial ends have their own independent corners.
    const auto Wall = [&](int32 Boundary, double Radius, double Sign)
    {
        const int32 First = Brick.Vertices.Num();
        CurvedFace(Boundary,Radius,Sign);
        for (int32 I=First; I<Brick.Vertices.Num(); ++I)
            Brick.ShadeCorner(I,CylinderNormal(Grid,Brick.Center+Brick.Vertices[I])*Sign);
    };
    Wall(Slot.Ring + 1, Outer, 1.);
    if (!bCap)
    {
        Wall(Slot.Ring, Inner, -1.);
        for (int32 Side : {0, 1})
        {
            const double Turn = (Slot.Sector + Side) / double(Count);
            const FVector A = Grid.Point(Inner, Turn, Lower);
            const FVector B = Grid.Point(Outer, Turn, Lower);
            const FVector TopA = Grid.Point(Inner, Turn, Upper);
            const FVector TopB = Grid.Point(Outer, Turn, Upper);
            if (Side == 0)
            {
                WallQuad(A, B, TopA, TopB);
            }
            else
            {
                WallQuad(B, A, TopB, TopA);
            }
        }
    }
}

template <typename PointAt>
FDynamicMesh3 WeldTriangles(int32 IndexCount, PointAt Point)
{
    FDynamicMesh3 Solid;
    TMap<FVector, int32> Vertices;
    for (int32 Index = 0; Index < IndexCount; Index += 3)
    {
        FIndex3i Triangle;
        for (int32 Corner = 0; Corner < 3; ++Corner)
        {
            const FVector Vertex = Point(Index + Corner);
            int32* Id = Vertices.Find(Vertex);
            Triangle[Corner] = Id ? *Id : Vertices.Add(Vertex, Solid.AppendVertex(Vertex));
        }
        Solid.AppendTriangle(Triangle);
    }
    return Solid;
}

void CaptureEdges(FArchitectBrickMesh& Brick, const FDynamicMesh3& Solid)
{
    for (int32 Edge : Solid.EdgeIndicesItr())
    {
        const FIndex2i Triangles = Solid.GetEdgeT(Edge);
        if (Triangles.B < 0 || FVector::DotProduct(Solid.GetTriNormal(Triangles.A),
                Solid.GetTriNormal(Triangles.B)) < .9999)
        {
            const FIndex2i Vertices = Solid.GetEdgeV(Edge);
            Brick.Edges.Emplace(Solid.GetVertex(Vertices.A) + Brick.Center, Solid.GetVertex(Vertices.B) + Brick.Center);
        }
    }
}

constexpr int32 SphereSkinGroup = 1;
constexpr int32 OuterRingGroup = 2;
constexpr int32 InnerRingGroup = 3;

// Welding drops per-corner attributes. Carry the original curved faces
// through splits so a trim cannot flatten them or smooth a new cut face.
static void MarkRingFaces(FDynamicMesh3& Solid, const FArchitectBrickMesh& Brick, const FArchitectCircleGrid& G)
{
    Solid.EnableTriangleGroups();
    for (int32 Id : Solid.TriangleIndicesItr())
    {
        const int32 A = Brick.Indices[3*Id], B = Brick.Indices[3*Id+1], C = Brick.Indices[3*Id+2];
        if (Brick.Normals[A]==Brick.Normals[B] && Brick.Normals[A]==Brick.Normals[C]) continue;
        const auto Alignment = [&](int32 I)
        {
            return Brick.Normals[I].Dot(CylinderNormal(G,Brick.Center+Brick.Vertices[I]));
        };
        const double First = Alignment(A);
        const double Sign = FMath::Sign(First);
        if (FMath::Abs(First)>.999999 && Sign*Alignment(B)>.999999 && Sign*Alignment(C)>.999999)
            Solid.SetTriangleGroup(Id, Sign>0. ? OuterRingGroup : InnerRingGroup);
    }
}

void WriteCut(FArchitectBrickMesh& Brick, const FDynamicMesh3& Solid, const FVector* SphereOrigin,
    const FArchitectCutVolume* Volume = nullptr, TConstArrayView<int8> Sources = {},
    const FArchitectCircleGrid* Circle = nullptr)
{
    const FVector Center = Brick.Center;
    Brick = FArchitectBrickMesh();
    Brick.Center = Center;
    for (int32 Id : Solid.TriangleIndicesItr())
    {
        const FIndex3i Triangle = Solid.GetTriangle(Id);
        const FVector A = Solid.GetVertex(Triangle.A) + Center;
        const FVector B = Solid.GetVertex(Triangle.B) + Center;
        const FVector C = Solid.GetVertex(Triangle.C) + Center;
        const FVector Up = -BrickNormal(A, B, C);
        const FVector Basis = FMath::Abs(Up.Z) > .7 ? FVector::ForwardVector : FVector::UpVector;
        const FVector U = FVector::CrossProduct(Basis, Up).GetSafeNormal();
        const FArchitectCut* Round = nullptr;
        if (Volume && Sources.IsValidIndex(Id) && Sources[Id]==1)
        {
            double Best = SphereToleranceCm*2. + .001;
            for (const auto& Side : Volume->Sides)
            {
                const double Error = FMath::Max3(FMath::Abs(Side.Distance(A-Center)),
                    FMath::Abs(Side.Distance(B-Center)),FMath::Abs(Side.Distance(C-Center)));
                if (Error < Best)
                {
                    Best = Error;
                    Round = Side.Radius ? &Side : nullptr;
                }
            }
        }
        if (Round)
        {
            // Keep one texture frame across the entire new face. The
            // per-triangle basis used by flat caps stripes curved cuts.
            const int32 Start = Brick.Vertices.Num();
            Brick.Triangle(A,B,C,U,FVector::CrossProduct(Up,U),Center);
            const FVector Pole = Round->Closest(FVector::ZeroVector)-Round->Origin;
            const FVector Ref = Round->Radial(Pole).GetSafeNormal();
            FVector Along = Round->Axis, Across;
            if (Along.IsZero()) Ref.FindBestAxisVectors(Along,Across);
            Across = Along.Cross(Ref).GetSafeNormal();
            double First = 0.;
            for (int32 K=Start; K<Brick.Vertices.Num(); ++K)
            {
                const FVector Delta = Brick.Vertices[K]-Round->Origin;
                const FVector Radial = Round->Radial(Delta).GetSafeNormal();
                double Theta = FMath::Atan2(Radial.Dot(Across),Radial.Dot(Ref));
                if (K==Start) First=Theta;
                else Theta=First+FMath::UnwindRadians(Theta-First);
                const double R=FMath::Abs(Round->Radius);
                const double V = Round->Axis.IsZero() ? R*FMath::Asin(Radial.Dot(Along)) : Delta.Dot(Along);
                Brick.UV[K] = FVector2D(Theta*R,V)*.01;
                Brick.Normals[K] = Radial*FMath::Sign(Round->Radius);
                const FVector Tangent = Along.Cross(Radial).GetSafeNormal();
                Brick.Tangents[K] = FProcMeshTangent(Tangent.IsZero() ? Across : Tangent, Round->Radius<0.);
            }
            continue;
        }
        const bool bSkin = SphereOrigin && Solid.GetTriangleGroup(Id) == SphereSkinGroup;
        const int32 Start = Brick.Vertices.Num();
        Brick.Triangle(A, B, C, U, FVector::CrossProduct(Up, U), Center, bSkin ? SphereOrigin : nullptr);
        if (Circle && Solid.HasTriangleGroups() && (!Sources.IsValidIndex(Id) || Sources[Id]==0))
        {
            const int32 Group = Solid.GetTriangleGroup(Id);
            if (Group==OuterRingGroup || Group==InnerRingGroup)
                for (int32 I=Start; I<Brick.Vertices.Num(); ++I)
                    Brick.ShadeCorner(I,CylinderNormal(*Circle,Center+Brick.Vertices[I])*(Group==OuterRingGroup ? 1. : -1.));
        }
    }
}

template <typename Visit>
void VisitBuckets(const FBox& Bounds, Visit VisitBucket)
{
    constexpr double BucketCm = 400.;
    const auto Key = [](const FVector& P)
    {
        return FIntVector(FMath::FloorToInt(P.X / BucketCm), FMath::FloorToInt(P.Y / BucketCm),
            FMath::FloorToInt(P.Z / BucketCm));
    };
    const FIntVector Min = Key(Bounds.Min);
    const FIntVector Max = Key(Bounds.Max);
    for (int32 X = Min.X; X <= Max.X; ++X)
    {
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
        {
            for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
            {
                VisitBucket(FIntVector(X, Y, Z));
            }
        }
    }
}
}

FVector FArchitectParentFaces::Project(const FVector& Point, const FVector& Axis, bool bFar) const
{
    const FPlane& Face = bFar ? Far : Near;
    return Point - Axis * (Face.PlaneDot(Point) / Face.GetNormal().Dot(Axis));
}

TOptional<int32> FArchitectBlockTarget::ParentCourse(const FArchitectBlockTarget& Parent) const
{
    if (Parent.GridId().IsValid()) return {};
    if (!(Circle && Circle->Grid.bPlanetFollowing) && !(CellGrid && CellGrid->bSphere)) return {};
    const FVector Pole = Circle ? Circle->Grid.Origin : CellGrid->BodyFromGrid.GetTranslation();
    const FVector Axis = Circle ? Circle->Grid.Axis : CellGrid->BodyFromGrid.GetUnitAxis(EAxis::Z);
    if (!Axis.Equals(Pole.GetSafeNormal(),1.e-7)) return {};
    const double Origin = Pole.Length()/FArchitectCircleGrid::CourseCm;
    const int32 Layer = FMath::RoundToInt(Origin);
    if (!FMath::IsNearlyEqual(Origin,double(Layer),1.e-5)) return {};
    return Parent.Cell.RadiusMeters-Layer;
}

bool FArchitectBlockTarget::AlignToParent(const FArchitectBlockTarget& Parent,
    const FArchitectCut& LocalCut, FGuid Contact)
{
    if (!Circle || !LocalCut.IsValid() || LocalCut.Radius >= 0. || Parent.GridId() == GridId()
        || !LocalCut.Axis.Equals(Circle->Grid.Axis, 1.e-7)
        || !FMath::IsNearlyEqual(-LocalCut.Radius, Circle->Grid.GuideRadius, .001)) return false;
    const FVector Axis = Circle->Grid.Axis;
    auto Faces = MakeShared<FArchitectParentFaces>();
    Faces->Contact = Contact;
    Faces->Rim = LocalCut;
    Faces->Rim.Origin += Parent.Center();
    if (Faces->Rim.Radial(Circle->Grid.Origin - Faces->Rim.Origin).Length() > .01) return false;

    // A side of a cube-map column is a plane through the grid origin. Its
    // opposite face has its own normal. Inherit both, including their taper.
    double Best = 0.;
    const auto Consider = [&](FPlane A, FPlane B)
    {
        const double Match = FMath::Min(FMath::Abs(A.GetNormal().Dot(Axis)), FMath::Abs(B.GetNormal().Dot(Axis)));
        if (Match <= Best) return;
        Best = Match;
        Faces->Near = A;
        Faces->Far = B;
    };
    if (Parent.Circle)
    {
        const auto& G = Parent.Circle->Grid;
        const double Z = Parent.Circle->Slot.Layer * G.CourseCm;
        Consider(FPlane(G.Point(0.,0.,Z),G.Axis), FPlane(G.Point(0.,0.,Z+G.CourseCm),G.Axis));
    }
    else if (Parent.Cell.RadiusMeters > 0)
    {
        const auto& C = Parent.Cell;
        const FTransform Frame = Parent.CellGrid ? Parent.CellGrid->BodyFromGrid : FTransform::Identity;
        const auto Face = [&](int32 U, int32 V, int32 DU, int32 DV)
        {
            const FVector A = C.Point(U,V,1.);
            const FVector B = C.Point(U+DU,V+DV,1.);
            return FPlane(Frame.GetTranslation(), Frame.TransformVectorNoScale(A.Cross(B).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER)));
        };
        Consider(Face(C.U,C.V,0,1), Face(C.U+1,C.V,0,1));
        Consider(Face(C.U,C.V,1,0), Face(C.U,C.V+1,1,0));
    }
    // A radial floor or a glancing cut has no compatible planar pair.
    if (Best < UE_DOUBLE_SQRT_2 * .5) return false;
    const FVector P = Parent.Center();
    const FVector Delta = Faces->Project(P,Axis,true) - Faces->Project(P,Axis,false);
    if (Delta.Dot(Axis) < 0.) Swap(Faces->Near,Faces->Far);
    ParentFaces = MoveTemp(Faces);
    return true;
}

int32 FArchitectCell::Resolution(int32 Radius)
{
    return static_cast<int32>(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(Radius * 3 / 2 + 1)));
}

FArchitectCell FArchitectCell::At(const FVector& BodyPoint)
{
    const double RadiusCm = BodyPoint.Length();
    if (RadiusCm < CourseCm)
    {
        return {};
    }
    const FVector Abs = BodyPoint.GetAbs();
    const int32 Axis = Abs.X >= Abs.Y && Abs.X >= Abs.Z ? 0 : (Abs.Y >= Abs.Z ? 1 : 2);
    const int32 FaceIndex = Axis * 2 + (BodyPoint[Axis] < 0. ? 1 : 0);
    const int32 Radius = FMath::FloorToInt(RadiusCm / CourseCm);
    const int32 Count = Resolution(Radius);
    const auto Index = [&](int32 FaceAxis)
    {
        const double Coordinate = ReadAxis(BodyPoint, FaceAxis) / Abs[Axis];
        return FMath::Clamp(FMath::FloorToInt((Coordinate + 1.) * Count * .5), 0, Count - 1);
    };
    return {FaceIndex, Radius, Index(FaceAxes[FaceIndex].Y), Index(FaceAxes[FaceIndex].Z)};
}

TArray<FVector2D> FArchitectRegions::FSection::GridCoordinates(TConstArrayView<FVector> Positions) const
{
    TArray<FVector2D> Result;
    Result.Reserve(Corners.Num());
    // Invert Point on one cube face per primitive. The two varying coordinates
    // of a wall are a column and altitude. Caps use both angular coordinates.
    for (int32 I = 0; I < Corners.Num();)
    {
        const int32 Count = I < QuadVertices ? 4 : 3;
        const FVector& A = Positions[Corners[I]];
        const FVector& B = Positions[Corners[I+1]];
        const FVector& C = Positions[Corners[I+2]];
        const FVector Mid = (A+B+C)/3.;
        const auto Cell = FArchitectCell::At(Mid);
        const FIntVector Axes = FaceAxes[Cell.Face];
        const double Half = .5 * FArchitectCell::Resolution(Cell.RadiusMeters);
        const FVector N = ((B-A) ^ (C-A)).GetSafeNormal(TNumericLimits<double>::Min());
        const bool bCap = FMath::Abs(N | Mid.GetSafeNormal()) > UE_INV_SQRT_2;
        const bool bAlongU = FMath::Abs(ReadAxis(N,Axes.Z)) > FMath::Abs(ReadAxis(N,Axes.Y));
        for (int32 K = 0; K < Count; ++K)
        {
            const FVector& P = Positions[Corners[I++]];
            const double D = ReadAxis(P, Axes.X);
            if (D <= UE_SMALL_NUMBER)
            {
                Result.Add(FVector2D::ZeroVector);
                continue;
            }
            // Drop integer offsets before upload to retain sub-cell precision
            // on large planets. Integral repeats have identical phase either way.
            const double U = (1.+ReadAxis(P,Axes.Y)/D)*Half - Cell.U;
            const double V = (1.+ReadAxis(P,Axes.Z)/D)*Half - Cell.V;
            if (bCap) Result.Emplace(U,V);
            else Result.Emplace(bAlongU ? U : V, P.Length()/CourseCm - Cell.RadiusMeters);
        }
    }
    return Result;
}

FVector FArchitectCell::Point(double UEdge, double VEdge, double RadiusCm) const
{
    const double Count = Resolution(RadiusMeters);
    return CubeRay(Face, 2. * UEdge / Count - 1., 2. * VEdge / Count - 1.) * RadiusCm;
}

FVector FArchitectCell::Center() const
{
    return RadiusMeters ? Point(U + .5, V + .5, (RadiusMeters + .5) * CourseCm) : FVector::ZeroVector;
}

namespace
{
// Cube coordinates in half-column units, with odd coordinates at cell centres.
FIntVector CubeCentre(const FArchitectCell& Cell, int32 Count)
{
    const auto Axes = FaceAxes[Cell.Face];
    FIntVector Centre;
    Centre[FMath::Abs(Axes.X) - 1] = FMath::Sign(Axes.X) * Count;
    Centre[FMath::Abs(Axes.Y) - 1] = FMath::Sign(Axes.Y) * (2 * Cell.U + 1 - Count);
    Centre[FMath::Abs(Axes.Z) - 1] = FMath::Sign(Axes.Z) * (2 * Cell.V + 1 - Count);
    return Centre;
}

constexpr int32 PlotWidth = 8;
// UE's core occupies radius [0,1). GT course zero starts at radius 1.
constexpr int32 FirstPlotRadius = 1 + 4;
}

FArchitectCell FArchitectCell::PlotAnchor() const
{
    if (RadiusMeters < FirstPlotRadius) return {};
    const int32 Inner = RadiusMeters - (RadiusMeters - FirstPlotRadius) % PlotWidth;
    const int32 Span = PlotWidth * (Resolution(RadiusMeters) / Resolution(Inner));
    return {Face, Inner, U / Span * PlotWidth, V / Span * PlotWidth};
}

TOptional<TStaticArray<FVector, 8>> FArchitectCell::PlotCorners() const
{
    const FArchitectCell A = PlotAnchor();
    if (!A.RadiusMeters) return {};
    // The inner footprint bounds the same rays on the outer shell, even
    // when its cells have subdivided. Point uses A's inner resolution.
    TStaticArray<FVector, 8> Corners;
    for (int32 Layer = 0; Layer < 2; ++Layer)
    {
        const double RadiusCm = (A.RadiusMeters + Layer * PlotWidth) * CourseCm;
        Corners[4 * Layer] = A.Point(A.U, A.V, RadiusCm);
        Corners[4 * Layer + 1] = A.Point(A.U + PlotWidth, A.V, RadiusCm);
        Corners[4 * Layer + 2] = A.Point(A.U + PlotWidth, A.V + PlotWidth, RadiusCm);
        Corners[4 * Layer + 3] = A.Point(A.U, A.V + PlotWidth, RadiusCm);
    }
    return Corners;
}

TOptional<FArchitectCell> FArchitectCell::PlotBelow() const
{
    const FArchitectCell A = PlotAnchor();
    if (!A.RadiusMeters) return {};
    const int32 Below = A.RadiusMeters - 1;
    const int32 Ratio = Resolution(A.RadiusMeters) / Resolution(Below);
    return FArchitectCell{A.Face, Below, A.U / Ratio, A.V / Ratio}.PlotAnchor();
}

void FArchitectCell::PlotsAbove(TFunctionRef<void(const FArchitectCell&)> Visit) const
{
    const FArchitectCell A = PlotAnchor();
    if (!A.RadiusMeters)
    {
        for (int32 Side = 0; Side < UE_ARRAY_COUNT(FaceAxes); ++Side)
            Visit({Side, FirstPlotRadius, 0, 0});
        return;
    }
    const int32 Outer = A.RadiusMeters + PlotWidth;
    const int32 Ratio = Resolution(Outer) / Resolution(A.RadiusMeters);
    for (int32 Row = 0; Row < Ratio; ++Row)
        for (int32 Column = 0; Column < Ratio; ++Column)
            Visit({A.Face, Outer, A.U * Ratio + Column * PlotWidth, A.V * Ratio + Row * PlotWidth});
}

TOptional<FArchitectCell> FArchitectCell::PlotNeighbour(EArchitectPlotEdge Edge) const
{
    FArchitectCell A = PlotAnchor();
    if (!A.RadiusMeters) return {};
    const auto Axes = FaceAxes[A.Face];
    int32 Across;
    switch (Edge)
    {
        case EArchitectPlotEdge::PositiveU: A.U += PlotWidth; Across = Axes.Y; break;
        case EArchitectPlotEdge::NegativeU: A.U -= PlotWidth; Across = -Axes.Y; break;
        case EArchitectPlotEdge::PositiveV: A.V += PlotWidth; Across = Axes.Z; break;
        case EArchitectPlotEdge::NegativeV: A.V -= PlotWidth; Across = -Axes.Z; break;
        default: return {};
    }
    const int32 N = Resolution(A.RadiusMeters);
    if (FMath::Min(A.U, A.V) >= 0 && FMath::Max(A.U, A.V) < N) return A;

    // Fold the first cell beyond the seam onto the next face. Its position
    // along the shared axis stays fixed, even where the edge order reverses.
    FIntVector Point = CubeCentre(A, N);
    Point[FMath::Abs(Axes.X) - 1] = FMath::Sign(Axes.X) * (N - 1);
    A.Face = 2 * (FMath::Abs(Across) - 1) + (Across < 0);
    const auto Index = [&](int32 Axis)
    {
        return (FMath::Sign(Axis) * Point[FMath::Abs(Axis) - 1] + N) / (2 * PlotWidth) * PlotWidth;
    };
    A.U = Index(FaceAxes[A.Face].Y);
    A.V = Index(FaceAxes[A.Face].Z);
    return A;
}

int32 FArchitectCell::ColumnStepsTo(const FArchitectCell& Other) const
{
    check(RadiusMeters > 0 && RadiusMeters == Other.RadiusMeters);
    if (Face == Other.Face)
    {
        return FMath::Max(FMath::Abs(U - Other.U), FMath::Abs(V - Other.V));
    }

    const int32 Count = Resolution(RadiusMeters);
    const FIntVector A = CubeCentre(*this, Count);
    const FIntVector B = CubeCentre(Other, Count);
    const int32 AxisA = Face / 2;
    const int32 AxisB = Other.Face / 2;
    if (AxisA != AxisB)
    {
        // Unfold the two faces about their shared edge before counting steps.
        const int32 EdgeAxis = 3 - AxisA - AxisB;
        const int32 AcrossEdge = 2 * Count - FMath::Sign(B[AxisB]) * A[AxisB] - FMath::Sign(A[AxisA]) * B[AxisA];
        const int32 AlongEdge = FMath::Abs(A[EdgeAxis] - B[EdgeAxis]);
        return FMath::Max(AcrossEdge, AlongEdge) / 2;
    }

    // Opposite faces span a full intermediate face. Choose the shortest strip.
    const int32 SideA = (AxisA + 1) % 3;
    const int32 SideB = (AxisA + 2) % 3;
    return 2 * Count - FMath::Max(FMath::Abs(A[SideA] + B[SideA]), FMath::Abs(A[SideB] + B[SideB])) / 2;
}

TOptional<FArchitectCell> FArchitectSurveyCellGrid::AcrossFace(const FArchitectCell& From,
    const FVector& Hit, const FVector& Normal) const
{
    constexpr double ProbeCm = 2.;
    if (!bSphere)
    {
        const FArchitectCell Next = At(Hit + Normal * ProbeCm);
        return Next == From ? TOptional<FArchitectCell>() : Next;
    }
    const FVector LocalHit = SourcePoint(Hit);
    const FVector LocalNormal = BodyFromGrid.InverseTransformVectorNoScale(Normal);
    const double RadialAlignment = FVector::DotProduct(LocalHit.GetSafeNormal(), LocalNormal);
    // Mesh faces are chordal. Use the struck shell and the face direction so
    // a hit just inside the analytic sphere still crosses its outer face.
    const bool bRadial = FMath::Abs(RadialAlignment) >= .7;
    const int32 Shell = From.RadiusMeters + (bRadial ? (RadialAlignment > 0. ? 1 : -1) : 0);
    if (Shell < 0)
    {
        return {};
    }
    const FVector Direction = (bRadial ? LocalHit : LocalHit + LocalNormal * ProbeCm).GetSafeNormal();
    const FArchitectCell Next = FArchitectCell::At(Direction * ((Shell + .5) * CourseCm));
    return Next == From ? TOptional<FArchitectCell>() : Next;
}

void UArchitectBlockWorld::SetProductResolver(FArchitectProductResolver Resolver)
{
    check(IsInGameThread());
    ResolveProduct = Resolver;
}

bool UArchitectBlockWorld::IsBlockDefinition(FName Definition)
{
    FArchitectProduct Product;
    return Surfaces.Contains(Definition) || Definition == Sandstone || Definition == Granite || ProductFor(Definition, Product);
}

void UArchitectBlockWorld::RegisterSurface(FName Definition, FSoftObjectPath Material, FSoftObjectPath Mesh, bool bTranslucent, bool bPane)
{
    check(IsInGameThread() && !Definition.IsNone() && Material.IsValid());
    Surfaces.Add(Definition, FBlockSurface{MoveTemp(Material), MoveTemp(Mesh), bTranslucent, bPane});
}

bool UArchitectBlockWorld::IsTranslucentSurface(FName Definition)
{
    const auto* Surface = Surfaces.Find(Definition);
    return Surface && Surface->bTranslucent;
}

FSoftObjectPath UArchitectBlockWorld::SurfacePath(FName Definition)
{
    const auto* Entry = Surfaces.Find(Definition);
    return Entry ? Entry->Material : FSoftObjectPath();
}

UMaterialInterface* UArchitectBlockWorld::SurfaceMaterial(FName Definition)
{
    FArchitectProduct Product;
    if (ProductFor(Definition, Product)) return TSoftObjectPtr<UMaterialInterface>(Product.Material).LoadSynchronous();
    if (!IsBlockDefinition(Definition)) return nullptr;
    const auto* Entry = Surfaces.Find(Definition);
    return TSoftObjectPtr<UMaterialInterface>(Entry ? Entry->Material : FSoftObjectPath(MaterialPath(Definition))).LoadSynchronous();
}

UStaticMesh* UArchitectBlockWorld::UnitMesh(FName Definition)
{
    const auto* Entry = Surfaces.Find(Definition);
    FArchitectProduct Product;
    if (!Entry && ProductFor(Definition, Product)) return TSoftObjectPtr<UStaticMesh>(Product.Unit).LoadSynchronous();
    return Entry && Entry->Unit.IsValid() ? TSoftObjectPtr<UStaticMesh>(Entry->Unit).LoadSynchronous() : nullptr;
}

// Fit the presentation only. Keep the procedural section for collision, cuts and replication.
static bool FitUnit(TConstArrayView<FVector> Points, FTransform& Result, bool bAllowSkew = false)
{
    if (Points.Num() != 36) return false;
    const FVector X = (Points[2] - Points[1]).GetSafeNormal();
    const FVector Z = FVector::CrossProduct(Points[2]-Points[0], Points[1]-Points[0]).GetSafeNormal();
    if (X.IsNearlyZero() || Z.IsNearlyZero()) return false;
    const FQuat Frame = FRotationMatrix::MakeFromXZ(X,Z).ToQuat();
    FBox Box(ForceInit);
    for (const auto& P : Points) Box += Frame.UnrotateVector(P);
    const FVector Half = Box.GetExtent();
    if (Half.GetMin() < 1.) return false;
    if (!bAllowSkew)
        for (const auto& P : Points)
            if (!(Frame.UnrotateVector(P)-Box.GetCenter()).GetAbs().Equals(Half, .5)) return false;
    Result = FTransform(Frame, Frame.RotateVector(Box.GetCenter()), Half / 50.);
    return true;
}

// FitUnit takes its Z axis from the first (lower) face normal. Scale the
// procedural collision itself so cuts, floor traces and presentation agree.
static bool ShapeProduct(FArchitectBrickMesh& Brick, FName Definition)
{
    FArchitectProduct Product;
    if (!ProductFor(Definition,Product) || Product.Size==FVector::OneVector) return true;
    FTransform Frame;
    if (Product.Size.GetMin()<=0. || Product.Size.GetMax()>1. || !FitUnit(Brick.Vertices,Frame,Product.bAllowSkew)) return false;
    Brick.Bounds=FBox(ForceInit);
    for (auto& Vertex : Brick.Vertices)
    {
        FVector P=Frame.InverseTransformPosition(Vertex);
        P.Z-=50.;
        P*=Product.Size;
        P.Z+=50.;
        Vertex=Frame.TransformPosition(P);
        Brick.Bounds+=Brick.Center+Vertex;
    }
    return true;
}

bool UArchitectBlockWorld::IsPlacedBlock(const AActor* Actor, const AActor& Planet) const
{
    static const FName BlockTag(TEXT("CatalystArchitectBlock"));
    return Actor && Actor->GetOwner() == &Planet && Actor->ActorHasTag(BlockTag);
}

bool UArchitectBlockWorld::IsOccupied(const AActor& Planet, const FArchitectCell& Cell) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    const auto* Block = State ? State->Slots.Find({Cell, {}}) : nullptr;
    return (Block && Block->IsValid()) || (State && State->Stored && State->Stored->Cells.Contains(Cell));
}

bool UArchitectBlockWorld::HasCourseNeighbor(const AActor& Planet, const FArchitectCircleTarget& Target) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    const int32 Count = Target.Grid.Sectors(Target.Slot.Ring, Target.Slot.Layer);
    if (!State || Count == 1)
    {
        return false;
    }
    for (int32 Offset : {-1, 1})
    {
        auto Neighbor = Target;
        Neighbor.Slot.Sector = (Target.Slot.Sector + Count + Offset) % Count;
        const auto* Found = State->Slots.Find({{}, Neighbor});
        const auto* Actor = Found ? Found->Get() : nullptr;
        if (IsPlacedBlock(Actor, Planet))
        {
            return true;
        }
    }
    return false;
}

const FArchitectBlockTarget* UArchitectBlockWorld::GuideOf(const AActor& Planet, const AActor* Block) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    return State && Block ? State->GuideActors.Find(FObjectKey(Block)) : nullptr;
}

FGuid UArchitectBlockWorld::IdentityOf(const AActor& Planet, const AActor* Block) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    const auto* Target = State && Block ? State->ActorTargets.Find(FObjectKey(Block)) : nullptr;
    const auto* Record = Target ? State->Accepted.Find(*Target) : nullptr;
    return Record ? Record->Id : FGuid();
}

// A projected cylinder triangle can collapse to a line. Include the
// closest points along edges as well as face interiors in that case.
static double NearestSquared(FVector A, FVector B, FVector C)
{
    const FVector O = FVector::ZeroVector;
    if ((B-A).Cross(C-A).SizeSquared()>1.e-14)
        return FMath::ClosestPointOnTriangleToPoint(O,A,B,C).SizeSquared();
    return FMath::Min3(FMath::PointDistToSegmentSquared(O,A,B), FMath::PointDistToSegmentSquared(O,B,C),
        FMath::PointDistToSegmentSquared(O,C,A));
}

static FVector2D RoundRange(double Nearest, double Furthest, double Radius)
{
    const double Low = FMath::Sqrt(Nearest)-FMath::Abs(Radius);
    const double High = FMath::Sqrt(Furthest)-FMath::Abs(Radius);
    return Radius>0. ? FVector2D(Low,High) : FVector2D(-High,-Low);
}

FVector2D FArchitectCut::BoxRange(FVector Center, FQuat Rotation, FVector Half) const
{
    if (!Radius)
    {
        const double R = Rotation.UnrotateVector(Axis).GetAbs().Dot(Half);
        return {Distance(Center)-R,Distance(Center)+R};
    }
    const FVector Delta = Center-Origin;
    double NearSq = Rotation.UnrotateVector(Delta).GetAbs().ComponentMax(Half).Equals(Half) ? 0. : DBL_MAX;
    double FarSq = 0.;
    FVector Points[8];
    for (int32 I=0; I<8; ++I)
    {
        const FVector Corner((I&1)?Half.X:-Half.X,(I&2)?Half.Y:-Half.Y,(I&4)?Half.Z:-Half.Z);
        Points[I] = Radial(Delta+Rotation.RotateVector(Corner));
        FarSq = FMath::Max(FarSq,Points[I].SizeSquared());
    }
    for (int32 I : {1,2,4})
    {
        const int32 J = I==4 ? 1 : I*2;
        const int32 K = 7-I-J;
        for (int32 V : {0,I})
            NearSq = FMath::Min3(NearSq,NearestSquared(Points[V],Points[V+J],Points[V+K]),
                NearestSquared(Points[V+J+K],Points[V+J],Points[V+K]));
    }
    return RoundRange(NearSq,FarSq,Radius);
}

FVector2D FArchitectCut::MeshRange(const FProcMeshSection& Section) const
{
    double Low = DBL_MAX, High = -DBL_MAX;
    if (!Radius)
    {
        for (const auto& Vertex : Section.ProcVertexBuffer)
        {
            const double D = Distance(Vertex.Position);
            Low = FMath::Min(Low,D);
            High = FMath::Max(High,D);
        }
        return {Low,High};
    }
    const auto At = [&](int32 I){ return Radial(Section.ProcVertexBuffer[Section.ProcIndexBuffer[I]].Position-Origin); };
    for (int32 I=0; I<Section.ProcIndexBuffer.Num(); I+=3)
    {
        const FVector A=At(I), B=At(I+1), C=At(I+2);
        Low = FMath::Min(Low,NearestSquared(A,B,C));
        High = FMath::Max(High,FMath::Max3(A.SizeSquared(),B.SizeSquared(),C.SizeSquared()));
    }
    // An enclosed sphere may not touch any triangle. Never classify it
    // as a whole release from vertex signs alone.
    if (Axis.IsZero() && Section.SectionLocalBox.IsInsideOrOn(Origin))
        Low=0.;
    return RoundRange(Low,High,Radius);
}

static bool RoundBoolean(FDynamicMesh3& Input, const FArchitectCut& Local, TArray<int8>* Sources = nullptr, bool AllowUnchanged = false)
{
    const bool bPatch = Sources==nullptr;
    const double R = FMath::Abs(Local.Radius);
    // Match the sphere grid's chord tolerance. Keep a common azimuth on
    // neighbouring blocks so the shared boundary has identical vertices.
    const int32 Sides = FMath::Clamp(FMath::CeilToInt(UE_DOUBLE_PI*FMath::Sqrt(R/SphereToleranceCm)),32,768);
    FDynamicMesh3 Tool;
    if (Local.Axis.IsZero())
    {
        FSphereGenerator Sphere;
        Sphere.Radius=R;
        Sphere.NumTheta=Sides;
        Sphere.NumPhi=(Sides+1)/2+1;
        Sphere.Generate();
        Tool.Copy(&Sphere);
        for (int32 V : Tool.VertexIndicesItr()) Tool.SetVertex(V, Local.Origin+Tool.GetVertex(V));
    }
    else
    {
        // Cap the boolean operand strictly beyond the entire solid.
        double Extent=0.;
        for (int32 V : Input.VertexIndicesItr())
            Extent=FMath::Max(Extent,FMath::Abs((Input.GetVertex(V)-Local.Origin).Dot(Local.Axis)));
        FCylinderGenerator Cylinder;
        Cylinder.AngleSamples=Sides;
        Cylinder.bCapped=true;
        Cylinder.Height=2.*(Extent+10.);
        Cylinder.Radius[0]=Cylinder.Radius[1]=R;
        Cylinder.Generate();
        Tool.Copy(&Cylinder);
        const FQuat Q = FRotationMatrix::MakeFromZ(Local.Axis).ToQuat();
        for (int32 V : Tool.VertexIndicesItr())
            Tool.SetVertex(V,Local.Origin+Q.RotateVector(Tool.GetVertex(V)-FVector(0,0,.5*Cylinder.Height)));
    }
    if (!Tool.IsClosed()) return false;
    Tool.DiscardAttributes();
    Tool.DiscardTriangleGroups();
    using Op = FMeshBoolean::EBooleanOp;
    const Op Mode = bPatch ? (Local.Radius<0. ? Op::TrimOutside : Op::TrimInside)
                           : (Local.Radius<0. ? Op::Difference : Op::Intersect);
    for (double Tolerance : {double(FMathf::ZeroTolerance),1.e-8,1.e-5})
    {
        FDynamicMesh3 Result;
        FMeshBoolean Cut(&Input,&Tool,&Result,Mode);
        Cut.SnapTolerance=Tolerance;
        if (Sources) Cut.TrackPerTriangleSourceMesh.Emplace();
        if (!Cut.Compute() || !Result.TriangleCount() || (!bPatch && !Result.IsClosed())) continue;
        if (!bPatch && !AllowUnchanged && FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Input).X)
            - FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Result).X) < 1.e-6) return false;
        if (Sources) *Sources = MoveTemp(*Cut.TrackPerTriangleSourceMesh);
        Input=MoveTemp(Result);
        return true;
    }
    return false;
}

bool FArchitectCutVolume::ClipPatch(const FProcMeshSection& Section, const TSet<int32>& Triangles,
    TArray<TArray<FVector>>& Loops) const
{
    if (Sides.IsEmpty()) return false;
    const TArray<int32> Faces = Triangles.Array();
    auto Patch = WeldTriangles(Faces.Num()*3,[&](int32 I)
    {
        return Section.ProcVertexBuffer[Section.ProcIndexBuffer[3*Faces[I/3]+I%3]].Position;
    });
    for (const auto& Side : Sides)
    {
        if (Side.Radius)
        {
            if (!RoundBoolean(Patch,Side)) return false;
        }
        else
        {
            FMeshPlaneCut Cut(&Patch,Side.Origin,-Side.Axis);
            if (!Cut.Cut() || !Patch.TriangleCount()) return false;
        }
    }
    FMeshBoundaryLoops Boundary(&Patch);
    for (const FEdgeLoop& Loop : Boundary.Loops)
    {
        auto& Points=Loops.AddDefaulted_GetRef();
        for (int32 V : Loop.Vertices) Points.Add(Patch.GetVertex(V));
    }
    return Loops.Num()>0;
}

// Build the shared removal volume outside the brick first. Clipping the
// brick once per surface would discard material protected by any other side.
static bool ApplyIntersection(FDynamicMesh3& Solid, const FArchitectCutVolume& Volume, TArray<int8>& Sources, bool bKeep)
{
    FMinimalBoxMeshGenerator Box;
    const auto Bounds = Solid.GetBounds();
    Box.Box = FOrientedBox3d(Bounds.Center(), Bounds.Extents()+FVector(10.));
    Box.Generate();
    FDynamicMesh3 Tool;
    Tool.Copy(&Box);
    Tool.DiscardAttributes();
    Tool.DiscardTriangleGroups();
    for (const auto& Side : Volume.Sides)
    {
        if (!Side.Radius)
        {
            FMeshPlaneCut Cut(&Tool,Side.Origin,-Side.Axis);
            if (!Cut.Cut() || !Tool.TriangleCount()) return false;
            if (!Tool.IsClosed()) Cut.HoleFill(ConstrainedDelaunayTriangulate<double>,false,0);
            if (!Tool.IsClosed()) return false;
        }
        else
        {
            TArray<int8> Unused;
            auto Inverse = Side;
            Inverse.Radius *= -1.;
            if (!RoundBoolean(Tool,Inverse,&Unused,true)) return false;
        }
    }
    const double Original = FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Solid).X);
    for (double Tolerance : {double(FMathf::ZeroTolerance),1.e-8,1.e-5})
    {
        FDynamicMesh3 Result;
        FMeshBoolean Difference(&Solid,&Tool,&Result,bKeep ? FMeshBoolean::EBooleanOp::Intersect : FMeshBoolean::EBooleanOp::Difference);
        Difference.TrackPerTriangleSourceMesh.Emplace();
        Difference.SnapTolerance = Tolerance;
        if (!Difference.Compute() || !Result.TriangleCount() || !Result.IsClosed()) continue;
        if (!bKeep && Original-FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Result).X)<1.e-6) return false;
        Sources = MoveTemp(*Difference.TrackPerTriangleSourceMesh);
        Solid = MoveTemp(Result);
        return true;
    }
    return false;
}

static bool TrimBrick(FArchitectBrickMesh& Brick, const FArchitectBlockTarget& Target,
    const FArchitectCutVolume& Volume, bool bKeep = false)
{
    if (Volume.Sides.IsEmpty() || Volume.Sides.ContainsByPredicate([](const auto& Side){ return !Side.IsValid(); })) return false;
    const auto& Local = Volume.Sides[0];
    auto Solid = WeldTriangles(Brick.Indices.Num(), [&](int32 I) { return Brick.Vertices[Brick.Indices[I]]; });
    if (!Solid.IsClosed() || !Solid.TriangleCount()) return false;
    const bool bSphere = Target.CellGrid && Target.CellGrid->bSphere;
    const FVector Origin = bSphere ? Target.CellGrid->Point(FVector::ZeroVector) : FVector::ZeroVector;
    if (bSphere)
    {
        Solid.EnableTriangleGroups();
        for (int32 I : Solid.TriangleIndicesItr())
        {
            const int32 K = 3*I;
            if (I < Brick.SkinTriangles || !Brick.Normals[Brick.Indices[K]].Equals(Brick.Normals[Brick.Indices[K+1]],1.e-8))
                Solid.SetTriangleGroup(I, SphereSkinGroup);
        }
    }
    else if (Target.Circle) MarkRingFaces(Solid,Brick,Target.Circle->Grid);
    TArray<int8> Sources;
    if (Volume.Sides.Num()>1)
    {
        if (!ApplyIntersection(Solid,Volume,Sources,bKeep)) return false;
    }
    else if (Local.Radius)
    {
        auto Side = Local;
        if (bKeep) Side.Radius *= -1.;
        if (!RoundBoolean(Solid,Side,&Sources)) return false;
    }
    else
    {
        FMeshPlaneCut Cut(&Solid, Local.Origin, bKeep ? -Local.Axis : Local.Axis);
        if (!Cut.Cut() || !Solid.TriangleCount()) return false;
        if (!Solid.IsClosed()) Cut.HoleFill(ConstrainedDelaunayTriangulate<double>, false, 0);
    }
    if (!Solid.IsClosed() || FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Solid).X) < 1.e-6) return false;
    WriteCut(Brick, Solid, bSphere ? &Origin : nullptr, &Volume, Sources, Target.Circle ? &Target.Circle->Grid : nullptr);
    CaptureEdges(Brick, Solid);
    Brick.bFitted = true;
    return true;
}

struct FArchitectPocketWall
{
    // A jamb can be shared by two openings. Rebuild from the unmodified
    // host whenever a fixture leaves or the host streams back in.
    TMap<FGuid,FArchitectCutVolume> Cuts;
    TSharedPtr<FProcMeshSection> Original;
    FName CellMaterial;
};

void UArchitectBlockWorld::RefitPocketWall(AActor& Planet, const FTransform& Frame,
    const FArchitectBlockTarget& Wall)
{
    auto& State = Planets.FindChecked(FObjectKey(&Planet));
    auto& Seat = *State.PocketWalls.FindChecked(Wall);
    const auto* Host = State.Accepted.Find(Wall);
    if (!Host) return; // The receiving chunk can arrive after the door.
    auto& Data = *State.Stored;
    if (!Wall.GridId().IsValid())
    {
        if (const auto* Cell = Data.Cells.Find(Wall.Cell))
        {
            if (Seat.Cuts.IsEmpty() || !ActivateCell(Planet,Frame,Wall.Cell,Cell->Material,Host->Id)) return;
            Seat.CellMaterial = Cell->Material;
        }
    }
    auto* Block = State.Slots.FindRef(Wall).Get();
    if (!Block) return;
    auto* Mesh = CastChecked<UProceduralMeshComponent>(Block->GetRootComponent());
    if (!Seat.Original)
    {
        Seat.Original = MakeShared<FProcMeshSection>(*Mesh->GetProcMeshSection(0));
        if (!Seat.CellMaterial.IsNone())
        {
            // Promote just these cells to the same exact shape path as cut
            // blocks. Keep the actor, placement ID, order and grid unchanged.
            Data.Remove(Wall.Cell);
            State.Exact.Add(Wall,Block);
            Data.AddShape(Wall,Seat.CellMaterial,*Block,State.BoundsByActor.FindChecked(FObjectKey(Block)));
        }
    }
    if (Seat.Cuts.IsEmpty())
    {
        Mesh->SetProcMeshSection(0,*Seat.Original);
        if (!Seat.CellMaterial.IsNone())
        {
            Data.RemoveShape(Wall,*Block);
            State.Exact.Remove(Wall);
            Data.Add(Wall.Cell,Seat.CellMaterial,Host->Id);
        }
        else Data.DirtyShape(Wall);
    }
    else
    {
        FArchitectBrickMesh Brick;
        Brick.Center = Wall.Center();
        for (const auto& V : Seat.Original->ProcVertexBuffer)
        {
            Brick.Vertices.Add(V.Position);
            Brick.Normals.Add(V.Normal);
        }
        for (uint32 I : Seat.Original->ProcIndexBuffer) Brick.Indices.Add(I);
        bool bChanged = false;
        for (const auto& Pair : Seat.Cuts)
            bChanged |= TrimBrick(Brick,Wall,Pair.Value);
        if (bChanged) Brick.Write(*Mesh);
        else Mesh->SetProcMeshSection(0,*Seat.Original);
        Data.DirtyShape(Wall);
    }
    SynchronizeEditedFaces(Planet,Wall);
    PreparedMesh.Reset();
    PreparedTarget.Reset();
}

void UArchitectBlockWorld::UpdatePocket(AActor& Planet, const FTransform& Frame,
    const FArchitectBlockTarget& Door, FGuid Id, bool bAdd)
{
    if (!Door.PaneUnits() || !Door.VolumeFit->Pane->bPocket) return;
    const auto& P = *Door.VolumeFit->Pane;
    FArchitectDoor D;
    if (!D.Fit(Door)) return;
    int32 Low = MAX_int32, High = MIN_int32;
    for (const auto& C : P.Cells)
    {
        const int32 Column = P.Axis ? C.U : C.V;
        Low = FMath::Min(Low,Column);
        High = FMath::Max(High,Column);
    }
    auto& Walls = Planets.FindChecked(FObjectKey(&Planet)).PocketWalls;
    for (auto C : P.Cells)
    {
        (P.Axis ? C.U : C.V) += (P.Hinge ? 1 : -1)*(High-Low+1);
        const auto Wall = Door.AtSlot(C);
        if (bAdd)
        {
            auto& Seat = Walls.FindOrAdd(Wall);
            if (!Seat) Seat = MakeShared<FArchitectPocketWall>();
            // Same 15 mm throat as the split frame. The open end of the
            // slot exits the reveal. Leave the far face of the wall intact.
            auto& Slot = Seat->Cuts.Add(Id);
            const FVector Pivot = D.Pivot()-Wall.Center();
            for (double Sign : {-1.,1.})
            {
                Slot.Sides.Emplace(Pivot+D.Normal*(Sign*.75),-Sign*D.Normal,0.);
                Slot.Sides.Emplace(Pivot+D.Up*(Sign*(D.LeafHeight()*.5+.2)),-Sign*D.Up,0.);
            }
            Slot.Sides.Emplace(Pivot-D.Across*(D.Travel()+.2),D.Across,0.);
        }
        else if (!Walls.Contains(Wall) || !Walls.FindChecked(Wall)->Cuts.Remove(Id)) continue;
        RefitPocketWall(Planet,Frame,Wall);
        if (Walls.FindChecked(Wall)->Cuts.IsEmpty()) Walls.Remove(Wall);
    }
}

TSharedPtr<FArchitectBrickMesh> UArchitectBlockWorld::PrepareTrim(const AActor& Planet,
    const FArchitectBlockTarget& Target, FGuid Id, const FArchitectCutVolume& LocalCut) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    const auto* Record = State ? State->Accepted.Find(Target) : nullptr;
    if (!Record || Record->Id != Id) return {};
    auto* Actor = State->Slots.FindRef(Target).Get();
    auto* Mesh = Actor ? Cast<UProceduralMeshComponent>(Actor->GetRootComponent()) : nullptr;
    const auto* Section = Mesh ? Mesh->GetProcMeshSection(0) : nullptr;
    if (!Section) return {};
    // A permanent cutter operation must not bake the temporary recess.
    if (const auto* Seat = State->PocketWalls.Find(Target); Seat && (*Seat)->Original)
        Section = (*Seat)->Original.Get();
    auto Result = MakeShared<FArchitectBrickMesh>();
    Result->Center = Target.Center();
    for (const auto& Vertex : Section->ProcVertexBuffer)
    {
        Result->Vertices.Add(Vertex.Position);
        Result->Normals.Add(Vertex.Normal);
    }
    for (uint32 I : Section->ProcIndexBuffer) Result->Indices.Add(I);
    if (!TrimBrick(*Result, Target, LocalCut)) return {};
    return Result;
}

bool UArchitectBlockWorld::InstallTrim(AActor& Planet, const FTransform& Frame, const FArchitectBlockTarget& Target,
    FName Definition, FGuid Id, const TSharedPtr<FArchitectBrickMesh>& Retained)
{
    auto* State = Planets.Find(FObjectKey(&Planet));
    const auto* Record = State ? State->Accepted.Find(Target) : nullptr;
    if (!Record || Record->Id != Id || !Retained || !Retained->bFitted || Retained->Center != Target.Center()) return false;
    const int32 Order = Record->Order;
    if (!UnloadPlacement(Planet, Target, Id)) return false;
    PreparedPlanet = FObjectKey(&Planet);
    PreparedTarget = Target;
    PreparedMesh = Retained;
    if (!Reserve(Planet, Frame, Target, Definition, Id)) return false;
    Finish(Id, true);
    if (!TrackPlacement(Planet, Frame, Target, Definition, Id) || !SetPlacementOrder(Planet, Target, Id, Order)) return false;
    SynchronizeEditedFaces(Planet, Target);
    return true;
}

bool UArchitectBlockWorld::TrackPlacement(AActor& Planet, const FTransform& Frame,
    const FArchitectBlockTarget& Target, FName Definition, FGuid Id, TConstArrayView<FArchitectCutVolume> LocalCuts,
    TConstArrayView<FArchitectDoorPose> Received)
{
    auto& State = Planets.FindOrAdd(FObjectKey(&Planet));
    if (!Id.IsValid() || State.Accepted.Contains(Target)) return false;
    const bool bAttached = Target.GridId().IsValid();
    auto* Actor = State.Slots.FindRef(Target).Get();
    // Refit only against the accepted prefix. Loading by distance would reverse
    // ownership when a newer planet cell intersects an older attached grid.
    FArchitectProduct Product;
    const bool bProduct = ProductFor(Definition, Product);
    bool bNeedsFit = bProduct || bAttached || Target.PaneUnits() || !LocalCuts.IsEmpty();
    if (!bNeedsFit && !Actor && !State.Exact.IsEmpty())
    {
        const auto Point = Target.Center();
        VisitBuckets(FBox(Point-FVector(300.), Point+FVector(300.)), [&](const FIntVector& Bucket)
        {
            if (const auto* Nearby = State.Nearby.Find(Bucket))
                for (const auto& Candidate : *Nearby)
                    if (Candidate.IsValid() && State.GuideActors.Contains(FObjectKey(Candidate.Get()))) bNeedsFit = true;
        });
    }
    if (!Actor && bNeedsFit)
    {
        if (!Prepare(Planet, Frame, Target)) return false;
        for (const FArchitectCutVolume& Plane : LocalCuts)
        {
            if (!TrimBrick(*PreparedMesh, Target, Plane))
            {
                PreparedMesh.Reset();
                PreparedTarget.Reset();
                return false;
            }
        }
        if (bProduct || bAttached || PreparedMesh->bFitted)
        {
            // Reconstruct accepted geometry locally without authorizing a new placement.
            if (!(State.bRegionalCheckout ? StagePiece(Planet, Frame, Target, Definition, Id)
                : Reserve(Planet, Frame, Target, Definition, Id))) return false;
            Finish(Id, true);
            Actor = State.Slots.FindRef(Target).Get();
            if (!Actor) return false;
        }
    }
    if (bProduct)
    {
        if (!Actor) return false;
        if (!State.Stored) State.Stored = MakeShared<FArchitectRegions>();
        State.Accepted.Add(Target, FPlanetBlocks::FAccepted{Id, State.NextOrder++});
        return true;
    }
    // Moving fixtures keep their own projected surfaces. Never bake a
    // second, closed copy of the leaf into the static regional mesh.
    if (Actor && Target.PaneUnits() && Target.VolumeFit->Pane->Hinge!=INDEX_NONE)
    {
        // A late join can receive motion before geometry. Install the live
        // collider with the leaf, before the next periodic residency pass.
        if (const int16 Position = FArchitectDoorPose::ForPiece(Received,Id))
        {
            auto* Leaf = State.Placed.FindByPredicate([Actor](const FPresentedBlock& Part)
                { return Part.Door && Part.Native.Get()==Actor->GetRootComponent(); });
            if (!Leaf || !Leaf->Native.IsValid()) return false;
            Leaf->bMoved |= Leaf->Door->Follow(Position,*Leaf->Native.Get(),Frame,Target.Center());
        }
        if (!State.Stored) State.Stored = MakeShared<FArchitectRegions>();
        State.Accepted.Add(Target, FPlanetBlocks::FAccepted{Id, State.NextOrder++});
        UpdatePocket(Planet,Frame,Target,Id,true);
        return true;
    }
    if (bAttached || (Actor && Actor->ActorHasTag(TEXT("CatalystArchitectFittedBrick"))))
    {
        if (!State.Stored) State.Stored = MakeShared<FArchitectRegions>();
        State.Exact.Add(Target, Actor);
        State.Stored->AddShape(Target, Definition, *Actor, State.BoundsByActor.FindChecked(FObjectKey(Actor)));
    }
    else if (!TrackCell(Planet, Target.Cell, Definition, Id)) return false;
    // A confirmed reservation can already have a presentation. Once indexed,
    // only the region draws it. Keep the actor and native geometry for fitting.
    if (Actor)
    {
        State.Placed.RemoveAllSwap([&](const FPresentedBlock& Block)
        {
            if (Block.Native.Get() != Actor->GetRootComponent()) return false;
            Actor->GetRootComponent()->SetVisibility(false);
            if (auto* Unit = Block.Unit.Get()) Unit->SetVisibility(false);
            if (auto* Visual = Block.Visual.Get()) Visual->SetVisibility(false);
            return true;
        }, EAllowShrinking::No);
        State.NumPresented = 0;
    }
    State.Accepted.Add(Target, FPlanetBlocks::FAccepted{Id, State.NextOrder++});
    if (!State.PocketWalls.IsEmpty() && State.PocketWalls.Contains(Target))
        RefitPocketWall(Planet,Frame,Target);
    PreparedTarget.Reset();
    PreparedMesh.Reset();
    return true;
}

static bool CombineSolids(FDynamicMesh3& A, FDynamicMesh3& B, FMeshBoolean::EBooleanOp Op)
{
    for (double Tolerance : {double(FMathf::ZeroTolerance),1.e-8,1.e-5})
    {
        FDynamicMesh3 Result;
        FMeshBoolean Boolean(&A,&B,&Result,Op);
        Boolean.SnapTolerance = Tolerance;
        if (!Boolean.Compute() || !Result.TriangleCount() || !Result.IsClosed()) continue;
        if (FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Result).X)<1.e-6) return false;
        A = MoveTemp(Result);
        return true;
    }
    return false;
}

// When one cylinder cuts a wall, form the outside of the parent cells
// before cutting it. Pairwise unions of trimmed neighbours can meet on
// just an edge, or have incompatible triangulation on a common face.
static bool CylinderVoid(const FArchitectBlockTarget& Target, FVector Center, FDynamicMesh3& Result)
{
    if (!Target.Circle || Target.VolumeFit->Sources.Num()<2) return false;
    TSet<FArchitectCell> Cells;
    TOptional<FArchitectCut> Rim;
    for (const auto& S : Target.VolumeFit->Sources)
    {
        const auto& C = S.Parent.Cell;
        // A radial slot owns exactly one planet shell. Never join across
        // courses or extend its cap through a different parent's layer.
        if (Target.Circle->Grid.bPlanetFollowing)
        {
            const auto Course = Target.ParentCourse(S.Parent);
            if (!Course || *Course != Target.Circle->Slot.Layer) return false;
        }
        if (S.Parent.GridId().IsValid() || S.Parent.VolumeFit || !C.RadiusMeters || Cells.Contains(C)
            || FArchitectCell::Resolution(C.RadiusMeters+1)!=FArchitectCell::Resolution(C.RadiusMeters)) return false;
        Cells.Add(C);
        if (S.bWhole && S.Strokes.IsEmpty()) continue;
        if (S.bWhole || S.Strokes.Num()!=1 || S.Strokes[0].Sides.Num()!=1) return false;
        const auto Cut = S.Strokes[0].Sides[0].RelativeTo(Center-S.Parent.Center());
        if (!Cut.Radius || Cut.Axis.IsZero() || (Rim && !Rim->Matches(Cut))) return false;
        Rim = Cut;
    }
    if (!Rim) return false;

    FArchitectBrickMesh Skin;
    Skin.Center = Center;
    for (const auto& C : Cells) BuildCell(Skin,C,nullptr,&Cells);
    auto Wall = WeldTriangles(Skin.Indices.Num(),[&](int32 I){ return Skin.Vertices[Skin.Indices[I]]; });
    if (!Wall.IsClosed() || Wall.TriangleCount()!=Skin.Indices.Num()/3) return false;
    Rim->Radius *= -1.;
    TArray<int8> Sources;
    if (!RoundBoolean(Wall,*Rim,&Sources)) return false;
    Result = MoveTemp(Wall);
    return true;
}

FArchitectCell FArchitectBlockTarget::SlotAddress() const
{
    if (!Circle) return Cell;
    const auto& S = Circle->Slot;
    return {S.Ring,S.Sector,S.Layer,0};
}

FArchitectBlockTarget FArchitectBlockTarget::AtSlot(FArchitectCell Address) const
{
    FArchitectBlockTarget Result{};
    Result.CellGrid = CellGrid;
    if (Circle) Result.Circle = FArchitectCircleTarget{Circle->Grid,{Address.Face,Address.RadiusMeters,Address.U}};
    else Result.Cell = Address;
    return Result;
}

int32 FArchitectBlockTarget::PaneUnits() const
{
    return VolumeFit && VolumeFit->Pane ? VolumeFit->Pane->Cells.Num() : 0;
}

FPlane FArchitectFixtureSection::Boundary(bool bHigh) const
{
    const auto& C = Cells[0];
    const double U = C.U + (!Axis && bHigh), V = C.V + (Axis && bHigh);
    const FVector A = C.Point(U,V,100.);
    const FVector B = C.Point(U+Axis,V+1-Axis,100.);
    FVector Normal = A.Cross(B).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER);
    if ((Normal.Dot(C.Center()) < 0.) != bHigh) Normal *= -1.;
    return FPlane(FVector::ZeroVector,Normal);
}

bool FArchitectFixtureSection::ContainsSlot(const FArchitectBlockTarget& Wall, FArchitectCell Slot) const
{
    if (Cells.IsEmpty()) return false;
    const auto& Base = Cells[0];
    if (Wall.Circle)
    {
        const auto& G = Wall.Circle->Grid;
        return Axis==2 && Slot.Face==Base.Face && Slot.Face>0 && Slot.V==0 && G.IsValidLayer(Slot.U)
            && Slot.RadiusMeters>=0 && Slot.RadiusMeters<G.Sectors(Slot.Face,Slot.U);
    }
    if (Slot.RadiusMeters<=0 || Slot.Face<0 || Slot.Face>5) return false;
    if (Axis==2) return Slot.RadiusMeters==Base.RadiusMeters;
    return Slot.Face==Base.Face && (Axis ? Slot.V==Base.V : Slot.U==Base.U)
        && Slot.Resolution(Slot.RadiusMeters+1)==Base.Resolution(Base.RadiusMeters)
        && Slot.Resolution(Slot.RadiusMeters)==Base.Resolution(Base.RadiusMeters);
}

// Measure distance in the original grid, undoing the spread of a
// planet-following cylinder before choosing its inner or outer stop.
static double RingRadius(const FArchitectCircleGrid& Grid, FVector Point)
{
    const double Z = (Point-Grid.Origin).Dot(Grid.Axis);
    const double Scale = Grid.bPlanetFollowing ? 1.+(Z-Grid.CourseCm)/(Grid.Origin.Dot(Grid.Axis)+Grid.CourseCm) : 1.;
    return (Point-Grid.Point(0.,0.,Z)).Length()/Scale;
}

int32 FArchitectFixtureSection::AimDepth(FVector Point, int32 Previous, const FArchitectBlockTarget* Wall) const
{
    if (Cells.IsEmpty()) return -1;
    if (Wall && Wall->CellGrid) Point = Wall->CellGrid->SourcePoint(Point);
    const double A = Axis!=2 ? Boundary(false).PlaneDot(Point)
        : Wall && Wall->Circle ? RingRadius(Wall->Circle->Grid,Point)-Wall->Circle->Grid.Radius(Cells[0].Face)
        : Point.Length()-Cells[0].RadiusMeters*100.;
    const double B = Axis==2 ? 100.-A : -Boundary(true).PlaneDot(Point);
    if (A+B < 1.) return -1;
    const int32 D = FMath::Clamp(FMath::RoundToInt(1000.*A/(A+B)),0,1000);
    for (int32 Snap : {0,500,1000})
        if (FMath::Abs(D-Snap) <= (Previous==Snap ? 125 : 85)) return Snap;
    return D;
}

static bool BuildFittedCell(FArchitectBrickMesh& Brick, const FArchitectBlockTarget& Target);

// Replay the same immutable parent geometry and stroke history for inserts
// and fixtures. Only the final cutter volume is inverted.
static bool RemovedPart(FArchitectBrickMesh& Part, const FArchitectVolumeFit::FSource& Source)
{
    if ((!Source.bWhole && Source.Strokes.IsEmpty()) || !BuildFittedCell(Part,Source.Parent)) return false;
    for (int32 I=0; I<Source.Strokes.Num(); ++I)
        if (!TrimBrick(Part,Source.Parent,Source.Strokes[I],!Source.bWhole && I==Source.Strokes.Num()-1)) return false;
    return true;
}

static FVector SectionNormal(const FArchitectFixtureSection& Section, const FTransform& Frame)
{
    const FVector Lo = Section.Boundary(false).GetNormal(), Hi = Section.Boundary(true).GetNormal();
    return Frame.TransformVectorNoScale(FMath::Lerp(Lo,Hi,Section.Depth/1000.).GetSafeNormal());
}

static bool SliceFixture(FDynamicMesh3& Opening, const FArchitectFixtureSection& Section,
    const FArchitectBlockTarget& Wall, FVector Center, double Thickness)
{
    const double D = Section.Depth/1000.;
    const FTransform Frame = Wall.CellGrid ? Wall.CellGrid->BodyFromGrid : FTransform::Identity;
    const FVector Normal = SectionNormal(Section,Frame);
    for (const double Side : {-1.,1.})
    {
        if (Side<0. ? Section.Depth==0 : Section.Depth==1000) continue;
        const FVector Origin = Normal * (((Side>0. ? 1. : 0.) - D)*Thickness - Normal.Dot(Center-Frame.GetLocation()));
        FMeshPlaneCut Cut(&Opening,Origin,Normal*Side);
        if (!Cut.Cut() || !Opening.TriangleCount()) return false;
        if (!Opening.IsClosed()) Cut.HoleFill(ConstrainedDelaunayTriangulate<double>,false,0);
        if (!Opening.IsClosed()) return false;
    }
    return true;
}

// Keep the wall's native tessellation, course boundaries and local origin.
// Only change the two radial distances, before applying any guide cuts.
static bool ShellSection(FDynamicMesh3& Mesh, const FArchitectBlockTarget& Slot,
    FVector Center, double Depth, double Thickness)
{
    FArchitectBrickMesh Cell;
    Cell.Center = Slot.Center();
    if (Slot.Circle) BuildWedge(Cell,*Slot.Circle);
    else BuildCell(Cell,Slot.Cell,Slot.CellGrid ? &*Slot.CellGrid : nullptr);
    Mesh = WeldTriangles(Cell.Indices.Num(),[&](int32 I)
    {
        const FVector P = Cell.Center+Cell.Vertices[Cell.Indices[I]];
        const FVector Origin = Slot.Circle ? Slot.Circle->Grid.Point(0.,0.,(P-Slot.Circle->Grid.Origin).Dot(Slot.Circle->Grid.Axis))
            : Slot.CellGrid ? Slot.CellGrid->BodyFromGrid.GetLocation() : FVector::ZeroVector;
        const double R = Slot.Circle ? RingRadius(Slot.Circle->Grid,P) : (P-Origin).Length();
        const double Inner = Slot.Circle ? Slot.Circle->Grid.Radius(Slot.Circle->Slot.Ring) : Slot.Cell.RadiusMeters*100.;
        const double Offset = (100.-Thickness)*Depth + (R>Inner+50. ? Thickness : 0.);
        return Origin-Center+(P-Origin)*((Inner+Offset)/R);
    });
    return Mesh.TriangleCount() && Mesh.IsClosed();
}

// Boolean fitting and the frame inset emit independent triangle corners.
// Recover the two glass skins from their owning wall, after the final cut.
// Keep the actual triangle planes for the reveal and frame.
static void ShadePaneTriangle(FArchitectBrickMesh& Brick, const FArchitectBlockTarget& Wall, int32 I, double Side = 0.)
{
    const FVector Origin = Wall.CellGrid ? Wall.CellGrid->BodyFromGrid.GetLocation() : FVector::ZeroVector;
    const auto Outward = [&](FVector Local)
    {
        const FVector P = Brick.Center + Local;
        if (!Wall.Circle) return (P-Origin).GetSafeNormal();
        return CylinderNormal(Wall.Circle->Grid,P);
    };
    if (Side==0.)
    {
        const FVector Mid = (Brick.Vertices[I]+Brick.Vertices[I+1]+Brick.Vertices[I+2])/3.;
        const double Alignment = Brick.Normals[I].Dot(Outward(Mid));
        if (FMath::Abs(Alignment)<.95) return;
        Side = FMath::Sign(Alignment);
    }
    for (int32 K=I; K<I+3; ++K)
    {
        Brick.ShadeCorner(K,Outward(Brick.Vertices[K])*Side);
    }
}

// Inset only the two exposed skins of the final, joined opening. Interior
// cell edges have already been removed. Keep the rim at the wall face,
// then stitch a square return to the recessed glass on each side.
static bool FrameWindow(FArchitectBrickMesh& Brick, FDynamicMesh3& Solid,
    const FArchitectBlockTarget& Wall, const FArchitectPane& Pane, double Thickness)
{
    const FTransform Frame = Wall.CellGrid ? Wall.CellGrid->BodyFromGrid : FTransform::Identity;
    const FVector PlaneNormal = Pane.Axis==2 ? FVector::ZeroVector : SectionNormal(Pane,Frame);
    const auto NormalAt = [&](FVector Local)
    {
        const FVector Point = Local+Brick.Center;
        if (Pane.Axis!=2)
            return PlaneNormal;
        if (!Wall.Circle) return (Point-Frame.GetLocation()).GetSafeNormal();
        const auto& G = Wall.Circle->Grid;
        return (Point-G.Point(0.,0.,(Point-G.Origin).Dot(G.Axis))).GetSafeNormal();
    };
    FInsetMeshRegion Inset(&Solid);
    Inset.InsetDistance = 5.;
    // Preserve which side each triangle belongs to before the inset moves
    // its rim. A short triangle at a corner can reverse winding there.
    TMap<int32,double> Glass;
    for (int32 Id : Solid.TriangleIndicesItr())
    {
        const double Alignment = Solid.GetTriNormal(Id).Dot(NormalAt(Solid.GetTriCentroid(Id)));
        if (FMath::Abs(Alignment)<.95) continue;
        Glass.Add(Id,FMath::Sign(Alignment));
        Inset.Triangles.Add(Id);
    }
    if (!Glass.Num() || !Inset.Apply() || Inset.InsetRegions.Num()!=2 || !Solid.IsClosed()) return false;
    FDynamicMeshEditor Editor(&Solid);
    const double Recess = (Thickness - 1.) * .5;
    for (const auto& Region : Inset.InsetRegions)
    {
        const double Sign = Glass.FindChecked(Region.InitialTriangles[0]);
        const auto SkinVertices = [&]()
        {
            TSet<int32> Vertices;
            for (int32 Id : Region.InitialTriangles)
            {
                const auto Tri = Solid.GetTriangle(Id);
                for (int32 K=0; K<3; ++K) Vertices.Add(Tri[K]);
            }
            return Vertices;
        };
        // The inset projects onto triangle chords. Put its new lip and skin
        // back on the actual course before separating them. The boundary
        // fitted against the wall stays untouched.
        if (Pane.Axis==2)
        {
            const double Inner = Wall.Circle ? Wall.Circle->Grid.Radius(Wall.Circle->Slot.Ring)
                : Wall.Cell.RadiusMeters*100.;
            const double Radius = Inner+(100.-Thickness)*(Pane.Depth/1000.)+(Sign>0. ? Thickness : 0.);
            for (int32 V : SkinVertices())
            {
                const FVector P = Solid.GetVertex(V)+Brick.Center;
                FVector AxisPoint = Frame.GetLocation();
                if (Wall.Circle)
                {
                    const auto& G = Wall.Circle->Grid;
                    AxisPoint = G.Point(0.,0.,(P-G.Origin).Dot(G.Axis));
                }
                const double R = Wall.Circle ? RingRadius(Wall.Circle->Grid,P) : (P-AxisPoint).Length();
                if (R<=UE_DOUBLE_SMALL_NUMBER) return false;
                Solid.SetVertex(V,AxisPoint-Brick.Center+(P-AxisPoint)*(Radius/R));
            }
        }
        // Moving the shared inset loop alone bevels the entire frame face.
        // Disconnect it so the front of the frame keeps its full width.
        TArray<FDynamicMeshEditor::FLoopPairSet> Loops;
        if (!Editor.DisconnectTriangles(Region.InitialTriangles,Loops,false) || Loops.IsEmpty()) return false;
        for (int32 V : SkinVertices())
        {
            const FVector Point = Solid.GetVertex(V);
            Solid.SetVertex(V,Point-NormalAt(Point)*(Sign*Recess));
        }
        for (const auto& Loop : Loops)
        {
            FDynamicMeshEditResult Return;
            if (!Editor.StitchVertexLoopsMinimal(Loop.InnerVertices,Loop.OuterVertices,Return)) return false;
        }
    }
    if (!Solid.IsClosed()) return false;
    for (bool bGlass : {true,false})
    {
        for (int32 Id : Solid.TriangleIndicesItr())
        {
            const auto* Side = Glass.Find(Id);
            if ((Side!=nullptr)!=bGlass) continue;
            const auto T = Solid.GetTriangle(Id);
            const FVector A = Solid.GetVertex(T.A), B = Solid.GetVertex(T.B), C = Solid.GetVertex(T.C);
            const FVector N = -BrickNormal(A,B,C);
            if (N.IsZero()) return false;
            const FVector Axis = FMath::Abs(N.Z)>.7 ? FVector::ForwardVector : FVector::UpVector;
            const FVector U = Axis.Cross(N).GetSafeNormal();
            const int32 Start = Brick.Vertices.Num();
            Brick.Triangle(A+Brick.Center,B+Brick.Center,C+Brick.Center,U,N.Cross(U),Brick.Center);
            if (Side && Pane.Axis==2 && Brick.Vertices.Num()>Start)
                ShadePaneTriangle(Brick,Wall,Start,*Side);
        }
        if (bGlass) Brick.GlassCorners = Brick.Vertices.Num();
    }
    Brick.FrameMaterial = Pane.FrameMaterial;
    return Brick.GlassCorners>0 && Brick.GlassCorners<Brick.Vertices.Num();
}

static bool BuildDoor(FArchitectBrickMesh& Brick, const FArchitectBlockTarget& Target)
{
    FArchitectDoor D;
    if (!D.Fit(Target)) return false;
    Brick.bDoor = Brick.bFitted = true;
    Brick.FrameMaterial = Target.VolumeFit->Pane->FrameMaterial;
    const auto Box = [&](FVector Center, double Width, double Depth, double Height)
    {
        const FVector Axis[] = {D.Across,D.Normal,D.Up};
        const double Size[] = {Width*.5,Depth*.5,Height*.5};
        for (int32 I=0; I<3; ++I)
        {
            const int32 J=(I+1)%3, K=(I+2)%3;
            for (double Sign : {-1.,1.})
            {
                const FVector P=Center+Axis[I]*(Size[I]*Sign);
                const FVector A=Axis[J]*(Size[J]*Sign), B=Axis[K]*Size[K];
                Brick.Triangle(P-A-B,P-A+B,P+A+B,Axis[J],Axis[K],D.Center);
                Brick.Triangle(P-A-B,P+A+B,P+A-B,Axis[J],Axis[K],D.Center);
            }
        }
    };
    Box(D.Pivot()+D.Across*(D.Length()*.5),D.Length(),1.,D.LeafHeight());
    Brick.GlassCorners = Brick.Vertices.Num();
    if (D.Border)
    {
        for (double Side : {-1.,1.})
        {
            const auto Jamb = D.Center+D.Across*(Side*.5*(D.Width-D.Border))-D.Up*(D.Border*.5);
            if (D.bPocket && Side<0.)
            {
                // Leave a central slot for the 1 cm leaf plus running clearance.
                for (double Face : {-1.,1.})
                    Box(Jamb+D.Normal*(Face*1.625),D.Border,1.75,D.Height-D.Border);
            }
            else Box(Jamb,D.Border,5.,D.Height-D.Border);
        }
        Box(D.Center+D.Up*((D.Height-D.Border)*.5),D.Width,5.,D.Border);
    }
    const FVector Base = D.Pivot()-D.Up*(D.LeafHeight()*.5);
    if (D.bPocket)
    {
        // Show the track on the same projection used for swing arcs.
        Brick.Edges.Emplace(Base+D.Across*D.Length(),Base-D.Across*D.Travel());
        return true;
    }
    for (double Side : {-1.,1.})
    {
        FVector Last = Base+D.Across*D.Length();
        for (int32 I=1; I<=18; ++I)
        {
            const FVector Tip = Base+D.Across.RotateAngleAxis(Side*5.*I,D.Up)*D.Length();
            Brick.Edges.Emplace(Last,Tip);
            Last = Tip;
        }
        Brick.Edges.Emplace(Base,Last);
    }
    return true;
}

static bool BuildPane(FArchitectBrickMesh& Brick, const FArchitectBlockTarget& Target, const FArchitectPane& Pane)
{
    if (Pane.Cells.IsEmpty() || Pane.Cells.Num()>FArchitectPane::MaxCells || Pane.Axis<0 || Pane.Axis>2
        || Pane.Depth<0 || Pane.Depth>1000) return false;
    const auto& Sources = Target.VolumeFit->Sources;
    const auto& Wall = Sources.IsEmpty() ? Target : Sources[0].Parent;
    if (!Sources.IsEmpty() && Sources.Num()!=Pane.Cells.Num()) return false;
    TSet<FArchitectCell> Cells;
    for (const auto& C : Pane.Cells)
    {
        if (!Pane.ContainsSlot(Wall,C) || Cells.Contains(C)) return false;
        Cells.Add(C);
    }
    if (Pane.Hinge!=INDEX_NONE) return BuildDoor(Brick,Target);
    const double Thickness = Pane.FrameMaterial.IsNone() ? 1. : 5.;
    FDynamicMesh3 Opening;
    if (Pane.Axis!=2 && Sources.IsEmpty())
    {
        FArchitectBrickMesh Skin;
        Skin.Center = Brick.Center;
        for (const auto& C : Pane.Cells) BuildCell(Skin,C,Wall.CellGrid ? &*Wall.CellGrid : nullptr,&Cells);
        Opening = WeldTriangles(Skin.Indices.Num(),[&](int32 I){ return Skin.Vertices[Skin.Indices[I]]; });
        if (!Opening.IsClosed() || !SliceFixture(Opening,Pane,Wall,Brick.Center,Thickness)) return false;
    }
    else if (Pane.Axis!=2 && CylinderVoid(Target,Brick.Center,Opening))
    {
        if (!SliceFixture(Opening,Pane,Wall,Brick.Center,Thickness)) return false;
    }
    else for (int32 I=0; I<Pane.Cells.Num(); ++I)
    {
        const auto Slot = Wall.AtSlot(Pane.Cells[I]);
        FDynamicMesh3 Piece;
        if (Pane.Axis==2 && !ShellSection(Piece,Slot,Brick.Center,Pane.Depth/1000.,Thickness)) return false;
        if (!Sources.IsEmpty())
        {
            const auto& S = Sources[I];
            if (!(S.Parent==Slot)) return false;
            if (Pane.Axis!=2 || !S.Strokes.IsEmpty() || S.Parent.VolumeFit || S.Parent.ParentFaces)
            {
                FArchitectBrickMesh Part;
                if (!RemovedPart(Part,S)) return false;
                const FVector Delta = Part.Center-Brick.Center;
                auto Void = WeldTriangles(Part.Indices.Num(),[&](int32 J){ return Part.Vertices[Part.Indices[J]]+Delta; });
                if (!Void.IsClosed()) return false;
                if (Pane.Axis==2)
                {
                    if (!CombineSolids(Piece,Void,FMeshBoolean::EBooleanOp::Intersect)) return false;
                }
                else
                {
                    Piece = MoveTemp(Void);
                    if (!SliceFixture(Piece,Pane,Wall,Brick.Center,Thickness)) return false;
                }
            }
        }
        if (!Piece.TriangleCount() || !Piece.IsClosed()) return false;
        if (!Opening.TriangleCount()) Opening = MoveTemp(Piece);
        else if (!CombineSolids(Opening,Piece,FMeshBoolean::EBooleanOp::Union)) return false;
    }
    if (!Opening.IsClosed() || !Opening.TriangleCount()) return false;
    FMeshConnectedComponents Components(&Opening);
    Components.FindConnectedTriangles();
    if (Components.Num()!=1) return false;
    if (Pane.FrameMaterial.IsNone())
    {
        WriteCut(Brick,Opening,nullptr);
        if (Pane.Axis==2)
            for (int32 I=0; I<Brick.Vertices.Num(); I+=3) ShadePaneTriangle(Brick,Wall,I);
    }
    else if (!FrameWindow(Brick,Opening,Wall,Pane,Thickness)) return false;
    Brick.bFitted = true;
    return true;
}

static bool BuildFittedCell(FArchitectBrickMesh& Brick, const FArchitectBlockTarget& Target)
{
    Brick.Center = Target.Center();
    if (Target.VolumeFit && Target.VolumeFit->Pane)
        return BuildPane(Brick,Target,*Target.VolumeFit->Pane);
    if (Target.Circle)
    {
        if (!Target.Circle->Grid.IsValidLayer(Target.Circle->Slot.Layer))
        {
            return false;
        }
        BuildWedge(Brick, *Target.Circle);
        if (Target.ParentFaces)
        {
            const auto& Faces = *Target.ParentFaces;
            const auto& G = Target.Circle->Grid;
            const double Middle = (Target.Circle->Slot.Layer + .5) * G.CourseCm;
            // Project shared vertices identically. This works even when a
            // parent face crosses the original end of a cylinder course.
            auto Aligned = WeldTriangles(Brick.Indices.Num(), [&](int32 I)
            {
                const FVector P = Brick.Vertices[Brick.Indices[I]] + Brick.Center;
                return Faces.Project(P,G.Axis,(P-G.Origin).Dot(G.Axis)>Middle) - Brick.Center;
            });
            if (!Aligned.IsClosed() || !Aligned.TriangleCount()) return false;
            MarkRingFaces(Aligned,Brick,G);
            for (int32 V : Aligned.VertexIndicesItr())
            {
                const FVector P = Aligned.GetVertex(V) + Brick.Center;
                if ((Faces.Project(P,G.Axis,true)-Faces.Project(P,G.Axis,false)).Dot(G.Axis) <= 0.) return false;
            }
            // Intersect with the *same* faceted boundary the cutter used.
            // Inner courses already inside it retain all of their geometry.
            auto Rim = Faces.Rim.RelativeTo(Brick.Center);
            Rim.Radius *= -1.;
            TArray<int8> Sources;
            if (!RoundBoolean(Aligned,Rim,&Sources,true)) return false;
            const FArchitectCutVolume Volume(Rim);
            WriteCut(Brick,Aligned,nullptr,&Volume,Sources,&G);
            Brick.bFitted = true;
        }
    }
    else
    {
        BuildCell(Brick, Target.Cell, Target.CellGrid ? &*Target.CellGrid : nullptr);
    }
    if (!Target.VolumeFit) return true;
    // Form the exact local void before clipping a guide cell to it. Never
    // intersect individual sides independently or flatten a curved parent.
    FDynamicMesh3 Void;
    bool bRadialCourse = true;
    double CoreEquator = 0.;
    const bool bSharedCylinder = CylinderVoid(Target, Brick.Center, Void);
    if (bSharedCylinder) bRadialCourse = Target.Circle->Grid.bPlanetFollowing;
    for (const auto& Source : Target.VolumeFit->Sources)
    {
        if (bSharedCylinder) break;
        const auto Course = Target.ParentCourse(Source.Parent);
        if (Course)
        {
            if (Target.Circle && *Course != Target.Circle->Slot.Layer) continue;
            if (Target.CellGrid && Target.Cell.RadiusMeters && ((*Course>=0)!=(Target.Cell.Center().Z>0.))) continue;
        }
        else bRadialCourse = false;
        FArchitectBrickMesh Part;
        if (!RemovedPart(Part,Source)) return false;
        if (!Part.Bounds.Intersect(Brick.Bounds)) continue;
        // The core spans both hemispheres. Only the upper course extends
        // below the tangent plane. Including the bottom of a lower course
        // here would move the shared edge by an entire block.
        if (Course && *Course >= 0 && Target.CellGrid && !Target.Cell.RadiusMeters)
        {
            const FVector Up = Target.CellGrid->BodyFromGrid.GetUnitAxis(EAxis::Z);
            for (const FVector& V : Part.Vertices)
                CoreEquator = FMath::Min(CoreEquator,Up.Dot(V+Part.Center-Brick.Center)-.001);
        }
        // A plane aligned to a planet slot already has the exact same
        // boundary. Keep the parent's remainder without intersecting
        // two coincident copies of every face.
        if (Target.VolumeFit->Sources.Num()==1 && Source.bWhole && !Source.Parent.GridId().IsValid()
            && Target.CellGrid && !Target.CellGrid->bSphere && Target.Cell==Source.Parent.Cell
            && Target.CellGrid->BodyFromGrid.Equals(FTransform::Identity))
        {
            Brick = MoveTemp(Part);
            Brick.bFitted = true;
            return true;
        }
        const FVector Offset = Part.Center-Brick.Center;
        auto Removed = WeldTriangles(Part.Indices.Num(),[&](int32 I){ return Part.Vertices[Part.Indices[I]] + Offset; });
        if (!Removed.IsClosed()) return false;
        if (!Void.TriangleCount()) Void = MoveTemp(Removed);
        else if (!CombineSolids(Void,Removed,FMeshBoolean::EBooleanOp::Union)) return false;
    }
    if (!Void.TriangleCount()) return false;
    auto Cell = WeldTriangles(Brick.Indices.Num(),[&](int32 I){ return Brick.Vertices[Brick.Indices[I]]; });
    if (!Cell.IsClosed()) return false;
    if (bRadialCourse && Target.Circle)
    {
        // A planet-following course owns one spherical shell. A flat cap
        // at the pole cuts short of the shell away from the pole. Extend
        // the side rays through the void and let its real faces close it.
        const auto& G = Target.Circle->Grid;
        const double Bottom = Target.Circle->Slot.Layer*G.CourseCm;
        const double Top = Bottom+G.CourseCm;
        double Near = Bottom, Far = Top;
        for (int32 V : Void.VertexIndicesItr())
        {
            const double Height = G.Axis.Dot(Void.GetVertex(V)+Brick.Center-G.Origin);
            Near = FMath::Min(Near,Height-.001);
            Far = FMath::Max(Far,Height+.001);
        }
        for (int32 V : Cell.VertexIndicesItr())
        {
            const FVector Point = Cell.GetVertex(V)+Brick.Center;
            const double Height = G.Axis.Dot(Point-G.Origin);
            const double End = Height < (Bottom+Top)*.5 ? Near : Far;
            Cell.SetVertex(V,Point*((G.Axis.Dot(G.Origin)+End)/G.Axis.Dot(Point))-Brick.Center);
        }
    }
    // A sphere course and a cutter use independent tessellations. Give the
    // coincident skin to the original cutter, keeping angular edges fixed.
    if (Target.CellGrid && Target.CellGrid->bSphere)
    {
        const FVector O = Target.CellGrid->Point(FVector::ZeroVector)-Brick.Center;
        if (bRadialCourse)
        {
            // The equator of a level sphere touches the parent shell only
            // at the pole. Keep each meridian fixed while continuing its
            // equatorial edge through the curved parent boundary. The core
            // shares those vertices with layer one on both sides.
            const FVector Up = Target.CellGrid->BodyFromGrid.GetUnitAxis(EAxis::Z);
            const double Sign = Target.Cell.RadiusMeters ? FMath::Sign(Target.Cell.Center().Z) : 1.;
            double Edge = CoreEquator;
            if (Target.Cell.RadiusMeters)
                for (int32 V : Void.VertexIndicesItr())
                    Edge = FMath::Min(Edge,Sign*Up.Dot(Void.GetVertex(V)-O)-.001);
            for (int32 V : Cell.VertexIndicesItr())
            {
                const FVector Ray = Cell.GetVertex(V)-O;
                if (FMath::Abs(Up.Dot(Ray))>.0001 || !Edge) continue;
                const double R = Ray.Length();
                if (FMath::Abs(Edge)>=R) return false;
                Cell.SetVertex(V,O+Ray.GetSafeNormal()*FMath::Sqrt(R*R-Edge*Edge)+Up*(Sign*Edge));
            }
        }
        for (const auto& Source : Target.VolumeFit->Sources)
        {
            if (Source.bWhole) continue;
            const auto* Rim = Source.Strokes.Last().Sides.FindByPredicate([&](const auto& Side)
            {
                return Side.Radius && Side.Axis.IsZero() && (Side.Origin+Source.Parent.Center()).Equals(O+Brick.Center,.01);
            });
            if (!Rim) continue;
            const auto& Side = *Rim;
            for (int32 V : Cell.VertexIndicesItr())
            {
                const FVector Ray = Cell.GetVertex(V)-O;
                if (FMath::IsNearlyEqual(Ray.Length(),FMath::Abs(Side.Radius),.01))
                    Cell.SetVertex(V,Cell.GetVertex(V)-Ray.GetSafeNormal()*FMath::Sign(Side.Radius)*(2.*SphereToleranceCm));
            }
            break;
        }
    }
    // MeshBoolean welds the split boundary onto its first operand. Keep
    // the shared wall as the reference at radial seams. The wedge caps
    // extend past that wall and must not determine the final surface.
    if (bSharedCylinder && bRadialCourse) Swap(Cell,Void);
    if (!CombineSolids(Cell,Void,FMeshBoolean::EBooleanOp::Intersect)) return false;
    FMeshConnectedComponents Components(&Cell);
    Components.FindConnectedTriangles();
    if (Components.Num()!=1) return false;
    WriteCut(Brick,Cell,nullptr);
    Brick.bFitted = true;
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectCylinderSkinTest, "Catalyst.Architect.Blocks.CylinderSkin",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectCylinderSkinTest::RunTest(const FString&)
{
    const FVector Axis = FVector(-.4,.5,.7).GetSafeNormal();
    const FVector Ray = Axis.Cross(FVector::UpVector).GetSafeNormal();
    for (bool bFollowing : {false,true})
    {
        const FArchitectCircleGrid G{FGuid::NewGuid(),Axis*137400.+Ray*12.,Axis,Ray,138.3216,{},bFollowing,{}};
        // Check both sides of the seam and the course above the glazing.
        for (int32 Sector : {0,3,G.Sectors(1,3)-1})
        {
            FArchitectBlockTarget Target{};
            Target.Circle = FArchitectCircleTarget{G,{1,Sector,3}};
            FArchitectBrickMesh Mesh;
            if (!TestTrue(TEXT("Cylinder course"),BuildFittedCell(Mesh,Target))) return false;
            for (bool bTrim : {false,true})
            {
                if (bTrim && !TestTrue(TEXT("Trim through course"),
                    TrimBrick(Mesh,Target,FArchitectCut(FPlane(FVector::ZeroVector,Axis))))) return false;
                int32 Inner = 0, Outer = 0, Flat = 0;
                bool bCorrect = true;
                for (int32 I=0; I<Mesh.Vertices.Num(); I+=3)
                {
                    const FVector Face = BrickNormal(Mesh.Vertices[I],Mesh.Vertices[I+1],Mesh.Vertices[I+2]);
                    bCorrect &= Mesh.FaceNormal(I).Equals(Face,1.e-6);
                    for (int32 K=I; K<I+3; ++K)
                    {
                        const FVector P = Mesh.Center+Mesh.Vertices[K];
                        // Undo planetary spread at this height before computing
                        // the circumferential tangent of an offset ring.
                        const double Scale = bFollowing ? P.Dot(Axis)/(G.Origin.Dot(Axis)+G.CourseCm) : 1.;
                        const FVector Around = Axis.Cross(P/Scale-G.Origin);
                        const FVector N = Around.Cross(bFollowing ? P : Axis).GetSafeNormal();
                        const double Dot = N.Dot(Face);
                        if (FMath::Abs(Dot)<.9)
                        {
                            ++Flat;
                            bCorrect &= Mesh.Normals[K].Equals(Face,1.e-6);
                            continue;
                        }
                        if (Dot>0.) ++Outer; else ++Inner;
                        bCorrect &= Mesh.Normals[K].Equals(N*FMath::Sign(Dot),1.e-6)
                            && Mesh.Tangents[K].TangentX.IsUnit()
                            && FMath::Abs(N.Dot(Mesh.Tangents[K].TangentX))<1.e-6;
                    }
                }
                TestTrue(*FString::Printf(TEXT("Smooth walls, sharp ends, geometric contacts (following %d, sector %d, trim %d)"),
                    bFollowing,Sector,bTrim), Inner && Outer && Flat && bCorrect);
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectFixtureTest, "Catalyst.Architect.Blocks.FixtureSection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectFixtureTest::RunTest(const FString&)
{
    const FTransform Frame(FRotator(17.,34.,-9.),FVector(120300.,-58000.,6100.));
    for (int32 Kind=0; Kind<4; ++Kind)
    {
        FArchitectBlockTarget Wall{};
        auto Fit = MakeShared<FArchitectVolumeFit>();
        auto& Pane = Fit->Pane.Emplace();
        Pane.Axis = Kind==0 ? 1 : 2;
        if (Kind==2)
        {
            Wall.Circle = FArchitectCircleTarget{FArchitectCircleGrid{FGuid::NewGuid(),FVector(0,0,137400.),
                FVector::UpVector,FVector::ForwardVector,110.,{},true,{}},{1,0,1}};
            Pane.Cells = {{1,0,1,0},{1,7,1,0}};
        }
        else
        {
            Wall.CellGrid = FArchitectSurveyCellGrid{FGuid::NewGuid(),Frame,{},Kind==1,{}};
            Wall.Cell = Kind==1 ? FArchitectCell{0,1,0,0} : FArchitectCell{0,1374,1198,1600};
            Pane.Cells.Add(Wall.Cell);
            if (Kind<2) { auto C=Wall.Cell; ++C.U; Pane.Cells.Add(C); }
        }
        FArchitectBlockTarget Target = Wall;
        if (Kind==3)
        {
            Target.CellGrid->Id = FGuid::NewGuid();
            FArchitectCutVolume Cut;
            Cut.Sides.Add(FArchitectCut(FPlane(FVector::ZeroVector,Frame.GetUnitAxis(EAxis::Y))));
            Cut.Sides.Add(FArchitectCut(FPlane(FVector::ZeroVector,Frame.GetUnitAxis(EAxis::Z))));
            Fit->Sources.Add({FGuid::NewGuid(),Wall,{Cut}});
        }
        Target.VolumeFit = Fit;
        for (int32 D : {0,239,500,1000})
        {
            const auto C = Wall.Cell;
            const double T = D/1000.;
            const auto Point = Wall.Circle ? Wall.Circle->Grid.Point(Wall.Circle->Grid.Radius(1)+100.*T,.06,150.)
                : Frame.TransformPosition(C.Point(C.U+.5,C.V+(Kind==0 ? T : .5),100.*(C.RadiusMeters+(Kind==0 ? .5 : T))));
            Pane.Depth = Pane.AimDepth(Point,-1,&Wall);
            TestEqual(TEXT("Local aim through wall"),Pane.Depth,D);
            FArchitectBrickMesh Mesh;
            const FString Label = FString::Printf(TEXT("Section kind %d at %d"),Kind,D);
            if (!TestTrue(*Label, BuildFittedCell(Mesh,Target))) continue;
            TestTrue(TEXT("Watertight"),WeldTriangles(Mesh.Indices.Num(),[&](int32 J)
                { return Mesh.Vertices[Mesh.Indices[J]]; }).IsClosed());
            TestEqual(TEXT("Bill wall slots"), Target.PaneUnits(),Kind==3 ? 1 : 2);
            const auto CheckShading = [&](const FArchitectBrickMesh& Glass)
            {
                int32 Front = 0, Back = 0;
                bool bSmooth = true, bSharp = true;
                TMap<FVector,FVector> Corners;
                for (int32 I=0; I<Glass.Vertices.Num(); I+=3)
                {
                    const auto& V = Glass.Vertices;
                    const FVector Face = BrickNormal(V[I],V[I+1],V[I+2]);
                    const bool bFrame = Glass.GlassCorners && I>=Glass.GlassCorners;
                    for (int32 K=I; K<I+3; ++K)
                    {
                        const FVector P = V[K]+Glass.Center;
                        FVector N = (P-Frame.GetLocation()).GetSafeNormal();
                        if (Wall.Circle)
                        {
                            const auto& G = Wall.Circle->Grid;
                            const FVector Around = G.Axis.Cross(P-G.Origin);
                            N = Around.Cross(G.bPlanetFollowing ? P : G.Axis).GetSafeNormal();
                        }
                        const double Dot = N.Dot(Face);
                        if (bFrame || Pane.Axis!=2 || FMath::Abs(Dot)<.95)
                        {
                            bSharp &= Glass.Normals[K].Equals(Face,1.e-5);
                            continue;
                        }
                        if (Dot>0.) ++Front; else ++Back;
                        const auto& Shared = Corners.FindOrAdd(V[K],Glass.Normals[K]);
                        bSmooth &= Shared.Equals(Glass.Normals[K],1.e-6)
                            && FMath::Abs(Glass.Normals[K].Dot(N))>1.-1.e-6
                            && Glass.Tangents[K].TangentX.IsUnit()
                            && FMath::Abs(Glass.Tangents[K].TangentX.Dot(N))<1.e-6;
                    }
                }
                TestTrue(*(Label+TEXT(" continuous inner and outer glass normals")),
                    bSmooth && (Pane.Axis!=2 || (Front && Back)));
                TestTrue(*(Label+TEXT(" crisp rim, frame and planar faces")),bSharp);
            };
            CheckShading(Mesh);
            Pane.FrameMaterial = TEXT("GraniteBlock");
            FArchitectBrickMesh Window;
            if (TestTrue(*(Label+TEXT(" framed")),BuildFittedCell(Window,Target)))
            {
                TestTrue(TEXT("Two finishes"),Window.GlassCorners>0 && Window.GlassCorners<Window.Indices.Num());
                CheckShading(Window);
                // Every corner along the glazing perimeter must have a
                // 2 cm frame edge running straight out to its own face.
                TSet<FVector> Glazing;
                for (int32 I=0; I<Window.GlassCorners; ++I) Glazing.Add(Window.Vertices[I]);
                const FVector Plane = Pane.Axis==2 ? FVector::ZeroVector : SectionNormal(Pane,Frame);
                TSet<FVector> Rim, Returns;
                int32 Front = 0, Back = 0;
                for (int32 I=Window.GlassCorners; I<Window.Vertices.Num(); I+=3)
                {
                    for (int32 K=0; K<3; ++K)
                    {
                        const FVector A = Window.Vertices[I+K];
                        if (!Glazing.Contains(A)) continue;
                        Rim.Add(A);
                        // Measure the rebate geometrically, independently of
                        // the shading normal of any incident cut triangle.
                        const FVector P = A+Window.Center;
                        FVector Axis = Plane;
                        double Side = Plane.Dot(P-Frame.GetLocation())-(.5-T)*5.;
                        if (Wall.Circle)
                        {
                            const auto& G = Wall.Circle->Grid;
                            Axis = (P-G.Point(0.,0.,(P-G.Origin).Dot(G.Axis))).GetSafeNormal();
                            Side = RingRadius(G,P)-G.Radius(Wall.Circle->Slot.Ring)-95.*T-2.5;
                        }
                        else if (Pane.Axis==2)
                        {
                            Axis = (P-Frame.GetLocation()).GetSafeNormal();
                            Side = (P-Frame.GetLocation()).Length()-C.RadiusMeters*100.-95.*T-2.5;
                        }
                        if (FMath::Abs(FMath::Abs(Side)-.5)>.01) continue;
                        for (int32 J=0; J<3; ++J)
                        {
                            const FVector Edge = Window.Vertices[I+J]-A;
                            if (!Edge.Equals(Axis*(2.*FMath::Sign(Side)),1.e-6)) continue;
                            Returns.Add(A);
                            if (Side>0.) ++Front; else ++Back;
                        }
                    }
                }
                TestTrue(*FString::Printf(TEXT("%s square 2 cm returns on both sides (%d/%d corners, %d front, %d back)"),
                    *Label,Returns.Num(),Rim.Num(),Front,Back),
                    Front && Back && Rim.Num()==Returns.Num());
                TestTrue(TEXT("Closed window"),WeldTriangles(Window.Indices.Num(),[&](int32 J)
                    { return Window.Vertices[Window.Indices[J]]; }).IsClosed());
            }
            Pane.FrameMaterial = NAME_None;
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectPaneTest, "Catalyst.Architect.Blocks.Pane",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectPaneTest::RunTest(const FString&)
{
    for (int32 Face=0; Face<6; ++Face)
    for (int32 Axis=0; Axis<2; ++Axis)
    {
        FArchitectBlockTarget Target{};
        auto Fit = MakeShared<FArchitectVolumeFit>();
        Target.VolumeFit = Fit;
        auto& Pane = Fit->Pane.Emplace();
        Pane.Axis = Axis;
        Target.Cell = {Face,1374,1198,1600};
        for (int32 I=0; I<4; ++I)
            Pane.Cells.Add({Face,1374+I/2,1198+Axis*(I%2),1600+(1-Axis)*(I%2)});
        const auto& C = Target.Cell;
        for (int32 D : {0,250,500,1000})
        {
            const double T = D/1000.;
            Pane.Depth = Pane.AimDepth(C.Point(C.U+(Axis ? .5 : T),C.V+(Axis ? T : .5),137500.));
            TestEqual(TEXT("Canonical depth"),Pane.Depth,D);
            FArchitectBrickMesh Sheet;
            if (!TestTrue(TEXT("Four-cell pane"),BuildFittedCell(Sheet,Target))) return false;
            const auto Mesh = WeldTriangles(Sheet.Indices.Num(),[&](int32 J){ return Sheet.Vertices[Sheet.Indices[J]]; });
            TestTrue(TEXT("Closed pane collision"),Mesh.IsClosed());
            for (const auto& V : Sheet.Vertices)
            {
                const FVector P = V + Sheet.Center;
                const double A = Pane.Boundary(false).PlaneDot(P), B = -Pane.Boundary(true).PlaneDot(P);
                TestTrue(TEXT("One cm inside reveal"),A>=-.001 && B>=-.001 && FMath::Abs(A*(1-T)-B*T)<=1.001);
            }
            // The aim references the outside of the frame. At either snap
            // the nearest stone face is flush and the glass is 2 cm in.
            Pane.FrameMaterial = TEXT("GraniteBlock");
            FArchitectBrickMesh Window;
            if (!TestTrue(TEXT("Four-cell framed window"),BuildFittedCell(Window,Target))) return false;
            Pane.FrameMaterial = NAME_None;
            FInterval1d FrameDepth, GlassDepth;
            for (int32 I=0; I<Window.Vertices.Num(); ++I)
            {
                const FVector P = Window.Vertices[I]+Window.Center;
                const double Z = FMath::Lerp(Pane.Boundary(false).PlaneDot(P),Pane.Boundary(true).PlaneDot(P),T);
                (I<Window.GlassCorners ? GlassDepth : FrameDepth).Contain(Z);
            }
            TestTrue(TEXT("5 cm frame aligned to the targeted section"),
                FMath::Abs(FrameDepth.Min+5.*T)<.001 && FMath::Abs(FrameDepth.Max-5.*(1.-T))<.001);
            TestTrue(TEXT("1 cm sheet centred between the two frame faces"),
                FMath::Abs(GlassDepth.Min-FrameDepth.Min-2.)<.001 && FMath::Abs(FrameDepth.Max-GlassDepth.Max-2.)<.001);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectRadialInfillTest, "Catalyst.Architect.Blocks.RadialInfill",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectRadialInfillTest::RunTest(const FString&)
{
    // FirstPlanet, face 4. Sector 23 crosses the source seam in both rings.
    const FQuat Q = FQuat(-.060500626783,.095413552919,.993580481599,-.005809876363).GetNormalized();
    const FArchitectCircleGrid Grid{FGuid::NewGuid(), FVector(-16076.6445,25029.1288,129117.5209),
        Q.GetAxisZ(), Q.GetAxisX(), 500.7855, FIntPoint::ZeroValue, true, {}};
    auto Fit = MakeShared<FArchitectVolumeFit>();
    const auto Add = [&](int32 U, FVector Local)
    {
        auto& S = Fit->Sources.AddDefaulted_GetRef();
        S.Parent.Cell = {4,1326,U,1226};
        S.Piece = FGuid::NewGuid();
        S.Strokes.Add(FArchitectCutVolume(FArchitectCut(Local,
            FVector(-.12133316568355419,.1888990853975334,.9744718561565451),500.7855327399625)));
    };
    Add(896,FVector(-11.564604283615163,-486.56546054952196,92.87964538371011));
    Add(897,FVector(-135.8656626170166,-489.51283294030253,77.97404819822307));
    FArchitectBlockTarget Target{};
    Target.VolumeFit = Fit;
    double Volume = 0.;
    for (int32 Ring : {5,6})
    // The inner ring also reaches sector 21 at the right reveal.
    for (int32 Sector = Ring==5 ? 21 : 22; Sector<=24; ++Sector)
    {
        Target.Circle = FArchitectCircleTarget{Grid,{Ring,Sector,1}};
        const FString Label = FString::Printf(TEXT("Ring %d sector %d"),Ring,Sector);
        FArchitectBrickMesh Part;
        if (!TestTrue(*Label,BuildFittedCell(Part,Target))) continue;
        const auto Mesh = WeldTriangles(Part.Indices.Num(),[&](int32 I){ return Part.Vertices[Part.Indices[I]]; });
        TestTrue(*(Label+TEXT(" closed after writing")),Mesh.IsClosed() && Mesh.TriangleCount()>0);
        Volume += FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Mesh).X);
    }
    FDynamicMesh3 Opening;
    if (TestTrue(TEXT("Common cylindrical opening"),CylinderVoid(Target,Grid.Origin,Opening)))
    {
        const double Expected = FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Opening).X);
        TestTrue(*FString::Printf(TEXT("Fitted volume %.5f of %.5f cm3"),Volume,Expected),
            FMath::IsNearlyEqual(Volume,Expected,Expected*1.e-6));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectGlazingFitTest, "Catalyst.Architect.Blocks.GlazingFit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectGlazingFitTest::RunTest(const FString&)
{
    // FirstPlanet window, in saved source order. The cylinder crosses
    // sixteen cells. Two had no remaining stone after the cut.
    const FQuat Q = FQuat(.804488857852,.585804645160,-.051179967282,-.083732946028).GetNormalized();
    const FArchitectCircleGrid Grid{FGuid::NewGuid(), FVector(124600.5653,-51622.8416,-26758.9489),
        Q.GetAxisZ(), Q.GetAxisX(), 112.8028, FIntPoint(0,-90), false, {}};
    auto Fit = MakeShared<FArchitectVolumeFit>();
    const auto Source = [&](int32 R, int32 U, FVector Local = FVector::ZeroVector)
    {
        auto& S = Fit->Sources.AddDefaulted_GetRef();
        S.Piece = FGuid::NewGuid();
        S.Parent.Cell = {0,R,U,1600};
        S.bWhole = Local.IsZero();
        if (!S.bWhole) S.Strokes.Add(FArchitectCutVolume(FArchitectCut(Local,
            FVector(-.18044972431916584,.074761519084381,-.9807388093969425),-112.80279887079469)));
    };
    Source(1374,1198,FVector(67.21184506583182,32.92107043064503,-9.856986982881892));
    Source(1374,1200,FVector(24.25056909283157,-70.83472200085787,-9.861667383220208));
    Source(1373,1198,FVector(157.8013747026045,-4.654983806733455,-29.389301154196403));
    Source(1376,1198,FVector(-113.96721420769806,108.07317890540888,29.207641359744855));
    Source(1375,1201,FVector(-87.84574708372412,-85.28863447572989,9.661525453099784));
    Source(1373,1200,FVector(114.87135465973094,-108.33529003058072,-29.393978149367683));
    Source(1375,1198,FVector(-23.377684570926036,70.49712466803066,9.675327188430458));
    Source(1376,1199,FVector(-135.48601554660084,56.13275595278633,29.207556574133662));
    Source(1374,1199);
    Source(1375,1197,FVector(-1.8607395279178007,122.37390488753539,9.67090204817589));
    Source(1375,1200,FVector(-66.37021647406792,-33.33415397114224,9.670643382926585));
    Source(1373,1199,FVector(136.3294723132165,-56.48220569226196,-29.389385755021294));
    Source(1375,1199);
    Source(1374,1201,FVector(2.7906513734739775,-122.751431163754,-9.870778684235802));
    Source(1374,1197,FVector(88.7131471099064,84.7601357972152,-9.861408906023428));
    Source(1376,1200,FVector(-156.99100204098073,4.1664140585801555,29.202954149076447));
    FArchitectBlockTarget Target{};
    Target.VolumeFit = Fit;
    double Volume = 0.;
    for (int32 I=-1; I<8; ++I)
    {
        Target.Circle = FArchitectCircleTarget{Grid,{I<0?0:1,FMath::Max(I,0),4}};
        FArchitectBrickMesh Part;
        if (!TestTrue(*FString::Printf(TEXT("Fit window sector %d"),I),BuildFittedCell(Part,Target))) continue;
        const auto Mesh = WeldTriangles(Part.Indices.Num(),[&](int32 J){ return Part.Vertices[Part.Indices[J]]; });
        TestTrue(TEXT("Closed glass solid"),Mesh.IsClosed());
        Volume += FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Mesh).X);
    }
    Target.Circle = FArchitectCircleTarget{Grid,{0,0,4}};
    auto& Pane = Fit->Pane.Emplace();
    Pane.Axis = 1;
    for (const auto& S : Fit->Sources) Pane.Cells.Add(S.Parent.Cell);
    TestEqual(TEXT("Partial and wholly removed cells billed once"),Target.PaneUnits(),16);
    for (const int32 Depth : {0,250,500,1000})
    {
        Pane.Depth = Depth;
        FArchitectBrickMesh Sheet;
        TestTrue(TEXT("Thin circular pane fits saved opening"),BuildFittedCell(Sheet,Target));
        Pane.FrameMaterial = TEXT("MarbleBlock");
        FArchitectBrickMesh Window;
        TestTrue(TEXT("Frame follows circular perimeter"),BuildFittedCell(Window,Target));
        Pane.FrameMaterial = NAME_None;
    }
    // Measured from the original wall minus the surviving sandstone, in cm³.
    TestTrue(*FString::Printf(TEXT("Glazing volume %.6f"),Volume),FMath::Abs(Volume-2378218.04057)<.1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSphereCoreFitTest, "Catalyst.Architect.Blocks.SphereCoreFit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectSphereCoreFitTest::RunTest(const FString&)
{
    // Recorded FirstPlanet projection across the -512 m seam. Both original
    // cells were completely removed, so the core and shells share one void.
    const FQuat Rotation(.722693581514,-.292144891450,.626371752385,.004876212821);
    const FVector Pole(124184.0783,-51329.0148,-29621.0558);
    FArchitectBlockTarget Target{};
    Target.CellGrid = FArchitectSurveyCellGrid{FGuid::NewGuid(),FTransform(Rotation.GetNormalized(),Pole),
        FIntPoint::ZeroValue,true,{}};
    auto Fit = MakeShared<FArchitectVolumeFit>();
    const auto Volume = [](const FArchitectBrickMesh& Mesh)
    {
        double Sum = 0.;
        const auto V = [&](int32 I) { return Mesh.Vertices[Mesh.Indices[I]]; };
        for (int32 I=0; I<Mesh.Indices.Num(); I+=3)
            Sum += V(I).Dot(V(I+1).Cross(V(I+2)));
        return FMath::Abs(Sum)/6.;
    };
    double Remaining = 0.;
    for (int32 U : {1203,1204})
    {
        FArchitectBlockTarget Parent{{0,1376,U,1559},{}};
        FArchitectBrickMesh Original;
        if (!TestTrue(TEXT("Original volume"),BuildFittedCell(Original,Parent))) return false;
        Remaining += Volume(Original);
        Fit->Sources.Add({FGuid::NewGuid(),Parent,{},true});
    }
    Target.VolumeFit = Fit;
    // A narrow eighth slot straddles the -X/-Y cube seam. Uniform face
    // samples alone miss its corner between the core and the polar cap.
    const FArchitectCell Slots[] = {{3,1,0,1},{4,1,0,0},{3,2,0,2},{3,2,1,2},{3,2,0,3},{3,2,1,3},
        {},{1,1,1,1}};
    for (const auto& Slot : Slots)
    {
        Target.Cell = Slot;
        FArchitectBrickMesh Part;
        if (!TestTrue(TEXT("Complete fitted slot"),BuildFittedCell(Part,Target))) return false;
        Remaining -= Volume(Part);
    }
    if (!TestTrue(*FString::Printf(TEXT("Core and shells recover both cells (delta %.6f cm3)"),Remaining),
        FMath::Abs(Remaining)<.001)) return false;

    // A second layer can be listed first after sorting by piece ID.
    Target.Cell = {};
    Fit->Sources.SetNum(1);
    auto Below = Fit->Sources[0];
    Below.Piece = FGuid::NewGuid();
    --Below.Parent.Cell.RadiusMeters;
    Fit->Sources.Add(Below);
    FArchitectBrickMesh UpperFirst, LowerFirst;
    if (!TestTrue(TEXT("Core across two courses"),BuildFittedCell(UpperFirst,Target))) return false;
    Fit->Sources.Swap(0,1);
    if (!TestTrue(TEXT("Core with lower course first"),BuildFittedCell(LowerFirst,Target))) return false;
    return TestTrue(TEXT("Source order preserves core volume"),
        FMath::Abs(Volume(UpperFirst)-Volume(LowerFirst))<.001);
}
#endif

static bool SameFit(const TSharedPtr<const FArchitectVolumeFit>& A, const TSharedPtr<const FArchitectVolumeFit>& B)
{
    if (A==B) return true;
    if (!A || !B || A->Sources.Num()!=B->Sources.Num() || A->Pane.IsSet()!=B->Pane.IsSet()) return false;
    if (A->Pane && (A->Pane->Axis!=B->Pane->Axis || A->Pane->Depth!=B->Pane->Depth
        || A->Pane->bPocket!=B->Pane->bPocket || A->Pane->Hinge!=B->Pane->Hinge || A->Pane->FrameMaterial!=B->Pane->FrameMaterial || A->Pane->Cells!=B->Pane->Cells)) return false;
    for (int32 I=0; I<A->Sources.Num(); ++I)
        if (A->Sources[I].Piece!=B->Sources[I].Piece || A->Sources[I].Reference()!=B->Sources[I].Reference()) return false;
    return true;
}

const FProcMeshSection* UArchitectBlockWorld::CollisionSurface(UProceduralMeshComponent& Mesh, FProcMeshSection& Scratch)
{
    if (Mesh.GetNumSections()<=1) return Mesh.GetProcMeshSection(0);
    Scratch.Reset();
    for (int32 I=0; I<Mesh.GetNumSections(); ++I)
    {
        const auto* Section = Mesh.GetProcMeshSection(I);
        if (!Section || !Section->bEnableCollision) continue;
        const uint32 Base = Scratch.ProcVertexBuffer.Num();
        Scratch.ProcVertexBuffer.Append(Section->ProcVertexBuffer);
        for (uint32 Index : Section->ProcIndexBuffer) Scratch.ProcIndexBuffer.Add(Base+Index);
        Scratch.SectionLocalBox += Section->SectionLocalBox;
    }
    return &Scratch;
}

bool UArchitectBlockWorld::Prepare(const AActor& Planet, const FTransform& PlanetFrame,
    const FArchitectBlockTarget& Target)
{
    const FObjectKey PlanetKey(&Planet);
    if (PreparedPlanet == PlanetKey && PreparedTarget && *PreparedTarget == Target
        && SameFit(PreparedTarget->VolumeFit,Target.VolumeFit)
        && (PreparedTarget->ParentFaces == Target.ParentFaces ||
            (PreparedTarget->ParentFaces && Target.ParentFaces &&
             PreparedTarget->ParentFaces->Contact == Target.ParentFaces->Contact)))
    {
        return PreparedMesh.IsValid();
    }
    PreparedPlanet = PlanetKey;
    PreparedTarget = Target;
    PreparedMesh.Reset();

    const auto* State = Planets.Find(PlanetKey);
    const auto* Occupant = State ? State->Slots.Find(Target) : nullptr;
    if ((Occupant && Occupant->IsValid()) || (State && State->Stored && !Target.Circle && !Target.CellGrid
        && State->Stored->Cells.Contains(Target.Cell)))
    {
        return false;
    }

    auto Brick = MakeShared<FArchitectBrickMesh>();
    if (!BuildFittedCell(*Brick,Target)) return false;
    // Prevent two unconfirmed pieces on different grids from claiming the same space.
    for (const auto& Entry : Pending)
    {
        const auto& Reservation = Entry.Value;
        if (Reservation.Planet == PlanetKey && !Reservation.Target.SharesGrid(Target)
            && Brick->Bounds.Intersect(Reservation.Bounds))
        {
            return false;
        }
    }

    TSet<const AActor*> Candidates;
    if (State)
    {
        VisitBuckets(Brick->Bounds, [&](const FIntVector& Key)
        {
            if (const auto* Bucket = State->Nearby.Find(Key))
            {
                for (const auto& Nearby : *Bucket)
                {
                    if (const AActor* Other = Nearby.Get())
                    {
                        const auto* Guide = State->GuideActors.Find(FObjectKey(Other));
                        if ((Guide ? !Guide->SharesGrid(Target) : Target.GridId().IsValid()) || (Guide && (Guide->PaneUnits() || Target.PaneUnits())))
                        {
                            Candidates.Add(Other);
                        }
                    }
                }
            }
        });
    }
    struct FOperand
    {
        int32 Order;
        const AActor* Actor;
        FArchitectBlockTarget Address;
    };
    TArray<FOperand> Neighbors;
    for (const AActor* Other : Candidates)
    {
        const auto& Address = State->ActorTargets.FindChecked(FObjectKey(Other));
        const auto* Record = State->Accepted.Find(Address);
        Neighbors.Add({Record ? Record->Order : MAX_int32, Other, Address});
    }
    // A distant planet cell can have no collision actor. Include it in the
    // same ordered boolean operation without activating the whole region.
    if (State && State->Stored && Target.GridId().IsValid())
    {
        const FBox Search = Brick->Bounds.ExpandBy(300.);
        for (const auto& Pair : State->Stored->Regions)
        {
            if (!Search.Intersect(Pair.Value.Bounds)) continue;
            for (const auto& Cell : Pair.Value.Members)
            {
                const FArchitectBlockTarget Address{Cell, {}};
                if (State->Slots.FindRef(Address).IsValid() || !Search.IsInsideOrOn(Cell.Center())) continue;
                if (const auto* Record = State->Accepted.Find(Address))
                    Neighbors.Add({Record->Order, nullptr, Address});
            }
        }
    }
    Neighbors.Sort([](const FOperand& A, const FOperand& B)
    {
        if (A.Order != B.Order) return A.Order < B.Order;
        return A.Actor && B.Actor && A.Actor->GetFName().LexicalLess(B.Actor->GetFName());
    });
    TOptional<FDynamicMesh3> Solid;
    const auto WeldBrick = [&]
    {
        auto Mesh = WeldTriangles(Brick->Indices.Num(), [&](int32 I) { return Brick->Vertices[Brick->Indices[I]]; });
        // Groups survive triangle splits. Newly exposed cutter faces stay flat.
        if (Brick->SkinTriangles)
        {
            Mesh.EnableTriangleGroups();
            for (int32 Id : Mesh.TriangleIndicesItr())
                if (Id < Brick->SkinTriangles) Mesh.SetTriangleGroup(Id, SphereSkinGroup);
        }
        else if (Target.Circle && !Target.PaneUnits()) MarkRingFaces(Mesh,*Brick,Target.Circle->Grid);
        return Mesh;
    };
    double OriginalVolume = 0.;
    double Volume = 0.;
    TSet<FObjectKey> FittedAgainst;
    for (int32 Index = 0; Index < Neighbors.Num(); ++Index)
    {
        const FOperand& Operand = Neighbors[Index];
        const AActor* Other = Operand.Actor;
        // These retained solids are complementary by construction. Repeating
        // the difference at coincident facets can introduce slivers.
        const auto* Accepted = State->Accepted.Find(Operand.Address);
        if (Target.VolumeFit && Accepted && Target.VolumeFit->Sources.ContainsByPredicate([&](const auto& S)
            { return S.Parent == Operand.Address && S.Piece == Accepted->Id; }))
        {
            if (Other) Brick->FittedAgainst.Add(FObjectKey(Other));
            continue;
        }
        const bool bOrdinary = !Operand.Address.GridId().IsValid() && State->Stored
            && State->Stored->Cells.Contains(Operand.Address.Cell);
        FProcMeshSection Combined;
        const auto* Section = Other && !bOrdinary
            ? CollisionSurface(*CastChecked<UProceduralMeshComponent>(Other->GetRootComponent()),Combined) : nullptr;
        FArchitectBrickMesh Native;
        Native.Center = Operand.Address.Center();
        if (!Section) BuildCell(Native, Operand.Address.Cell, nullptr);
        const FBox OtherBounds = Other ? State->BoundsByActor.FindChecked(FObjectKey(Other)) : Native.Bounds;
        const FBox Intersection = Brick->Bounds.Overlap(OtherBounds);
        if (!Intersection.IsValid || Intersection.GetSize().GetMin() < .01
            || (bOrdinary && Separated(*Brick, Native)))
        {
            continue;
        }
        if (!Solid)
        {
            Solid.Emplace(WeldBrick());
            OriginalVolume = Volume = FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(*Solid).X);
        }
        auto OtherSolid = WeldTriangles(Section ? Section->ProcIndexBuffer.Num() : Native.Indices.Num(), [&](int32 I)
        {
            const FVector P = Section ? Section->ProcVertexBuffer[Section->ProcIndexBuffer[I]].Position
                : Native.Vertices[Native.Indices[I]];
            return Native.Center - Brick->Center + P;
        });
        // Consecutive intact neighbours on one planet course form one cutter.
        // Subtracting their shared internal walls twice can leave open seams.
        // Never group fitted pieces or cross an intervening foreign grid.
        const auto& First = Operand.Address.Cell;
        const auto SameCourse = [&](const FOperand& N)
        {
            const auto& C = N.Address.Cell;
            return !N.Address.GridId().IsValid() && C.Face == First.Face && C.RadiusMeters == First.RadiusMeters
                && State->Stored && State->Stored->Cells.Contains(C);
        };
        bool bCombined = false;
        if (SameCourse(Operand))
        {
            TArray<FArchitectCell> Cells{First};
            int32 Next = Index+1;
            for (; Next < Neighbors.Num() && SameCourse(Neighbors[Next]); ++Next)
            {
                const auto& Cell = Neighbors[Next].Address.Cell;
                FArchitectBrickMesh Test;
                Test.Center = Cell.Center();
                BuildCell(Test, Cell, nullptr);
                const auto Touch = Brick->Bounds.Overlap(Test.Bounds);
                if (Touch.IsValid && Touch.GetSize().GetMin() >= .01 && !Separated(*Brick, Test)) Cells.Add(Cell);
            }
            if (Cells.Num() > 1)
            {
                const TSet<FArchitectCell> Members(Cells);
                FArchitectBrickMesh Skin;
                Skin.Center = Brick->Center;
                for (const auto& C : Cells) BuildCell(Skin, C, nullptr, &Members);
                auto Joined = WeldTriangles(Skin.Indices.Num(), [&](int32 I) { return Skin.Vertices[Skin.Indices[I]]; });
                if (Joined.IsClosed() && Joined.TriangleCount() == Skin.Indices.Num()/3)
                {
                    OtherSolid = MoveTemp(Joined);
                    bCombined = true;
                    Index = Next-1;
                }
            }
        }
        if (!Solid->IsClosed() || !OtherSolid.IsClosed())
        {
            UE_LOG(LogTemp, Log, TEXT("Architect fit rejected open input order=%d grouped=%d"), Operand.Order, bCombined);
            return false;
        }
        FDynamicMesh3 Cut;
        bool bClosed = false;
        for (const double Tolerance : {double(FMathf::ZeroTolerance), 1.e-8, 1.e-5})
        {
            Cut = FDynamicMesh3();
            FMeshBoolean Difference(&*Solid, &OtherSolid, &Cut, FMeshBoolean::EBooleanOp::Difference);
            Difference.SnapTolerance = Tolerance;
            if (!Difference.Compute() || !Cut.IsClosed()) continue;
            bClosed = true;
            break;
        }
        if (Cut.TriangleCount() == 0 || !bClosed)
        {
            UE_LOG(LogTemp, Log, TEXT("Architect fit rejected cut order=%d grouped=%d closed=%d triangles=%d"),
                Operand.Order, bCombined, bClosed, Cut.TriangleCount());
            return false;
        }
        const double Remaining = FMath::Abs(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Cut).X);
        if (Remaining < 1.)
        {
            UE_LOG(LogTemp, Log, TEXT("Architect fit rejected consumed block order=%d"), Operand.Order);
            return false;
        }
        if (Volume - Remaining > .01)
        {
            *Solid = MoveTemp(Cut);
            Volume = Remaining;
            if (Other && !bCombined) FittedAgainst.Add(FObjectKey(Other));
        }
    }
    if (OriginalVolume - Volume > .01)
    {
        // A fixture must fit as previewed. Never subtract another insert
        // from its area after the wall profile has been priced.
        if (Target.PaneUnits()) return false;
        // A single placed brick must remain a connected solid.
        FMeshConnectedComponents Components(&*Solid);
        Components.FindConnectedTriangles();
        if (Components.Num() != 1)
        {
            UE_LOG(LogTemp, Log, TEXT("Architect fit rejected disconnected result components=%d"), Components.Num());
            return false;
        }
        const FVector Origin = Brick->SkinTriangles ? Target.CellGrid->Point(FVector::ZeroVector) : FVector::ZeroVector;
        FittedAgainst.Append(Brick->FittedAgainst);
        WriteCut(*Brick, *Solid, Brick->SkinTriangles ? &Origin : nullptr, nullptr, {}, Target.Circle ? &Target.Circle->Grid : nullptr);
        Brick->bFitted = true;
        Brick->FittedAgainst = MoveTemp(FittedAgainst);
    }
    if (!Solid)
    {
        Solid.Emplace(WeldBrick());
    }
    CaptureEdges(*Brick, *Solid);
    PreparedMesh = MoveTemp(Brick);
    return true;
}

TConstArrayView<FArchitectBrickEdge> UArchitectBlockWorld::PreviewEdges() const
{
    return PreparedMesh ? TConstArrayView<FArchitectBrickEdge>(PreparedMesh->Edges) : TConstArrayView<FArchitectBrickEdge>();
}

bool UArchitectBlockWorld::PreviewFitsAgainst(const AActor& Block, const FVector& Hit, const FVector& Normal) const
{
    if (!PreparedMesh)
    {
        return false;
    }
    const auto& Mesh = *PreparedMesh;
    if (Mesh.FittedAgainst.Contains(FObjectKey(&Block)))
    {
        return true;
    }
    // A face already flush with the hit surface needs no cut. Sample an area
    // around the hit so an edge or a point contact cannot start a course.
    FVector Across, Along;
    Normal.FindBestAxisVectors(Across, Along);
    const FVector LocalHit = Hit - Mesh.Center;
    for (const FVector& Sample : {LocalHit, LocalHit + Across, LocalHit - Across, LocalHit + Along, LocalHit - Along})
    {
        bool bTouches = false;
        for (int32 Index = 0; Index < Mesh.Indices.Num(); Index += 3)
        {
            const int32 A = Mesh.Indices[Index];
            if (FVector::DotProduct(Mesh.FaceNormal(Index), Normal) < -.99
                && FVector::DistSquared(Sample, FMath::ClosestPointOnTriangleToPoint(Sample,
                    Mesh.Vertices[A], Mesh.Vertices[Mesh.Indices[Index + 1]], Mesh.Vertices[Mesh.Indices[Index + 2]])) < .01)
            {
                bTouches = true;
                break;
            }
        }
        if (!bTouches)
        {
            return false;
        }
    }
    return true;
}

// Check the actual fitted surface, including curved and partially cut apertures.
// Restore bypasses this check because an existing fixture owns its space.
bool UArchitectBlockWorld::FixtureClear(const FTransform& Frame) const
{
    if (!PreparedMesh) return false;
    const auto& Mesh = *PreparedMesh;
    // A guest only owns its own controller. Remote characters still obstruct it.
    for (TActorIterator<ACharacter> It(GetWorld()); It; ++It)
    {
        if (!It->IsPlayerControlled() && !It->GetPlayerState()) continue;
        const auto* Capsule = It->GetCapsuleComponent();
        const double Radius = Capsule->GetScaledCapsuleRadius();
        const FVector Body = Frame.InverseTransformPosition(Capsule->GetComponentLocation());
        if (Mesh.Bounds.ComputeSquaredDistanceToPoint(Body) > FMath::Square(Capsule->GetScaledCapsuleHalfHeight())) continue;
        const FVector Center = Body - Mesh.Center;
        const FVector Offset = Frame.InverseTransformVectorNoScale(Capsule->GetUpVector())
            * (Capsule->GetScaledCapsuleHalfHeight() - Radius);
        const FVector Start = Center - Offset, End = Center + Offset;
        const double R2 = FMath::Square(Radius);
        for (int32 I=0; I<Mesh.Indices.Num(); I+=3)
        {
            const auto& A = Mesh.Vertices[Mesh.Indices[I]];
            const auto& B = Mesh.Vertices[Mesh.Indices[I+1]];
            const auto& C = Mesh.Vertices[Mesh.Indices[I+2]];
            FVector P,Q;
            if (FMath::SegmentTriangleIntersection(Start,End,A,B,C,P,Q)
                || FVector::DistSquared(Start,FMath::ClosestPointOnTriangleToPoint(Start,A,B,C)) < R2
                || FVector::DistSquared(End,FMath::ClosestPointOnTriangleToPoint(End,A,B,C)) < R2)
                return false;
            for (int32 J=0; J<3; ++J)
            {
                FMath::SegmentDistToSegmentSafe(Start,End,Mesh.Vertices[Mesh.Indices[I+J]],
                    Mesh.Vertices[Mesh.Indices[I+(J+1)%3]],P,Q);
                if (FVector::DistSquared(P,Q) < R2) return false;
            }
        }
    }
    return true;
}

bool UArchitectBlockWorld::Reserve(AActor& Planet, const FTransform& PlanetFrame,
    const FArchitectCell& Cell, FName Definition, const FGuid& Request)
{
    return Reserve(Planet, PlanetFrame, FArchitectBlockTarget{Cell, {}}, Definition, Request);
}

bool UArchitectBlockWorld::Reserve(AActor& Planet, const FTransform& PlanetFrame,
    const FArchitectBlockTarget& Target, FName Definition, const FGuid& Request)
{
    if (!Planet.HasAuthority() || GetWorld()->GetNetMode() == NM_Client) return false;
    if (Target.PaneUnits() && (!Prepare(Planet,PlanetFrame,Target) || !FixtureClear(PlanetFrame))) return false;
    return StagePiece(Planet, PlanetFrame, Target, Definition, Request);
}

bool UArchitectBlockWorld::StagePiece(AActor& Planet, const FTransform& PlanetFrame,
    const FArchitectBlockTarget& Target, FName Definition, const FGuid& Request)
{
    const auto* Surface = Surfaces.Find(Definition);
    if ((Surface && Surface->bPane) != (Target.PaneUnits()>0)) return false;
    if (!IsBlockDefinition(Definition)
        || Pending.Contains(Request) || !Prepare(Planet, PlanetFrame, Target))
    {
        return false;
    }

    if (!ShapeProduct(*PreparedMesh,Definition))
    {
        PreparedMesh.Reset();
        PreparedTarget.Reset();
        return false;
    }
    const auto& Brick = *PreparedMesh;
    AActor* Block = SpawnPiece(Planet, PlanetFrame, Brick, Definition, Request);
    if (!Block)
    {
        return false;
    }
    auto& State = Planets.FindOrAdd(FObjectKey(&Planet));
    State.Slots.Add(Target, Block);
    TSharedPtr<FArchitectPiece> Piece;
    // Regional peers load the same committed page. Publishing a second Fast
    // Array would duplicate its geometry and bypass page retirement.
    if (!State.bRegionalCheckout && GetWorld()->GetNetMode() != NM_Standalone)
    {
        Piece = MakeShared<FArchitectPiece>();
        Piece->Id = Request;
        Piece->Definition = Definition;
        Piece->Address = FArchitectAddress::FromTarget(Target);
        if (Brick.bFitted)
        {
            Piece->GlassCorners = Brick.GlassCorners;
            Piece->FrameMaterial = Brick.FrameMaterial;
            Piece->CutVertices.Reserve(Brick.Vertices.Num());
            Piece->CutNormals.Reserve(Brick.Vertices.Num());
            Piece->CutUV.Reserve(Brick.Vertices.Num());
            for (int32 I = 0; I < Brick.Vertices.Num(); ++I)
            {
                Piece->CutVertices.Add(FVector3f(Brick.Vertices[I]));
                Piece->CutNormals.Add(FVector3f(Brick.Normals[I]));
                Piece->CutUV.Add(FVector2f(Brick.UV[I]));
            }
        }
    }
    Pending.Add(Request, {&Planet, Target, Block, Brick.Bounds, MoveTemp(Piece), PlanetFrame, Definition});
    PreparedTarget.Reset();
    PreparedMesh.Reset();
    return true;
}

AActor* UArchitectBlockWorld::SpawnPiece(AActor& Planet, const FTransform& PlanetFrame,
    const FArchitectBrickMesh& Brick, FName Definition, const FGuid& PieceId, bool bCollisionOnly) const
{
    auto* Material = SurfaceMaterial(Definition);
    if (!Material)
    {
        UE_LOG(LogTemp, Error, TEXT("Architect material missing for %s"), *Definition.ToString());
        return nullptr;
    }

    const FVector Location = PlanetFrame.TransformPosition(Brick.Center);
    FActorSpawnParameters Params;
    Params.Owner = &Planet;
    // Region replication reconstructs each piece locally. Movement corrections still
    // need the exact same address for the pawn's movable floor on both peers.
    const bool bNetworked = GetWorld()->GetNetMode() != NM_Standalone;
    if (bNetworked)
    {
        if (!PieceId.IsValid()) return nullptr;
        Params.Name = FName(*(TEXT("ArchitectPiece_") + PieceId.ToString(EGuidFormats::Digits)));
        Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Required_ErrorAndReturnNull;
        Params.bDeferConstruction = true;
    }
    Params.ObjectFlags = RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    FArchitectProduct Product;
    UClass* Type = ProductFor(Definition,Product) && Product.ActorClass ? Product.ActorClass : AActor::StaticClass();
    auto* Block = GetWorld()->SpawnActor<AActor>(Type,Location,PlanetFrame.Rotator(),Params);
    if (!Block)
    {
        return nullptr;
    }
    if (bNetworked)
    {
        Block->SetNetAddressable();
        Block->FinishSpawning(FTransform(PlanetFrame.GetRotation(), Location));
    }
    auto* Mesh = NewObject<UProceduralMeshComponent>(Block, TEXT("ArchitectCollision"));
    if (bNetworked) Mesh->SetNetAddressable();
    Block->SetRootComponent(Mesh);
    Mesh->SetWorldLocationAndRotation(Location, PlanetFrame.GetRotation());
    Mesh->bAllowCullDistanceVolume = false;
    Mesh->bNeverDistanceCull = true;
    Mesh->SetCollisionProfileName(BlockCollisionProfile);
    // Sphere shell seams can expose 45-degree faces. Let CharacterMovement
    // classify the native contact in its gravity frame, including after reload.
    Mesh->SetWalkableSlopeOverride(FWalkableSlopeOverride(WalkableSlope_Increase, 50.f));
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetVisibility(false);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->RegisterComponent();
    Brick.Write(*Mesh);
    Mesh->SetMaterial(0, Material);
    if (!Brick.FrameMaterial.IsNone())
    {
        auto* FrameFinish = SurfaceMaterial(Brick.FrameMaterial);
        if (!FrameFinish) { Block->Destroy(); return nullptr; }
        if (Brick.bDoor)
        {
            // Both components belong to one cutter target. Only the leaf
            // moves. Attach the jambs directly to the planet.
            auto* Jambs = NewObject<UProceduralMeshComponent>(Block,TEXT("ArchitectDoorFrame"));
            if (bNetworked) Jambs->SetNetAddressable();
            Jambs->SetWorldTransform(Mesh->GetComponentTransform());
            Jambs->SetCollisionProfileName(BlockCollisionProfile);
            Jambs->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Jambs->SetCanEverAffectNavigation(false);
            Jambs->SetVisibility(false);
            Jambs->RegisterComponent();
            Jambs->AttachToComponent(Planet.GetRootComponent(),FAttachmentTransformRules::KeepWorldTransform);
            Jambs->SetProcMeshSection(0,*Mesh->GetProcMeshSection(1));
            Jambs->SetMaterial(0,FrameFinish);
            Mesh->ClearMeshSection(1);
        }
        else Mesh->SetMaterial(1, FrameFinish);
    }
    if (!bCollisionOnly && !Brick.bFitted && GetWorld()->GetNetMode() != NM_DedicatedServer)
    {
        FTransform UnitTransform;
        // A skew cell keeps its procedural surface. The empty unit component
        // gives fixture attachments the same projected frame as a regular cell.
        const bool bBox = FitUnit(Brick.Vertices, UnitTransform);
        if (auto* Asset = UnitMesh(Definition); Asset && (bBox ||
            (Product.bAllowSkew && FitUnit(Brick.Vertices, UnitTransform, true))))
        {
            auto* Unit = NewObject<UStaticMeshComponent>(Block, TEXT("ArchitectUnitSurface"));
            Unit->SetupAttachment(Mesh);
            Unit->SetRelativeTransform(UnitTransform);
            Unit->SetCollisionProfileName(TEXT("NoCollision"));
            Unit->SetCanEverAffectNavigation(false);
            if (bBox) Unit->SetStaticMesh(Asset);
            Unit->SetMaterial(0, Material);
            Unit->SetVisibility(false);
            Unit->RegisterComponent();
        }
    }
    if (Brick.bFitted)
    {
        Block->Tags.Add(TEXT("CatalystArchitectFittedBrick"));
    }
    Block->AttachToActor(&Planet, FAttachmentTransformRules::KeepWorldTransform);
    return Block;
}

void UArchitectBlockWorld::AdmitPiece(FPlanetBlocks& State, AActor& Block, const FArchitectBlockTarget& Target,
    const FBox& Bounds, bool bCollisionOnly)
{
    Block.Tags.Add(TEXT("CatalystArchitectBlock"));
    State.ActorTargets.Add(FObjectKey(&Block), Target);
    if (Target.Circle)
    {
        Block.Tags.Add(TEXT("CatalystArchitectCircleBrick"));
    }
    else if (Target.CellGrid)
    {
        Block.Tags.Add(Target.CellGrid->bSphere ? TEXT("CatalystArchitectSphereBrick") : TEXT("CatalystArchitectPlaneBrick"));
    }
    else
    {
        Block.Tags.Add(TEXT("CatalystArchitectPlanetBrick"));
    }
    if (Target.GridId().IsValid())
    {
        State.GuideActors.Add(FObjectKey(&Block), Target);
    }
    auto* Mesh = CastChecked<UProceduralMeshComponent>(Block.GetRootComponent());
    Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    if (!bCollisionOnly)
    {
        auto* Unit = Block.FindComponentByClass<UStaticMeshComponent>();
        Mesh->SetVisibility((!Unit || !Unit->GetStaticMesh()) && GetWorld()->GetNetMode() != NM_DedicatedServer);
        if (Unit) Unit->SetVisibility(true);
        auto& Presented = State.Placed.Add_GetRef({Mesh, nullptr, Unit, Unit ? Unit->GetRelativeTransform() : FTransform::Identity, {}});
        if (Target.PaneUnits() && Target.VolumeFit->Pane->Hinge!=INDEX_NONE)
        {
            Presented.Door = MakeShared<FArchitectDoor>();
            verify(Presented.Door->Fit(Target));
            TInlineComponentArray<UProceduralMeshComponent*> Parts(&Block);
            for (auto* Part : Parts)
            {
                if (Part==Mesh) continue;
                Part->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
                Part->SetVisibility(GetWorld()->GetNetMode()!=NM_DedicatedServer);
                State.Placed.Add({Part,nullptr,nullptr,FTransform::Identity,{}});
            }
        }
    }
    State.BoundsByActor.Add(FObjectKey(&Block), Bounds);
    VisitBuckets(Bounds, [&](const FIntVector& Key) { State.Nearby.FindOrAdd(Key).Add(&Block); });
    PreparedTarget.Reset();
    PreparedMesh.Reset();
}

void UArchitectBlockWorld::PublishPiece(FPlanetBlocks& State, AActor& Planet, const FReservation& Reservation)
{
    constexpr double RegionCm = 800.;
    const FVector Centre = Reservation.Target.Center();
    const FIntVector Key(FMath::FloorToInt(Centre.X / RegionCm), FMath::FloorToInt(Centre.Y / RegionCm),
        FMath::FloorToInt(Centre.Z / RegionCm));
    auto& Existing = State.Regions.FindOrAdd(Key);
    if (!Existing.IsValid())
    {
        const FVector RegionCentre = Reservation.PlanetFrame.TransformPosition((FVector(Key) + FVector(.5)) * RegionCm);
        const FTransform At(RegionCentre);
        auto* Region = GetWorld()->SpawnActorDeferred<AArchitectBuildRegion>(AArchitectBuildRegion::StaticClass(), At,
            nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Region)
        {
            return;
        }
        Region->FinishSpawning(At);
        Region->SetFrame(Planet, Reservation.PlanetFrame);
        Existing = Region;
    }
    Existing->AddPiece(MoveTemp(*Reservation.Piece));
}

void UArchitectBlockWorld::Finish(const FGuid& Request, bool bConfirmed)
{
    FReservation Reserved;
    if (!Pending.RemoveAndCopyValue(Request, Reserved))
    {
        return;
    }
    PreparedTarget.Reset();
    PreparedMesh.Reset();
    AActor* Block = Reserved.Block.Get();
    auto* State = Planets.Find(Reserved.Planet);
    auto* Planet = Cast<AActor>(Reserved.Planet.ResolveObjectPtr());
    if (bConfirmed && Block && State && Planet)
    {
        AdmitPiece(*State, *Block, Reserved.Target, Reserved.Bounds);
        ConfigureProduct(*Block, Reserved.Definition, Request, Reserved.Target);
        if (Reserved.Piece)
            State->Accepted.Add(Reserved.Target, FPlanetBlocks::FAccepted{Request, State->NextOrder++});
        if (Reserved.Piece)
        {
            PublishPiece(*State, *Planet, Reserved);
        }
        return;
    }
    if (State)
    {
        State->Slots.Remove(Reserved.Target);
    }
    if (Block)
    {
        Block->Destroy();
    }
}

AActor* UArchitectBlockWorld::ReceivePiece(AActor& Planet, const FTransform& PlanetFrame, const FArchitectPiece& Piece)
{
    const FArchitectBlockTarget Target = Piece.Address.ToTarget();
    auto& State = Planets.FindOrAdd(FObjectKey(&Planet));
    if (State.Slots.Contains(Target))
    {
        return nullptr;
    }
    FArchitectBrickMesh Brick;
    Brick.Center = Target.Center();
    if (!Piece.CutVertices.IsEmpty())
    {
        const int32 Count = Piece.CutVertices.Num();
        if (!Piece.FrameMaterial.IsNone())
        {
            if (Piece.GlassCorners<=0 || Piece.GlassCorners>=Count || Piece.GlassCorners%3
                || !IsBlockDefinition(Piece.FrameMaterial) || IsTranslucentSurface(Piece.FrameMaterial)) return nullptr;
            Brick.GlassCorners = Piece.GlassCorners;
            Brick.FrameMaterial = Piece.FrameMaterial;
        }
        if (Count % 3 != 0 || Piece.CutUV.Num() != Count || Piece.CutNormals.Num() != Count)
        {
            return nullptr;
        }
        Brick.bFitted = true;
        for (int32 I = 0; I < Piece.CutVertices.Num(); I += 3)
        {
            const FVector A(Piece.CutVertices[I]), B(Piece.CutVertices[I + 1]), C(Piece.CutVertices[I + 2]);
            const FVector2D UV0(Piece.CutUV[I]);
            const FVector2D UV1(Piece.CutUV[I + 1]), UV2(Piece.CutUV[I + 2]);
            const FVector Tangent = ((B - A) * (UV2.Y - UV0.Y) - (C - A) * (UV1.Y - UV0.Y))
                * FMath::Sign(FVector2D::CrossProduct(UV1 - UV0, UV2 - UV0));
            for (int32 Corner = I; Corner < I + 3; ++Corner)
            {
                const FVector Position(Piece.CutVertices[Corner]);
                Brick.Bounds += Brick.Center + Position;
                Brick.Vertices.Add(Position);
                const FVector Normal(Piece.CutNormals[Corner]);
                Brick.Normals.Add(Normal);
                Brick.Indices.Add(Corner);
                Brick.UV.Add(FVector2D(Piece.CutUV[Corner]));
                Brick.Tangents.Emplace(FVector::VectorPlaneProject(Tangent, Normal).GetSafeNormal(), false);
            }
        }
    }
    else if (Target.Circle)
    {
        BuildWedge(Brick, *Target.Circle);
    }
    else
    {
        BuildCell(Brick, Target.Cell, Target.CellGrid ? &*Target.CellGrid : nullptr);
    }
    if (Piece.CutVertices.IsEmpty() && !ShapeProduct(Brick,Piece.Definition)) return nullptr;
    auto* Block = SpawnPiece(Planet, PlanetFrame, Brick, Piece.Definition, Piece.Id);
    if (Block)
    {
        State.Slots.Add(Target, Block);
        AdmitPiece(State, *Block, Target, Brick.Bounds);
        ConfigureProduct(*Block, Piece.Definition, Piece.Id, Target);
        State.Accepted.Add(Target, FPlanetBlocks::FAccepted{Piece.Id, State.NextOrder++});
    }
    return Block;
}

void UArchitectBlockWorld::RetirePiece(AActor& Planet, const FArchitectBlockTarget& Target, AActor& Block)
{
    if (auto* State = Planets.Find(FObjectKey(&Planet)))
    {
        if (const auto* Record = State->Accepted.Find(Target))
            UpdatePocket(Planet,FTransform::Identity,Target,Record->Id,false);
        if (auto* Seat = State->PocketWalls.Find(Target))
        {
            (*Seat)->Original.Reset();
            (*Seat)->CellMaterial = NAME_None;
        }
        State->Accepted.Remove(Target);
        if (State->Exact.Remove(Target) && State->Stored) State->Stored->RemoveShape(Target, Block);
        if (State->Stored && !Target.GridId().IsValid()) State->Stored->Remove(Target.Cell);
    }
    ReleaseActor(Planet, Target, Block);
}

bool UArchitectBlockWorld::ActivateCell(AActor& Planet, const FTransform& Frame, const FArchitectCell& Cell,
    FName Definition, FGuid Id)
{
    auto& State = Planets.FindChecked(FObjectKey(&Planet));
    const FArchitectBlockTarget Target{Cell, {}};
    if (State.Slots.FindRef(Target).IsValid()) return true;
    FArchitectBrickMesh Brick;
    Brick.Center = Cell.Center();
    BuildCell(Brick, Cell, nullptr);
    AActor* Actor = nullptr;
    while (!State.IdleProxies.IsEmpty())
    {
        Actor = State.IdleProxies.Pop(EAllowShrinking::No).Get();
        if (Actor) break;
    }
    if (Actor)
    {
        auto* Mesh = CastChecked<UProceduralMeshComponent>(Actor->GetRootComponent());
        auto* Material = SurfaceMaterial(Definition);
        if (!Material)
        {
            State.IdleProxies.Add(Actor);
            return false;
        }
        // Same component and body setup, new exact curved cell. Replacing
        // section zero synchronously recooks collision before admission.
        Mesh->SetWorldLocationAndRotation(Frame.TransformPosition(Brick.Center), Frame.GetRotation(),
            false, nullptr, ETeleportType::TeleportPhysics);
        Brick.Write(*Mesh);
        Mesh->SetMaterial(0,Material);
        ++State.Reused;
    }
    else
    {
        Actor = SpawnPiece(Planet, Frame, Brick, Definition, Id, true);
        if (!Actor) return false;
        if (!State.Spawned) Planet.OnDestroyed.AddUniqueDynamic(this, &UArchitectBlockWorld::ReleasePlanetProxies);
        ++State.Spawned;
    }
    State.ActiveProxies.Add(FObjectKey(Actor));
    State.Slots.Add(Target, Actor);
    AdmitPiece(State, *Actor, Target, Brick.Bounds, true);
    return true;
}

void UArchitectBlockWorld::ReleasePlanetProxies(AActor* Planet)
{
    if (auto* State = Planets.Find(FObjectKey(Planet)))
    {
        for (const auto& Key : State->ActiveProxies)
            if (auto* Block = Cast<AActor>(Key.ResolveObjectPtr())) Block->Destroy();
        for (const auto& Ref : State->IdleProxies)
            if (auto* Block = Ref.Get()) Block->Destroy();
        for (const auto& Ref : State->RetiringProxies)
            if (auto* Block = Ref.Get()) Block->Destroy();
        Planets.Remove(FObjectKey(Planet));
    }
}

void UArchitectBlockWorld::ReleaseActor(AActor& Planet, const FArchitectBlockTarget& Target, AActor& Block)
{
    if (auto* State = Planets.Find(FObjectKey(&Planet)))
    {
        State->Slots.Remove(Target);
        const FObjectKey Key(&Block);
        State->GuideActors.Remove(Key);
        State->ActorTargets.Remove(Key);
        FBox Bounds(ForceInit);
        if (State->BoundsByActor.RemoveAndCopyValue(Key, Bounds))
        {
            VisitBuckets(Bounds, [&](const FIntVector& Bucket)
            {
                if (auto* Actors = State->Nearby.Find(Bucket))
                {
                    Actors->Remove(&Block);
                    if (Actors->IsEmpty())
                    {
                        State->Nearby.Remove(Bucket);
                    }
                }
            });
        }
        PreparedTarget.Reset();
        PreparedMesh.Reset();
        if (State->ActiveProxies.Remove(Key))
        {
            auto* Mesh = CastChecked<UProceduralMeshComponent>(Block.GetRootComponent());
            if (State->IdleProxies.Num()+State->RetiringProxies.Num() < State->IdleLimit
                && Mesh->GetAttachChildren().IsEmpty() && Block.GetOwner()==&Planet)
            {
                Block.Tags.Remove(TEXT("CatalystArchitectBlock"));
                Block.Tags.Remove(TEXT("CatalystArchitectPlanetBrick"));
                Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                State->RetiringProxies.Add(&Block);
                return;
            }
            ++State->Destroyed;
        }
        else
        {
            State->Placed.RemoveAll([&](const FPresentedBlock& Piece) { return !Piece.Native.IsValid() || Piece.Native->GetOwner()==&Block; });
            State->NumPresented = 0;
        }
    }
    // A regional refresh can reconstruct the same piece before GC collects
    // this old proxy. Release its deterministic movement-base name now.
    if (GetWorld()->GetNetMode()!=NM_Standalone)
        Block.Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
    Block.Destroy();
}

void UArchitectBlockWorld::PresentBlocks(const AActor& Planet, bool bChartChanged,
    TFunctionRef<bool(const FVector&, FVector&)> ProjectPosition, bool bParallelProjection,
    const FArchitectPresentation* Presentation)
{
    auto* State = Planets.Find(FObjectKey(&Planet));
    if (!State)
    {
        return;
    }

    if (State->Stored) State->Stored->Present(Planet, bChartChanged, ProjectPosition, bParallelProjection, Presentation);
    TArray<FVector> Positions, Normals;
    TArray<FProcMeshTangent> Tangents;
    for (int32 Index = 0; Index < State->Placed.Num(); ++Index)
    {
        FPresentedBlock& Block = State->Placed[Index];
        if (!bChartChanged && Index<State->NumPresented && !Block.bMoved) continue;
        Block.bMoved = false;
        auto* Native = Block.Native.Get();
        if (!Native)
        {
            continue;
        }
        auto* Visual = Block.Visual.Get();
        for (int32 Slot=0; Slot<Native->GetNumSections(); ++Slot)
        {
            const FProcMeshSection& Section = *Native->GetProcMeshSection(Slot);
            if (Section.ProcVertexBuffer.IsEmpty()) continue;
            const FTransform& NativeTransform = Native->GetComponentTransform();
            FVector Pivot;
            bool bInChart = ProjectPosition(NativeTransform.GetLocation(), Pivot);
            const int32 Count = Section.ProcVertexBuffer.Num();
            Positions.Reset(Count);
            for (int32 Vertex = 0; bInChart && Vertex < Count; ++Vertex)
            {
                FVector Point;
                bInChart = ProjectPosition(NativeTransform.TransformPosition(Section.ProcVertexBuffer[Vertex].Position), Point);
                if (bInChart)
                {
                    Positions.Add(Point - Pivot);
                }
            }

            if (auto* Unit = Block.Unit.Get())
            {
                FTransform Projected;
                if (!bInChart || FitUnit(Positions, Projected, !Unit->GetStaticMesh()))
                {
                    if (bInChart)
                    {
                        Projected.AddToTranslation(Pivot);
                        Unit->SetWorldTransform(Projected);
                    }
                    else Unit->SetRelativeTransform(Block.NativeUnit);
                    if (Unit->GetStaticMesh())
                    {
                        if (Visual) Visual->SetVisibility(false);
                        Unit->SetVisibility(true);
                        Native->SetVisibility(false);
                        break;
                    }
                }
                Unit->SetVisibility(false);
            }
            if (!bInChart)
            {
                if (Visual)
                {
                    Visual->SetVisibility(false);
                }
                Native->SetVisibility(true);
                break;
            }

            if (!Visual)
            {
                auto* Owner = Native->GetOwner();
                const FName Name = Native==Owner->GetRootComponent() ? TEXT("ArchitectPresentedMesh") : TEXT("ArchitectPresentedFrame");
                Visual = NewObject<UProceduralMeshComponent>(Owner, Name, RF_Transient);
                Visual->SetupAttachment(Native);
                Visual->SetAbsolute(true, true, true);
                Visual->SetCollisionProfileName(TEXT("NoCollision"));
                Visual->SetCanEverAffectNavigation(false);
                Visual->bAllowCullDistanceVolume = false;
                Visual->bNeverDistanceCull = true;
                Visual->RegisterComponent();
                Block.Visual = Visual;
            }
            if (Visual->GetNumSections()<=Slot)
            {
                Visual->SetMaterial(Slot, Native->GetMaterial(Slot));
                FProcMeshSection RenderSection = Section;
                RenderSection.bEnableCollision = false;
                Visual->SetProcMeshSection(Slot, RenderSection);
            }

            Normals.SetNumUninitialized(Count);
            Tangents.SetNumUninitialized(Count);
            // Architect meshes use separate face vertices. Rebuild their tangent basis
            // after projection while keeping the source indices, UVs and materials.
            for (int32 Triangle = 0; Triangle < Section.ProcIndexBuffer.Num(); Triangle += 3)
            {
                const int32 A = Section.ProcIndexBuffer[Triangle];
                const int32 B = Section.ProcIndexBuffer[Triangle + 1];
                const int32 C = Section.ProcIndexBuffer[Triangle + 2];
                const FVector Normal = BrickNormal(Positions[A], Positions[B], Positions[C]);
                const auto& Source = Section.ProcVertexBuffer[A];
                if (Source.Normal != Section.ProcVertexBuffer[B].Normal || Source.Normal != Section.ProcVertexBuffer[C].Normal)
                {
                    // Map the curved tangent plane through the same planet chart as
                    // the vertices. A triangle cross product would flatten it again.
                    for (int32 Vertex : {A, B, C})
                    {
                        const auto& V = Section.ProcVertexBuffer[Vertex];
                        const FVector At = NativeTransform.TransformPosition(V.Position);
                        const FVector X = NativeTransform.TransformVectorNoScale(V.Tangent.TangentX);
                        const FVector Y = NativeTransform.TransformVectorNoScale(V.Normal ^ V.Tangent.TangentX);
                        FVector PX, PY;
                        const FVector T = ProjectPosition(At + X, PX) ? PX - Pivot - Positions[Vertex] : X;
                        const FVector Bitangent = ProjectPosition(At + Y, PY) ? PY - Pivot - Positions[Vertex] : Y;
                        Normals[Vertex] = (T ^ Bitangent).GetSafeNormal();
                        Tangents[Vertex] = FProcMeshTangent(T.GetSafeNormal(), V.Tangent.bFlipTangentY);
                    }
                    continue;
                }
                const FVector NativeTangent = NativeTransform.TransformVectorNoScale(Source.Tangent.TangentX);
                FVector TangentPoint;
                const FVector Tangent = ProjectPosition(NativeTransform.TransformPosition(Source.Position) + NativeTangent, TangentPoint)
                    ? TangentPoint - Pivot - Positions[A] : NativeTangent;
                const FProcMeshTangent Basis(FVector::VectorPlaneProject(Tangent, Normal).GetSafeNormal(), Source.Tangent.bFlipTangentY);
                for (int32 Vertex : {A, B, C})
                {
                    Normals[Vertex] = Normal;
                    Tangents[Vertex] = Basis;
                }
            }
            Visual->SetWorldLocation(Pivot);
            Visual->UpdateMeshSection(Slot, Positions, Normals, {}, {}, Tangents);
            Visual->SetVisibility(true);
            Native->SetVisibility(false);
        }
    }
    State->NumPresented = State->Placed.Num();
}

void UArchitectBlockWorld::RestoreNativeBlocks(const AActor& Planet)
{
    auto* State = Planets.Find(FObjectKey(&Planet));
    if (State && State->Stored) State->Stored->PresentNative(Planet);
    if (!State || State->NumPresented == 0)
    {
        return;
    }
    for (const FPresentedBlock& Block : State->Placed)
    {
        if (auto* Visual = Block.Visual.Get())
        {
            Visual->SetVisibility(false);
        }
        if (auto* Native = Block.Native.Get())
        {
            if (auto* Unit = Block.Unit.Get())
            {
                Unit->SetRelativeTransform(Block.NativeUnit);
                Unit->SetVisibility(true);
            }
            Native->SetVisibility(!Block.Unit.IsValid() || !Block.Unit->GetStaticMesh());
        }
    }
    State->NumPresented = 0;
}
