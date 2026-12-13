#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ArchitectSurveyMarker.generated.h"

/** Local presentation of a survey marker in flight or attached to a surface. */
UCLASS(NotBlueprintable)
class CATALYSTARCHITECT_API AArchitectSurveyMarker final : public AActor
{
    GENERATED_BODY()

public:
    static constexpr double CentreAboveSurfaceCm = 24.;

    AArchitectSurveyMarker();
};
