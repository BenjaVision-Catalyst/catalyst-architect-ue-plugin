#if WITH_DEV_AUTOMATION_TESTS
#include "ArchitectBlockWorld.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectBlocksTest, "Catalyst.Architect.Blocks.StockPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectBlocksTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Architect is installed in the world"), Blocks)
        || !TestNotNull(TEXT("Planet actor"), Planet))
    {
        return false;
    }

    TestEqual(TEXT("The 1 m core has one address"), FArchitectCell::At(FVector(10., -10., 0.)).RadiusMeters, 0);
    TestEqual(TEXT("1000 m resolution"), FArchitectCell::Resolution(1000), 2048);
    TestEqual(TEXT("A radial transition doubles angular resolution"), FArchitectCell::Resolution(1366), 4096);
    const FArchitectCell Lower = FArchitectCell::At(FVector(136550., 1., 1.));
    const FArchitectCell Upper = FArchitectCell::At(FVector(136650., 1., 1.));
    TestTrue(TEXT("The upper cell shares the parent's radial boundary"),
        Lower.Point(Lower.U, Lower.V, 136600.).Equals(Upper.Point(Upper.U, Upper.V, 136600.)));
    TestEqual(TEXT("Stacking advances one radial course"), Upper.RadiusMeters - Lower.RadiusMeters, 1);

    TestTrue(TEXT("A clear planet-grid slot has an outline before reserving a block"),
        Blocks->Prepare(*Planet, FTransform::Identity, {Lower, {}}) && !Blocks->PreviewEdges().IsEmpty());

    const FGuid Refused = FGuid::NewGuid();
    const FGuid Sandstone = FGuid::NewGuid();
    const FGuid Granite = FGuid::NewGuid();
    if (!TestTrue(TEXT("Sandstone material resolves and creates a reservation"),
        Blocks->Reserve(*Planet, FTransform::Identity, Lower, TEXT("SandstoneBlock"), Refused)))
    {
        return false;
    }
    TestFalse(TEXT("An awaiting debit locks the target cell"),
        Blocks->Reserve(*Planet, FTransform::Identity, Lower, TEXT("GraniteBlock"), Granite));
    Blocks->Finish(Refused, false);
    TestFalse(TEXT("A refused debit releases the cell"), Blocks->IsOccupied(*Planet, Lower));
    TestTrue(TEXT("The cell can be reserved again"),
        Blocks->Reserve(*Planet, FTransform::Identity, Lower, TEXT("SandstoneBlock"), Sandstone));
    Blocks->Finish(Sandstone, true);
    TestTrue(TEXT("A confirmed debit occupies the cell"), Blocks->IsOccupied(*Planet, Lower));
    TestTrue(TEXT("An occupied slot clears the outline"),
        !Blocks->Prepare(*Planet, FTransform::Identity, {Lower, {}}) && Blocks->PreviewEdges().IsEmpty());

    FHitResult Hit;
    const FVector Origin = Lower.Center().GetSafeNormal() * 136610.;
    const FVector End = Lower.Center();
    TestTrue(TEXT("Confirmed sandstone blocks trace as solid"),
        World->LineTraceSingleByChannel(Hit, Origin, End, ECC_Visibility) && Blocks->IsPlacedBlock(Hit.GetActor(), *Planet));
    AActor* Placed = Hit.GetActor();
    if (!TestNotNull(TEXT("A confirmed brick has a native actor"), Placed))
    {
        return false;
    }
    auto* Native = CastChecked<UProceduralMeshComponent>(Placed->GetRootComponent());
    const FVector Offset(0., 450., 300.);
    const auto Project = [&](const FVector& Source, FVector& Out)
    {
        Out = Source + Offset;
        return true;
    };
    Blocks->PresentBlocks(*Planet, true, Project);
    auto* Visual = FindObject<UProceduralMeshComponent>(Placed, TEXT("ArchitectPresentedMesh"));
    if (!TestNotNull(TEXT("The terrain chart gets a separate render mesh"), Visual))
    {
        return false;
    }
    TestTrue(TEXT("The projected brick stays eligible for rendering at distance"),
        Visual->IsVisible() && Visual->bNeverDistanceCull && !Visual->bAllowCullDistanceVolume && !Native->IsVisible());
    TestTrue(TEXT("The visible mesh uses the projected location"), Visual->GetComponentLocation().Equals(Lower.Center() + Offset));
    TestTrue(TEXT("The projected mesh has no collision"), Visual->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    TestTrue(TEXT("Native geometry still receives placement traces"),
        Placed->GetActorLocation().Equals(Lower.Center())
        && World->LineTraceSingleByChannel(Hit, Origin, End, ECC_Visibility) && Hit.GetActor() == Placed);
    TestTrue(TEXT("Granite material resolves for the cell above"),
        Blocks->Reserve(*Planet, FTransform::Identity, Upper, TEXT("GraniteBlock"), Granite));
    Blocks->Finish(Granite, true);
    TestTrue(TEXT("Confirmed granite occupies the cell above"), Blocks->IsOccupied(*Planet, Upper));
    Blocks->PresentBlocks(*Planet, false, Project);
    int32 VisibleCopies = 0;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (auto* Copy = FindObject<UProceduralMeshComponent>(*It, TEXT("ArchitectPresentedMesh")); Copy && Copy->IsVisible())
        {
            ++VisibleCopies;
        }
    }
    TestEqual(TEXT("A new brick joins the current chart without a camera move"), VisibleCopies, 2);
    Blocks->RestoreNativeBlocks(*Planet);
    TestTrue(TEXT("Natural curvature switches back to the same native brick"),
        !Visual->IsVisible() && Native->IsVisible() && Native->bNeverDistanceCull);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectCircleBricksTest, "Catalyst.Architect.Blocks.CircleCourses",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectCircleBricksTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    const FTransform Frame = FTransform::Identity;
    const auto Cell = FArchitectCell::At(FVector(100050., 1., 1.));
    const FVector Axis = Cell.Center().GetSafeNormal();
    const FVector Ray = FVector::VectorPlaneProject(FVector::RightVector, Axis).GetSafeNormal();
    const FVector Across = FVector::CrossProduct(Axis, Ray);
    const FArchitectCircleGrid Grid{FGuid::NewGuid(), Cell.Center() - Axis * 60. - Ray * 325. - Across * 20.,
        Axis, Ray, 310.};
    const auto First = Grid.At(Grid.Point(310., .02));
    TestTrue(TEXT("The guide is centred on a one-metre course"), Grid.Radius(First.Ring) == 260.
        && Grid.Radius(First.Ring + 1) == 360.);
    TestEqual(TEXT("The next course subdivides into two across this boundary"),
        Grid.Sectors(First.Ring + 1), 2 * Grid.Sectors(First.Ring));
    TestTrue(TEXT("The last and first sectors share exactly the same vertices"),
        Grid.Point(360., 1., 100.) == Grid.Point(360., 0., 100.));
    for (int32 Child = 0; Child < 2; ++Child)
    {
        const double Turn = (First.Sector + (.25 + Child * .5)) / Grid.Sectors(First.Ring);
        const FVector Normal = (Grid.Point(360., Turn) - Grid.Origin).GetSafeNormal();
        const auto Outer = Grid.AcrossSide(First, Grid.Point(360., Turn, 80.), Normal);
        const auto Inner = Grid.AcrossSide(First, Grid.Point(260., Turn, 80.), -Normal);
        TestTrue(TEXT("Aim at distinct halves of the split face to select each child"),
            Outer && Outer->Ring == First.Ring + 1 && Outer->Sector == 2 * First.Sector + Child);
        TestTrue(TEXT("Aim inward to select the previous course"), Inner && Inner->Ring == First.Ring - 1);
    }

    const auto ReserveWedge = [&](AActor& Planet, FName Material, const FGuid& Request)
    {
        return Blocks->Reserve(Planet, Frame, FArchitectBlockTarget{{}, FArchitectCircleTarget{Grid, First}},
            Material, Request);
    };
    const auto Placed = [&](const AActor* Planet, FName Tag) -> AActor*
    {
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (It->GetOwner() == Planet && It->ActorHasTag(Tag))
            {
                return *It;
            }
        }
        return nullptr;
    };
    const auto Volume = [](const AActor& Actor)
    {
        const FProcMeshSection* Mesh = CastChecked<UProceduralMeshComponent>(Actor.GetRootComponent())->GetProcMeshSection(0);
        double VolumeCm3 = 0.;
        for (int32 I = 0; I < Mesh->ProcIndexBuffer.Num(); I += 3)
        {
            const FVector& A = Mesh->ProcVertexBuffer[Mesh->ProcIndexBuffer[I]].Position;
            const FVector& B = Mesh->ProcVertexBuffer[Mesh->ProcIndexBuffer[I + 1]].Position;
            const FVector& C = Mesh->ProcVertexBuffer[Mesh->ProcIndexBuffer[I + 2]].Position;
            VolumeCm3 += FVector::DotProduct(A, FVector::CrossProduct(C, B)) / 6.;
        }
        return VolumeCm3;
    };
    const FName Sand(TEXT("SandstoneBlock"));
    const FName Granite(TEXT("GraniteBlock"));
    const FName CircleTag(TEXT("CatalystArchitectCircleBrick"));
    const FName PlanetTag(TEXT("CatalystArchitectPlanetBrick"));
    const FName FittedTag(TEXT("CatalystArchitectFittedBrick"));

    for (bool bWallFirst : {true, false})
    {
        auto* Planet = World->SpawnActor<AActor>();
        const FGuid FirstDebit = FGuid::NewGuid();
        const FGuid SecondDebit = FGuid::NewGuid();
        const auto PlaceFirst = bWallFirst ? Blocks->Reserve(*Planet, Frame, Cell, Granite, FirstDebit)
            : ReserveWedge(*Planet, Sand, FirstDebit);
        if (!TestTrue(TEXT("First debit reserves the uncut brick"), PlaceFirst))
        {
            return false;
        }
        const FArchitectCircleTarget AroundSeam{Grid, {First.Ring, Grid.Sectors(First.Ring) - 1}};
        TestFalse(TEXT("A pending reservation cannot support a neighbor"), Blocks->HasCourseNeighbor(*Planet, AroundSeam));
        Blocks->Finish(FirstDebit, true);
        if (!bWallFirst)
        {
            TestTrue(TEXT("A confirmed brick can support its neighbor across the closing seam"),
                Blocks->HasCourseNeighbor(*Planet, AroundSeam));
        }
        const AActor* Existing = Placed(Planet, bWallFirst ? PlanetTag : CircleTag);
        if (!TestNotNull(TEXT("Initial brick is confirmed"), Existing))
        {
            return false;
        }
        const double Before = Volume(*Existing);
        const auto PlaceSecond = bWallFirst ? ReserveWedge(*Planet, Sand, SecondDebit)
            : Blocks->Reserve(*Planet, Frame, Cell, Granite, SecondDebit);
        if (!TestTrue(TEXT("An intersecting brick on the other grid gets a fitted reservation"), PlaceSecond))
        {
            return false;
        }
        Blocks->Finish(SecondDebit, true);
        const AActor* Fitted = Placed(Planet, FittedTag);
        if (!TestNotNull(TEXT("A closed cut was committed"), Fitted))
        {
            return false;
        }
        TestTrue(TEXT("The fitted brick retains positive volume"), Volume(*Fitted) > 1.);
        TestEqual(TEXT("The already placed brick keeps its exact shape"), Volume(*Existing), Before);
        TestFalse(TEXT("The circle address cannot be debited twice"), ReserveWedge(*Planet, Sand, FGuid::NewGuid()));
    }

    const auto ContactArea = [](const AActor& Fitted, const AActor& Existing)
    {
        const auto& A = *CastChecked<UProceduralMeshComponent>(Fitted.GetRootComponent())->GetProcMeshSection(0);
        const auto& B = *CastChecked<UProceduralMeshComponent>(Existing.GetRootComponent())->GetProcMeshSection(0);
        const auto LocalToExisting = Fitted.GetActorTransform().GetRelativeTransform(Existing.GetActorTransform());
        double Area = 0.;
        for (int32 I = 0; I < A.ProcIndexBuffer.Num(); I += 3)
        {
            const FVector V0 = LocalToExisting.TransformPosition(A.ProcVertexBuffer[A.ProcIndexBuffer[I]].Position);
            const FVector V1 = LocalToExisting.TransformPosition(A.ProcVertexBuffer[A.ProcIndexBuffer[I + 1]].Position);
            const FVector V2 = LocalToExisting.TransformPosition(A.ProcVertexBuffer[A.ProcIndexBuffer[I + 2]].Position);
            const FVector Mid = (V0 + V1 + V2) / 3.;
            for (int32 J = 0; J < B.ProcIndexBuffer.Num(); J += 3)
            {
                if (FMath::ClosestPointOnTriangleToPoint(Mid, B.ProcVertexBuffer[B.ProcIndexBuffer[J]].Position,
                    B.ProcVertexBuffer[B.ProcIndexBuffer[J + 1]].Position,
                    B.ProcVertexBuffer[B.ProcIndexBuffer[J + 2]].Position).Equals(Mid, .01))
                {
                    Area += FVector::CrossProduct(V1 - V0, V2 - V0).Length() * .5;
                    break;
                }
            }
        }
        return Area;
    };
    const auto CheckRotatedJoin = [&](const FArchitectBlockTarget& A, const FArchitectBlockTarget& B)
    {
        auto* Planet = World->SpawnActor<AActor>();
        const auto FirstRequest = FGuid::NewGuid();
        const auto SecondRequest = FGuid::NewGuid();
        if (!TestTrue(TEXT("The first block can be placed"), Blocks->Reserve(*Planet, Frame, A, Sand, FirstRequest)))
        {
            return;
        }
        Blocks->Finish(FirstRequest, true);
        const auto* Existing = Placed(Planet, TEXT("CatalystArchitectBlock"));
        const double Before = Volume(*Existing);
        if (!TestTrue(TEXT("The incoming rotated join can be prepared and has a fitted contact"),
            Blocks->Prepare(*Planet, Frame, B) && Blocks->PreviewFitsAgainst(*Existing, FVector::ZeroVector, FVector::UpVector)))
        {
            return;
        }
        if (!TestTrue(TEXT("The preview can be reserved"), Blocks->Reserve(*Planet, Frame, B, Granite, SecondRequest)))
        {
            return;
        }
        Blocks->Finish(SecondRequest, true);
        if (const auto* Fitted = Placed(Planet, FittedTag); TestNotNull(TEXT("The fitted block was committed"), Fitted))
        {
            TestTrue(TEXT("The seam has a shared surface patch to within 0.1 mm"), ContactArea(*Fitted, *Existing) > 1.);
            TestEqual(TEXT("The existing block keeps its exact volume"), Volume(*Existing), Before);
        }
    };
    const FQuat Tilt(Ray, FMath::DegreesToRadians(15.));
    const FVector Pivot = Cell.Center();
    const FArchitectCircleGrid TiltedRing{Grid.Id, Pivot + Tilt.RotateVector(Grid.Origin - Pivot),
        Tilt.RotateVector(Axis), Tilt.RotateVector(Ray), Grid.GuideRadius, FIntPoint(0, 15)};
    const FArchitectPlaneGrid TiltedPlane{FGuid::NewGuid(), Pivot - Across * 180. + Axis * 85.,
        FQuat(Ray, FMath::DegreesToRadians(-15.)), FIntPoint(0, -15)};
    const FArchitectBlockTarget RingTarget{{}, FArchitectCircleTarget{TiltedRing, First}};
    const FArchitectBlockTarget PlaneTarget{Cell, {}, TiltedPlane};
    const FArchitectBlockTarget PlanetTarget{Cell, {}};
    CheckRotatedJoin(PlanetTarget, RingTarget);
    CheckRotatedJoin(RingTarget, PlanetTarget);
    CheckRotatedJoin(PlanetTarget, PlaneTarget);
    CheckRotatedJoin(PlaneTarget, PlanetTarget);
    CheckRotatedJoin(RingTarget, PlaneTarget);
    CheckRotatedJoin(PlaneTarget, RingTarget);
    return true;
}
#endif
