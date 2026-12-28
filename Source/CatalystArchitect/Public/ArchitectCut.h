#pragma once

#include "CoreMinimal.h"

struct FProcMeshSection;

// Centimetres in a common frame. Positive distance is the working side.
// Zero radius is a plane. A round surface has a unit cylinder axis or
// zero axis for a sphere. Negative radius selects the inside for removal.
struct CATALYSTARCHITECT_API FArchitectCut
{
    FVector Origin = FVector::ZeroVector;
    FVector Axis = FVector::UpVector;
    double Radius = 0.;

    FArchitectCut() = default;
    FArchitectCut(const FPlane& Plane) : Origin(Plane.GetNormal()*Plane.W), Axis(Plane.GetNormal()) {}
    FArchitectCut(FVector Point, FVector Normal, double SignedRadius)
        : Origin(Point), Axis(Normal), Radius(SignedRadius) {}

    FVector Radial(FVector Delta) const { return Delta - Axis * Axis.Dot(Delta); }
    double Distance(FVector Point) const
    {
        if (!Radius) return Axis.Dot(Point-Origin);
        return FMath::Sign(Radius) * Radial(Point-Origin).Length() - Radius;
    }
    FVector Closest(FVector Point) const
    {
        if (!Radius) return Point - Axis*Distance(Point);
        FVector N = Radial(Point-Origin).GetSafeNormal();
        if (N.IsZero())
        {
            N = FVector::ForwardVector;
            if (!Axis.IsZero())
            {
                FVector Other;
                Axis.FindBestAxisVectors(N,Other);
            }
        }
        return Origin + Axis*Axis.Dot(Point-Origin) + N*FMath::Abs(Radius);
    }
    FArchitectCut RelativeTo(FVector Center) const
    {
        return {Radius ? Radial(Origin-Center) : -Axis*Distance(Center), Axis, Radius};
    }
    bool IsValid() const
    {
        return !Origin.ContainsNaN() && !Axis.ContainsNaN() && FMath::IsFinite(Radius)
            && (Axis.IsNormalized() || (Radius && Axis.IsZero()))
            && (!Radius || FMath::Abs(Radius)>=1.);
    }
    bool Matches(const FArchitectCut& Other) const
    {
        return Origin.Equals(Other.Origin,.0001) && Axis.Equals(Other.Axis,1.e-9) && Radius==Other.Radius;
    }
    FVector2D BoxRange(FVector Center, FQuat Rotation, FVector Half) const;
    FVector2D MeshRange(const FProcMeshSection& Section) const;
    bool ClipPatch(const FProcMeshSection& Section, const TSet<int32>& Triangles, TArray<TArray<FVector>>& Loops) const;
};
