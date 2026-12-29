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
};

// One pull removes the intersection of the working sides. Multiple pulls
// are replayed separately to preserve the material between them.
struct CATALYSTARCHITECT_API FArchitectCutVolume
{
    TArray<FArchitectCut> Sides;

    FArchitectCutVolume() = default;
    FArchitectCutVolume(const FArchitectCut& Side) : Sides{Side} {}
    bool Matches(const FArchitectCutVolume& Other) const
    {
        if (Sides.Num()!=Other.Sides.Num()) return false;
        for (int32 I=0; I<Sides.Num(); ++I)
            if (!Sides[I].Matches(Other.Sides[I])) return false;
        return true;
    }
    double Distance(FVector Point) const
    {
        double D=DBL_MAX;
        for (const auto& Side : Sides) D=FMath::Min(D,Side.Distance(Point));
        return D;
    }
    FVector2D BoxRange(FVector Center, FQuat Rotation, FVector Half) const
    {
        FVector2D Range(DBL_MAX,DBL_MAX);
        for (const auto& Side : Sides)
        {
            const auto Bounds=Side.BoxRange(Center,Rotation,Half);
            Range.X=FMath::Min(Range.X,Bounds.X);
            Range.Y=FMath::Min(Range.Y,Bounds.Y);
        }
        return Range;
    }
    bool ClipPatch(const FProcMeshSection& Section, const TSet<int32>& Triangles,
        TArray<TArray<FVector>>& Loops) const;
};
