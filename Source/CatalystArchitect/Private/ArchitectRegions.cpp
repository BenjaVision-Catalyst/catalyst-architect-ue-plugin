#include "ArchitectRegions.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace
{
using FCell = FArchitectCell;
constexpr double RegionCm = 800.;
constexpr double CollisionCm = 1500.;
constexpr double DetailCm = 8000.;

// Bottom, top, then the four edges in the same order as BuildCell.
// Resolution doubles at some layer boundaries: a parent has four top neighbours.
FCell Neighbour(FCell C, int32 Side, int32 X = 0, int32 Y = 0)
{
    const int32 N = FCell::Resolution(C.RadiusMeters);
    switch (Side)
    {
        case 0:
            if (C.RadiusMeters > 1 && FCell::Resolution(C.RadiusMeters - 1) < N)
            {
                C.U /= 2;
                C.V /= 2;
            }
            --C.RadiusMeters;
            break;
        case 1:
            if (FCell::Resolution(++C.RadiusMeters) > N)
            {
                C.U = 2*C.U + X;
                C.V = 2*C.V + Y;
            }
            break;
        case 2: --C.V; break;
        case 3: ++C.U; break;
        case 4: ++C.V; break;
        case 5: --C.U; break;
    }
    return C;
}

int32 SplitCount(const FCell& Cell)
{
    return FCell::Resolution(Cell.RadiusMeters + 1) / FCell::Resolution(Cell.RadiusMeters);
}

FIntVector RegionKey(FVector Point)
{
    return FIntVector(FMath::FloorToInt(Point.X / RegionCm), FMath::FloorToInt(Point.Y / RegionCm),
        FMath::FloorToInt(Point.Z / RegionCm));
}
}

bool FArchitectRegions::Add(const FCell& Cell, FName Definition, FGuid Id)
{
    if (const auto* Existing = Cells.Find(Cell))
        return Existing->Id == Id && Existing->Material == Definition;
    if (!Id.IsValid() || Addresses.Contains(Id) || !UArchitectBlockWorld::IsBlockDefinition(Definition)
        || Cell.Face < 0 || Cell.Face >= 6 || Cell.RadiusMeters < 1 || Cell.RadiusMeters > 100000000
        || FMath::Min(Cell.U, Cell.V) < 0 || FMath::Max(Cell.U, Cell.V) >= FCell::Resolution(Cell.RadiusMeters))
        return false;
    const FVector Point = Cell.Center();
    const auto Key = RegionKey(Point);
    Cells.Add(Cell, FRecord{Id, Definition, Key});
    Addresses.Add(Id, Cell);
    auto& Region = Regions.FindOrAdd(Key);
    Region.Members.Add(Cell);
    Region.Bounds += Point;
    Region.bResidencyDirty = Region.bDirty = true;
    DirtyNeighbours(Cell);
    return true;
}

void FArchitectRegions::Remove(const FCell& Cell)
{
    FRecord Record;
    if (!Cells.RemoveAndCopyValue(Cell, Record)) return;
    Addresses.Remove(Record.Id);
    auto& Region = Regions.FindChecked(Record.Key);
    Region.Members.RemoveSwap(Cell);
    if (Region.Members.IsEmpty())
    {
        if (auto* Mesh = Region.Mesh.Get()) Mesh->DestroyComponent();
        Regions.Remove(Record.Key);
    }
    else
    {
        Region.Bounds = FBox(ForceInit);
        for (const auto& Member : Region.Members) Region.Bounds += Member.Center();
        Region.bDirty = true;
    }
    DirtyNeighbours(Cell);
}

void FArchitectRegions::DirtyNeighbours(const FCell& Cell)
{
    bChanged = true;
    for (int32 Side = 0; Side < 6; ++Side)
    {
        const int32 Split = Side == 1 ? SplitCount(Cell) : 1;
        for (int32 X = 0; X < Split; ++X)
            for (int32 Y = 0; Y < Split; ++Y)
                if (const auto* Other = Cells.Find(Neighbour(Cell, Side, X, Y)))
                    Regions.FindChecked(Other->Key).bDirty = true;
    }
}

bool UArchitectBlockWorld::TrackCell(AActor& Planet, const FCell& Cell, FName Definition, const FGuid& Id)
{
    if (GetWorld()->GetNetMode() != NM_Standalone) return false;
    auto& State = Planets.FindOrAdd(FObjectKey(&Planet));
    if (!State.Stored) State.Stored = MakeShared<FArchitectRegions>();
    if (const auto* Actor = State.Slots.FindRef({Cell,{}}).Get();
        Actor && Actor->ActorHasTag(TEXT("CatalystArchitectFittedBrick"))) return true;
    return State.Stored->Add(Cell, Definition, Id);
}

FGuid UArchitectBlockWorld::PieceAt(const AActor& Planet, const FCell& Cell) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    const auto* Record = State && State->Stored ? State->Stored->Cells.Find(Cell) : nullptr;
    return Record ? Record->Id : FGuid();
}

bool UArchitectBlockWorld::UpdateResidency(AActor& Planet, const FTransform& Frame, TConstArrayView<FVector> Observers)
{
    auto* State = Planets.Find(FObjectKey(&Planet));
    if (!State || !State->Stored) return true;
    auto& Data = *State->Stored;
    // Wedges and clipped solids keep their exact surface, including at the horizon.
    for (const auto& Entry : State->Exact)
    {
        auto* Actor = Entry.Value.Get();
        if (!Actor) return false;
        auto* Mesh = CastChecked<UProceduralMeshComponent>(Actor->GetRootComponent());
        const bool bActive = Mesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
        const auto& Bounds = State->BoundsByActor.FindChecked(FObjectKey(Actor));
        const double Range = CollisionCm + (bActive ? 400. : 0.);
        bool bNear = false;
        for (const auto& Point : Observers)
            if (Bounds.ComputeSquaredDistanceToPoint(Point) <= Range*Range) { bNear = true; break; }
        if (bActive != bNear)
            Mesh->SetCollisionEnabled(bNear ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
    }
    using EDetail = FArchitectRegions::EDetail;
    const auto Relative = Frame.GetRelativeTransform(Planet.GetActorTransform());
    if (!Relative.Equals(Data.RelativeFrame))
    {
        Data.RelativeFrame = Relative;
        Data.bChanged = true;
        for (auto& Pair : Data.Regions) Pair.Value.bDirty = true;
    }
    for (auto& Pair : Data.Regions)
    {
        auto& Region = Pair.Value;
        double DistanceSq = TNumericLimits<double>::Max();
        for (const FVector& Observer : Observers)
            DistanceSq = FMath::Min(DistanceSq, Region.Bounds.ComputeSquaredDistanceToPoint(Observer));

        // Different enter/leave radii prevent churning physics and components at a boundary.
        const double Near = CollisionCm + (Region.Detail == EDetail::Individual ? 400. : 0.);
        const double Mid = DetailCm + (Region.Detail == EDetail::Distant ? 0. : 1000.);
        const auto Desired = DistanceSq <= Near*Near ? EDetail::Individual
            : DistanceSq <= Mid*Mid ? EDetail::Surface : EDetail::Distant;
        if (Region.Detail == Desired && !Region.bResidencyDirty) continue;
        if (Region.Detail == EDetail::Individual || Desired == EDetail::Individual || Region.bResidencyDirty)
        {
            for (const auto& Cell : Region.Members)
            {
                const auto& R = Data.Cells.FindChecked(Cell);
                if (Desired == EDetail::Individual)
                {
                    if (!ActivateCell(Planet, Frame, Cell, R.Material, R.Id)) return false;
                }
                else if (auto* Block = State->Slots.FindRef({Cell, {}}).Get())
                {
                    ReleaseActor(Planet, {Cell, {}}, *Block);
                }
            }
        }
        Region.Detail = Desired;
        Region.bResidencyDirty = false;
        Region.bDirty = Data.bChanged = true;
    }
    if (!Data.bChart && Data.bChanged) Data.PresentNative(Planet);
    return true;
}

void FArchitectRegions::Build(FRegion& Region)
{
    Region.Sections.Reset();
    Region.Positions.Reset();
    Region.Exposed = Region.Quads = 0;
    TMap<FVector, int32> Vertices;
    TMap<FName, int32> Materials;
    TMap<FCell, uint8> Consumed;
    for (const auto& C : Region.Members)
    {
        const auto& Record = Cells.FindChecked(C);
        const int32 Split = SplitCount(C);
        const FVector Centre = C.Center();
        const double Lower = C.RadiusMeters * 100.;
        const auto Quad = [&](FVector A, FVector B, FVector D, FVector E)
        {
            // Four corners in perimeter order. Keep a separate UV seam for each
            // face, but project each shared native position only once per chart.
            int32* Slot = Materials.Find(Record.Material);
            if (!Slot)
            {
                const int32 Index = Region.Sections.AddDefaulted();
                Region.Sections[Index].Material = Record.Material;
                Slot = &Materials.Add(Record.Material, Index);
            }
            auto& S = Region.Sections[*Slot];
            const int32 Base = S.Corners.Num();
            for (const FVector& Point : {A,B,D,E})
            {
                int32* Index = Vertices.Find(Point);
                if (!Index) Index = &Vertices.Add(Point, Region.Positions.Add(Point));
                S.Corners.Add(*Index);
            }
            const double Width = (B-A).Length() / 100.;
            const double Height = (E-A).Length() / 100.;
            S.UV.Append({{0.,0.},{Width,0.},{Width,Height},{0.,Height}});
            const bool Reverse = FVector::DotProduct(FVector::CrossProduct(D-A,B-A), A-Centre) < 0.;
            for (int32 K : {0,1,2,0,2,3}) S.Indices.Add(Base + (Reverse && (K & 1) ? 4-K : K));
            ++Region.Quads;
        };
        for (int32 Side = 0; Side < 6; ++Side)
        {
            if (Side == 1 && Split > 1)
            {
                for (int32 X = 0; X < Split; ++X)
                    for (int32 Y = 0; Y < Split; ++Y)
                    {
                        const auto Above = Neighbour(C, 1, X, Y);
                        if (Cells.Contains(Above)) continue;
                        const double U = Above.U, V = Above.V, R = Lower+100.;
                        Quad(Above.Point(U,V,R), Above.Point(U+1,V,R), Above.Point(U+1,V+1,R), Above.Point(U,V+1,R));
                        ++Region.Exposed;
                    }
                continue;
            }
            if (Cells.Contains(Neighbour(C, Side))) continue;
            ++Region.Exposed;
            const uint8 Flag = 1 << Side;
            if (Consumed.FindRef(C) & Flag) continue;

            // At distance merge short runs within one region only. Never bridge
            // an opening, a material boundary or a change in grid resolution.
            int32 Run = 1;
            if (Region.Detail == EDetail::Distant && Split == 1)
            {
                auto Next = C;
                for (; Run < 4; ++Run)
                {
                    if (Side < 2) ++Next.U;
                    else ++Next.RadiusMeters;
                    const auto* Other = Cells.Find(Next);
                    if (!Other || Other->Key != Record.Key || Other->Material != Record.Material
                        || SplitCount(Next) != 1 || Cells.Contains(Neighbour(Next, Side))
                        || (Consumed.FindRef(Next) & Flag)) break;
                    Consumed.FindOrAdd(Next) |= Flag;
                }
            }
            Consumed.FindOrAdd(C) |= Flag;
            const double U = C.U, V = C.V;
            if (Side < 2)
            {
                const double R = Lower + 100.*Side;
                Quad(C.Point(U,V,R), C.Point(U+Run,V,R), C.Point(U+Run,V+1,R), C.Point(U,V+1,R));
            }
            else
            {
                const FVector2D Corners[] = {{U,V},{U+1,V},{U+1,V+1},{U,V+1}};
                const auto A = Corners[Side-2], B = Corners[(Side-1)%4];
                const double R = Lower + 100.*Run;
                for (int32 I = 0; I < Split; ++I)
                {
                    const FVector2D P = FMath::Lerp(A,B,double(I)/Split);
                    const FVector2D Q = FMath::Lerp(A,B,double(I+1)/Split);
                    Quad(C.Point(P.X,P.Y,Lower), C.Point(Q.X,Q.Y,Lower),
                        C.Point(Q.X,Q.Y,R), C.Point(P.X,P.Y,R));
                }
            }
        }
    }
}

void FArchitectRegions::Present(const AActor& Planet, bool bChartChanged,
    TFunctionRef<bool(const FVector&, FVector&)> Project)
{
    const bool bAll = bChartChanged || !bChart;
    bChart = true;
    if (!bAll && !bChanged) return;
    const auto Frame = RelativeFrame * Planet.GetActorTransform();
    for (auto& Pair : Regions)
    {
        auto& R = Pair.Value;
        if (R.bResidencyDirty || (!bAll && !R.bDirty)) continue;
        const bool bRebuild = R.bDirty || !R.Mesh.IsValid();
        R.bDirty = false;
        if (R.Detail == EDetail::Individual)
        {
            if (auto* Old = R.Mesh.Get()) Old->DestroyComponent();
            R.Mesh.Reset();
            R.Sections.Reset();
            R.Positions.Reset();
            R.Projected.Reset();
            R.Exposed = R.Quads = 0;
            continue;
        }
        if (bRebuild) Build(R);
        auto* Mesh = R.Mesh.Get();
        if (R.Positions.IsEmpty())
        {
            if (Mesh) Mesh->DestroyComponent();
            R.Mesh.Reset();
            continue;
        }

        // Fall back as a unit at the edge of the chart, never mix spaces in a triangle.
        R.Projected.SetNumUninitialized(R.Positions.Num());
        for (int32 I = 0; I < R.Positions.Num(); ++I)
        {
            if (Project(Frame.TransformPosition(R.Positions[I]), R.Projected[I])) continue;
            for (int32 J = 0; J < R.Positions.Num(); ++J)
                R.Projected[J] = Frame.TransformPosition(R.Positions[J]);
            break;
        }
        const FVector Pivot = R.Projected[0];
        for (auto& P : R.Projected) P -= Pivot;
        if (!Mesh)
        {
            Mesh = NewObject<UProceduralMeshComponent>(const_cast<AActor*>(&Planet), NAME_None, RF_Transient);
            R.Mesh = Mesh;
            Mesh->ComponentTags.Add(TEXT("ArchitectRegion"));
            Mesh->SetAbsolute(true, true, true);
            Mesh->SetCollisionProfileName(TEXT("NoCollision"));
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetCanEverAffectNavigation(false);
            Mesh->bAllowCullDistanceVolume = false;
            Mesh->bNeverDistanceCull = true;
        }
        else if (bRebuild) Mesh->ClearAllMeshSections();
        Mesh->SetWorldLocation(Pivot);
        for (int32 I = 0; I < R.Sections.Num(); ++I)
        {
            auto& S = R.Sections[I];
            const int32 Count = S.Corners.Num();
            S.Points.SetNumUninitialized(Count);
            S.Normals.SetNumUninitialized(Count);
            S.Tangents.SetNumUninitialized(Count);
            for (int32 J = 0; J < Count; ++J) S.Points[J] = R.Projected[S.Corners[J]];
            for (int32 J = 0, K = 0; J < Count; J += 4, K += 6)
            {
                const FVector& A = S.Points[J];
                const FVector N = FVector::CrossProduct(S.Points[S.Indices[K+2]] - A,
                    S.Points[S.Indices[K+1]] - A).GetSafeNormal();
                const FVector T = FVector::VectorPlaneProject(S.Points[J+1] - A,N).GetSafeNormal();
                const FProcMeshTangent Basis(T, FVector::DotProduct(FVector::CrossProduct(N,T), S.Points[J+3]-A) < 0.);
                for (int32 L = J; L < J + 4; ++L)
                {
                    S.Normals[L] = N;
                    S.Tangents[L] = Basis;
                }
            }
            if (bRebuild)
            {
                Mesh->CreateMeshSection(I, S.Points, S.Indices, S.Normals, S.UV, {}, S.Tangents, false);
                Mesh->SetMaterial(I, UArchitectBlockWorld::SurfaceMaterial(S.Material));
            }
            else Mesh->UpdateMeshSection(I, S.Points, S.Normals, {}, {}, S.Tangents);
        }
        if (!Mesh->IsRegistered()) Mesh->RegisterComponent();
    }
    bChanged = false;
}

void FArchitectRegions::PresentNative(const AActor& Planet)
{
    Present(Planet, true, [](const FVector& P, FVector& Out) { Out = P; return true; });
    bChart = false;
}

FString FArchitectRegions::Stats() const
{
    int32 NearCount = 0, MidCount = 0, FarCount = 0, Meshes = 0, Sections = 0, Exposed = 0, Quads = 0;
    for (const auto& Pair : Regions)
    {
        const auto& R = Pair.Value;
        if (R.Detail == EDetail::Individual) NearCount += R.Members.Num();
        else if (R.Detail == EDetail::Surface) MidCount += R.Members.Num();
        else FarCount += R.Members.Num();
        Meshes += R.Mesh.IsValid();
        Sections += R.Sections.Num();
        Exposed += R.Exposed;
        Quads += R.Quads;
    }
    return FString::Printf(TEXT("cells=%d regions=%d near=%d mid=%d far=%d meshes=%d sections=%d exposed=%d quads=%d"),
        Cells.Num(), Regions.Num(), NearCount, MidCount, FarCount, Meshes, Sections, Exposed, Quads);
}

FString UArchitectBlockWorld::RegionalStats(const AActor& Planet) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    return State && State->Stored ? State->Stored->Stats() : FString(TEXT("cells=0"));
}

TArray<FString> UArchitectBlockWorld::InspectRegions(AActor* Planet)
{
    TArray<FString> Rows;
    if (!IsValid(Planet) || !Planet->GetWorld()) return Rows;
    const auto* Blocks = Planet->GetWorld()->GetSubsystem<UArchitectBlockWorld>();
    const auto* State = Blocks ? Blocks->Planets.Find(FObjectKey(Planet)) : nullptr;
    if (!State || !State->Stored) return Rows;
    Rows.Reserve(State->Stored->Cells.Num()+1);
    Rows.Add(Blocks->RegionalStats(*Planet));
    for (const auto& Pair : State->Stored->Cells)
    {
        const auto& C = Pair.Key;
        Rows.Add(FString::Printf(TEXT("%d,%d,%d,%d,%s,%s"), C.Face, C.RadiusMeters, C.U, C.V,
            *Pair.Value.Material.ToString(), *Pair.Value.Id.ToString()));
    }
    return Rows;
}
