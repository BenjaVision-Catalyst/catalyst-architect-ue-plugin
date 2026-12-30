#include "ArchitectBuildRegion.h"

#include "Components/SceneComponent.h"
#include "Net/UnrealNetwork.h"

FArchitectAddress FArchitectAddress::FromTarget(const FArchitectBlockTarget& Target)
{
    return {Target.Cell, Target.Circle.Get(FArchitectCircleTarget()), Target.CellGrid.Get(FArchitectSurveyCellGrid()),
        Target.PaneUnits() ? Target.VolumeFit->Pane->Depth : INDEX_NONE};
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
    return ToTarget() == Target && FixtureDepth == (Target.PaneUnits() ? Target.VolumeFit->Pane->Depth : INDEX_NONE);
}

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
