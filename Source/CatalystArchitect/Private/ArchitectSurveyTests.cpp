#if WITH_DEV_AUTOMATION_TESTS

#include "ArchitectSurvey.h"
#include "ArchitectSurveyDraw.h"
#include "CanvasItem.h"
#include "GlobalRenderResources.h"
#include "Materials/MaterialInterface.h"

#include "Engine/HitResult.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyPlots, "Catalyst.Architect.Survey.PlotActions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectSurveyPlots::RunTest(const FString&)
{
    FArchitectSurveySession Survey;
    Survey.SetAiming(true, {4, 1366, 8, 8});
    Survey.SelectShape({1.,0.});
    Survey.SelectShape({.7,-.7});
    TestTrue(TEXT("Add replaces circle controls"), Survey.PlotAction()==EArchitectPlotAction::Add && !Survey.HasDiameterControl());
    Survey.SelectShape({0.,0.});
    TestTrue(TEXT("Neutral retains action"), Survey.PlotAction()==EArchitectPlotAction::Add);
    Survey.SelectShape({-.7,-.7});
    TestTrue(TEXT("Remove"), Survey.PlotAction()==EArchitectPlotAction::Remove);
    Survey.SelectShape({1.,0.});
    TestTrue(TEXT("Return to circle"), Survey.PlotAction()==EArchitectPlotAction::None && Survey.HasDiameterControl());
    for (const FArchitectCell A : {FArchitectCell{}, FArchitectCell{4,1366,10,10}})
    {
        ArchitectSurveyDraw::FHaze Haze;
        int32 Edges = 0;
        ArchitectSurveyDraw::Plot(Haze, A, [](const FVector& P){return P;}, FLinearColor::Blue, FVector::ZeroVector,
            [&](const FVector&,const FVector&){++Edges;}, [](const FArchitectCell&){return true;});
        TestTrue(TEXT("Outlined surface"), Edges>0 && !Haze.Vertices.IsEmpty() && Haze.Vertices.Num()==Haze.Colors.Num());
        for (const FVector& P : Haze.Vertices)
            if (!FMath::IsNearlyEqual(P.Size(), A.RadiusMeters ? 136500. : 500., .01)
                && !(A.RadiusMeters && FMath::IsNearlyEqual(P.Size(),137300.,.01))) AddError(TEXT("Plot radius"));
    }
    const auto Surface = [&](FArchitectCell Cell, TFunctionRef<bool(const FArchitectCell&)> Exposed)
    {
        ArchitectSurveyDraw::FHaze Haze;
        ArchitectSurveyDraw::Plot(Haze, Cell, [](const FVector& P){ return P; }, FLinearColor::Blue, FVector::ZeroVector,
            [](const FVector&, const FVector&){}, Exposed);
        return Haze.Indices.Num()/6;
    };
    const FArchitectCell A{4,1365,0,0};
    const auto Seam = A.PlotNeighbour(EArchitectPlotEdge::NegativeU).GetValue();
    TestEqual(TEXT("No interior tint"), Surface(A, [](const auto&){return false;}), 0);
    TestEqual(TEXT("Folded edge is one wall"), Surface(A, [&](const auto& B){return B==Seam;}), 4);
    TestEqual(TEXT("Only one quarter exposed above"), Surface(A, [](const auto& B){
        return B.RadiusMeters==1373 && B.U==0 && B.V==0;
    }), 4);
    TestEqual(TEXT("One exposed core patch"), Surface({}, [](const auto& B){return B.Face==4;}), 256);
    const FVector Eye(2500.,120.,80.);
    const float Near = ArchitectSurveyDraw::PlotFade(Eye, Eye);
    const float Mid = ArchitectSurveyDraw::PlotFade(Eye, Eye+FVector(0.,4000.,0.));
    const float Far = ArchitectSurveyDraw::PlotFade(Eye, Eye+FVector(8000.,0.,0.));
    TestTrue(TEXT("Plot distance fade"), Near==1.f && Mid==.5f && Far>0.f && Far<Mid);
    FCanvasTriangleItem Lines(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, GWhiteTexture);
    Lines.TriangleList.Reset();
    ArchitectSurveyDraw::PlotEdge(Lines, {0,0,1}, {10,0,1},
        FLinearColor::Blue.CopyWithNewOpacity(Near), FLinearColor::Blue.CopyWithNewOpacity(Far));
    TestTrue(TEXT("One pixel with interpolated alpha"), Lines.TriangleList.Num()==2
        && Lines.TriangleList[0].V0_Color.A==Near && Lines.TriangleList[1].V1_Color.A==Far
        && (Lines.TriangleList[0].V1_Pos-Lines.TriangleList[0].V2_Pos).Size()==1.);
    ArchitectSurveyDraw::FHaze Faces;
    ArchitectSurveyDraw::Plot(Faces, A, [&](const FVector& P){return Eye+FVector(P.X,0,0);},
        FLinearColor::Blue, Eye, [](const FVector&,const FVector&){}, [](const auto&){return true;});
    TestTrue(TEXT("Exposed faces use the same falloff"), !Faces.Colors.IsEmpty()
        && FMath::IsNearlyEqual(Faces.Colors[0].A,.15f*ArchitectSurveyDraw::PlotFade(Eye,Faces.Vertices[0])));
    const auto* Boundary = LoadObject<UMaterialInterface>(nullptr, TEXT("/CatalystArchitect/Survey/MI_PlotBoundary.MI_PlotBoundary"));
    TestTrue(TEXT("Unlit translucent plot boundary visible from both sides"), Boundary
        && Boundary->GetBlendMode()==BLEND_Translucent && Boundary->IsTwoSided()
        && Boundary->GetShadingModels().IsUnlit());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyTest, "Catalyst.Architect.Survey.PlaneAndCircle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyEditTest, "Catalyst.Architect.Survey.ToggleAndClear",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyReticleTest, "Catalyst.Architect.Survey.ReticleSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyCircleSnapTest, "Catalyst.Architect.Survey.MountedCirclePlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyRotateTest, "Catalyst.Architect.Survey.RotateGuide",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveySphereTest, "Catalyst.Architect.Survey.MountedSpherePlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
int32 MountImmediately(FArchitectSurveySession& Survey, const FHitResult& Hit)
{
    const auto Shot = Survey.BeginShot();
    return Shot ? Survey.Deploy(*Shot, Hit, FTransform::Identity) : 0;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectToolProjectionTest, "Catalyst.Architect.Survey.ToolProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectToolProjectionTest::RunTest(const FString&)
{
    const FArchitectCell Foot{0, 1000, 1024, 1024};
    const FVector Aim = Foot.Point(Foot.U + 6.5, Foot.V + .5, Foot.Center().Length());
    const FGuid Item = FGuid::NewGuid();
    FArchitectSurveySession Survey;
    Survey.UpdateTool(Item, Foot.Center(), 1000.);
    Survey.SetAiming(true, Foot);
    for (const FVector2D Stick : {FVector2D(-1,0), FVector2D(1,0), FVector2D(0,1)})
    {
        Survey.SelectShape(Stick);
        Survey.UpdatePreview(Foot,Aim);
        Survey.UpdateSquare(true, 1.);
        if (!TestTrue(TEXT("Square sets the guide"), Survey.UpdateSquare(false,1.1)==EArchitectSurveyEdit::Added))
            return false;
    }
    Survey.SetAiming(false, {});
    const auto Guides = Survey.GetLockedGuides();
    const auto Point = Guides[0].Guide.Edge;
    const auto Circle = Guides[1].Guide.Edge;
    const auto Sphere = Guides[2].Guide.Edge;
    const auto Check = [&](bool Expected)
    {
        const auto A = Survey.SnapToMountedPlane(Point);
        const auto B = Survey.SnapToMountedCircle(Circle);
        const auto C = Survey.SnapToMountedSphere(Sphere);
        TestTrue(TEXT("Plane uses the placed guide"), Expected ? A && A->Grid.Id == Guides[0].Id : !A);
        TestTrue(TEXT("Cylinder uses the placed guide"), Expected ? B && B->Grid.Id == Guides[1].Id : !B);
        TestTrue(TEXT("Sphere uses the placed guide"), Expected ? C && C->Grid.Id == Guides[2].Id : !C);
    };
    Check(true);
    const auto& Line = Guides[0].Guide;
    const auto Extension = [&](double Fraction)
    {
        const FVector At = Line.TracePoint(Fraction);
        const auto Snap = Survey.SnapToMountedPlane(At);
        return Snap && Snap->Grid.Id==Guides[0].Id && Snap->Point.Equals(At,.001);
    };
    TestTrue(TEXT("Both line extensions use the original grid"),Extension(-.5) && Extension(1.5));
    TestFalse(TEXT("Plane extension respects throw"),Survey.SnapToMountedPlane(Line.TracePoint(2.)).IsSet());
    Survey.UpdateTool(Item, Point + FVector(21000,0,0), 1000.);
    Check(false);
    Survey.UpdateTool(Item, Point, 1000.);
    Check(true);
    Survey.SetAiming(true, Foot);
    auto Shot = Survey.BeginShot();
    if (!Shot) return false;
    Shot->OptimalRangeCm = 1000.;
    FHitResult Mount;
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = Point;
    Mount.ImpactNormal = Point.GetSafeNormal();
    TestEqual(TEXT("One impact transfers all three"), Survey.Deploy(*Shot, Mount, FTransform::Identity), 3);
    TestNull(TEXT("No duplicate projection"), Survey.ToolProjection());
    Survey.SelectShape({-1,0});
    Survey.UpdatePreview(Foot, Foot.Point(Foot.U+3.5, Foot.V+.5, Foot.Center().Length()));
    Survey.UpdateSquare(true,2.);
    Survey.UpdateSquare(false,2.1);
    TestNotNull(TEXT("A second layout is active"), Survey.ToolProjection());
    Survey.UpdateTool(FGuid::NewGuid(), Point, 1000.);
    TestTrue(TEXT("Replacing the Aux clears only its layout"), Survey.GetLockedGuides().IsEmpty()
        && Survey.GetProjections().Num()==1 && Survey.SnapToMountedSphere(Sphere).IsSet());
    return !HasAnyErrors();
}

bool FArchitectSurveyRotateTest::RunTest(const FString&)
{
    const FArchitectCell Foot{0, 1000, 1024, 1024};
    const FVector Aim = Foot.Point(Foot.U + 6.5, Foot.V + .5, Foot.Center().Length());
    FArchitectSurveySession Survey;
    TestFalse(TEXT("Rotate requires a preview or selected guide"), Survey.ToggleRotation());
    Survey.UpdatePreview(Foot, Aim);
    if (!TestTrue(TEXT("Rotate uses a plane preview with L2 released"), Survey.ToggleRotation() && Survey.GetPreview()))
    {
        return false;
    }
    const auto Plane = *Survey.GetPreview();
    Survey.UpdateRotation({1., -1.}, 1.);
    Survey.UpdateRotation({1., -1.}, 1.1);
    Survey.UpdatePreview(Foot, FVector::ZeroVector);
    const auto& Rotated = *Survey.GetPreview();
    TestTrue(TEXT("Both axes step five degrees and the reticle cannot move a rotating preview"),
        Rotated.TiltDegrees == FIntPoint(5, -5) && !Rotated.Overlaps(Plane));
    TestTrue(TEXT("The rotated plane holds its anchor and length and rotates its haze"),
        Rotated.TracePoint(0.).Equals(Plane.TracePoint(0.)) && Rotated.GridUnits == Plane.GridUnits
        && FMath::IsNearlyEqual(FVector::Dist(Rotated.TracePoint(0.), Rotated.TracePoint(1.)), Plane.AimSpanCm())
        && !Rotated.GlowDirection(Rotated.TracePoint(0.)).Equals(Plane.GlowDirection(Plane.TracePoint(0.))));
    for (int32 Step = 2; Step <= 25; ++Step)
    {
        Survey.UpdateRotation({1., -1.}, Step);
    }
    TestTrue(TEXT("Holding the stick reaches each signed limit"), Survey.GetPreview()->TiltDegrees == FIntPoint(90, -90));
    Survey.ToggleRotation();
    Survey.UpdatePreview(Foot, Aim);
    TestTrue(TEXT("Move keeps the tilt while following the aim"), Survey.GetPreview()->TiltDegrees == FIntPoint(90, -90));
    Survey.UpdateSquare(true, 26.);
    Survey.UpdateSquare(false, 26.1);
    if (!TestEqual(TEXT("A rotated preview can be set"), Survey.GetLockedGuides().Num(), 1))
    {
        return false;
    }
    const FGuid PlaneId = Survey.GetLockedGuides()[0].Id;
    Survey.SetAiming(true, Foot);
    Survey.SelectShape({1., 0.});
    Survey.ToggleCircleMeasure();
    Survey.UpdatePreview(Foot, Aim);
    if (!TestTrue(TEXT("Diameter mode has a circle preview"), Survey.GetPreview().IsSet()))
    {
        return false;
    }
    const auto Circle = *Survey.GetPreview();
    Survey.SetAiming(false, Foot);
    Survey.ToggleRotation();
    Survey.UpdateRotation({1., 0.}, 28.);
    const auto TiltedCircle = *Survey.GetPreview();
    TestTrue(TEXT("A diameter-mode circle rotates around the near rim and keeps the diameter number"),
        TiltedCircle.TracePoint(.5).Equals(Circle.AimOrigin()) && TiltedCircle.GridUnits == Circle.GridUnits
        && !TiltedCircle.TracePoint(1.).Equals(Circle.TracePoint(1.))
        && TiltedCircle.GlowDirection(TiltedCircle.TracePoint(1.)).Equals(TiltedCircle.OrientedNormal()));
    Survey.UpdateSquare(true, 28.1);
    Survey.UpdateSquare(false, 28.2);
    if (!TestEqual(TEXT("The tilted circle also sets as a guide"), Survey.GetLockedGuides().Num(), 2))
    {
        return false;
    }
    const FGuid CircleId = Survey.GetLockedGuides()[1].Id;
    TestTrue(TEXT("A selected guide takes over rotation from the live preview"), Survey.SelectGuide(PlaneId));
    Survey.UpdateRotation({-1., 1.}, 29.);
    TestTrue(TEXT("Only the selected guide changes"), Survey.GetLockedGuides()[0].Guide.TiltDegrees == FIntPoint(85, -85)
        && Survey.GetLockedGuides()[1].Guide.TiltDegrees == TiltedCircle.TiltDegrees);

    FHitResult Mount;
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = Aim;
    Mount.ImpactNormal = FVector::ForwardVector;
    Survey.SetAiming(true, Foot);
    if (!TestEqual(TEXT("Both guides can be mounted"), MountImmediately(Survey, Mount), 2))
    {
        return false;
    }
    Survey.SetAiming(false, Foot);
    Survey.SelectGuide(CircleId);
    TestTrue(TEXT("Rotating a mounted guide edits the projection immediately"), Survey.UpdateRotation({-1., 0.}, 30.)
        && Survey.GetProjections()[0].Guides.ContainsByPredicate([&](const FArchitectSurveySetGuide& Guide)
        {
            return Guide.Id == CircleId && Guide.Guide.TiltDegrees == FIntPoint::ZeroValue;
        }));
    return true;
}

bool FArchitectSurveyTest::RunTest(const FString&)
{
    const FArchitectCell Foot = FArchitectCell::At(FVector(100050., 100., 110.));
    const FArchitectCell OtherFoot = FArchitectCell::At(FVector(100050., 555., 110.));
    const FVector Target = FVector(100050., 965., 255.).GetSafeNormal() * 100550.;
    FArchitectSurveySession Survey;
    Survey.UpdatePreview(Foot, Target);
    if (!TestTrue(TEXT("Equip previews a plane"), Survey.GetPreview().IsSet()))
    {
        return false;
    }
    const auto Plane = *Survey.GetPreview();
    const FVector AnchorUp = Plane.Anchor.GetSafeNormal();
    auto ReversePlane = Plane;
    Swap(ReversePlane.Anchor, ReversePlane.Edge);
    TestFalse(TEXT("A plane with the opposite anchor is a different guide"), Plane.Overlaps(ReversePlane));
    const FArchitectCell PlaneEnd = FArchitectCell::At(Plane.Edge.GetSafeNormal() * 100050.);
    TestEqual(TEXT("The endpoint stays in the foot cell's row"), PlaneEnd.V, Foot.V);
    const int32 PlaneLength = FMath::Abs(PlaneEnd.U - Foot.U);
    TestTrue(TEXT("The line shows the number of steps to its snapped endpoint"),
        PlaneLength > 0 && Plane.GridUnits == PlaneLength);
    const auto PlaneInDiameterMode = FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::SinglePlane,
        Foot, Target, 0., EArchitectSurveyMeasure::Diameter);
    TestTrue(TEXT("Circle diameter mode does not change the line's length"),
        PlaneInDiameterMode && PlaneInDiameterMode->GridUnits == PlaneLength);
    TestTrue(TEXT("The midpoint stays on the same radial course"),
        FMath::IsNearlyEqual(Plane.TracePoint(.5).Length(), Plane.Anchor.Length()));
    TestTrue(TEXT("The plane's glow extends vertically in the plane"),
        Plane.GlowDirection(Plane.Anchor).Equals(AnchorUp)
        && FMath::IsNearlyZero(FVector::DotProduct(Plane.Normal, AnchorUp)));
    Survey.UpdateSquare(true, 0.);
    if (!TestTrue(TEXT("Square sets a guide with aim released"), Survey.UpdateSquare(false, .1) == EArchitectSurveyEdit::Added))
    {
        return false;
    }
    Survey.UpdateSquare(true, .2, Survey.GetLockedGuides()[0].Id);
    TestTrue(TEXT("Square also removes the match with aim released"),
        Survey.UpdateSquare(false, .3) == EArchitectSurveyEdit::Removed);

    Survey.SetAiming(true, Foot);
    Survey.UpdatePreview(OtherFoot, Target);
    TestTrue(TEXT("Aim freezes the foot anchor"), Survey.GetPreview()->Anchor.Equals(Plane.Anchor));
    Survey.UpdateSquare(true, 1.);
    TestTrue(TEXT("Square adds the plane"), Survey.UpdateSquare(false, 1.1) == EArchitectSurveyEdit::Added);
    Survey.SelectShape(FVector2D(.2, 0.));
    TestTrue(TEXT("Stick drift does not change shape"), Survey.GetShape() == EArchitectSurveyShape::SinglePlane);
    Survey.SelectShape(FVector2D(1., 0.));
    Survey.SetCircleTilt(15.);
    const FVector AlongAim = FVector::VectorPlaneProject(Target - Plane.Anchor, AnchorUp).GetSafeNormal();
    const FVector RimAim = Plane.Anchor + AlongAim * 400.;
    const FArchitectCell RimCell = FArchitectCell::At(RimAim.GetSafeNormal() * Foot.Center().Length());
    Survey.UpdatePreview(OtherFoot, RimAim);
    if (!TestTrue(TEXT("The other radial choice previews a circle"), Survey.GetPreview().IsSet()
        && Survey.GetShape() == EArchitectSurveyShape::Circle))
    {
        return false;
    }
    const auto Circle = *Survey.GetPreview();
    TestTrue(TEXT("Aiming snaps the rim to the planet column and preserves the centre"), Circle.Anchor.Equals(Plane.Anchor)
        && Circle.Edge.GetSafeNormal().Equals(RimCell.Center().GetSafeNormal(), UE_DOUBLE_SMALL_NUMBER));
    TestTrue(TEXT("The far rim slopes down 15 degrees"), FMath::IsNearlyEqual(
        FVector::DotProduct((Circle.Edge - Circle.Anchor).GetSafeNormal(), AnchorUp),
        -FMath::Sin(FMath::DegreesToRadians(15.))));
    TestTrue(TEXT("The entire rim stays in one plane"), FMath::IsNearlyZero(
        FVector::DotProduct(Circle.TracePoint(.75) - Circle.Anchor, Circle.Normal)));
    TestTrue(TEXT("The last segment closes exactly on the first"), Circle.TracePoint(0.) == Circle.TracePoint(1.));
    TestTrue(TEXT("The circle haze runs along the tilted cylinder axis on both sides of the rim"),
        Circle.GlowDirection(Circle.TracePoint(0.)).Equals(Circle.Normal)
        && Circle.GlowDirection(Circle.TracePoint(.5)).Equals(Circle.Normal));
    auto ShiftedCylinder = Circle;
    ShiftedCylinder.Anchor += Circle.Normal * 100.;
    ShiftedCylinder.Edge += Circle.Normal * 100.;
    TestFalse(TEXT("A coaxial cylinder at another anchor is a different guide"), Circle.Overlaps(ShiftedCylinder));
    auto TiltedCylinder = Circle;
    TiltedCylinder.Normal = AnchorUp;
    TestFalse(TEXT("A cylinder with the same anchor and radius but a different axis does not match"),
        Circle.Overlaps(TiltedCylinder));
    Survey.UpdateSquare(true, 2.);
    TestTrue(TEXT("Square adds the circle without moving the plane"),
        Survey.UpdateSquare(false, 2.1) == EArchitectSurveyEdit::Added
        && Survey.GetLockedGuides().Num() == 2 && Survey.GetLockedGuides()[0].Guide.Edge.Equals(Plane.Edge));

    Survey.SetAiming(false, OtherFoot);
    Survey.SetAiming(true, OtherFoot);
    Survey.SelectShape(FVector2D(-1., 0.));
    Survey.UpdatePreview(OtherFoot, Target);
    TestTrue(TEXT("Aiming again from another block starts a fresh preview"), Survey.GetPreview().IsSet()
        && !Survey.GetPreview()->Anchor.Equals(Plane.Anchor) && Survey.GetLockedGuides().Num() == 2);

    FHitResult Mount;
    const FTransform Frame(FRotator(15., 30., 0.), FVector(212., 357., 789.));
    auto Fired = Survey.BeginShot();
    if (!TestTrue(TEXT("R2 carries the two locked guides and waits for impact"), Fired.IsSet()
        && Fired->GuideIds.Num() == 2 && Survey.GetLockedGuides().Num() == 2 && Survey.GetProjections().IsEmpty()))
    {
        return false;
    }
    Fired->OptimalRangeCm = 1375.;
    TestEqual(TEXT("A missed shot keeps the locked guides"), Survey.Deploy(*Fired, Mount, Frame), 0);
    Survey.UpdateSquare(true, 3.);
    TestTrue(TEXT("Another guide can be locked during flight"),
        Survey.UpdateSquare(false, 3.1) == EArchitectSurveyEdit::Added);
    Survey.SetAiming(false, OtherFoot);
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = FVector(752., 1344., 927.);
    Mount.ImpactNormal = FVector::UpVector;
    if (!TestEqual(TEXT("Impact after releasing aim deploys only the guides fired together"), Survey.Deploy(*Fired, Mount, Frame), 2))
    {
        return false;
    }
    const auto& Shot = Survey.GetProjections()[0];
    TestEqual(TEXT("Throw follows the deployed item"), Shot.OptimalRangeCm, 1375.);
    TestTrue(TEXT("A separate mount does not shift either guide"), Shot.Guides[0].Guide.Anchor.Equals(Plane.Anchor)
        && Shot.Guides[1].Guide.Edge.Equals(Circle.Edge)
        && Frame.TransformPosition(Shot.MountPoint).Equals(Mount.ImpactPoint));
    TestTrue(TEXT("The marker keeps its identifier and the later guide stays locked"),
        Shot.Id == Fired->Id && Survey.GetLockedGuides().Num() == 1);
    TestEqual(TEXT("An impact cannot deploy the same guides twice"), Survey.Deploy(*Fired, Mount, Frame), 0);
    FArchitectSurveySession Measurement;
    Measurement.SetAiming(true, Foot);
    Measurement.SelectShape({1., 0.});
    const FArchitectCell ThreeColumnsAway{Foot.Face, Foot.RadiusMeters, Foot.U + 3, Foot.V};
    Measurement.UpdatePreview(Foot, ThreeColumnsAway.Center());
    if (!TestTrue(TEXT("Radius mode creates a circle"), Measurement.GetPreview().IsSet()))
    {
        return false;
    }
    const auto CircleBeforeToggle = *Measurement.GetPreview();
    Measurement.ToggleCircleMeasure();
    Measurement.UpdatePreview(Foot, ThreeColumnsAway.Center());
    if (!TestTrue(TEXT("Triangle switches the new draft to diameter"), Measurement.GetPreview().IsSet()
        && Measurement.GetCircleMeasure() == EArchitectSurveyMeasure::Diameter))
    {
        return false;
    }
    const auto& CircleAfterToggle = *Measurement.GetPreview();
    TestTrue(TEXT("The readout is the full diameter in both modes, including an odd diameter"),
        CircleBeforeToggle.GridUnits == 6 && CircleAfterToggle.GridUnits == 3);
    TestTrue(TEXT("Diameter turns the foot centre into the opposite rim with the aimed rim fixed"),
        CircleAfterToggle.Anchor.Equals((CircleBeforeToggle.Anchor + CircleBeforeToggle.Edge) * .5)
        && CircleAfterToggle.Edge.Equals(CircleBeforeToggle.Edge)
        && CircleAfterToggle.TracePoint(.5).Equals(CircleBeforeToggle.Anchor)
        && FMath::IsNearlyEqual(CircleAfterToggle.RadiusCm(), CircleBeforeToggle.RadiusCm() * .5));
    Measurement.SetAiming(false, Foot);
    Measurement.ToggleCircleMeasure();
    TestTrue(TEXT("Triangle outside aim leaves the measurement mode alone"),
        Measurement.GetCircleMeasure() == EArchitectSurveyMeasure::Diameter);
    return true;
}

bool FArchitectSurveyEditTest::RunTest(const FString&)
{
    const FArchitectCell Foot = FArchitectCell::At(FVector(100050., 100., 110.));
    const FVector Point(100050., 965., 110.);
    const FVector OtherPoint(100050., 2200., 110.);
    FArchitectSurveySession Survey;
    Survey.SetAiming(true, Foot);
    Survey.SelectShape({1., 0.});
    Survey.UpdatePreview(Foot, Point);
    if (!TestTrue(TEXT("A circle preview is available"), Survey.GetPreview().IsSet()))
    {
        return false;
    }
    const auto Circle = *Survey.GetPreview();
    const auto Tap = [&](double At, const FGuid& Pointed = FGuid())
    {
        Survey.UpdateSquare(true, At, Pointed);
        return Survey.UpdateSquare(false, At + .1);
    };
    TestTrue(TEXT("First tap sets the circle"), Tap(1.) == EArchitectSurveyEdit::Added);
    if (!TestEqual(TEXT("One guide was set"), Survey.GetLockedGuides().Num(), 1))
    {
        return false;
    }
    TestEqual(TEXT("Flash starts when the tap commits"), Survey.GetLockedGuides()[0].SetAtSeconds, 1.1);
    const auto OtherRim = Circle.TracePoint(.25);
    Survey.UpdatePreview(Foot, OtherRim);
    TestFalse(TEXT("A different seam on the same circle cannot create a duplicate"), Survey.CanSetPreview());
    const FGuid LockedId = Survey.GetLockedGuides()[0].Id;
    TestTrue(TEXT("A tap removes the pointed-to guide"), Tap(2., LockedId) == EArchitectSurveyEdit::Removed);

    Tap(3.);
    FHitResult Mount;
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = OtherRim;
    Mount.ImpactNormal = Circle.Normal;
    if (!TestEqual(TEXT("The circle can be mounted"), MountImmediately(Survey, Mount), 1))
    {
        return false;
    }
    const FGuid MountedId = Survey.GetProjections()[0].Guides[0].Id;
    TestTrue(TEXT("A tap also removes a pointed-to mounted guide"), Tap(4., MountedId) == EArchitectSurveyEdit::Removed);
    TestTrue(TEXT("An empty mount disappears"), Survey.GetProjections().IsEmpty());
    Tap(5.);
    if (!TestEqual(TEXT("A deployed circle is present before bulk clear"), MountImmediately(Survey, Mount), 1))
    {
        return false;
    }
    const auto DeployedCircle = Survey.GetProjections()[0];
    Survey.UpdatePreview(Foot, OtherPoint);
    TestTrue(TEXT("A different radius can still be set"), Survey.CanSetPreview());
    Tap(6.);
    const FGuid DeployedGuide = DeployedCircle.Guides[0].Id;
    TestTrue(TEXT("The player can also have a deployed guide selected"), Survey.SelectGuide(DeployedGuide));
    Survey.UpdatePreview(Foot, FVector::ZeroVector);
    Survey.SetAiming(false, Foot);
    Survey.UpdateSquare(true, 7., DeployedGuide);
    TestTrue(TEXT("Holding outside aim reports progress"), Survey.GetClearHoldProgress(8.).Get(0.) == .5);
    TestTrue(TEXT("Holding does not toggle partway through"), Survey.UpdateSquare(true, 8.99) == EArchitectSurveyEdit::None
        && Survey.GetLockedGuides().Num() == 1 && Survey.GetProjections().Num() == 1);
    TestTrue(TEXT("Two seconds clears only the loaded set, even over a deployed guide"),
        Survey.UpdateSquare(true, 9.) == EArchitectSurveyEdit::Cleared
        && Survey.GetLockedGuides().IsEmpty()
        && Survey.GetProjections().Num() == 1 && Survey.GetProjections()[0].Id == DeployedCircle.Id
        && Survey.GetProjections()[0].Guides[0].Id == DeployedGuide
        && Survey.GetSelectedGuideId() == DeployedGuide);
    TestTrue(TEXT("The same held button and its release are consumed"),
        Survey.UpdateSquare(true, 9.5) == EArchitectSurveyEdit::None
        && Survey.UpdateSquare(false, 9.6) == EArchitectSurveyEdit::None);
    Survey.ClearSelection();
    Survey.UpdatePreview(Foot, OtherPoint);
    Survey.UpdateSquare(true, 10., DeployedGuide);
    TestFalse(TEXT("A deployed guide alone gives no bulk clear progress"), Survey.GetClearHoldProgress(11.).IsSet());
    TestTrue(TEXT("Holding a disabled Remove all has no effect"),
        Survey.UpdateSquare(true, 12.1) == EArchitectSurveyEdit::None
        && Survey.UpdateSquare(false, 12.2) == EArchitectSurveyEdit::None
        && Survey.GetLockedGuides().IsEmpty()
        && Survey.GetProjections().Num() == 1 && Survey.GetProjections()[0].Id == DeployedCircle.Id);
    Tap(12.4);
    Survey.SetAiming(true, Foot);
    Survey.UpdateSquare(true, 13.);
    TestTrue(TEXT("An aimed hold reports clear progress"), Survey.GetClearHoldProgress(14.).Get(0.) == .5);
    Survey.SetAiming(false, Foot);
    TestTrue(TEXT("Progress survives releasing aim"), Survey.GetClearHoldProgress(14.).Get(0.) == .5);
    Survey.CancelSquare(true);
    TestTrue(TEXT("Stowing cancels the pending gesture"), Survey.UpdateSquare(false, 15.2) == EArchitectSurveyEdit::None
        && Survey.GetLockedGuides().Num() == 1);
    return true;
}

bool FArchitectSurveyReticleTest::RunTest(const FString&)
{
    const FArchitectCell Foot = FArchitectCell::At(FVector(100050., 100., 110.));
    const FVector Target(100050., 2200., 110.);
    FArchitectSurveySession Survey;
    Survey.SetAiming(true, Foot);
    Survey.UpdatePreview(Foot, Target);
    Survey.UpdateSquare(true, 1.);
    Survey.UpdateSquare(false, 1.1);
    FHitResult Mount;
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = Target;
    Mount.ImpactNormal = FVector::ForwardVector;
    if (!TestEqual(TEXT("The plane is mounted"), MountImmediately(Survey, Mount), 1))
    {
        return false;
    }
    const auto& Plane = Survey.GetProjections()[0].Guides[0];
    Survey.SelectShape({1., 0.});
    const FVector Along = FVector::VectorPlaneProject(Target - Plane.Guide.Anchor, Plane.Guide.Anchor.GetSafeNormal()).GetSafeNormal();
    Survey.UpdatePreview(Foot, Plane.Guide.Anchor + Along * 400.);
    Survey.UpdateSquare(true, 2.);
    Survey.UpdateSquare(false, 2.1);
    if (!TestEqual(TEXT("A different shape stays in the draft"), Survey.GetLockedGuides().Num(), 1))
    {
        return false;
    }
    const auto& Circle = Survey.GetLockedGuides()[0];
    const auto ToScreen = [](const FVector& Point) { return FVector(Point.Y, Point.Z, 1.); };
    const FVector2D PlanePoint(ToScreen(Plane.Guide.TracePoint(.75)));
    const FVector2D CirclePoint(ToScreen(Circle.Guide.TracePoint(.25)));
    TestTrue(TEXT("The reticle selects a mounted stroke from any current shape"),
        ArchitectSurveyDraw::PickGuide(Survey, ToScreen, PlanePoint + FVector2D(0., 5.), 12.) == &Plane);
    TestTrue(TEXT("Draft guides are also selectable"), ArchitectSurveyDraw::PickGuide(Survey, ToScreen, CirclePoint, 12.) == &Circle);
    TestNull(TEXT("Looking away leaves the cursor selection alone"),
        ArchitectSurveyDraw::PickGuide(Survey, ToScreen, FVector2D(-10000., -10000.), 12.));
    TestTrue(TEXT("Picking never changes the selected shape"), Survey.GetShape() == EArchitectSurveyShape::Circle);
    Survey.SetAiming(false, Foot);
    TestTrue(TEXT("Cross selects a pointed-to mounted guide and adopts its shape outside aim"),
        Survey.SelectGuide(Plane.Id) && Survey.GetSelectedGuideId() == Plane.Id
        && Survey.GetShape() == EArchitectSurveyShape::SinglePlane);
    Survey.UpdatePreview(Foot, FVector::ZeroVector);
    TestTrue(TEXT("Looking away leaves the selected geometry as the cursor"),
        Survey.GetPreview() && Survey.GetPreview()->Edge == Plane.Guide.Edge && !Survey.CanSetPreview());
    TestTrue(TEXT("Cross again releases the selected guide without removing it"),
        Survey.SelectGuide(Plane.Id) && !Survey.GetSelectedGuideId().IsValid() && Survey.HasGuides());
    TestTrue(TEXT("Cross can select a locked draft as well"), Survey.SelectGuide(Circle.Id));
    const FVector LockedCentre = Circle.Guide.Anchor;
    Survey.SetAiming(true, Foot);
    Survey.ToggleCircleMeasure();
    TestTrue(TEXT("Changing modes starts a new cursor with the locked guide intact"),
        !Survey.GetSelectedGuideId().IsValid() && Survey.GetCircleMeasure() == EArchitectSurveyMeasure::Diameter
        && Survey.GetLockedGuides().Num() == 1 && Circle.Guide.Anchor.Equals(LockedCentre));
    TestTrue(TEXT("Cross restores the selected circle's placement mode"), Survey.SelectGuide(Circle.Id)
        && Survey.GetCircleMeasure() == EArchitectSurveyMeasure::Radius);
    Survey.SelectShape({-1., 0.});
    TestFalse(TEXT("Choosing another shape releases the pinned cursor"), Survey.GetSelectedGuideId().IsValid());
    TestNull(TEXT("A stroke behind the camera cannot be pointed to"),
        ArchitectSurveyDraw::PickGuide(Survey, [](const FVector& Point) { return FVector(Point.Y, Point.Z, 0.); }, PlanePoint, 12.));
    Survey.UpdatePreview(Foot, FVector::ZeroVector);
    Survey.UpdateSquare(true, 3., Plane.Id);
    TestTrue(TEXT("Square removes the guide that was pointed to at press even after looking away"),
        Survey.UpdateSquare(false, 3.1, Circle.Id) == EArchitectSurveyEdit::Removed && Survey.GetProjections().IsEmpty()
        && Survey.GetLockedGuides().Num() == 1);
    return true;
}

bool FArchitectSurveyCircleSnapTest::RunTest(const FString&)
{
    const auto Foot = FArchitectCell::At(FVector(100050., 100., 110.));
    const FVector Aim(100050., 450., 110.);
    FArchitectSurveySession Survey;
    Survey.SetAiming(true, Foot);
    Survey.SelectShape({1., 0.});
    Survey.UpdatePreview(Foot, Aim);
    Survey.UpdateSquare(true, 0.);
    Survey.UpdateSquare(false, .1);
    if (!TestEqual(TEXT("One level draft"), Survey.GetLockedGuides().Num(), 1))
    {
        return false;
    }
    const auto Draft = Survey.GetLockedGuides()[0];
    const FArchitectCell AimCell = FArchitectCell::At(Aim.GetSafeNormal() * Foot.Center().Length());
    const FVector FootPoint = Foot.Center() - Foot.Center().GetSafeNormal() * 13.;
    const FVector NearEdgeOfCell = AimCell.Point(AimCell.U + .85, AimCell.V + .15, 100850.);
    const auto FromSameColumn = FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::Circle, Foot, NearEdgeOfCell, 0.);
    TestTrue(TEXT("Aiming anywhere in the same column keeps the rim and seam fixed"),
        FromSameColumn && FromSameColumn->Edge.Equals(Draft.Guide.Edge, UE_DOUBLE_SMALL_NUMBER));
    const FVector NextColumn = AimCell.Point(AimCell.U + 1.5, AimCell.V + .5, 100850.);
    const auto FromNextColumn = FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::Circle, Foot, NextColumn, 0.);
    TestTrue(TEXT("Aiming into the next column moves the rim by a grid step"),
        FromNextColumn && !FromNextColumn->Edge.Equals(Draft.Guide.Edge, 50.)
        && FromNextColumn->Edge.GetSafeNormal().Equals(NextColumn.GetSafeNormal(), UE_DOUBLE_SMALL_NUMBER));
    TestTrue(TEXT("A one-column increase in radius adds two grid units to the diameter"),
        FromSameColumn && FromNextColumn && FromSameColumn->GridUnits == Draft.Guide.GridUnits
        && FromNextColumn->GridUnits == Draft.Guide.GridUnits + 2);
    const int32 RowCount = FArchitectCell::Resolution(Foot.RadiusMeters);
    const FArchitectCell SeamStart{0, Foot.RadiusMeters, RowCount - 1, RowCount / 2};
    const FArchitectCell SeamEnd{2, Foot.RadiusMeters, 0, RowCount / 2};
    const auto AcrossSeam = FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::Circle, SeamStart, SeamEnd.Center(), 0.);
    TestTrue(TEXT("A one-column radius across a cube-face seam has a two-unit diameter"),
        AcrossSeam && AcrossSeam->GridUnits == 2
        && SeamEnd.ColumnStepsTo(SeamStart) == 1
        && AcrossSeam->Edge.GetSafeNormal().Equals(SeamEnd.Center().GetSafeNormal(), UE_DOUBLE_SMALL_NUMBER));
    const auto FourColumnGuide = [](int32 Layer)
    {
        const int32 MidRow = FArchitectCell::Resolution(Layer) / 2;
        const FArchitectCell Start{0, Layer, MidRow, MidRow};
        const FArchitectCell End{0, Layer, MidRow + 4, MidRow};
        return FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::Circle, Start, End.Center(), 0.);
    };
    const auto BelowSplit = FourColumnGuide(1365);
    const auto AboveSplit = FourColumnGuide(1366);
    TestTrue(TEXT("An eight-unit diameter keeps the same reading across subdivision"),
        BelowSplit && AboveSplit && BelowSplit->GridUnits == 8 && AboveSplit->GridUnits == 8
        && AboveSplit->RadiusCm() < BelowSplit->RadiusCm() * .6);
    const FVector AnchorTop = Foot.Point(Foot.U + .5, Foot.V + .5, 100. * (Foot.RadiusMeters + 1.));
    TestTrue(TEXT("The centre snaps to the exact top of the foot cell"),
        FromNextColumn && FromNextColumn->Anchor.Equals(AnchorTop, UE_DOUBLE_SMALL_NUMBER));
    TestTrue(TEXT("The level rim stays in the tangent plane at the snapped anchor"),
        FromNextColumn && FMath::IsNearlyZero(
            FVector::DotProduct(FromNextColumn->Edge - AnchorTop, FromNextColumn->Normal)));
    TestFalse(TEXT("The anchor column cannot create a zero-radius guide"),
        FArchitectSurveyGuide::FromAim(EArchitectSurveyShape::Circle, Foot, FootPoint, 0.).IsSet());

    if (!FromNextColumn)
    {
        return false;
    }
    FArchitectSurveySession ReticleSurvey;
    ReticleSurvey.SetAiming(true, Foot);
    ReticleSurvey.SelectShape({1., 0.});
    const FVector Along = (Draft.Guide.Edge - AnchorTop).GetSafeNormal();
    const FVector Direction = (Along - Draft.Guide.Normal * .6).GetSafeNormal();
    const double FirstRadius = FVector::Distance(Draft.Guide.Edge, AnchorTop);
    const double NextRadius = FVector::Distance(FromNextColumn->Edge, AnchorTop);
    const double Midpoint = (FirstRadius + NextRadius) * .5;
    const auto AimAtRadius = [&](double Radius)
    {
        const FVector PlaneAim = AnchorTop + Along * Radius;
        const auto BodyPointAt = [&](double Distance)
        {
            // The ray curves in body coordinates and reaches the plane at 300 cm.
            return PlaneAim + Direction * (Distance - 300.) + Draft.Guide.Normal *
                (.00005 * FMath::Square(Distance - 300.));
        };
        ReticleSurvey.UpdateCirclePreviewFromReticle(Foot, BodyPointAt(600.), BodyPointAt, 1000.);
    };
    const auto HasRadius = [&](double Radius)
    {
        const auto& Preview = ReticleSurvey.GetPreview();
        return Preview && FMath::IsNearlyEqual(FVector::Distance(Preview->Edge, AnchorTop), Radius);
    };
    AimAtRadius(FirstRadius);
    TestTrue(TEXT("The circle snaps at the plane crossing of an oblique reticle ray"), HasRadius(FirstRadius));
    AimAtRadius(Midpoint + .5);
    TestTrue(TEXT("Reticle jitter near the outward midpoint holds the current radius"), HasRadius(FirstRadius));
    AimAtRadius(Midpoint + 12.);
    TestTrue(TEXT("Aiming past the midpoint selects the outer radius"), HasRadius(NextRadius));
    AimAtRadius(Midpoint - .5);
    TestTrue(TEXT("Reticle jitter near the inward midpoint holds the current radius"), HasRadius(NextRadius));
    AimAtRadius(Midpoint - 12.);
    TestTrue(TEXT("Aiming inside the midpoint selects the inner radius"), HasRadius(FirstRadius));
    ReticleSurvey.ToggleCircleMeasure();
    AimAtRadius(FirstRadius);
    const auto& DiameterPreview = ReticleSurvey.GetPreview();
    TestTrue(TEXT("The reticle keeps the diameter endpoints and halves the preview's physical radius"),
        DiameterPreview && DiameterPreview->Measure == EArchitectSurveyMeasure::Diameter
        && DiameterPreview->AimOrigin().Equals(AnchorTop) && HasRadius(FirstRadius)
        && FMath::IsNearlyEqual(DiameterPreview->RadiusCm(), FirstRadius * .5));
    AimAtRadius(Midpoint + .5);
    TestTrue(TEXT("Diameter uses the full aimed span for snap hysteresis"), HasRadius(FirstRadius));
    ReticleSurvey.UpdateCirclePreviewFromReticle(Foot, Aim, [&](double Distance)
    {
        return Draft.Guide.Edge + Draft.Guide.Normal * (100. + Distance);
    }, 1000.);
    TestFalse(TEXT("An upward reticle ray without a plane crossing has no circle preview"),
        ReticleSurvey.GetPreview().IsSet());
    const FVector Rim = Draft.Guide.TracePoint(.25);
    const FVector Outward = (Rim - Draft.Guide.Anchor).GetSafeNormal();
    const FVector Hit = Rim + Outward * 30. - Draft.Guide.Normal * 70.;
    TestFalse(TEXT("A draft has no placement snap"), Survey.SnapToMountedCircle(Hit).IsSet());

    FHitResult Mount;
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = Aim;
    Mount.ImpactNormal = Draft.Guide.Normal;
    TestEqual(TEXT("The level circle mounts"), MountImmediately(Survey, Mount), 1);
    const auto Snap = Survey.SnapToMountedCircle(Hit);
    TestTrue(TEXT("Near terrain snaps to the actual trace and keeps its guide identity"),
        Snap && Snap->Point.Equals(Rim) && Snap->Grid.Id == Draft.Id);
    TestTrue(TEXT("The first brick seam inherits the snapped bearing at the projected rim"),
        Snap && Snap->Grid.Point(Snap->Grid.GuideRadius, 0., FArchitectCircleGrid::CourseCm)
            .Equals(Draft.Guide.Edge, UE_DOUBLE_SMALL_NUMBER));
    TestTrue(TEXT("The top of the first brick course meets the anchor plane"),
        Snap && (Snap->Grid.Origin + Snap->Grid.Axis * FArchitectCircleGrid::CourseCm)
            .Equals(AnchorTop, UE_DOUBLE_SMALL_NUMBER));
    TestFalse(TEXT("Away from the ring ordinary placement still applies"),
        Survey.SnapToMountedCircle(Rim + Outward * 60.).IsSet());
    TestFalse(TEXT("A different floor cannot snap"), Survey.SnapToMountedCircle(Rim - Draft.Guide.Normal * 110.).IsSet());

    Survey.UpdateSquare(true, 1., Draft.Id);
    Survey.UpdateSquare(false, 1.1);
    TestFalse(TEXT("Removing the guide removes its snap"), Survey.SnapToMountedCircle(Hit).IsSet());
    Survey.SetCircleTilt(15.);
    Survey.UpdatePreview(Foot, Aim);
    Survey.UpdateSquare(true, 2.);
    Survey.UpdateSquare(false, 2.1);
    if (!TestEqual(TEXT("The tilted circle mounts"), MountImmediately(Survey, Mount), 1))
    {
        return false;
    }
    const auto& TiltedGuide = Survey.GetProjections()[0].Guides[0].Guide;
    const auto TiltedSnap = Survey.SnapToMountedCircle(TiltedGuide.TracePoint(1.) - TiltedGuide.OrientedNormal() * 60.,
        nullptr, false);
    TestTrue(TEXT("A tilted ring can start from a wall and inherits the guide normal"), TiltedSnap
        && TiltedSnap->Grid.Axis.Equals(TiltedGuide.OrientedNormal()) && TiltedSnap->Point.Equals(TiltedGuide.TracePoint(1.)));

    Survey.SelectShape({-1., 0.});
    Survey.UpdatePreview(Foot, Aim);
    if (!TestTrue(TEXT("A line can be rotated for placement"), Survey.ToggleRotation()))
    {
        return false;
    }
    Survey.UpdateRotation({0., 1.}, 3.);
    const auto PlaneGuide = *Survey.GetPreview();
    const FVector AlongTrace = PlaneGuide.TracePoint(.6);
    const FVector NearLine = AlongTrace - PlaneGuide.GlowDirection(AlongTrace) * 60.;
    TestFalse(TEXT("An unmounted tilted line has no placement grid"), Survey.SnapToMountedPlane(NearLine).IsSet());
    Survey.UpdateSquare(true, 3.1);
    Survey.UpdateSquare(false, 3.2);
    TestEqual(TEXT("The tilted line mounts"), MountImmediately(Survey, Mount), 1);
    const auto PlaneSnap = Survey.SnapToMountedPlane(NearLine);
    TestTrue(TEXT("A tilted line snaps to its transformed planet grid"), PlaneSnap && PlaneSnap->Point.Equals(AlongTrace)
        && PlaneSnap->Grid.BodyFromGrid.GetRotation().Equals(PlaneGuide.Tilt));
    if (PlaneSnap)
    {
        const FArchitectBlockTarget Struck{{}, {}, PlaneSnap->Grid};
        TestFalse(TEXT("The struck grid is excluded so other guides can seed a join"),
            Survey.SnapToMountedPlane(NearLine, &Struck).IsSet());
    }
    return true;
}

bool FArchitectSurveySphereTest::RunTest(const FString&)
{
    const FArchitectCell Foot{0, 1000, 1024, 1024};
    const FVector Anchor = Foot.Center().GetSafeNormal() * 100100.;
    const FVector Bearing = FVector::VectorPlaneProject(FVector::RightVector, Anchor.GetSafeNormal()).GetSafeNormal();
    const FVector Aim = Anchor + Bearing * 420.;
    FArchitectSurveySession Survey;
    Survey.SetAiming(true, Foot);
    Survey.SelectShape({0., 1.});
    Survey.UpdatePreview(Foot, Aim);
    if (!TestTrue(TEXT("The upper radial choice previews a sphere with its centre at the foot anchor"),
        Survey.GetPreview() && Survey.GetPreview()->Shape == EArchitectSurveyShape::Sphere
        && Survey.GetPreview()->Anchor.Equals(Anchor) && Survey.GetPreview()->GridUnits == 8))
    {
        return false;
    }
    Survey.ToggleCircleMeasure();
    Survey.UpdatePreview(Foot, Aim);
    const auto Guide = *Survey.GetPreview();
    TestTrue(TEXT("Diameter mode puts the near edge at the foot anchor and displays the full diameter"),
        Guide.GridUnits == 4 && Guide.AimOrigin().Equals(Anchor) && FMath::IsNearlyEqual(Guide.RadiusCm(), 200.));
    Survey.SetAiming(false, Foot);
    Survey.ToggleRotation();
    Survey.UpdateRotation({1., 1.}, 1.);
    const auto Rotated = *Survey.GetPreview();
    TestTrue(TEXT("Rotation moves the sphere seams without moving or resizing the sphere"),
        Rotated.Anchor == Guide.Anchor && Rotated.GridUnits == Guide.GridUnits && Rotated.Overlaps(Guide)
        && !Rotated.TracePoint(0.).Equals(Guide.TracePoint(0.)));
    for (int32 Trace = 0; Trace < Rotated.TraceCount(); ++Trace)
    {
        TestTrue(TEXT("Every stroke closes on itself and lies on the projected shell"),
            Rotated.TracePoint(0., Trace).Equals(Rotated.TracePoint(1., Trace))
            && FMath::IsNearlyEqual(FVector::Dist(Rotated.TracePoint(.275, Trace), Rotated.Anchor), 200.));
    }
    const FVector Rim = Rotated.TracePoint(.25, 1);
    const FVector Ray = (Rim - Rotated.Anchor).GetSafeNormal();
    TestFalse(TEXT("A sphere preview cannot snap a block"), Survey.SnapToMountedSphere(Rim).IsSet());
    Survey.UpdateSquare(true, 1.1);
    Survey.UpdateSquare(false, 1.2);
    FHitResult Mount;
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = Aim;
    Mount.ImpactNormal = Guide.Normal;
    Survey.SetAiming(true, Foot);
    TestEqual(TEXT("The configured sphere deploys"), MountImmediately(Survey, Mount), 1);
    const auto Snap = Survey.SnapToMountedSphere(Rim - Ray * 25.);
    if (TestTrue(TEXT("The deployed sphere snaps outside the equator and retains its own grid centre"),
        Snap && Snap->Point.Equals(Rim) && Snap->Grid.bSphere
        && Snap->Grid.SourcePoint(Rotated.Anchor).IsNearlyZero()))
    {
        TestEqual(TEXT("The first brick sits inside the projected shell"), Snap->Grid.At(Rim - Ray * 50.).RadiusMeters, 1);
    }
    TestFalse(TEXT("A surface out of range of the shell cannot snap"), Survey.SnapToMountedSphere(Rim + Ray * 55.).IsSet());
    return true;
}

#endif
