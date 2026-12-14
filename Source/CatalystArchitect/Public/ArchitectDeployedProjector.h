#pragma once

#include "ArchitectSurvey.h"
#include "GameFramework/Actor.h"
#include "ArchitectDeployedProjector.generated.h"

class APlayerState;

UCLASS(NotPlaceable)
class CATALYSTARCHITECT_API AArchitectDeployedProjector final : public AActor
{
    GENERATED_BODY()

public:
    AArchitectDeployedProjector();
    void Initialize(AActor& InPlanet, APlayerState& InBuilder, FArchitectSurveyProjection InProjection);
    const FArchitectSurveyProjection& GetProjection() const { return Projection; }
    const AActor* GetPlanet() const { return Planet; }
    bool CanEdit(const APlayerState* Player) const { return Builder && Builder == Player; }
    bool EditGuide(APlayerState& Player, const FGuid& GuideId, const FIntPoint& Tilt, bool bRemove);
    static TArray<FArchitectSurveyProjection> OnPlanet(const AActor& InPlanet);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;

private:
    UPROPERTY(Replicated)
    TObjectPtr<AActor> Planet;
    UPROPERTY(Replicated)
    TObjectPtr<APlayerState> Builder;
    UPROPERTY(Replicated)
    FArchitectSurveyProjection Projection;
};
