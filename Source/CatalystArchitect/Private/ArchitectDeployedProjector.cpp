#include "ArchitectDeployedProjector.h"

#include "Components/SceneComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"

AArchitectDeployedProjector::AArchitectDeployedProjector()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Mount")));
    bReplicates = true;
}

void AArchitectDeployedProjector::Initialize(AActor& InPlanet, APlayerState& InBuilder,
    FArchitectSurveyProjection InProjection)
{
    check(HasAuthority());
    Planet = &InPlanet;
    Builder = &InBuilder;
    Projection = MoveTemp(InProjection);
    AttachToActor(&InPlanet, FAttachmentTransformRules::KeepWorldTransform);
}

bool AArchitectDeployedProjector::EditGuide(APlayerState& Player, const FGuid& GuideId,
    const FIntPoint& Tilt, bool bRemove)
{
    if (!HasAuthority() || !CanEdit(&Player))
    {
        return false;
    }
    const int32 Index = Projection.Guides.IndexOfByPredicate([&](const auto& Guide) { return Guide.Id == GuideId; });
    if (Index == INDEX_NONE)
    {
        return false;
    }
    if (bRemove)
    {
        Projection.Guides.RemoveAt(Index);
        if (Projection.Guides.IsEmpty())
        {
            Destroy();
            return true;
        }
    }
    else
    {
        Projection.Guides[Index].Guide.SetTilt(Tilt);
    }
    ForceNetUpdate();
    return true;
}

TArray<FArchitectSurveyProjection> AArchitectDeployedProjector::OnPlanet(const AActor& InPlanet)
{
    TArray<FArchitectSurveyProjection> Found;
    for (TActorIterator<AArchitectDeployedProjector> It(InPlanet.GetWorld()); It; ++It)
    {
        if (It->GetPlanet() == &InPlanet && It->Projection.Id.IsValid())
        {
            Found.Add(It->GetProjection());
        }
    }
    Found.Sort([](const auto& A, const auto& B) { return A.Id < B.Id; });
    return Found;
}

void AArchitectDeployedProjector::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AArchitectDeployedProjector, Planet);
    DOREPLIFETIME(AArchitectDeployedProjector, Builder);
    DOREPLIFETIME(AArchitectDeployedProjector, Projection);
}
