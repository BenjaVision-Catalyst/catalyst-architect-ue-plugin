#include "ArchitectDoor.h"
#include "ArchitectBlockWorld.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "ProceduralMeshComponent.h"

bool FArchitectDoor::Fit(const FArchitectBlockTarget& Target)
{
    const auto& P = *Target.VolumeFit->Pane;
    if (P.Axis<0 || P.Axis>1 || P.Cells.IsEmpty() || P.Hinge<0 || P.Hinge>1 ||
        !Target.VolumeFit->Sources.IsEmpty() || Target.Circle || (Target.CellGrid && Target.CellGrid->bSphere))
        return false;
    const auto& Base = P.Cells[0];
    int32 Low = MAX_int32, High = 0, Bottom = MAX_int32, Top = 0;
    for (const auto& C : P.Cells)
    {
        const int32 Column = P.Axis ? C.U : C.V;
        Low = FMath::Min(Low,Column);
        High = FMath::Max(High,Column+1);
        Bottom = FMath::Min(Bottom,C.RadiusMeters);
        Top = FMath::Max(Top,C.RadiusMeters+1);
    }
    if (Top-Bottom<2 || int64(Top-Bottom)*(High-Low)!=P.Cells.Num()) return false;
    Border = P.FrameMaterial.IsNone() ? 0. : 5.;
    bPocket = P.bPocket;
    // Keep both surfaces of a retracted frameless leaf inside the wall.
    const double HalfDepth = Border ? 2.5 : (bPocket ? 1.5 : .5);
    // Use the actual two wall planes, including cube-face skew. The rigid
    // leaf must fit even at the narrowest part of a diverging radial wall.
    const auto Point = [&](double Column, double Depth, double Radius)
    {
        const FVector V = Base.Point(P.Axis ? Column : Base.U+Depth,
            P.Axis ? Base.V+Depth : Column,Radius);
        return Target.CellGrid ? Target.CellGrid->Point(V) : V;
    };
    const double Middle = (High+Low)*.5;
    const double R = Bottom*100.;
    const FVector DepthNormal = (Target.CellGrid ?
        Target.CellGrid->BodyFromGrid.TransformVectorNoScale(P.Boundary(false).GetNormal()) :
        P.Boundary(false).GetNormal());
    const double Thickness = DepthNormal.Dot(Point(Middle,1.,R)-Point(Middle,0.,R));
    if (Thickness<2.*HalfDepth) return false;
    const double D = (HalfDepth+(Thickness-2.*HalfDepth)*P.Depth/1000.)/Thickness;
    const FVector L = Point(Low,D,R), H = Point(High,D,R);
    Up = (Point(Middle,D,R+100.)-Point(Middle,D,R)).GetSafeNormal();
    Across = FVector::VectorPlaneProject(H-L,Up).GetSafeNormal();
    Normal = Up.Cross(Across);
    const FVector Foot = Point(Middle,D,R);
    // A jamb is oblique to the reveal away from a cube-face centre.
    // Intersect both sides of the door thickness with the jamb planes.
    auto Inset = [&](double Column)
    {
        const FVector A = Point(Column,0.,R);
        const FVector N = (Point(Column,1.,R)-A).Cross(Point(Column,0.,R+100.)-A).GetSafeNormal();
        return HalfDepth*FMath::Abs(N.Dot(Normal))/FMath::Max(.01,FMath::Abs(N.Dot(Across)));
    };
    const double Min = (L-Foot).Dot(Across)+Inset(Low);
    const double Max = (H-Foot).Dot(Across)-Inset(High);
    Width = Max-Min;
    Height = (Top-Bottom)*100.;
    Center = Foot + Across*((Min+Max)*.5) + Up*(Height*.5);
    if (P.Hinge) { Across *= -1.; Normal *= -1.; }
    return Length()>0. && LeafHeight()>0. && !Center.ContainsNaN();
}

FTransform FArchitectDoor::Pose(double Degrees, const FVector& Origin) const
{
    const FQuat Q(Up,FMath::DegreesToRadians(Degrees));
    return FTransform(Q,Pivot()+Q.RotateVector(Origin-Pivot()));
}

// In the current leaf frame, distance to a point behind the moving face
// increases as the leaf swings away. This is also true beyond the tip.
// Restrict the test to the forward half of the hinge and an arc <= 90 degrees.
static bool Separating(double Along, double Side, double From, double To)
{
    const double A = FMath::DegreesToRadians(From);
    const double LocalX = Along*FMath::Cos(A)+Side*FMath::Sin(A);
    const double LocalY = Side*FMath::Cos(A)-Along*FMath::Sin(A);
    return LocalX>1. && LocalY*(To-From)<0.;
}

// Movement can run before the next fixture update. Start retracting one
// capsule diameter ahead of contact so the trailing edge clears the player
// even if a long movement step crosses that last diameter in a single frame.
static constexpr double PocketOpenSeconds = .32;
static bool InPocketApproach(double Distance, double Radius, double Speed)
{
    return Distance <= 2.*Radius+Speed*PocketOpenSeconds;
}

bool FArchitectDoor::Follow(int16 Value, UProceduralMeshComponent& Leaf, const FTransform& Frame,
    const FVector& Origin)
{
    if (Value==Position()) return false;
    const double Fraction = FMath::Clamp(Value/32767., bPocket ? 0. : -1., 1.);
    if (bPocket) Slide = Fraction*Travel();
    else Angle = Fraction*90.;
    Leaf.SetWorldTransform((bPocket ? PocketPose(Slide,Origin) : Pose(Angle,Origin))*Frame);
    return true;
}

bool FArchitectDoor::Step(UProceduralMeshComponent& Leaf, const FTransform& Frame,
    const FVector& Origin, double Delta)
{
    UWorld* World = Leaf.GetWorld();
    const FVector Hinge = Frame.TransformPosition(Pivot());
    const FVector X = Frame.TransformVectorNoScale(Across);
    const FVector Y = Frame.TransformVectorNoScale(Normal);
    const FVector Z = Frame.TransformVectorNoScale(Up);
    const double Span = Length();
    bool bOccupied = false;
    double Speed = 0.;
    for (auto It=World->GetPlayerControllerIterator();It;++It)
    {
        const auto* PC = It->Get();
        const auto* Player = PC ? PC->GetCharacter() : nullptr;
        if (!Player) continue;
        const auto* Capsule = Player->GetCapsuleComponent();
        const FVector Offset = Capsule->GetComponentLocation()-Hinge;
        const double Radius = Capsule->GetScaledCapsuleRadius();
        const double Along = Offset.Dot(X), Side = Offset.Dot(Y);
        if (FMath::Abs(Offset.Dot(Z))>LeafHeight()*.5+Capsule->GetScaledCapsuleHalfHeight() ||
            Along < -Radius || Along > Span+Radius) continue;
        const FVector Velocity = Player->GetVelocity();
        double Through = Velocity.Dot(Y);
        // CharacterMovement can already have stopped at the closed surface.
        // Its existing acceleration supplies intent even after a long frame.
        if (FMath::Abs(Through)<5. && FMath::Abs(Side)<Radius+5.)
        {
            const auto Intent = Player->GetCharacterMovement()->GetCurrentAcceleration();
            Through = FMath::Clamp(Intent.Dot(Y),-100.,100.);
        }
        const double Distance = FMath::Max(0.,FMath::Abs(Side)-Radius);
        const double Arrival = Distance/FMath::Max(1.,FMath::Abs(Through));
        const double Crossing = Along+Velocity.Dot(X)*Arrival;
        const bool bApproach = Through*Side<0. && FMath::Abs(Through)>5. &&
            (bPocket ? InPocketApproach(Distance,Radius,FMath::Abs(Through)) : Arrival<.28) &&
            Crossing>0. && Crossing<Span;
        if (bApproach && !bPocket && !Direction) Direction = Through>0. ? 1. : -1.;
        if (bApproach) Speed = FMath::Max(Speed,FMath::Abs(Through));
        if (bPocket)
        {
            bOccupied |= bApproach || (FMath::Abs(Side)<Radius+12. && Along>-Radius && Along<Span+Radius);
            continue;
        }
        // Keep the swing clear until the trailing edge of the capsule
        // has left the leaf's travel, even if the player stops mid-stride.
        const bool bInSwing = Direction && Side*Direction >= 0. &&
            FMath::Square(Along)+FMath::Square(Side)<FMath::Square(Span+Radius);
        bOccupied |= bApproach || ((FMath::Abs(Side)<Radius+8. || bInSwing) && Along>0. && Along<Span);
    }
    if (bPocket)
    {
        Hold = bOccupied ? .25 : FMath::Max(0.,Hold-Delta);
        const double Track = Travel();
        const double Next = FMath::FInterpConstantTo(Slide,Hold>0. ? Track : 0.,
            Delta,Track/(Hold>0. ? PocketOpenSeconds : .6));
        if (Next==Slide) return false;
        // Retraction only vacates the aperture. On return, sweep the
        // newly occupied strip, excluding the receiving wall and jamb.
        if (Next<Slide)
        {
            const double Start = FMath::Max(0.,Span-Slide);
            const double End = Span-Next;
            if (End>Start && World->OverlapBlockingTestByChannel(
                Hinge+X*((Start+End)*.5),FRotationMatrix::MakeFromXZ(X,Z).ToQuat(),ECC_Pawn,
                FCollisionShape::MakeBox(FVector((End-Start)*.5,.5,LeafHeight()*.5)),
                FCollisionQueryParams(SCENE_QUERY_STAT(ArchitectPocketDoor),true,Leaf.GetOwner())))
                return false;
        }
        Slide = Next;
        Leaf.SetWorldTransform(PocketPose(Slide,Origin)*Frame);
        return true;
    }
    if (!Direction) return false;
    Hold = bOccupied ? .2 : FMath::Max(0.,Hold-Delta);
    const double Goal = Hold>0. ? Direction*90. : 0.;
    const double Rate = Hold>0. ? FMath::Clamp(380.+Speed*.4,380.,760.) :
        FMath::Clamp(FMath::Abs(Angle)*5.,15.,105.);
    const double Next = FMath::FInterpConstantTo(Angle,Goal,FMath::Min(.1,Delta),Rate);
    if (Next==Angle)
    {
        // An obstructed first step can leave a closed door with a stale swing side.
        if (!Angle && !Hold) Direction = 0.;
        return false;
    }
    // Bound each swept arc by a box in its mid-angle frame, including the
    // tip travel between samples. Keep the last safe pose on obstruction.
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ArchitectDoor),true,Leaf.GetOwner());
    // A swept box includes the starting contact. Exclude only capsules
    // already separating from the leaf. Players on the advancing side
    // and the environment still block every substep.
    for (auto It=World->GetPlayerControllerIterator(); It; ++It)
    {
        const auto* PC = It->Get();
        const auto* Player = PC ? PC->GetCharacter() : nullptr;
        if (!Player) continue;
        const FVector Offset = Player->GetCapsuleComponent()->GetComponentLocation()-Hinge;
        if (Separating(Offset.Dot(X),Offset.Dot(Y),Angle,Next)) Query.AddIgnoredActor(Player);
    }
    const double Before = Angle;
    const auto Clear = [&](double From,double To)
    {
        const double Arc = FMath::DegreesToRadians(.5*FMath::Abs(To-From));
        const FVector Ray = FQuat(Z,FMath::DegreesToRadians((From+To)*.5)).RotateVector(X);
        const FQuat Rotation = FRotationMatrix::MakeFromXZ(Ray,Z).ToQuat();
        return !World->OverlapBlockingTestByChannel(Hinge+Ray*(Span*.5),Rotation,ECC_Pawn,
            FCollisionShape::MakeBox(FVector(Span*.5+.5*FMath::Sin(Arc),
                .5+Span*FMath::Sin(Arc),LeafHeight()*.5)),Query);
    };
    // Refine only obstructed sweeps. A wide tip's swept box can otherwise
    // catch its own wall at the hinge even when the full arc fits.
    for (int32 I=0; Angle!=Next && I<64; ++I)
    {
        double End = Next;
        while (!Clear(Angle,End))
        {
            if (Span*FMath::DegreesToRadians(FMath::Abs(End-Angle))<.3) { End=Angle; break; }
            End = (End+Angle)*.5;
        }
        if (End==Angle) break;
        Angle = End;
    }
    if (Angle==0.) Direction = 0.;
    if (Before==Angle) return false;
    Leaf.SetWorldTransform(Pose(Angle,Origin)*Frame);
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectPocketTest,"Catalyst.Architect.Blocks.PocketDoor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectPocketTest::RunTest(const FString&)
{
    // Recorded FirstPlanet approach. At 87 cm from the track, movement
    // advanced 55 cm before the next door update. No leaf may remain there.
    for (double Speed : {157.,450.})
    {
        double Distance = 350.;
        double Fraction = 0.;
        while (Distance>87.)
        {
            if (InPocketApproach(Distance-50.,50.,Speed))
                Fraction = FMath::Min(1.,Fraction+1./(30.*PocketOpenSeconds));
            Distance -= Speed/30.;
        }
        TestEqual(TEXT("Trailing edge clears before a long movement step"),Fraction,1.);
    }
    TestFalse(TEXT("Distant walk does not activate the door"), InPocketApproach(350.,50.,157.));
    for (int32 Axis : {0,1})
    for (int32 End : {0,1})
    for (int32 Depth : {0,500,1000})
    for (bool Framed : {false,true})
    {
        FArchitectBlockTarget Target{};
        Target.Cell = FArchitectCell::At(FVector(-15000.,24000.,130000.));
        auto Fit = MakeShared<FArchitectVolumeFit>();
        Target.VolumeFit = Fit;
        auto& P = Fit->Pane.Emplace();
        P.Axis = Axis;
        P.Hinge = End;
        P.Depth = Depth;
        P.bPocket = true;
        if (Framed) P.FrameMaterial=TEXT("PolishedGraniteBlock");
        auto Top=Target.Cell;
        ++Top.RadiusMeters;
        P.Cells={Target.Cell,Top};
        FArchitectDoor Door;
        if (!TestTrue(TEXT("Fitted pocket"),Door.Fit(Target) && Door.bPocket)) return false;
        const FVector Origin = Target.Cell.Center();
        const auto Open = Door.PocketPose(Door.Travel(),Origin);
        const auto Tip = Open.TransformPosition(Door.Pivot()+Door.Across*Door.Length()-Origin);
        TestTrue(TEXT("Trailing edge clears the jamb"),(Tip-Door.Pivot()).Dot(Door.Across)<=-.99);
        TestTrue(TEXT("No depth drift"),FMath::Abs((Open.GetLocation()-Origin).Dot(Door.Normal))<.001);
        TestTrue(TEXT("Track returns to origin"),Door.PocketPose(0.,Origin).GetLocation()==Origin);
        auto* Leaf = NewObject<UProceduralMeshComponent>();
        TestTrue(TEXT("Late subscriber receives open track"),Door.Follow(32767,*Leaf,FTransform::Identity,Origin));
        TestTrue(TEXT("Replicated pocket pose"),Leaf->GetComponentTransform().Equals(Open));
        TestFalse(TEXT("Unchanged track stays still"),Door.Follow(32767,*Leaf,FTransform::Identity,Origin));
        TestTrue(TEXT("Absence closes track"),Door.Follow(0,*Leaf,FTransform::Identity,Origin) && !Door.IsOpen());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectDoorTest,"Catalyst.Architect.Blocks.SwingDoor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectDoorTest::RunTest(const FString&)
{
    for (double Sign : {-1.,1.})
    {
        TestTrue(TEXT("Opening moves away from a player stalled against the moving leaf"),
            Separating(65.,Sign*87.,Sign*77.,Sign*90.));
        TestFalse(TEXT("The same contact blocks closing"),
            Separating(65.,Sign*87.,Sign*77.,Sign*70.));
        TestFalse(TEXT("A player in front blocks the swing"),Separating(65.,Sign*51.,0.,Sign*90.));
    }
    for (int32 Axis : {0,1})
    {
        FArchitectBlockTarget Target{};
        Target.Cell = FArchitectCell::At(FVector(-15000.,24000.,130000.));
        auto Fit = MakeShared<FArchitectVolumeFit>();
        auto& P = Fit->Pane.Emplace();
        Target.VolumeFit = Fit;
        P.Axis = Axis;
        P.Hinge = 0;
        auto A = Target.Cell, B = A;
        ++B.RadiusMeters;
        P.Cells = {A,B};
        FArchitectDoor Low,High;
        if (!TestTrue(TEXT("Rectangular opening"),Low.Fit(Target))) return false;
        P.Hinge = 1;
        if (!TestTrue(TEXT("Opposite jamb"),High.Fit(Target))) return false;
        TestTrue(TEXT("Independent of approach"),Low.Center.Equals(High.Center) && Low.Across.Equals(-High.Across));
        TestTrue(TEXT("Opposite pivots"),FMath::IsNearlyEqual((High.Pivot()-Low.Pivot()).Length(),Low.Length(),.001));
        for (double Sign : {-1.,1.})
        {
            const auto Pose = Low.Pose(90.*Sign,A.Center());
            auto* Leaf = NewObject<UProceduralMeshComponent>();
            const FTransform Frame(FRotator(12.,23.,-30.),FVector(100,200,300));
            const int16 Encoded = int16(Sign*32767.);
            TestTrue(TEXT("Signed host pose"),Low.Follow(Encoded,*Leaf,Frame,A.Center())
                && Low.Position()==Encoded && Leaf->GetComponentTransform().Equals(Pose*Frame));
            TestTrue(TEXT("Closed snapshot"),Low.Follow(0,*Leaf,Frame,A.Center()) && !Low.IsOpen());
            TestTrue(TEXT("Hinge fixed"),Pose.TransformPosition(Low.Pivot()-A.Center()).Equals(Low.Pivot(),.001));
            TestTrue(TEXT("Tip clears opening"),Pose.TransformPosition(High.Pivot()-A.Center()).Equals(
                Low.Pivot()+Low.Normal*Low.Length()*Sign,.001));
        }
        P.FrameMaterial = TEXT("PolishedGraniteBlock");
        FArchitectDoor Near,Far;
        P.Depth = 0;
        if (!TestTrue(TEXT("Near framed"),Near.Fit(Target))) return false;
        P.Depth = 1000;
        if (!TestTrue(TEXT("Far framed"),Far.Fit(Target))) return false;
        TestTrue(TEXT("Frame reduces aperture"),Near.LeafHeight()==Low.LeafHeight()-5.);
        TestTrue(TEXT("Aim traverses reveal"),(Far.Center-Near.Center).Length()>90.);
        ++P.Cells.Last().RadiusMeters;
        TestFalse(TEXT("Incomplete opening"),Far.Fit(Target));
    }
    return true;
}
#endif
