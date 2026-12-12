#include "ArchitectBlockWorld.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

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

const TCHAR* MaterialPath(FName Definition)
{
    return Definition == Sandstone
        ? TEXT("/Game/Catalyst/MaterialsTextures/Surfaces/Rock/Sandstone/ErodedSandstoneCliff_vdygdim/Materials/MI_Eroded_Sandstone_Cliff_vdygdim_4K.MI_Eroded_Sandstone_Cliff_vdygdim_4K")
        : TEXT("/Game/Catalyst/MaterialsTextures/Surfaces/Rock/Granite/GraniteRock_visscjf/Materials/MI_Granite_Rock_visscjf_4K.MI_Granite_Rock_visscjf_4K");
}

void BuildCell(UProceduralMeshComponent& Mesh, const FArchitectCell& Cell)
{
    TArray<FVector> Vertices, Normals;
    TArray<int32> Indices;
    TArray<FVector2D> UV;
    TArray<FProcMeshTangent> Tangents;
    const FVector Center = Cell.Center();
    const auto Triangle = [&](FVector A, FVector B, FVector C, const FVector& UAxis, const FVector& VAxis)
    {
        FVector Out = FVector::CrossProduct(C - A, B - A).GetSafeNormal();
        if (FVector::DotProduct(Out, (A + B + C) / 3. - Center) < 0.)
        {
            Swap(B, C);
            Out *= -1.;
        }
        for (const FVector& Point : {A, B, C})
        {
            Indices.Add(Vertices.Num());
            Vertices.Add(Point - Center);
            Normals.Add(Out);
            UV.Emplace(FVector::DotProduct(Point - A, UAxis) / CourseCm,
                FVector::DotProduct(Point - A, VAxis) / CourseCm);
            Tangents.Emplace((UAxis - Out * FVector::DotProduct(UAxis, Out)).GetSafeNormal(), false);
        }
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
        Triangle(Point(Corners[0], Lower), Point(Corners[1], Lower), Point(Corners[2], Lower), UAxis, VAxis);
        Triangle(Point(Corners[0], Lower), Point(Corners[2], Lower), Point(Corners[3], Lower), UAxis, VAxis);
        for (int32 U = 0; U < Split; ++U)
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
    Mesh.CreateMeshSection(0, Vertices, Indices, Normals, UV, TArray<FColor>(), Tangents, true);
}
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

FVector FArchitectCell::Point(double UEdge, double VEdge, double RadiusCm) const
{
    const FIntVector Axes = FaceAxes[Face];
    const double Count = Resolution(RadiusMeters);
    FVector Cube;
    Cube[FMath::Abs(Axes.X) - 1] = FMath::Sign(Axes.X);
    Cube[FMath::Abs(Axes.Y) - 1] = FMath::Sign(Axes.Y) * (2. * UEdge / Count - 1.);
    Cube[FMath::Abs(Axes.Z) - 1] = FMath::Sign(Axes.Z) * (2. * VEdge / Count - 1.);
    return Cube.GetSafeNormal() * RadiusCm;
}

FVector FArchitectCell::Center() const
{
    return RadiusMeters ? Point(U + .5, V + .5, (RadiusMeters + .5) * CourseCm) : FVector::ZeroVector;
}

bool UArchitectBlockWorld::IsBlockDefinition(FName Definition)
{
    return Definition == Sandstone || Definition == Granite;
}

bool UArchitectBlockWorld::IsPlacedBlock(const AActor* Actor, const AActor& Planet) const
{
    static const FName BlockTag(TEXT("CatalystArchitectBlock"));
    return Actor && Actor->GetOwner() == &Planet && Actor->ActorHasTag(BlockTag);
}

bool UArchitectBlockWorld::IsOccupied(const AActor& Planet, const FArchitectCell& Cell) const
{
    const auto* PlanetCells = Cells.Find(FObjectKey(&Planet));
    const auto* Block = PlanetCells ? PlanetCells->Find(Cell) : nullptr;
    return Block && Block->IsValid();
}

bool UArchitectBlockWorld::Reserve(AActor& Planet, const FTransform& PlanetFrame,
    const FArchitectCell& Cell, FName Definition, const FGuid& Request)
{
    if (GetWorld()->GetNetMode() != NM_Standalone || !IsBlockDefinition(Definition)
        || Pending.Contains(Request) || IsOccupied(Planet, Cell))
    {
        return false;
    }
    auto* Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(MaterialPath(Definition))).LoadSynchronous();
    if (!Material)
    {
        UE_LOG(LogTemp, Error, TEXT("Architect material missing for %s"), *Definition.ToString());
        return false;
    }
    FActorSpawnParameters Params;
    Params.Owner = &Planet;
    Params.ObjectFlags = RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AActor* Block = GetWorld()->SpawnActor<AActor>(PlanetFrame.TransformPosition(Cell.Center()),
        PlanetFrame.Rotator(), Params);
    if (!Block)
    {
        return false;
    }
    auto* Mesh = NewObject<UProceduralMeshComponent>(Block);
    Block->SetRootComponent(Mesh);
    Mesh->SetWorldLocationAndRotation(PlanetFrame.TransformPosition(Cell.Center()), PlanetFrame.GetRotation());
    Mesh->SetCollisionProfileName(TEXT("BlockAll"));
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetVisibility(false);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->RegisterComponent();
    BuildCell(*Mesh, Cell);
    Mesh->SetMaterial(0, Material);
    Block->AttachToActor(&Planet, FAttachmentTransformRules::KeepWorldTransform);
    Cells.FindOrAdd(FObjectKey(&Planet)).Add(Cell, Block);
    Pending.Add(Request, {&Planet, Cell, Block});
    return true;
}

void UArchitectBlockWorld::Finish(const FGuid& Request, bool bConfirmed)
{
    FReservation Reserved;
    if (!Pending.RemoveAndCopyValue(Request, Reserved))
    {
        return;
    }
    AActor* Block = Reserved.Block.Get();
    if (bConfirmed && Block && Reserved.Planet.ResolveObjectPtr())
    {
        Block->Tags.Add(TEXT("CatalystArchitectBlock"));
        auto* Mesh = CastChecked<UProceduralMeshComponent>(Block->GetRootComponent());
        Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Mesh->SetVisibility(true);
        return;
    }
    if (auto* PlanetCells = Cells.Find(Reserved.Planet))
    {
        PlanetCells->Remove(Reserved.Cell);
    }
    if (Block)
    {
        Block->Destroy();
    }
}
