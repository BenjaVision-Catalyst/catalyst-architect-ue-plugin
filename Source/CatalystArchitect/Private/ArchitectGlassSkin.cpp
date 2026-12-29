#include "ArchitectGlassSkin.h"

namespace ArchitectGlass
{
using FVertex = FArchitectGlassSkin::FVertex;
using FPolygon = TArray<FVertex,TInlineAllocator<8>>;
using FFragments = TArray<FPolygon,TInlineAllocator<4>>;

// In centimetres. Compare positions relative to the face, never a float
// world-space plane equation at planetary radii.
constexpr double PlaneTolerance = .001;
constexpr double EdgeTolerance = .000001;

template<class F>
void VisitBins(const FBox& Box, F Visit)
{
    const auto Bin = [](const FVector& P)
    {
        return FIntVector(FMath::FloorToInt(P.X/50.), FMath::FloorToInt(P.Y/50.), FMath::FloorToInt(P.Z/50.));
    };
    const auto First = Bin(Box.Min), Last = Bin(Box.Max);
    for (int X=First.X; X<=Last.X; ++X)
        for (int Y=First.Y; Y<=Last.Y; ++Y)
            for (int Z=First.Z; Z<=Last.Z; ++Z) Visit(FIntVector(X,Y,Z));
}

// Subtract a convex mask. Only the portion inside all three edges is
// hidden. Do not introduce splits for disjoint triangles or edge contact.
void Subtract(const FPolygon& Source, const FArchitectGlassSkin::FTriangle& Mask,
    const FVector& Normal, FFragments& Result)
{
    const int32 Before = Result.Num();
    FPolygon Inside = Source;
    for (int32 I=0; I<3; ++I)
    {
        const FVector O = Mask.V[I].P;
        const FVector Axis = (Normal ^ (Mask.V[(I+1)%3].P - O)).GetSafeNormal(1.e-24);
        const auto Distance = [&](const FVertex& V)
        {
            const double D = (V.P-O) | Axis;
            return FMath::Abs(D) <= EdgeTolerance ? 0. : D;
        };
        FPolygon Keep, Next;
        const FVertex* A = &Inside.Last();
        double DA = Distance(*A);
        for (const auto& B : Inside)
        {
            const double DB = Distance(B);
            if (DA*DB < 0.)
            {
                const double T = DA/(DA-DB);
                FVertex Cut{FMath::Lerp(A->P,B.P,T), FMath::Lerp(A->N,B.N,T).GetSafeNormal(),
                    FMath::Lerp(A->UV,B.UV,T)};
                Next.Add(Cut);
                Keep.Add(Cut);
            }
            if (DB >= 0.) Next.Add(B);
            if (DB <= 0.) Keep.Add(B);
            A = &B;
            DA = DB;
        }
        if (Next.Num() < 3)
        {
            Result.SetNum(Before,EAllowShrinking::No);
            Result.Add(Source);
            return;
        }
        if (Keep.Num() >= 3) Result.Add(MoveTemp(Keep));
        Inside = MoveTemp(Next);
    }
}
}

void FArchitectGlassSkin::Add(FName Material, const FTriangle& Triangle, bool bBorder)
{
    const auto& V = Triangle.V;
    const FVector Normal = ((V[1].P-V[0].P) ^ (V[2].P-V[0].P)).GetSafeNormal(1.e-24);
    if (Normal.IsZero()) return;
    const FBox Bounds = (FBox(ForceInit) + V[0].P + V[1].P + V[2].P).ExpandBy(ArchitectGlass::PlaneTolerance);
    const int32 Id = Faces.Add(FFace{Material, Triangle, Normal, Bounds, bBorder});
    ArchitectGlass::VisitBins(Bounds,[&](FIntVector K){ Bins.FindOrAdd(K).Add(Id); });
}

void FArchitectGlassSkin::Emit(TFunctionRef<void(FName, const FTriangle&)> Output) const
{
    using namespace ArchitectGlass;
    TArray<int32> Seen;
    Seen.Init(INDEX_NONE,Faces.Num());
    for (int32 Id=0; Id<Faces.Num(); ++Id)
    {
        const auto& Face = Faces[Id];
        if (Face.bBorder) continue;
        FFragments Remaining;
        Remaining.AddDefaulted_GetRef().Append(Face.Triangle.V,3);
        VisitBins(Face.Bounds,[&](FIntVector K)
        {
            if (Remaining.IsEmpty()) return;
            for (const int32 Index : Bins.FindChecked(K))
            {
                if (Seen[Index] == Id) continue;
                Seen[Index] = Id;
                const auto& Other = Faces[Index];
                if (Other.Material != Face.Material || (Other.Normal | Face.Normal) > -.999999 ||
                    !Face.Bounds.Intersect(Other.Bounds)) continue;
                bool bCoplanar = true;
                for (const auto& V : Other.Triangle.V)
                    if (FMath::Abs((V.P-Face.Triangle.V[0].P) | Face.Normal) > PlaneTolerance)
                        bCoplanar = false;
                if (!bCoplanar) continue;
                FFragments Visible;
                for (const auto& Part : Remaining) Subtract(Part,Other.Triangle,Other.Normal,Visible);
                Remaining = MoveTemp(Visible);
                if (Remaining.IsEmpty()) break;
            }
        });
        for (const auto& P : Remaining)
            for (int32 I=2; I<P.Num(); ++I)
                if (((P[I-1].P-P[0].P) ^ (P[I].P-P[0].P)).SizeSquared() > 1.e-20)
                    Output(Face.Material, FTriangle{{P[0],P[I-1],P[I]}});
    }
}
