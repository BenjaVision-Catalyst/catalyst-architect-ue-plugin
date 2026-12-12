#if WITH_DEV_AUTOMATION_TESTS

#include "ArchitectSurvey.h"

#include "Engine/HitResult.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSurveyTest, "Catalyst.Architect.Survey.PlaneAndCircle",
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
    const FArchitectCell PlaneEnd = FArchitectCell::At(Plane.Edge.GetSafeNormal() * 100050.);
    TestEqual(TEXT("The endpoint stays in the foot cell's row"), PlaneEnd.V, Foot.V);
    TestTrue(TEXT("The midpoint stays on the same radial course"),
        FMath::IsNearlyEqual(Plane.TracePoint(.5).Length(), Plane.Anchor.Length()));
    TestTrue(TEXT("The plane's glow extends vertically in the plane"),
        Plane.GlowDirection(Plane.Anchor).Equals(AnchorUp)
        && FMath::IsNearlyZero(FVector::DotProduct(Plane.Normal, AnchorUp)));
    TestFalse(TEXT("A preview can only lock in aim"), Survey.LockPreview());

    Survey.SetAiming(true, Foot);
    Survey.UpdatePreview(OtherFoot, Target);
    TestTrue(TEXT("Aim freezes the foot anchor"), Survey.GetPreview()->Anchor.Equals(Plane.Anchor));
    TestTrue(TEXT("Square adds the plane"), Survey.LockPreview());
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
    TestTrue(TEXT("Square adds the circle without moving the plane"), Survey.LockPreview()
        && Survey.GetLockedGuides().Num() == 2 && Survey.GetLockedGuides()[0].Edge.Equals(Plane.Edge));

    Survey.SetAiming(false, OtherFoot);
    Survey.SetAiming(true, OtherFoot);
    Survey.SelectShape(FVector2D(-1., 0.));
    Survey.UpdatePreview(OtherFoot, Target);
    TestTrue(TEXT("Aiming again from another block starts a fresh preview"), Survey.GetPreview().IsSet()
        && !Survey.GetPreview()->Anchor.Equals(Plane.Anchor) && Survey.GetLockedGuides().Num() == 2);

    FHitResult Mount;
    const FTransform Frame(FRotator(15., 30., 0.), FVector(212., 357., 789.));
    TestFalse(TEXT("A missed mount keeps the locked guides"), Survey.Deploy(Mount, Frame).IsSet());
    Mount.bBlockingHit = true;
    Mount.ImpactPoint = FVector(752., 1344., 927.);
    Mount.ImpactNormal = FVector::UpVector;
    const auto Shot = Survey.Deploy(Mount, Frame);
    if (!TestTrue(TEXT("A valid shot deploys both locked guides together"), Shot && Shot->Guides.Num() == 2))
    {
        return false;
    }
    TestTrue(TEXT("A separate mount does not shift either guide"), Shot->Guides[0].Anchor.Equals(Plane.Anchor)
        && Shot->Guides[1].Edge.Equals(Circle.Edge)
        && Frame.TransformPosition(Shot->MountPoint).Equals(Mount.ImpactPoint));
    TestTrue(TEXT("Only a successful shot clears the set"), Survey.GetLockedGuides().IsEmpty());
    return true;
}

#endif
