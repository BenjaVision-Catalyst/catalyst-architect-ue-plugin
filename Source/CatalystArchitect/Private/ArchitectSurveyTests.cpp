#if WITH_DEV_AUTOMATION_TESTS

#include "ArchitectSurvey.h"

#include "Engine/HitResult.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyTest, "Catalyst.Architect.Survey.PlaneAndCircle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyEditTest, "Catalyst.Architect.Survey.ToggleAndClear",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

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
    TestTrue(TEXT("The midpoint stays on the same radial course"),
        FMath::IsNearlyEqual(Plane.TracePoint(.5).Length(), Plane.Anchor.Length()));
    TestTrue(TEXT("The plane's glow extends vertically in the plane"),
        Plane.GlowDirection(Plane.Anchor).Equals(AnchorUp)
        && FMath::IsNearlyZero(FVector::DotProduct(Plane.Normal, AnchorUp)));
    Survey.UpdateSquare(true, 0.);
    TestTrue(TEXT("Square sets a guide with aim released"), Survey.UpdateSquare(false, .1) == EArchitectSurveyEdit::Added);
    Survey.UpdateSquare(true, .2);
    TestTrue(TEXT("Square also removes the match with aim released"),
        Survey.UpdateSquare(false, .3) == EArchitectSurveyEdit::Removed);

    const FVector StandPoint(100071., 105., 113.);
    Survey.SetAiming(true, Foot, StandPoint);
    Survey.UpdatePreview(OtherFoot, Target, StandPoint + FVector(0., 300., 0.));
    TestTrue(TEXT("Aim freezes the foot anchor"), Survey.GetPreview()->Anchor.Equals(Plane.Anchor));
    TestTrue(TEXT("The marker records where the player stood"), Survey.GetPreview()->StandPoint.Equals(StandPoint));
    Survey.UpdateSquare(true, 1.);
    TestTrue(TEXT("Square adds the plane"), Survey.UpdateSquare(false, 1.1) == EArchitectSurveyEdit::Added);
    Survey.SelectShape(FVector2D(.2, 0.));
    TestTrue(TEXT("Stick drift does not change shape"), Survey.GetShape() == EArchitectSurveyShape::SinglePlane);
    Survey.SelectShape(FVector2D(1., 0.));
    Survey.SetCircleTilt(15.);
    const FVector AlongAim = FVector::VectorPlaneProject(Target - Plane.Anchor, AnchorUp).GetSafeNormal();
    Survey.UpdatePreview(OtherFoot, Plane.Anchor + AlongAim * 400.);
    if (!TestTrue(TEXT("The other radial choice previews a circle"), Survey.GetPreview().IsSet()
        && Survey.GetShape() == EArchitectSurveyShape::Circle))
    {
        return false;
    }
    const auto Circle = *Survey.GetPreview();
    TestTrue(TEXT("Aiming sets the radius while preserving the centre"), Circle.Anchor.Equals(Plane.Anchor)
        && FMath::IsNearlyEqual(FVector::Distance(Circle.Anchor, Circle.Edge), 400.));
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
    TestEqual(TEXT("A missed mount keeps the locked guides"), Survey.Deploy(Mount, Frame), 0);
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = FVector(752., 1344., 927.);
    Mount.ImpactNormal = FVector::UpVector;
    if (!TestEqual(TEXT("A valid shot deploys both locked guides together"), Survey.Deploy(Mount, Frame), 2))
    {
        return false;
    }
    const auto& Shot = Survey.GetProjections()[0];
    TestTrue(TEXT("A separate mount does not shift either guide"), Shot.Guides[0].Guide.Anchor.Equals(Plane.Anchor)
        && Shot.Guides[0].Guide.StandPoint.Equals(StandPoint)
        && Shot.Guides[1].Guide.Edge.Equals(Circle.Edge)
        && Frame.TransformPosition(Shot.MountPoint).Equals(Mount.ImpactPoint));
    TestTrue(TEXT("Only a successful shot clears the set"), Survey.GetLockedGuides().IsEmpty());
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
    const auto Tap = [&](double At)
    {
        Survey.UpdateSquare(true, At);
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
    TestNotNull(TEXT("A different seam on the same circle still matches"), Survey.GetAlignedGuide());
    TestTrue(TEXT("A second tap toggles the matching guide off"), Tap(2.) == EArchitectSurveyEdit::Removed);

    Tap(3.);
    FHitResult Mount;
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = OtherRim;
    Mount.ImpactNormal = Circle.Normal;
    Survey.Deploy(Mount, FTransform::Identity);
    TestTrue(TEXT("A tap also removes a mounted match"), Tap(4.) == EArchitectSurveyEdit::Removed);
    TestTrue(TEXT("An empty mount disappears"), Survey.GetProjections().IsEmpty());
    Tap(5.);
    Survey.Deploy(Mount, FTransform::Identity);
    Survey.UpdatePreview(Foot, OtherPoint);
    TestNull(TEXT("A different radius leaves the earlier guide alone"), Survey.GetAlignedGuide());
    Tap(6.);
    Survey.UpdatePreview(Foot, FVector::ZeroVector);
    Survey.SetAiming(false, Foot);
    Survey.UpdateSquare(true, 7.);
    TestTrue(TEXT("Holding outside aim reports progress"), Survey.GetClearHoldProgress(8.).Get(0.) == .5);
    TestTrue(TEXT("Holding does not toggle partway through"), Survey.UpdateSquare(true, 8.99) == EArchitectSurveyEdit::None
        && Survey.GetLockedGuides().Num() == 1 && Survey.GetProjections().Num() == 1);
    TestTrue(TEXT("Two seconds clears the entire set without a valid preview"),
        Survey.UpdateSquare(true, 9.) == EArchitectSurveyEdit::Cleared
        && Survey.GetLockedGuides().IsEmpty() && Survey.GetProjections().IsEmpty());
    TestTrue(TEXT("The same held button and its release are consumed"),
        Survey.UpdateSquare(true, 9.5) == EArchitectSurveyEdit::None
        && Survey.UpdateSquare(false, 9.6) == EArchitectSurveyEdit::None);
    Survey.UpdatePreview(Foot, Point);
    Survey.UpdateSquare(true, 10.);
    TestFalse(TEXT("Remove all has no clear progress when there are no guides"), Survey.GetClearHoldProgress(11.).IsSet());
    TestTrue(TEXT("Holding a disabled Remove all has no effect"),
        Survey.UpdateSquare(true, 12.1) == EArchitectSurveyEdit::None
        && Survey.UpdateSquare(false, 12.2) == EArchitectSurveyEdit::None
        && !Survey.HasGuides());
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

#endif
