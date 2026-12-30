#include "ArchitectBuildRegion.h"

#include "Components/SceneComponent.h"
#include "Net/UnrealNetwork.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

FArchitectAddress FArchitectAddress::FromTarget(const FArchitectBlockTarget& Target)
{
    FArchitectAddress Address;
    Address.Cell = Target.Cell;
    Address.Circle = Target.Circle.Get(FArchitectCircleTarget());
    Address.SurveyGrid = Target.CellGrid.Get(FArchitectSurveyCellGrid());
    if (Target.PaneUnits())
    {
        const auto& Pane = *Target.VolumeFit->Pane;
        Address.FixtureDepth = Pane.Depth;
        Address.FixtureAxis = Pane.Axis;
        Address.FixtureJamb = Pane.Hinge;
        Address.FixtureCells = Pane.Cells;
    }
    return Address;
}

FArchitectBlockTarget FArchitectAddress::ToTarget() const
{
    FArchitectBlockTarget Target{Cell, {}, {}};
    if (Circle.Grid.Id.IsValid())
    {
        Target.Circle = Circle;
    }
    else if (SurveyGrid.Id.IsValid())
    {
        Target.CellGrid = SurveyGrid;
    }
    return Target;
}

bool FArchitectAddress::Matches(const FArchitectBlockTarget& Target) const
{
    if (!(ToTarget() == Target)) return false;
    if (!Target.PaneUnits()) return FixtureCells.IsEmpty() && FixtureDepth==INDEX_NONE
        && FixtureAxis==INDEX_NONE && FixtureJamb==INDEX_NONE;
    const auto& Pane = *Target.VolumeFit->Pane;
    return FixtureDepth==Pane.Depth && FixtureAxis==Pane.Axis && FixtureJamb==Pane.Hinge
        && FixtureCells.Num()<=FArchitectFixtureSection::MaxCells && FixtureCells==Pane.Cells;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectFixtureRequestTest,"Catalyst.Architect.Blocks.FixtureRequest",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FArchitectFixtureRequestTest::RunTest(const FString&)
{
    FArchitectBlockTarget Target{};
    Target.Cell = FArchitectCell::At(FVector(-15000.,24000.,130000.));
    auto Fit = MakeShared<FArchitectVolumeFit>();
    Target.VolumeFit = Fit;
    auto& Pane = Fit->Pane.Emplace();
    Pane.Hinge = 0;
    Pane.Cells = {Target.Cell,Target.Cell};
    ++Pane.Cells[1].RadiusMeters;
    const auto Offer = FArchitectAddress::FromTarget(Target);
    TestTrue(TEXT("Unchanged fit"),Offer.Matches(Target));
    Pane.Hinge = 1;
    TestFalse(TEXT("Other jamb"),Offer.Matches(Target));
    Pane.Hinge = 0;
    ++Pane.Cells[1].U;
    TestFalse(TEXT("Other opening with the same anchor and cost"),Offer.Matches(Target));
    Pane.Cells.Pop();
    TestFalse(TEXT("Changed cost"),Offer.Matches(Target));
    return true;
}
#endif

void FArchitectPieces::PostReplicatedReceive(const FPostReplicatedReceiveParameters&)
{
    Region->Reconcile();
}

AArchitectBuildRegion::AArchitectBuildRegion()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("RegionOrigin")));
    bReplicates = true;
    SetReplicateMovement(false);
    Pieces.Region = this;
}

void AArchitectBuildRegion::SetFrame(AActor& Planet, const FTransform& PlanetFrame)
{
    Frame.Planet = &Planet;
    Frame.BodyRelativeToActor = PlanetFrame.GetRelativeTransform(Planet.GetActorTransform());
    AttachToActor(&Planet, FAttachmentTransformRules::KeepWorldTransform);
}

void AArchitectBuildRegion::AddPiece(FArchitectPiece Piece)
{
    Pieces.MarkItemDirty(Pieces.Items.Add_GetRef(MoveTemp(Piece)));
    ForceNetUpdate();
}

void AArchitectBuildRegion::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AArchitectBuildRegion, Frame);
    DOREPLIFETIME(AArchitectBuildRegion, Pieces);
}

void AArchitectBuildRegion::OnRep_Frame()
{
    Reconcile();
}

void AArchitectBuildRegion::Reconcile()
{
    auto* Blocks = GetWorld()->GetSubsystem<UArchitectBlockWorld>();
    if (HasAuthority() || !Blocks || !IsValid(Frame.Planet))
    {
        return;
    }
    const FTransform PlanetFrame = Frame.BodyRelativeToActor * Frame.Planet->GetActorTransform();
    for (const auto& Piece : Pieces.Items)
    {
        if (!LocalPieces.Contains(Piece.Id))
        {
            if (auto* Actor = Blocks->ReceivePiece(*Frame.Planet, PlanetFrame, Piece))
            {
                LocalPieces.Add(Piece.Id, {Piece.Address.ToTarget(), Actor});
            }
        }
    }
}

void AArchitectBuildRegion::EndPlay(const EEndPlayReason::Type Reason)
{
    auto* Blocks = GetWorld()->GetSubsystem<UArchitectBlockWorld>();
    if (Blocks && IsValid(Frame.Planet) && Reason == EEndPlayReason::Destroyed)
    {
        for (auto& Entry : LocalPieces)
        {
            if (auto* Block = Entry.Value.Actor.Get())
            {
                Blocks->RetirePiece(*Frame.Planet, Entry.Value.Target, *Block);
            }
        }
    }
    Super::EndPlay(Reason);
}
