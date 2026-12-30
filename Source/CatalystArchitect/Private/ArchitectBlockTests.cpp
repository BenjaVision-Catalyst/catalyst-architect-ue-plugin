#if WITH_DEV_AUTOMATION_TESTS
#include "ArchitectBlockWorld.h"
#include "ArchitectBuildRegion.h"
#include "ArchitectDoor.h"
#include "ArchitectRegions.h"
#include "ArchitectPageStream.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectRecessTest,"Catalyst.Architect.Blocks.PocketRecess",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectRecessTest::RunTest(const FString&)
{
    auto* World = UWorld::CreateWorld(EWorldType::Game,false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    const auto Frame = FTransform::Identity;
    for (int32 End : {0,1})
    {
        auto* Planet = World->SpawnActor<AActor>();
        FArchitectCell Bottom{4,1326,901,1213};
        auto Top = Bottom;
        ++Top.RadiusMeters;
        FArchitectBlockTarget Door{Bottom,{}};
        auto Fit = MakeShared<FArchitectVolumeFit>();
        auto& P = Fit->Pane.Emplace();
        P.Cells = {Bottom,Top};
        P.Axis = 0;
        P.Depth = End ? 86 : 500;
        P.Hinge = End;
        P.bPocket = true;
        Door.VolumeFit = Fit;
        FArchitectDoor D;
        if (!TestTrue(TEXT("Fit the existing frameless door"),D.Fit(Door))) return false;
        auto Wall = Bottom;
        Wall.V += End ? 1 : -1;
        const auto HostId = FGuid::NewGuid(), DoorId = FGuid::NewGuid();
        const auto Host = Door.AtSlot(Wall);
        const auto AddHost = [&]{return Blocks->TrackPlacement(*Planet,Frame,Host,TEXT("SandstoneBlock"),HostId);};
        if (!End && !TestTrue(TEXT("Wall first"),AddHost())) return false;
        if (!TestTrue(TEXT("Door accepted"),Blocks->TrackPlacement(*Planet,Frame,Door,TEXT("GlassPocketDoor"),DoorId))) return false;
        if (End && !TestTrue(TEXT("Late wall"),AddHost())) return false;
        const FVector Start = D.Pivot()-D.Up*45.-D.Across*.1;
        const auto Distance = [&](double Offset)
        {
            const FVector A = Start+D.Normal*Offset;
            FHitResult Hit;
            if (!World->LineTraceSingleByChannel(Hit,A,A-D.Across*150.,ECC_Visibility)) return -1.;
            TestTrue(TEXT("Stone remains the cutter target"),Blocks->IdentityOf(*Planet,Hit.GetActor())==HostId);
            return double(Hit.Distance);
        };
        TestTrue(TEXT("Track reaches the back of the receiving block"),Distance(0.)>D.Length()-1.);
        for (double Side : {-1.,1.})
            TestTrue(TEXT("Stone remains on each lip"),FMath::IsWithin(Distance(Side*1.2),0.,3.));
        TestTrue(TEXT("Address retained"),Blocks->PieceAt(*Planet,Wall)==HostId);
        if (!TestTrue(TEXT("Retire the fixture"),Blocks->UnloadPlacement(*Planet,Door,DoorId))) return false;
        TestTrue(TEXT("Full stone returns"),FMath::IsWithin(Distance(0.),0.,3.));
        // Rejoin with the same door or its replacement. An open leaf now
        // occupies the recess, so check passage across the doorway instead.
        const FArchitectDoorPose Snapshot{DoorId,32767};
        const FGuid Installed = End ? DoorId : FGuid::NewGuid();
        if (!TestTrue(TEXT("Rejoin"),Blocks->TrackPlacement(*Planet,Frame,Door,TEXT("GlassPocketDoor"),Installed,
            {},{&Snapshot,1}))) return false;
        FHitResult Leaf;
        const bool bBlocked = World->LineTraceSingleByChannel(Leaf,D.Center-D.Normal*40.,D.Center+D.Normal*40.,ECC_Visibility);
        TestEqual(TEXT("Only the matching snapshot opens collision at install"),bBlocked,!End);
        if (!TestTrue(TEXT("Unload after rejoin"),Blocks->UnloadPlacement(*Planet,Door,Installed))) return false;
        if (!TestTrue(TEXT("Release wall"),Blocks->UnloadPlacement(*Planet,Host,HostId))) return false;
    }
    return true;
}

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
    const auto& Slope = Native->GetWalkableSlopeOverride();
    TestTrue(TEXT("A 45 degree shell seam and slopes through 50 degrees are walkable"),
        FMath::IsNearlyEqual(Slope.ModifyWalkableFloorZ(.71f), FMath::Cos(FMath::DegreesToRadians(50.f))));
    TestTrue(TEXT("A character with a higher limit retains it"), Slope.ModifyWalkableFloorZ(.5f) == .5f);
    TestTrue(TEXT("Native build surfaces still block character movement"),
        Native->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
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
        if (!Blocks->IsPlacedBlock(*It, *Planet)) continue;
        const auto* Copy = FindObject<UProceduralMeshComponent>(*It, TEXT("ArchitectPresentedMesh"));
        const auto* Unit = FindObject<UStaticMeshComponent>(*It, TEXT("ArchitectUnitSurface"));
        const bool bCopy = Copy && Copy->IsVisible();
        const bool bUnit = Unit && Unit->IsVisible();
        TestTrue(TEXT("Exactly one projected representation per piece"), bCopy != bUnit);
        if (bCopy || bUnit)
        {
            // Rectangular rough granite uses the registered displaced unit mesh.
            const USceneComponent* Surface = bCopy ? static_cast<const USceneComponent*>(Copy) : Unit;
            TestTrue(TEXT("Each visible surface follows the current projection"),
                Surface->GetComponentLocation().Equals(It->GetActorLocation()+Offset, .5));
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectCircleLayersTest, "Catalyst.Architect.Blocks.CircleLayers",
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
    TestEqual(TEXT("The exact lower face maps to layer zero on a non-cardinal axis"), First.Layer, 0);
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
        const auto Outer = Grid.AcrossFace(First, Grid.Point(360., Turn, 80.), Normal);
        const auto Inner = Grid.AcrossFace(First, Grid.Point(260., Turn, 80.), -Normal);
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
        if (!TestNotNull(bWallFirst ? TEXT("The circle brick is cut against the wall")
            : TEXT("The wall brick is cut against the circle"), Fitted))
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
            if (B.CellGrid && B.CellGrid->bSphere)
            {
                FArchitectPiece Piece;
                Piece.Address = FArchitectAddress::FromTarget(B);
                Piece.Definition = Granite;
                Piece.Id = SecondRequest;
                TestTrue(TEXT("Shared sphere address preserves its grid and shell"), Piece.Address.Matches(B));
                const auto& Section = *CastChecked<UProceduralMeshComponent>(Fitted->GetRootComponent())->GetProcMeshSection(0);
                for (const uint32 Index : Section.ProcIndexBuffer)
                {
                    const auto& Vertex = Section.ProcVertexBuffer[Index];
                    Piece.CutVertices.Add(FVector3f(Vertex.Position));
                    Piece.CutNormals.Add(FVector3f(Vertex.Normal));
                    Piece.CutUV.Add(FVector2f(Vertex.UV0));
                }
                auto* OtherPlanet = World->SpawnActor<AActor>();
                auto* Replica = Blocks->ReceivePiece(*OtherPlanet, Frame, Piece);
                if (TestNotNull(TEXT("An accepted cut creates collision without the neighbour already loaded"), Replica))
                {
                    TestTrue(TEXT("The replica touches the same wall patch"), ContactArea(*Replica, *Existing) > 1.);
                    TestFalse(TEXT("A duplicate replicated piece cannot replace its slot"),
                        Blocks->ReceivePiece(*OtherPlanet, Frame, Piece) != nullptr);
                    Blocks->RetirePiece(*OtherPlanet, B, *Replica);
                    TestNotNull(TEXT("The same piece returns after its region becomes relevant again"),
                        Blocks->ReceivePiece(*OtherPlanet, Frame, Piece));
                }
            }
        }
    };
    const FQuat Tilt(Ray, FMath::DegreesToRadians(15.));
    const FVector Pivot = Cell.Center();
    const FArchitectCircleGrid TiltedRing{Grid.Id, Pivot + Tilt.RotateVector(Grid.Origin - Pivot),
        Tilt.RotateVector(Axis), Tilt.RotateVector(Ray), Grid.GuideRadius, FIntPoint(0, 15)};
    const FVector PlanePivot = Pivot - Across * 180. + Axis * 85.;
    const FQuat PlaneRotation(Ray, FMath::DegreesToRadians(-15.));
    const FArchitectSurveyCellGrid TiltedPlane{FGuid::NewGuid(),
        FTransform(PlaneRotation, PlanePivot - PlaneRotation.RotateVector(PlanePivot)), FIntPoint(0, -15)};
    const FArchitectBlockTarget RingTarget{{}, FArchitectCircleTarget{TiltedRing, First}};
    const FArchitectBlockTarget PlaneTarget{Cell, {}, TiltedPlane};
    const FArchitectBlockTarget PlanetTarget{Cell, {}};
    CheckRotatedJoin(PlanetTarget, RingTarget);
    CheckRotatedJoin(RingTarget, PlanetTarget);
    CheckRotatedJoin(PlanetTarget, PlaneTarget);
    CheckRotatedJoin(PlaneTarget, PlanetTarget);
    CheckRotatedJoin(RingTarget, PlaneTarget);
    CheckRotatedJoin(PlaneTarget, RingTarget);
    const FVector SphereCenter = Cell.Center() - Axis * 250. - Across * 35.;
    const FArchitectSurveyCellGrid Sphere{FGuid::NewGuid(), FTransform(Tilt, SphereCenter), {0, 15}, true};
    const FArchitectBlockTarget SphereTarget{Sphere.At(Cell.Center()), {}, Sphere};
    CheckRotatedJoin(PlanetTarget, SphereTarget);
    CheckRotatedJoin(SphereTarget, PlanetTarget);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSphereLayersTest, "Catalyst.Architect.Blocks.SphereLayers",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectSphereLayersTest::RunTest(const FString&)
{
    const FQuat Rotation(FVector::UpVector, .31);
    const FArchitectSurveyCellGrid Grid{FGuid::NewGuid(), FTransform(Rotation, FVector(100000., 200., 300.)), {15, 0}, true};
    const FArchitectCell Parent{0, 2, 3, 1};
    const FVector SeamDirection = FVector(-1., 1., 0.).GetSafeNormal();
    const FVector Seam = Grid.Point(Parent.Point(4., 1.5, 250.));
    const auto Adjacent = Grid.AcrossFace(Parent, Seam, Rotation.RotateVector(SeamDirection));
    TestTrue(TEXT("A sideways placement wraps onto the next cube face in the same shell"),
        Adjacent && Adjacent->RadiusMeters == 2 && Adjacent->Face == 2);
    if (Adjacent)
    {
        const auto Back = Grid.AcrossFace(*Adjacent, Seam, Rotation.RotateVector(-SeamDirection));
        TestTrue(TEXT("The seam can be crossed in both directions"), Back && *Back == Parent);
    }

    TSet<FArchitectCell> Children;
    for (const double U : {3.25, 3.75})
    {
        for (const double V : {1.25, 1.75})
        {
            const FVector Hit = Parent.Point(U, V, 296.);
            const FVector Normal = Rotation.RotateVector(Hit.GetSafeNormal());
            const auto Child = Grid.AcrossFace(Parent, Grid.Point(Hit), Normal);
            if (!TestTrue(TEXT("An outer chord hit resolves to the next shell"), Child && Child->RadiusMeters == 3))
            {
                return false;
            }
            Children.Add(*Child);
            const auto Back = Grid.AcrossFace(*Child, Grid.Point(Hit), -Normal);
            TestTrue(TEXT("The finer cell places inward onto its exact parent"), Back && *Back == Parent);
        }
    }
    TestEqual(TEXT("One outward face leads to four distinct finer cells"), Children.Num(), 4);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSphereSurfaceTest, "Catalyst.Architect.Blocks.SphereSurface",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectSphereSurfaceTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    const FVector Origin(100000., -350., 72000.);
    const FArchitectSurveyCellGrid Grid{FGuid::NewGuid(), FTransform(FQuat(FVector::RightVector, .37), Origin), {}, true};
    const auto Place = [&](const FArchitectCell& Cell)
    {
        const FGuid Id = FGuid::NewGuid();
        return Blocks->TrackPlacement(*Planet, FTransform::Identity, {Cell, {}, Grid}, TEXT("SandstoneBlock"), Id);
    };
    if (!TestTrue(TEXT("The core has a closed skin"), Place({}))) return false;
    for (int32 Face = 0; Face < 6; ++Face)
        for (int32 U = 0; U < 2; ++U)
            for (int32 V = 0; V < 2; ++V)
                if (!TestTrue(TEXT("Every shell address is independently available"), Place({Face, 1, U, V}))) return false;

    if (!Blocks->UpdateResidency(*Planet, FTransform::Identity, {&Origin,1})) return false;
    const FVector Delta(0., 0., 20.);
    Blocks->PresentBlocks(*Planet, true, [&](const FVector& P, FVector& Q) { Q = P + Delta; return true; }, true);
    // Match the full projected triangle stream across material/region boundaries.
    TMap<FVector, TArray<FVector>> Corners;
    int32 DisplayCount = 0, NativeCount = 0;
    TInlineComponentArray<UProceduralMeshComponent*> Surfaces(Planet);
    for (auto* Surface : Surfaces)
    {
        if (!Surface->ComponentHasTag(TEXT("ArchitectRegion"))) continue;
        TestTrue(TEXT("Only batches render the sphere"), Surface->IsVisible()
            && Surface->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
        for (int32 Section = 0; Section < Surface->GetNumSections(); ++Section)
        {
            const auto& Display = *Surface->GetProcMeshSection(Section);
            for (uint32 Index : Display.ProcIndexBuffer)
            {
                const auto& Vertex = Display.ProcVertexBuffer[Index];
                const FVector P = Surface->GetComponentTransform().TransformPosition(Vertex.Position);
                Corners.FindOrAdd((P - Delta - Origin).GridSnap(.001)).Add(Vertex.Normal);
                ++DisplayCount;
            }
        }
    }
    TSet<FGuid> Ids;
    TMap<FIntVector, int32> Inner;
    double Error = 0.;
    double Alignment = 1.;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        const auto* Target = Blocks->GuideOf(*Planet, *It);
        if (!Target) continue;
        Ids.Add(Blocks->IdentityOf(*Planet, *It));
        auto* Native = CastChecked<UProceduralMeshComponent>(It->GetRootComponent());
        const auto& S = *Native->GetProcMeshSection(0);
        if (!TestTrue(TEXT("Native sphere supplies only collision"), !Native->IsVisible() && S.bEnableCollision))
            return false;
        const FVector Offset = It->GetActorLocation() - Origin;
        for (uint32 K : S.ProcIndexBuffer)
        {
            const auto& Vertex = S.ProcVertexBuffer[K];
            auto* Found = Corners.Find((Offset + Vertex.Position).GridSnap(.001));
            if (!Found) { AddError(TEXT("Missing projected vertex")); return false; }
            const int32 Index = Found->IndexOfByPredicate([&](const FVector& N) { return N.Equals(Vertex.Normal,.0001); });
            if (Index == INDEX_NONE) { AddError(TEXT("Projected normal mismatch")); return false; }
            Found->RemoveAtSwap(Index);
            ++NativeCount;
        }
        for (int32 I = 0; I < S.ProcIndexBuffer.Num(); I += 3)
        {
            const auto At = [&](int32 J) { return Offset + S.ProcVertexBuffer[S.ProcIndexBuffer[I + J]].Position; };
            const FVector A = At(0), B = At(1), C = At(2);
            const double R = A.Length();
            if (FMath::Abs(B.Length() - R) > .001 || FMath::Abs(C.Length() - R) > .001) continue;
            const FVector Nearest = FMath::ClosestPointOnTriangleToPoint(FVector::ZeroVector, A, B, C);
            Error = FMath::Max(Error, R - Nearest.Length());
            const bool bInside = R < 150. && Target->Cell.RadiusMeters == 1;
            if (R < 150.)
            {
                // Match the core against all 24 inward patches, including the diagonals.
                const FVector Key = (A + B + C) * 100.;
                Inner.FindOrAdd(FIntVector(FMath::RoundToInt(Key.X), FMath::RoundToInt(Key.Y),
                    FMath::RoundToInt(Key.Z))) += bInside ? -1 : 1;
            }
            for (int32 J = 0; J < 3; ++J)
            {
                const auto K = S.ProcIndexBuffer[I + J];
                const FVector Expected = At(J).GetSafeNormal() * (bInside ? -1. : 1.);
                Alignment = FMath::Min(Alignment, Expected | S.ProcVertexBuffer[K].Normal);
            }
        }
    }
    TestTrue(TEXT("All pieces retain their own identity"), Ids.Num() == 25 && !Ids.Contains(FGuid()));
    TestTrue(TEXT("The entire triangle stays within 3 mm"), Error > 0. && Error <= .3001);
    TestEqual(TEXT("All projected corners match the native skin"), DisplayCount, NativeCount);
    TestTrue(TEXT("Native normals are radial"), Alignment > .99999);
    TestTrue(TEXT("Core and shell meet"), !Inner.IsEmpty());
    for (const auto& Pair : Inner)
        if (!TestEqual(TEXT("Every internal triangle has an opposite"), Pair.Value, 0)) return false;
    const FVector Direction = Grid.BodyFromGrid.TransformVectorNoScale(FVector(1., .036, .036).GetSafeNormal());
    FHitResult Hit;
    TestTrue(TEXT("Visibility traces hit the accepted outer skin within 3 mm"),
        World->LineTraceSingleByChannel(Hit, Origin + Direction * 220., Origin + Direction * 180., ECC_Visibility)
        && Ids.Contains(Blocks->IdentityOf(*Planet, Hit.GetActor())) && FMath::Abs(Hit.Distance - 20.) <= .3001);
    return true;
}

bool FArchitectCircleLayersTest::RunTest(const FString&)
{
    constexpr double Course = FArchitectCircleGrid::CourseCm;
    const FVector Axis = FVector::ForwardVector;
    const FArchitectCircleGrid Grid{FGuid::NewGuid(), Axis * 99900., Axis, FVector::RightVector,
        661., FIntPoint::ZeroValue, true};
    const int32 Ring = Grid.AtLayer(Grid.Point(Grid.GuideRadius, 0., Course), 0).Ring;
    const FVector Reference = Grid.Point(Grid.GuideRadius, .1, Course);
    const FVector Higher = Grid.Point(Grid.GuideRadius, .1, Course + 40000.);
    TestTrue(TEXT("The elevated ring keeps its angular footprint"), Reference.GetSafeNormal().Equals(Higher.GetSafeNormal()));
    TestTrue(TEXT("A ring at 1400 m is 40 percent wider than at 1000 m"), Higher.Equals(Reference * 1.4));
    TestFalse(TEXT("A circle cannot claim the planet core"), Grid.IsValidLayer(-999));

    const int32 Coarse = Grid.Sectors(Ring, 0);
    int32 Split = 1;
    while (Split <= 6 && Grid.Sectors(Ring, Split) == Coarse)
    {
        ++Split;
    }
    if (!TestTrue(TEXT("The first widening split doubles the ring"), Split <= 6 && Grid.Sectors(Ring, Split) == 2 * Coarse))
    {
        return false;
    }
    const FArchitectCircleSlot Parent{Ring, 3, Split - 1};
    const double Seam = Course * Split;
    const auto LeftPoint = Grid.Point(Grid.GuideRadius, (Parent.Sector + .25) / Coarse, Seam);
    const auto RightPoint = Grid.Point(Grid.GuideRadius, (Parent.Sector + .75) / Coarse, Seam);
    const auto Left = Grid.AcrossFace(Parent, LeftPoint, Axis);
    const auto Right = Grid.AcrossFace(Parent, RightPoint, Axis);
    if (!TestTrue(TEXT("Both halves of the top face target separate upper bricks"), Left && Right
        && *Left == FArchitectCircleSlot{Ring, 2 * Parent.Sector, Split}
        && *Right == FArchitectCircleSlot{Ring, 2 * Parent.Sector + 1, Split}))
    {
        return false;
    }
    const auto BelowLeft = Grid.AcrossFace(*Left, LeftPoint, -Axis);
    const auto BelowRight = Grid.AcrossFace(*Right, RightPoint, -Axis);
    TestTrue(TEXT("Both finer bottom faces lead to the same lower brick"),
        BelowLeft && BelowRight && *BelowLeft == Parent && *BelowRight == Parent);

    const FArchitectCircleGrid Free{FGuid::NewGuid(), FVector(100000., 20., 0.), FVector::RightVector, Axis, 661.};
    const FArchitectCircleSlot FlatSlot{Ring, 0, 0};
    const auto Below = Free.AcrossFace(FlatSlot, Free.Point(Free.GuideRadius, .25 / Free.Sectors(Ring)), -Free.Axis);
    TestTrue(TEXT("A rotated circle can stack backwards with its original width"), Below && Below->Layer == -1
        && Free.Sectors(Ring, Below->Layer) == Free.Sectors(Ring, 0)
        && (Free.Center(FlatSlot) - Free.Center(*Below)).Equals(Free.Axis * Course));

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    TArray<TArray<FVector>> Faces;
    for (const auto& Slot : {Parent, *Left, *Right})
    {
        const auto Request = FGuid::NewGuid();
        const FArchitectBlockTarget Target{{}, FArchitectCircleTarget{Grid, Slot}};
        if (!TestTrue(TEXT("Each vertical slot reserves independently"),
            Blocks->Reserve(*Planet, FTransform::Identity, Target, TEXT("SandstoneBlock"), Request)))
        {
            return false;
        }
        Blocks->Finish(Request, true);
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            const auto* Guide = Blocks->GuideOf(*Planet, *It);
            if (!Guide || Guide->Circle->Slot != Slot)
            {
                continue;
            }
            auto& Face = Faces.AddDefaulted_GetRef();
            auto* Mesh = CastChecked<UProceduralMeshComponent>(It->GetRootComponent());
            const auto& Section = *Mesh->GetProcMeshSection(0);
            for (int32 Index = 0; Index < Section.ProcIndexBuffer.Num(); Index += 3)
            {
                FVector Vertices[3];
                bool bOnFace = true;
                for (int32 Corner = 0; Corner < 3; ++Corner)
                {
                    Vertices[Corner] = Mesh->GetComponentTransform().TransformPosition(
                        Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + Corner]].Position);
                    bOnFace &= FMath::IsNearlyEqual(FVector::DotProduct(Vertices[Corner] - Grid.Origin, Axis), Seam, .001);
                }
                if (bOnFace)
                {
                    Face.Append(Vertices, 3);
                }
            }
            break;
        }
    }
    if (!TestEqual(TEXT("All three adjoining meshes were placed"), Faces.Num(), 3))
    {
        return false;
    }
    auto& UpperFaces = Faces[1];
    UpperFaces.Append(Faces[2]);
    const auto& LowerFace = Faces[0];
    bool bCapMeshesMatch = LowerFace.Num() >= 6 && LowerFace.Num() == UpperFaces.Num();
    for (int32 A = 0; bCapMeshesMatch && A < LowerFace.Num(); A += 3)
    {
        bCapMeshesMatch = false;
        for (int32 B = 0; B < UpperFaces.Num() && !bCapMeshesMatch; B += 3)
        {
            for (int32 Corner = 0; Corner < 3; ++Corner)
            {
                bCapMeshesMatch |= LowerFace[A].Equals(UpperFaces[B + Corner], .001)
                    && LowerFace[A + 1].Equals(UpperFaces[B + (Corner + 2) % 3], .001)
                    && LowerFace[A + 2].Equals(UpperFaces[B + (Corner + 1) % 3], .001);
            }
        }
    }
    TestTrue(TEXT("The two upper meshes cover the coarse cap with the same oppositely wound triangles"), bCapMeshesMatch);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectDistanceTest, "Catalyst.Architect.Blocks.CurvedResidency",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectDistanceTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    const FVector Origin(6400., 6400., 6400.);
    const FArchitectSurveyCellGrid Grid{FGuid::NewGuid(), FTransform(Origin), {}, true};
    const FArchitectBlockTarget A{{0,1,1,1}, {}, Grid}, B{{2,1,0,1}, {}, Grid};
    const FGuid First = FGuid::NewGuid(), Second = FGuid::NewGuid();
    if (!TestTrue(TEXT("Two neighbouring sphere blocks"),
        Blocks->TrackPlacement(*Planet, FTransform::Identity, A, TEXT("SandstoneBlock"), First)
        && Blocks->TrackPlacement(*Planet, FTransform::Identity, B, TEXT("SandstoneBlock"), Second))) return false;

    const auto Observe = [&](double Distance)
    {
        const FVector At = Origin + FVector(Distance,0,0);
        TestTrue(TEXT("Update curved residency"), Blocks->UpdateResidency(*Planet, FTransform::Identity, {&At,1}));
        Blocks->PresentBlocks(*Planet, true, [](const FVector& In, FVector& Out) { Out = In; return true; });
    };
    const auto Hit = [&]() -> AActor*
    {
        FHitResult H;
        const auto Direction = (A.Center() - Origin + FVector(0., 3., 0.)).GetSafeNormal();
        World->LineTraceSingleByChannel(H, Origin + Direction * 260., A.Center(), ECC_Visibility);
        return H.GetActor();
    };
    const auto Count = [&]()
    {
        int32 Total = 0;
        TInlineComponentArray<UProceduralMeshComponent*> Meshes(Planet);
        for (auto* Mesh : Meshes)
        {
            if (!Mesh->ComponentHasTag(TEXT("ArchitectRegion"))) continue;
            TestTrue(TEXT("A visible render batch never supplies collision"),
                Mesh->IsVisible() && Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision
                && Mesh->bNeverDistanceCull);
            for (int32 I = 0; I < Mesh->GetNumSections(); ++I)
                Total += Mesh->GetProcMeshSection(I)->ProcIndexBuffer.Num()/3;
        }
        return Total;
    };
    Observe(0.);
    auto* Block = Hit();
    if (!TestNotNull(TEXT("The exact near mesh is traceable"), Block)) return false;
    auto* Native = CastChecked<UProceduralMeshComponent>(Block->GetRootComponent());
    const int32 Full = Native->GetProcMeshSection(0)->ProcIndexBuffer.Num()/3;
    TestEqual(TEXT("Near hit keeps its ID"), Blocks->IdentityOf(*Planet, Block), First);
    Observe(4400.);
    const int32 Mid = Count();
    TestTrue(TEXT("The middle tier simplifies both skins"), Mid > 0 && Mid < 2*Full);
    TestTrue(TEXT("Same-material shapes share a section"),
        Blocks->RegionalStats(*Planet).Contains(TEXT("meshes=1 sections=1 ")));
    TestNull(TEXT("The exact collider is inactive"), Hit());
    Observe(500000.);
    const int32 Far = Count();
    AddInfo(FString::Printf(TEXT("Sphere pair triangles near=%d middle=%d far=%d"), 2*Full, Mid, Far));
    TestTrue(TEXT("Horizon detail is cheaper and remains visible"), Far > 0 && Far < Mid);
    TestTrue(TEXT("The distant hit mesh and address remain intact"),
        Native->GetProcMeshSection(0)->ProcIndexBuffer.Num() == 3*Full
        && Blocks->IdentityOf(*Planet, Block) == First && !Blocks->Prepare(*Planet,FTransform::Identity,A));
    Observe(0.);
    TestTrue(TEXT("Return restores the full batched skin and exact collider"),
        Count() == 2*Full && Hit() == Block && !Native->IsVisible());
    // The closest observer owns the detail decision, independent of order.
    const FVector Both[] = {Origin + FVector(500000.,0,0), Origin};
    TestTrue(TEXT("A second local player retains physical contact"),
        Blocks->UpdateResidency(*Planet, FTransform::Identity, Both) && Hit() == Block);
    Observe(500000.);
    TestEqual(TEXT("Revisit reuses the same detail"), Count(), Far);
    Blocks->RetirePiece(*Planet, A, *Block);
    Observe(500000.);
    TestTrue(TEXT("Retirement removes only one member"), Count() > 0 && Count() < Far);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectBodyPageTest, "Catalyst.Architect.Blocks.BodySpaceProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectBodyPageTest::RunTest(const FString&)
{
    FArchitectRegions Data;
    const FArchitectCell C{4,1351,427,1737};
    if (!Data.Add(C,TEXT("SandstoneBlock"),FGuid(1,2,3,4))) return false;
    const FIntVector K = Data.Cells.FindChecked(C).Key;
    Data.Regions.FindChecked(K).Detail = FArchitectRegions::EDetail::Full;
    const auto Original = FArchitectPageStream::Signature(Data,{K});
    Data.Cells.FindChecked(C).Id = FGuid();
    const auto Root = FIntVector(FMath::FloorToInt(K.X/4.),FMath::FloorToInt(K.Y/4.),FMath::FloorToInt(K.Z/4.))*4;
    Data.Cells.FindChecked(C).Key = Root;
    if (Root != K) Data.Regions.Add(Root,FArchitectRegions::FRegion(Data.Regions.FindChecked(K)));
    TestTrue(TEXT("A visual run and its exact checkout share one surface"),
        Original == FArchitectPageStream::Signature(Data,{Root}));
    Data.Cells.FindChecked(C).Material = TEXT("GraniteBlock");
    TestTrue(TEXT("Changing finish invalidates the surface"),
        Original != FArchitectPageStream::Signature(Data,{Root}));
    FArchitectRegions::FBatch Page;
    Page.Positions = {C.Center(), C.Center()+FVector(12,34,56)};
    Page.PresentBody(FTransform::Identity,true);
    TestTrue(TEXT("First upload"),Page.bUpload);
    const auto Vertices = Page.Projected;
    const FTransform Body(FQuat(FVector::UpVector,.7),FVector(1.e8,300,10));
    Page.PresentBody(Body,false);
    TestTrue(TEXT("Body motion keeps encoded vertices"),!Page.bUpload && Vertices==Page.Projected);
    TestTrue(TEXT("Region pivot follows the body"),
        Page.Pose.TransformPosition(Vertices[1]).Equals(Body.TransformPosition(Page.Positions[1]),1.e-6));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectProjectionTest, "Catalyst.Architect.Blocks.RegionalProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectProjectionTest::RunTest(const FString&)
{
    FArchitectRegions::FBatch R;
    R.Positions = {{0,0,0},{200,0,0},{0,200,0},{10,10,0}};
    const auto Identity = [](const FVector& P, FVector& Q) { Q = P; return true; };
    R.ProjectVertices(FTransform::Identity, Identity, true, true);
    TestTrue(TEXT("Initial upload"), R.bUpload);
    auto Far = R;
    Far.SetObserverDistance(FMath::Square(50000.));
    TestEqual(TEXT("Horizon reuse is capped"),Far.MaxReuseErrorCm,2.);
    const auto WarpOne = [](const FVector& P, FVector& Q)
        { Q=P; if (P.X==10.) Q.Z+=1.; return true; };
    Far.ProjectVertices(FTransform::Identity,WarpOne,false,true);
    TestFalse(TEXT("Subpixel distant motion preserves the hierarchy"),Far.bUpload);
    Far.SetObserverDistance(FMath::Square(1500.));
    TestEqual(TEXT("Near fit keeps the original half millimetre bound"),Far.MaxReuseErrorCm,.05);
    Far.bRootOnly = true;
    Far.ProjectVertices(FTransform::Identity,WarpOne,false,true);
    TestTrue(TEXT("Evicted CPU source needs reloading without losing its old reference"),
        Far.bUpload && Far.Uploaded==R.Uploaded);
    Far.bRootOnly = false;
    Far.ProjectVertices(FTransform::Identity,WarpOne,false,true);
    TestTrue(TEXT("Near geometry refreshes on re-entry"),Far.bUpload && Far.Uploaded!=R.Uploaded);
    const FTransform Motion(FQuat(FVector::UpVector, .3), FVector(300,400,500));
    double Warp = 0.;
    const auto Chart = [&](const FVector& P, FVector& Q)
    {
        Q = Motion.TransformPosition(P);
        if (P.X == 10.) Q.Z += Warp;
        return true;
    };
    R.ProjectVertices(FTransform::Identity, Chart, false, true);
    TestTrue(TEXT("Rigid motion changes only the component transform"), !R.bUpload && R.Pose.Equals(Motion));
    for (int32 I = 1; I <= 10; ++I)
    {
        Warp = I*.01;
        R.ProjectVertices(FTransform::Identity, Chart, false, true);
        for (int32 J = 0; J < R.Positions.Num(); ++J)
        {
            FVector Expected;
            Chart(R.Positions[J], Expected);
            TestTrue(TEXT("Repeated small changes stay bounded"),
                FVector::Dist(Expected, R.Pose.TransformPosition(R.Uploaded[J])) <= .05001);
        }
    }
    Warp = 5.;
    R.ProjectVertices(FTransform::Identity, Chart, false, true);
    TestTrue(TEXT("One displaced interior vertex forces a fresh upload"), R.bUpload);
    R.ProjectVertices(FTransform::Identity, [](const FVector& P, FVector& Q)
        { Q = P + FVector(1,2,3); return P.X != 10.; }, false, true);
    TestTrue(TEXT("Chart edge resets the entire batch"), R.bUpload && R.Uploaded == R.Positions);
    FArchitectRegions::FBatch Column;
    Column.Positions = {{1,0,0},{2,0,0},{3,0,0},{2,1,0}};
    int32 Calls = 0;
    Column.ProjectVertices(FTransform::Identity, [&](const FVector& P, FVector& Q)
    {
        ++Calls;
        Q = P + FVector(10,20,30);
        return true;
    }, true, true, true);
    TestEqual(TEXT("Project column endpoints and the separate ray"), Calls, 3);
    TestTrue(TEXT("Interior altitude follows the chart"),
        Column.Pose.TransformPosition(Column.Uploaded[1]).Equals(FVector(12,20,30)));
    Column.ProjectVertices(FTransform::Identity, [](const FVector& P, FVector& Q)
        { Q = P * 2.; return P.X < 3.; }, false, true, true);
    TestTrue(TEXT("Endpoint outside chart restores entire column"), Column.Uploaded[1].Equals(FVector(1,0,0)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectResidencyTest, "Catalyst.Architect.Blocks.RegionalResidency",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectResidencyTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    const FArchitectCell Lower{4,1351,427,1737}, Upper{4,1352,427,1737};
    const auto Id = FGuid::NewGuid();
    const FName Type(TEXT("SandstoneBlock"));
    TestTrue(TEXT("Index accepted piece"), Blocks->TrackCell(*Planet, Lower, Type, Id));
    TestFalse(TEXT("Reject duplicate ID"), Blocks->TrackCell(*Planet, Upper, Type, Id));
    TestFalse(TEXT("Reject occupied cell"), Blocks->TrackCell(*Planet, Lower, Type, FGuid::NewGuid()));
    TestTrue(TEXT("Two stacked pieces"), Blocks->TrackCell(*Planet, Upper, Type, FGuid::NewGuid()));
    const auto Observe = [&](double Cm)
    {
        const FVector Observer = Lower.Center() + FVector(Cm,0,0);
        TestTrue(TEXT("Update residency"), Blocks->UpdateResidency(*Planet, FTransform::Identity, {&Observer,1}));
        TestTrue(TEXT("Retain ID and occupancy"), Blocks->PieceAt(*Planet, Lower) == Id && Blocks->IsOccupied(*Planet, Lower));
    };
    const auto HasFloor = [&]()
    {
        FHitResult Hit;
        const auto End = Upper.Center();
        return World->LineTraceSingleByChannel(Hit, End+End.GetSafeNormal()*120., End, ECC_Visibility)
            && Blocks->IsPlacedBlock(Hit.GetActor(), *Planet);
    };
    Observe(50000.);
    TestFalse(TEXT("Far mesh has no physics"), HasFloor());
    TestTrue(TEXT("Cull both interior faces"), Blocks->RegionalStats(*Planet).Contains(TEXT("exposed=10 ")));
    TestFalse(TEXT("Cannot reserve distant cell twice"),
        Blocks->Reserve(*Planet, FTransform::Identity, Lower, Type, FGuid::NewGuid()));
    int32 Projected = 0;
    const auto Project = [&](const FVector& P, FVector& Out)
        { ++Projected; Out = P + FVector(200,0,0); return true; };
    Blocks->PresentBlocks(*Planet, true, Project);
    TestTrue(TEXT("Project region through chart"), Projected > 0);
    Projected = 0;
    Blocks->PresentBlocks(*Planet, false, Project);
    TestEqual(TEXT("Stable chart reuses geometry"), Projected, 0);
    Observe(4000.);
    Blocks->PresentBlocks(*Planet, false, Project);
    TestTrue(TEXT("Middle distance keeps exposed surfaces"), Blocks->RegionalStats(*Planet).Contains(TEXT("mid=2 ")));
    Projected = 0;
    Observe(0.);
    Blocks->PresentBlocks(*Planet, false, Project);
    TestEqual(TEXT("Collision activation reuses the surface"), Projected, 0);
    TestTrue(TEXT("Near cells stay batched"), Blocks->RegionalStats(*Planet).Contains(TEXT("exposed=10 ")));
    TestTrue(TEXT("Native floor returns"), HasFloor());
    Observe(1700.);
    TestTrue(TEXT("Retain collision in the hysteresis band"), HasFloor());
    Observe(2100.);
    TestFalse(TEXT("Retire collision outside the band"), HasFloor());
    Observe(1700.);
    TestFalse(TEXT("Do not recreate collision early"), HasFloor());
    Blocks->PresentBlocks(*Planet, false, Project);
    TestEqual(TEXT("Collision exits without a reproject"), Projected, 0);
    Observe(50000.);
    Blocks->PresentBlocks(*Planet, false, Project);
    TestFalse(TEXT("Departing retires physics"), HasFloor());
    Blocks->RestoreNativeBlocks(*Planet);
    Observe(0.);
    TestTrue(TEXT("Revisit restores floor"), HasFloor());

    // A coarse roof has four fine neighbours. One fine block hides just
    // its own quarter. Removing it must expose that same quarter again.
    FArchitectRegions Split;
    const FArchitectCell Coarse{4,1365,427,1737}, Fine{4,1366,854,3474};
    const auto CountFaces = [&]()
    {
        FArchitectRegions::FBatch Batch;
        Split.Regions.GenerateKeyArray(Batch.Children);
        Split.Build(Batch);
        return Batch.Exposed;
    };
    TestTrue(TEXT("Index split layer"), Split.Add(Coarse, Type, Id));
    TestEqual(TEXT("Four exposed roof tiles"), CountFaces(), 9);
    TestTrue(TEXT("Index finer adjacent layer"), Split.Add(Fine, Type, FGuid::NewGuid()));
    TestEqual(TEXT("Cull one roof tile and one bottom"), CountFaces(), 13);
    Split.Remove(Fine);
    TestEqual(TEXT("Removal restores all roof tiles"), CountFaces(), 9);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectProxyTest, "Catalyst.Architect.Blocks.ColliderReuse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectProxyTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    const FArchitectCell A{4,1351,427,1737}, B{4,1352,550,1737};
    const auto One = FGuid::NewGuid(), Two = FGuid::NewGuid();
    const FName Sand(TEXT("SandstoneBlock")), Granite(TEXT("GraniteBlock"));
    const auto Frame = FTransform(FRotator(15.,25.,0.),FVector(100.,-50.,90.));
    if (!TestTrue(TEXT("Two distinct accepted cells"),
        Blocks->TrackPlacement(*Planet,Frame,{A,{}},Sand,One) &&
        Blocks->TrackPlacement(*Planet,Frame,{B,{}},Granite,Two))) return false;
    auto Observe = [&](FVector Eye)
    {
        TestTrue(TEXT("Update colliders"),Blocks->UpdateResidency(*Planet,Frame,{&Eye,1}));
    };
    auto Hit = [&](const FArchitectCell& Cell)
    {
        FHitResult H;
        const auto P = Cell.Center();
        World->LineTraceSingleByChannel(H, Frame.TransformPosition(P+P.GetSafeNormal()*120.),
            Frame.TransformPosition(P), ECC_Visibility);
        return H.GetActor();
    };
    Observe(A.Center());
    auto* Block = Hit(A);
    if (!TestNotNull(TEXT("Initial hit"),Block)) return false;
    auto* Mesh = CastChecked<UProceduralMeshComponent>(Block->GetRootComponent());
    const auto Profile = Mesh->GetCollisionProfileName();
    TestEqual(TEXT("First hit identity"),Blocks->IdentityOf(*Planet,Block),One);
    Observe(FVector::ZeroVector);
    TestTrue(TEXT("Parked proxy is absent from hit, identity and placement queries"),
        IsValid(Block) && !Hit(A) && !Blocks->IsPlacedBlock(Block,*Planet)
        && !Blocks->IdentityOf(*Planet,Block).IsValid() && Mesh->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
    Observe(B.Center());
    TestTrue(TEXT("Both objects reused at the new cell"),Hit(B)==Block && Block->GetRootComponent()==Mesh && !Hit(A));
    TestTrue(TEXT("Material and collision restored"),Mesh->GetMaterial(0)==Blocks->SurfaceMaterial(Granite)
        && Mesh->GetCollisionProfileName()==Profile && Mesh->GetCollisionEnabled()==ECollisionEnabled::QueryAndPhysics);
    TestTrue(TEXT("Address and original ownership independent of actor reuse"),
        Blocks->IdentityOf(*Planet,Block)==Two && Blocks->PieceAt(*Planet,A)==One && Blocks->PieceAt(*Planet,B)==Two);
    TestFalse(TEXT("Stale identity cannot unload second piece"),Blocks->UnloadPlacement(*Planet,{B,{}},One));
    TestTrue(TEXT("Unload second piece"),Blocks->UnloadPlacement(*Planet,{B,{}},Two));
    Observe(A.Center());
    TestTrue(TEXT("Old surface restored with original identity"),Hit(A)==Block && !Hit(B)
        && Blocks->IdentityOf(*Planet,Block)==One && Mesh->GetMaterial(0)==Blocks->SurfaceMaterial(Sand));
    Observe(FVector::ZeroVector);
    Planet->Destroy();
    TestTrue(TEXT("Planet destruction retires parked colliders"),!IsValid(Block) || Block->IsActorBeingDestroyed());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectGlassGridTest, "Catalyst.Architect.Blocks.GlassGrid",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FArchitectGlassGridTest::RunTest(const FString&)
{
    for (int32 Face = 0; Face < 6; ++Face)
    {
        const FArchitectCell Cell{Face,1374,1185,1600};
        const auto P = [&](double U, double V, double H)
            { return Cell.Point(Cell.U+U, Cell.V+V, (Cell.RadiusMeters+H)*100.); };
        FArchitectRegions::FSection Section;
        // Four merged columns, a cap and two independently clipped wall triangles.
        const TArray<FVector> Positions = {
            P(0,0,0),P(4,0,0),P(4,0,2),P(0,0,2),
            P(0,0,1),P(1,0,1),P(1,1,1),P(0,1,1),
            P(0,0,0),P(0,.25,0),P(0,.25,.5),
            P(0,.25,.5),P(0,1,1),P(0,.25,1)};
        for (int32 I=0; I<Positions.Num(); ++I) Section.Corners.Add(I);
        Section.QuadVertices = 8;
        const auto UV = Section.GridCoordinates(Positions);
        TestTrue(TEXT("Merged cells retain one period per column and course"), (UV[2]-UV[0]).Equals({4,2}));
        TestTrue(TEXT("Cap uses both grid axes"), (UV[6]-UV[4]).Equals({1,1}));
        TestTrue(TEXT("Cut retains fractional position"), (UV[10]-UV[8]).Equals({.25,.5}));
        TestTrue(TEXT("Shared vertex keeps pattern phase"), UV[10].Equals(UV[11]));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectGlassSeamTest, "Catalyst.Architect.Blocks.GlassSeams",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectGlassSeamTest::RunTest(const FString&)
{
    const FName Glass(TEXT("GlassBlock"));
    if (!UArchitectBlockWorld::IsTranslucentSurface(Glass))
    {
        AddInfo(TEXT("No glass finish registered by the host"));
        return true;
    }
    FArchitectRegions Live;
    const FIntVector Left(-1,0,0), Right(0,0,0);
    // Two panes meet on x=0. Opposite faces use different diagonals.
    const auto Pane = [&](FIntVector Key, double Height)
    {
        const bool bLeft = Key == Left;
        const FVector Centre(bLeft ? -50. : 50.,50.,50.);
        auto& Region = Live.Regions.FindOrAdd(Key);
        Region.Shapes.Reset();
        auto& Shape = Region.Shapes.AddDefaulted_GetRef();
        Shape.Material = Glass;
        Shape.Center = Centre;
        auto* Mesh = NewObject<UProceduralMeshComponent>();
        Shape.Native = Mesh;
        FProcMeshSection Face;
        for (const auto& P : {FVector(0.,0.,0.),FVector(0.,100.,0.),FVector(0.,100.,Height),FVector(0.,0.,Height)})
        {
            auto& V = Face.ProcVertexBuffer.AddDefaulted_GetRef();
            V.Position = P-Centre;
            V.Normal = FVector(bLeft ? -1. : 1.,0.,0.);
            Face.SectionLocalBox += V.Position;
        }
        Face.ProcIndexBuffer = bLeft ? TArray<uint32>{0,1,2,0,2,3} : TArray<uint32>{0,3,1,1,3,2};
        Mesh->SetProcMeshSection(0,Face);
        Shape.Bounds = Region.Bounds = FBox(FVector::ZeroVector,FVector(0.,100.,Height));
        Live.DirtyGlassNeighbours(Shape.Bounds);
    };
    const auto Measure = [&](FIntVector Key, double Expected, FBlake3Hash& Id)
    {
        FArchitectRegions Copy;
        if (!Live.Snapshot({Key},FArchitectRegions::EDetail::Full,Copy)) return false;
        Id = FArchitectPageStream::Signature(Copy,{Key});
        FArchitectRegions::FBatch Page;
        Page.Children.Add(Key);
        Copy.Build(Page);
        double Area = 0.;
        for (const auto& S : Page.Sections)
            for (int32 I=0; I<S.Indices.Num(); I+=3)
            {
                const auto P = [&](int32 K) { return Page.Positions[S.Corners[S.Indices[I+K]]]; };
                Area += .5*((P(1)-P(0)) ^ (P(2)-P(0))).Size();
            }
        return TestTrue(TEXT("Exposed glass area"), FMath::IsNearlyEqual(Area,Expected,1.e-6));
    };
    FBlake3Hash Open, Closed, Partial, Restored, Other;
    Pane(Left,100.);
    if (!Measure(Left,10000.,Open)) return false;
    Live.Regions.FindChecked(Left).bDirty = false;
    Pane(Right,100.);
    TestTrue(TEXT("Adjacent page invalidated"),Live.Regions.FindChecked(Left).bDirty);
    if (!Measure(Left,0.,Closed) || !Measure(Right,0.,Other)) return false;
    Pane(Right,60.);
    if (!Measure(Left,4000.,Partial) || !Measure(Right,0.,Other)) return false;
    Live.Regions.Remove(Right);
    if (!Measure(Left,10000.,Restored)) return false;
    TestTrue(TEXT("Cache tracks neighbour geometry"),Open!=Closed && Closed!=Partial && Open==Restored);
    TestEqual(TEXT("Source stays closed"),Live.Regions.FindChecked(Left).Shapes[0].Native.Get()->GetProcMeshSection(0)->ProcIndexBuffer.Num(),6);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectStreamTest, "Catalyst.Architect.Blocks.StreamedPages",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectStreamTest::RunTest(const FString&)
{
    using FBatch = FArchitectRegions::FBatch;
    using FStream = FArchitectPageStream;
    const FName Type(TEXT("SandstoneBlock"));
    const auto Parent = [](FIntVector K)
    {
        return FIntVector(FMath::FloorToInt(K.X/4.),FMath::FloorToInt(K.Y/4.),FMath::FloorToInt(K.Z/4.));
    };
    FArchitectRegions Source;
    for (int32 Y = 0; Y < 2; ++Y)
        for (int32 X = 0; X < 2; ++X)
            if (!Source.Add({4,1351,427+X,1737+Y},Type,FGuid(1,2,3,4+X+2*Y))) return false;
    TArray<FIntVector> Keys;
    Source.Regions.GenerateKeyArray(Keys);
    FArchitectRegions Frozen;
    if (!Source.Snapshot(Keys,FArchitectRegions::EDetail::Distant,Frozen)) return false;
    FBatch Page, Copy;
    Page.Children = Keys;
    Frozen.Build(Page);
    TestEqual(TEXT("All exposed faces counted"),Page.Exposed,16);
    TestTrue(TEXT("Horizon merges rectangles"),Page.Quads < Page.Exposed);
    const auto Id = FStream::Signature(Frozen,Keys);
    TArray<uint8> Bytes;
    if (!FStream::Encode(Page,Id,Bytes) || !FStream::Decode(Bytes,Id,Copy)) return false;
    TestTrue(TEXT("Body geometry roundtrip"),Copy.Positions == Page.Positions &&
        Copy.Sections[0].Indices == Page.Sections[0].Indices && Copy.Sections[0].UV == Page.Sections[0].UV);
    TestFalse(TEXT("Wrong page"),FStream::Decode(Bytes,FBlake3::HashBuffer(Bytes.GetData(),Bytes.Num()),Copy));
    Bytes[20] ^= 1;
    TestFalse(TEXT("Corrupt page"),FStream::Decode(Bytes,Id,Copy));
    Bytes.SetNum(32);
    TestFalse(TEXT("Short page"),FStream::Decode(Bytes,Id,Copy));

    FArchitectRegions Border;
    FArchitectCell Left{4,1351,427,1737};
    for (; Left.U < 550; ++Left.U)
    {
        auto Right = Left;
        ++Right.U;
        if (!Border.Add(Left,Type,FGuid(1,2,3,1)) || !Border.Add(Right,Type,FGuid(1,2,3,2))) return false;
        const auto K = Border.Cells.FindChecked(Left).Key;
        if (Parent(K) != Parent(Border.Cells.FindChecked(Right).Key))
        {
            Keys = {K};
            FArchitectRegions A,B;
            if (!Border.Snapshot(Keys,FArchitectRegions::EDetail::Distant,A)) return false;
            Border.Remove(Right);
            if (!Border.Snapshot(Keys,FArchitectRegions::EDetail::Distant,B)) return false;
            TestTrue(TEXT("Neighbour changes key"),FStream::Signature(A,Keys) != FStream::Signature(B,Keys));
            Page.Children = Keys;
            A.Build(Page);
            TestEqual(TEXT("Cross-page face hidden"),Page.Exposed,5);
            B.Build(Page);
            TestEqual(TEXT("Cross-page face restored"),Page.Exposed,6);
            // A distant run from the other page only occludes during meshing.
            B.Borders.Add(FIntVector(42),MakeShared<TArray<FArchitectSurfaceRun>>(
                TArray<FArchitectSurfaceRun>{{Right,1,Type}}));
            B.ExpandRuns();
            B.Build(Page);
            TestEqual(TEXT("Render-only neighbour hides seam"), Page.Exposed,5);
            TestFalse(TEXT("No gameplay ID for distant neighbour"), B.Cells.FindChecked(Right).Id.IsValid());
            break;
        }
        Border.Remove(Left);
        Border.Remove(Right);
    }
    if (Border.Cells.Num() != 1) return false;
    FStream Stream;
    auto Start = [&]()
    {
        for (auto& Pair : Border.Regions) Pair.Value.bResidencyDirty = false;
        Stream.Tick(Border,true);
    };
    Start();
    Border.Remove(Left);
    if (!Border.Add(Left,TEXT("GraniteBlock"),FGuid(1,2,3,3))) return false;
    Start();
    const double Deadline = FPlatformTime::Seconds()+5.;
    while (Stream.bPending && FPlatformTime::Seconds()<Deadline)
    {
        FPlatformProcess::Sleep(.001f);
        Stream.Tick(Border,false);
    }
    TestEqual(TEXT("Obsolete result discarded"),Stream.Stale,1);
    if (Border.Batches.Num() != 1) return false;
    TestEqual(TEXT("Replacement visible"),Border.Batches.CreateConstIterator().Value().Sections[0].Material,
        FName(TEXT("GraniteBlock")));
    // Simulate an interest promotion arriving after the residency pass.
    const auto PriorSerial = Stream.Serial;
    Border.Regions.FindChecked(Border.Cells.FindChecked(Left).Key).bResidencyDirty = true;
    Stream.Tick(Border,true);
    TestEqual(TEXT("An unclassified replacement retains the existing surface"),Border.Batches.Num(),1);
    TestEqual(TEXT("No transient eviction"),Stream.Evictions,0);
    TestEqual(TEXT("Promotion waits for a complete snapshot"),Stream.Serial,PriorSerial);
    Start();
    TestEqual(TEXT("Classified page retained"),Stream.Targets.Num(),1);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    const FArchitectBlockTarget Target{Left,{}};
    const auto PlacementId = FGuid::NewGuid();
    const auto Key = Parent(Border.Cells.FindChecked(Left).Key);
    Blocks->SetSurfaceRuns(*Planet,Key,{{Left,1,Type}});
    TestFalse(TEXT("Horizon never claims a gameplay ID"),Blocks->PieceAt(*Planet,Left).IsValid());
    Blocks->SetSurfaceRuns(*Planet,Key,{});
    TestTrue(TEXT("Promote real placement"),Blocks->TrackPlacement(*Planet,FTransform::Identity,Target,Type,PlacementId));
    TestTrue(TEXT("Restore Fabric order"),Blocks->SetPlacementOrder(*Planet,Target,PlacementId,95));
    TestFalse(TEXT("Reject stale retirement"),Blocks->UnloadPlacement(*Planet,Target,FGuid::NewGuid()));
    TestTrue(TEXT("Evict distant gameplay record"),Blocks->UnloadPlacement(*Planet,Target,PlacementId));
    TestFalse(TEXT("No stale address"),Blocks->IsOccupied(*Planet,Left));
    TestTrue(TEXT("Rejoin with original identity"),Blocks->TrackPlacement(*Planet,FTransform::Identity,Target,Type,PlacementId));
    TestEqual(TEXT("Exact identity"),Blocks->PieceAt(*Planet,Left),PlacementId);
    return true;
}
#endif
