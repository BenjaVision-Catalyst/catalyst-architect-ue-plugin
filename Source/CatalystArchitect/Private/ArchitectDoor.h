#pragma once

#include "CoreMinimal.h"

struct FArchitectBlockTarget;
class UProceduralMeshComponent;

// All dimensions and directions are in the owning planet's native frame.
// A swing is transient. The fitted closed pose is the durable state.
struct FArchitectDoor
{
    FVector Center, Across, Up, Normal;
    double Width = 0., Height = 0., Border = 0.;
    double Angle = 0.;
    double Hold = 0.;
    double Direction = 0.;
    bool Fit(const FArchitectBlockTarget& Target);
    double Length() const { return Width-2.*Border-2.; }
    double LeafHeight() const { return Height-Border-2.; }
    FVector Pivot() const { return Center-Across*(Length()*.5)+Up*((1.-Border)*.5); }
    FTransform Pose(double Degrees, const FVector& Origin) const;
    bool Step(UProceduralMeshComponent& Leaf, const FTransform& Frame, const FVector& Origin, double Delta);
};
