#include "ArchitectSurveyMarker.h"

#include "Components/StaticMeshComponent.h"
#include "UObject/ConstructorHelpers.h"

AArchitectSurveyMarker::AArchitectSurveyMarker()
{
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> Ball(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));

    auto* Origin = CreateDefaultSubobject<USceneComponent>(TEXT("Emitter"));
    SetRootComponent(Origin);

    auto* Sphere = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("EmitterSphere"));
    Sphere->SetupAttachment(Origin);
    Sphere->SetStaticMesh(Ball.Object);
    Sphere->SetRelativeScale3D(FVector(.24));
    Sphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    auto* Spike = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Spike"));
    Spike->SetupAttachment(Origin);
    Spike->SetStaticMesh(Cone.Object);
    Spike->SetRelativeLocation(FVector(0., 0., -17.));
    Spike->SetRelativeRotation(FRotator(180., 0., 0.));
    Spike->SetRelativeScale3D(FVector(.13, .13, .28));
    Spike->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}
