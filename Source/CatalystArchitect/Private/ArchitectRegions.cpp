#include "ArchitectRegions.h"
#include "ArchitectDoor.h"
#include "ArchitectPageStream.h"
#include "ArchitectGlassSkin.h"

#include "Async/ParallelFor.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"

namespace
{
using FCell = FArchitectCell;
constexpr double RegionCm = 800.;
constexpr double CollisionCm = 1500.;
constexpr double DetailCm = 8000.;
TAutoConsoleVariable<int32> TraceRegions(TEXT("Architect.TraceRegions"), 0,
    TEXT("Log game-thread region residency and mesh timings per pass."));
TAutoConsoleVariable<int32> CollisionPoolLimit(TEXT("Architect.CollisionPoolLimit"), 512,
    TEXT("Maximum idle ordinary cell colliders per planet in standalone play. Zero disables reuse."));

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

// Keep the 8 m residency grid independent of the coarser render grid.
FIntVector BatchKey(const FIntVector& Key)
{
    return FIntVector(FMath::FloorToInt(Key.X / 4.), FMath::FloorToInt(Key.Y / 4.), FMath::FloorToInt(Key.Z / 4.));
}

// Decimate the accepted skin only. A fitted face, a brick wall or an open
// patch boundary pins its vertices, including across material and batch seams.
// Every survivor is an original sample. The collision mesh is never mutated.
void SphereIndices(const FProcMeshSection& Source, const FVector& Origin, FArchitectRegions::EDetail Detail,
    TArray<int32>& Result)
{
    using namespace UE::Geometry;
    FDynamicMesh3 Skin;
    TMap<FVector, int32> Points;
    TArray<int32> Samples;
    TSet<FVector> Cuts;
    TArray<int32> Flat;
    const auto& V = Source.ProcVertexBuffer;
    const auto& Indices = Source.ProcIndexBuffer;
    const auto Weld = [&](int32 Sample)
    {
        const FVector P = V[Sample].Position;
        if (const auto* Found = Points.Find(P)) return *Found;
        const int32 Id = Skin.AppendVertex(P);
        Points.Add(P, Id);
        Samples.Add(Sample);
        return Id;
    };
    for (int32 I = 0; I < Indices.Num(); I += 3)
    {
        const int32 A = Indices[I], B = Indices[I+1], C = Indices[I+2];
        if (V[A].Normal == V[B].Normal && V[A].Normal == V[C].Normal)
        {
            for (int32 K : {A,B,C})
            {
                Flat.Add(K);
                Cuts.Add(V[K].Position);
            }
        }
        else
        {
            const int32 I0 = Weld(A), I1 = Weld(B), I2 = Weld(C);
            if (Skin.AppendTriangle(I0, I1, I2) < 0)
            {
                // A non-manifold patch can still be presented exactly.
                for (uint32 K : Indices) Result.Add(K);
                return;
            }
        }
    }
    const double ErrorCm = Detail == FArchitectRegions::EDetail::Distant ? 5. : 1.2;
    const auto CanReplace = [&](int32 Remove, int32 Keep)
    {
        const FVector P = Skin.GetVertex(Keep);
        // Cut vertices may already lie just inside the analytical metre shell.
        const double MinRadius = FMath::RoundToDouble((P - Origin).Length() / 100.) * 100. - ErrorCm;
        for (int32 T : Skin.VtxTrianglesItr(Remove))
        {
            const auto Tri = Skin.GetTriangle(T);
            if (Tri.A == Keep || Tri.B == Keep || Tri.C == Keep) continue;
            const FVector A = Tri.A == Remove ? P : Skin.GetVertex(Tri.A);
            const FVector B = Tri.B == Remove ? P : Skin.GetVertex(Tri.B);
            const FVector C = Tri.C == Remove ? P : Skin.GetVertex(Tri.C);
            // Match the left-handed winding used by FDynamicMesh3::GetTriNormal.
            const auto N = ((C - A) ^ (B - A)).GetSafeNormal();
            if ((Skin.GetTriNormal(T) | N) < .9) return false;
            const auto Near = FMath::ClosestPointOnTriangleToPoint(Origin, A, B, C);
            if (FVector::DistSquared(Near, Origin) < MinRadius * MinRadius) return false;
        }
        return true;
    };
    for (int32 Remove = 0; Remove < Skin.MaxVertexID(); ++Remove)
    {
        if (!Skin.IsVertex(Remove) || Skin.IsBoundaryVertex(Remove)) continue;
        const auto P = Skin.GetVertex(Remove);
        if (Cuts.Contains(P)) continue;
        int32 Keep = INDEX_NONE;
        double Best = TNumericLimits<double>::Max();
        for (const int32 Other : Skin.VtxVerticesItr(Remove))
        {
            const double D = FVector::DistSquared(P, Skin.GetVertex(Other));
            if (D < Best && CanReplace(Remove, Other))
            {
                Keep = Other;
                Best = D;
            }
        }
        if (Keep != INDEX_NONE)
        {
            FDynamicMesh3::FEdgeCollapseInfo Info;
            Skin.CollapseEdge(Keep, Remove, Info);
        }
    }
    Result = MoveTemp(Flat);
    for (int32 T : Skin.TriangleIndicesItr())
    {
        const auto Tri = Skin.GetTriangle(T);
        for (int32 Id : {Tri.A, Tri.B, Tri.C}) Result.Add(Samples[Id]);
    }
}

void RefitBounds(FArchitectRegions::FRegion& Region)
{
    Region.Bounds = FBox(ForceInit);
    for (const auto& Member : Region.Members) Region.Bounds += Member.Center();
    for (const auto& Shape : Region.Shapes) Region.Bounds += Shape.Bounds;
    if (Region.Runs)
        for (const auto& Run : *Region.Runs)
        {
            Region.Bounds += Run.First.Center();
            auto Last = Run.First;
            Last.U += Run.Count-1;
            Region.Bounds += Last.Center();
        }
    Region.bDirty = true;
}
}

namespace
{
// A regular cell spans one radial metre. The cube grid resolution is
// greater than 1.5 times the radius in metres, including at layer changes.
constexpr double CellReachCm = 200.;

template<class F>
void VisitGlassRegions(const FBox& Bounds, F Visit)
{
    // Fitted cells live at their native centre. Include the adjacent 8 m
    // buckets and the separate 32 m run owners, including negative keys.
    const auto Lo = RegionKey(Bounds.Min) - FIntVector(1);
    const auto Hi = RegionKey(Bounds.Max) + FIntVector(1);
    TSet<FIntVector> Owners;
    for (int X=Lo.X; X<=Hi.X; ++X)
        for (int Y=Lo.Y; Y<=Hi.Y; ++Y)
            for (int Z=Lo.Z; Z<=Hi.Z; ++Z)
            {
                const FIntVector K(X,Y,Z);
                Visit(K,false);
                Owners.Add(BatchKey(K)*4);
            }
    for (const auto& K : Owners) Visit(K,true);
}
}

void FArchitectRegions::DirtyGlassNeighbours(const FBox& Bounds)
{
    VisitGlassRegions(Bounds,[&](FIntVector Key, bool bRuns)
    {
        if (auto* R = Regions.Find(Key); R && (!bRuns || R->Runs) &&
            R->Bounds.ExpandBy(CellReachCm).Intersect(Bounds)) R->bDirty = true;
    });
}

bool FArchitectRegions::CaptureGlassBorder(const TArray<FIntVector>& Children, FGlassBorder& Out) const
{
    FBox Local(ForceInit);
    for (const auto& Key : Children)
    {
        const auto& R = Regions.FindChecked(Key);
        for (const auto& Shape : R.Shapes)
            if (UArchitectBlockWorld::IsTranslucentSurface(Shape.Material)) Local += Shape.Bounds;
        if (R.Members.ContainsByPredicate([&](const FCell& Cell)
                { return UArchitectBlockWorld::IsTranslucentSurface(Cells.FindChecked(Cell).Material); }) ||
            (R.Runs && R.Runs->ContainsByPredicate([](const auto& Run)
                { return UArchitectBlockWorld::IsTranslucentSurface(Run.Material); })))
            Local += R.Bounds.ExpandBy(CellReachCm);
    }
    if (!Local.IsValid) return true;
    const FBox Search = Local.ExpandBy(.001);
    const FBox CellSearch = Search.ExpandBy(CellReachCm);
    const auto AddCell = [&](const FCell& Cell, FName Material)
    {
        if (UArchitectBlockWorld::IsTranslucentSurface(Material) && CellSearch.IsInsideOrOn(Cell.Center()))
            Out.Cells.Emplace(Cell,Material);
    };
    bool bReady = true;
    VisitGlassRegions(Search,[&](FIntVector Key, bool bRuns)
    {
        const auto* R = Regions.Find(Key);
        if (!R || Children.Contains(Key) || !CellSearch.Intersect(R->Bounds)) return;
        if (bRuns)
        {
            if (R->Runs)
                for (const auto& Run : *R->Runs)
                    if (UArchitectBlockWorld::IsTranslucentSurface(Run.Material))
                    {
                        auto Cell = Run.First;
                        for (int32 I=0; I<Run.Count; ++I, ++Cell.U) AddCell(Cell,Run.Material);
                    }
            return;
        }
        for (const auto& Cell : R->Members) AddCell(Cell,Cells.FindChecked(Cell).Material);
        for (const auto& Shape : R->Shapes)
        {
            if (!UArchitectBlockWorld::IsTranslucentSurface(Shape.Material) || !Search.Intersect(Shape.Bounds)) continue;
            auto* Native = Shape.Native.Get();
            const auto* Mesh = Shape.Snapshot ? Shape.Snapshot.Get() : Native ? Native->GetProcMeshSection(Shape.SectionIndex) : nullptr;
            if (!Mesh) { bReady = false; continue; }
            auto& S = Out.Shapes.AddDefaulted_GetRef();
            S.Center = Shape.Center;
            S.Material = Shape.Material;
            S.Snapshot = MakeShared<FProcMeshSection>(*Mesh);
        }
    });
    return bReady;
}

void FArchitectRegions::AddShape(const FArchitectBlockTarget& Target, FName Material, AActor& Actor, const FBox& Bounds)
{
    const FVector Center = Target.Center();
    auto& Region = Regions.FindOrAdd(RegionKey(Center));
    FShape Shape{CastChecked<UProceduralMeshComponent>(Actor.GetRootComponent()), Material, Bounds, Center, {}, {}, {}, {}};
    if (Target.PaneUnits() && !Target.VolumeFit->Pane->FrameMaterial.IsNone())
    {
        auto& Frame = Region.Shapes.Add_GetRef(Shape);
        Frame.Material = Target.VolumeFit->Pane->FrameMaterial;
        Frame.SectionIndex = 1;
    }
    if (!Target.PaneUnits() && Target.CellGrid && Target.CellGrid->bSphere) Shape.SphereOrigin = Target.CellGrid->Point(FVector::ZeroVector);
    Region.Shapes.Add(MoveTemp(Shape));
    if (UArchitectBlockWorld::IsTranslucentSurface(Material)) DirtyGlassNeighbours(Bounds);
    Region.Bounds += Bounds;
    Region.bDirty = Region.bResidencyDirty = bChanged = true;
}

void FArchitectRegions::DirtyShape(const FArchitectBlockTarget& Target)
{
    auto& Region = Regions.FindChecked(RegionKey(Target.Center()));
    Region.bDirty = Region.bResidencyDirty = bChanged = true;
}

void FArchitectRegions::RemoveShape(const FArchitectBlockTarget& Target, AActor& Actor)
{
    const auto Key = RegionKey(Target.Center());
    auto& Region = Regions.FindChecked(Key);
    for (const auto& S : Region.Shapes)
        if (S.Native.Get()==Actor.GetRootComponent() && UArchitectBlockWorld::IsTranslucentSurface(S.Material))
            DirtyGlassNeighbours(S.Bounds);
    Region.Shapes.RemoveAll([&](const FShape& Shape) { return Shape.Native.Get() == Actor.GetRootComponent(); });
    if (Region.Shapes.IsEmpty() && Region.Members.IsEmpty() && !Region.Runs) Regions.Remove(Key);
    else RefitBounds(Region);
    if (auto* Batch = Batches.Find(BatchKey(Key)); !Stream && Batch) Batch->bDirty = true;
    bChanged = true;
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
    Region.Centers.Add(Point);
    Region.Bounds += Point;
    if (UArchitectBlockWorld::IsTranslucentSurface(Definition))
        DirtyGlassNeighbours(FBox(Point,Point).ExpandBy(CellReachCm));
    Region.bResidencyDirty = Region.bDirty = true;
    DirtyNeighbours(Cell);
    return true;
}

void FArchitectRegions::Remove(const FCell& Cell)
{
    FRecord Record;
    if (!Cells.RemoveAndCopyValue(Cell, Record)) return;
    Addresses.Remove(Record.Id);
    if (UArchitectBlockWorld::IsTranslucentSurface(Record.Material))
        DirtyGlassNeighbours(FBox(Cell.Center(),Cell.Center()).ExpandBy(CellReachCm));
    auto& Region = Regions.FindChecked(Record.Key);
    const int32 Member = Region.Members.Find(Cell);
    Region.Members.RemoveAtSwap(Member);
    Region.Centers.RemoveAtSwap(Member);
    if (Region.Members.IsEmpty() && Region.Shapes.IsEmpty() && !Region.Runs)
    {
        if (auto* Batch = Batches.Find(BatchKey(Record.Key)); !Stream && Batch) Batch->bDirty = true;
        Regions.Remove(Record.Key);
    }
    else RefitBounds(Region);
    DirtyNeighbours(Cell);
}

namespace
{
void VisitNeighbours(const FCell& Cell, TFunctionRef<void(const FCell&)> Visit)
{
    for (int32 Side = 0; Side < 6; ++Side)
    {
        const int32 Split = Side == 1 ? SplitCount(Cell) : 1;
        for (int32 X = 0; X < Split; ++X)
            for (int32 Y = 0; Y < Split; ++Y)
                Visit(Neighbour(Cell, Side, X, Y));
    }
}
}

void FArchitectRegions::DirtyNeighbours(const FCell& Cell)
{
    bChanged = true;
    VisitNeighbours(Cell, [&](const FCell& Adjacent)
    {
        if (const auto* Other = Cells.Find(Adjacent)) Regions.FindChecked(Other->Key).bDirty = true;
    });
}

void UArchitectBlockWorld::SynchronizeEditedFaces(AActor& Planet, const FArchitectBlockTarget& Target)
{
    auto* State = Planets.Find(FObjectKey(&Planet));
    if (!State || !State->Stored || !State->Stored->Stream || Target.GridId().IsValid()) return;
    auto& Data = *State->Stored;
    const auto Page = BatchKey(RegionKey(Target.Cell.Center()));
    VisitNeighbours(Target.Cell, [&](const FCell& Adjacent)
    {
        const auto* Other = Data.Cells.Find(Adjacent);
        if (!Other || BatchKey(Other->Key) == Page) return;
        Data.Stream->Edited.Add(Page);
        Data.Stream->Edited.Add(BatchKey(Other->Key));
    });
}

bool UArchitectBlockWorld::TrackCell(AActor& Planet, const FCell& Cell, FName Definition, const FGuid& Id)
{
    auto& State = Planets.FindOrAdd(FObjectKey(&Planet));
    if (!State.bRegionalCheckout && GetWorld()->GetNetMode() != NM_Standalone) return false;
    if (!State.Stored) State.Stored = MakeShared<FArchitectRegions>();
    if (const auto* Actor = State.Slots.FindRef({Cell,{}}).Get();
        Actor && Actor->ActorHasTag(TEXT("CatalystArchitectFittedBrick"))) return true;
    return State.Stored->Add(Cell, Definition, Id);
}

FGuid UArchitectBlockWorld::PieceAt(const AActor& Planet, const FCell& Cell) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    const auto* Record = State && State->Stored ? State->Stored->Cells.Find(Cell) : nullptr;
    if (Record) return Record->Id;
    if (State && !State->PocketWalls.IsEmpty() && State->PocketWalls.Contains({Cell,{}}))
        if (const auto* Host = State->Accepted.Find({Cell,{}})) return Host->Id;
    return {};
}

bool UArchitectBlockWorld::UpdateResidency(AActor& Planet, const FTransform& Frame, TConstArrayView<FVector> Observers,
    TConstArrayView<FArchitectDoorPose> Received, TArray<FArchitectDoorPose>* Published)
{
    if (Published) Published->Reset();
    auto* State = Planets.Find(FObjectKey(&Planet));
    if (!State || !State->Stored) return true;
    auto& Data = *State->Stored;
    for (auto& Piece : State->Placed)
    {
        if (!Piece.Door || !Piece.Native.IsValid()) continue;
        auto& D = *Piece.Door;
        auto* Leaf = Piece.Native.Get();
        const double Range = CollisionCm+.5*(D.Width+D.Height);
        bool bNear = false;
        for (const auto& Observer : Observers)
            if (FVector::DistSquared(Observer,D.Center)<Range*Range) { bNear=true; break; }
        if (bNear != Leaf->IsCollisionEnabled())
        {
            TInlineComponentArray<UProceduralMeshComponent*> Parts(Leaf->GetOwner());
            for (auto* Part : Parts)
                if (Part==Leaf || Part->GetFName()==TEXT("ArchitectDoorFrame"))
                    Part->SetCollisionEnabled(bNear ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
        }
        if (GetWorld()->GetNetMode()==NM_Client)
        {
            // Reapply the latest snapshot even if the leaf streamed in after replication.
            if (!D.IsOpen() && Received.IsEmpty()) continue;
            const auto& Address = State->ActorTargets.FindChecked(FObjectKey(Leaf->GetOwner()));
            const auto* Saved = State->Accepted.Find(Address);
            const auto* Pose = Saved ? Received.FindByPredicate(
                [&](const FArchitectDoorPose& P){ return P.Piece==Saved->Id; }) : nullptr;
            Piece.bMoved |= D.Follow(Pose ? Pose->Position : 0,*Leaf,Frame,Address.Center());
        }
        else if (bNear || D.IsOpen())
        {
            const auto& Address = State->ActorTargets.FindChecked(FObjectKey(Leaf->GetOwner()));
            Piece.bMoved |= D.Step(*Leaf,Frame,Address.Center(),GetWorld()->GetDeltaSeconds());
            if (Published && D.IsOpen())
                if (const auto* Saved = State->Accepted.Find(Address))
                    Published->Add({Saved->Id,D.Position()});
        }
    }
    const double Start = TraceRegions.GetValueOnGameThread() ? FPlatformTime::Seconds() : 0.;
    int32 Changes = 0;
    // Do not retarget a component during the pass that removed its identity.
    State->IdleLimit = GetWorld()->GetNetMode()==NM_Standalone
        ? FMath::Clamp(CollisionPoolLimit.GetValueOnGameThread(),0,4096) : 0;
    State->IdleProxies.Append(State->RetiringProxies);
    State->RetiringProxies.Reset();
    while (State->IdleProxies.Num() > State->IdleLimit)
    {
        if (auto* Actor = State->IdleProxies.Pop(EAllowShrinking::No).Get())
        {
            Actor->Destroy();
            ++State->Destroyed;
        }
    }
    using EDetail = FArchitectRegions::EDetail;
    if (Data.Stream && Data.Stream->Deferred)
    {
        auto& Last = Data.Stream->Priorities;
        bool bMoved = Last.Num() != Observers.Num();
        for (int32 I = 0; !bMoved && I < Observers.Num(); ++I)
            bMoved = !Observers[I].Equals(Last[I],100.);
        if (bMoved)
        {
            Last.Reset();
            Last.Append(Observers.GetData(),Observers.Num());
            Data.bChanged = true;
        }
    }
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
        Region.DistanceSq = DistanceSq;

        // Different enter/leave radii prevent churning physics and components at a boundary.
        const double Near = CollisionCm + (Region.Detail == EDetail::Full ? 400. : 0.);
        const double Mid = DetailCm + (Region.Detail == EDetail::Distant ? 0. : 1000.);
        const auto Desired = DistanceSq <= Near*Near ? EDetail::Full
            : DistanceSq <= Mid*Mid ? EDetail::Surface : EDetail::Distant;
        // Only inspect individual bounds in or crossing the nearby tier.
        if (Region.bResidencyDirty || Desired == EDetail::Full || Region.Detail == EDetail::Full)
        {
            for (const auto& Shape : Region.Shapes)
            {
                auto* Mesh = Shape.Native.Get();
                if (!Mesh) return false;
                const bool bActive = Mesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
                const double Range = CollisionCm + (bActive ? 400. : 0.);
                bool bNear = false;
                for (const auto& Point : Observers)
                    if (Desired == EDetail::Full && Shape.Bounds.ComputeSquaredDistanceToPoint(Point) <= Range*Range) { bNear = true; break; }
                if (bActive != bNear)
                    Mesh->SetCollisionEnabled(bNear ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);

            }
            for (int32 Index = 0; Index < Region.Members.Num(); ++Index)
            {
                const auto& Cell = Region.Members[Index];
                const FVector& Center = Region.Centers[Index];
                double Nearest = TNumericLimits<double>::Max();
                for (const auto& Point : Observers)
                    Nearest = FMath::Min(Nearest, FVector::DistSquared(Center, Point));
                auto* Block = State->Slots.FindRef({Cell, {}}).Get();
                const double Range = CollisionCm + (Block ? 400. : 0.);
                const bool bActivate = Desired == EDetail::Full && Nearest <= Range*Range;
                if (bActivate && !Block)
                {
                    const auto& R = Data.Cells.FindChecked(Cell);
                    if (!ActivateCell(Planet, Frame, Cell, R.Material, R.Id)) return false;
                }
                else if (!bActivate && Block) ReleaseActor(Planet, {Cell, {}}, *Block);
            }
        }
        if (Region.Detail == Desired && !Region.bResidencyDirty) continue;
        ++Changes;
        // Ordinary surfaces already have full geometry at middle distance.
        // Only distant quads and simplified sphere skins change topology.
        if (Region.bResidencyDirty || Region.Detail == EDetail::Distant || Desired == EDetail::Distant
            || Region.Shapes.ContainsByPredicate([](const auto& Shape) { return Shape.SphereOrigin.IsSet(); }))
        {
            Data.bChanged = true;
            // Streamed LOD changes are coalesced at the parent. Only content
            // changes invalidate a page whose selected detail hasn't changed.
            if (!Data.Stream || Region.bResidencyDirty) Region.bDirty = true;
        }
        Region.Detail = Desired;
        Region.bResidencyDirty = false;
    }
    if (Start)
        UE_LOG(LogTemp, Display, TEXT("Architect residency changed=%d ms=%.4f active=%d idle=%d spawned=%lld reused=%lld destroyed=%lld"),
            Changes, (FPlatformTime::Seconds()-Start)*1000., State->ActiveProxies.Num(),
            State->IdleProxies.Num()+State->RetiringProxies.Num(), State->Spawned, State->Reused, State->Destroyed);
    if (!Data.bChart && (Data.bChanged || (Data.Stream && Data.Stream->NeedsTick()))) Data.PresentNative(Planet);
    return true;
}

void UArchitectBlockWorld::EnableRegionStreaming(AActor& Planet)
{
    auto& State = Planets.FindOrAdd(FObjectKey(&Planet));
    State.bRegionalCheckout = true;
    if (!State.Stored) State.Stored = MakeShared<FArchitectRegions>();
    if (!State.Stored->Stream)
    {
        State.Stored->Stream = MakeShared<FArchitectPageStream>();
        State.Stored->bChanged = true;
    }
}

bool FArchitectRegions::Snapshot(const TArray<FIntVector>& Children, EDetail Detail, FArchitectRegions& Out) const
{
    const auto Parent = BatchKey(Children[0]);
    for (int32 X=-1; X<=1; ++X)
        for (int32 Y=-1; Y<=1; ++Y)
            for (int32 Z=-1; Z<=1; ++Z)
            {
                if (!X && !Y && !Z) continue;
                const auto K = (Parent + FIntVector(X,Y,Z))*4;
                if (const auto* R = Regions.Find(K); R && R->Runs) Out.Borders.Add(K,R->Runs);
            }
    for (const auto& Key : Children)
    {
        const FRegion& Source = Regions.FindChecked(Key);
        auto& Copy = Out.Regions.Add(Key);
        Copy.Detail = Detail;
        Copy.Runs = Source.Runs;
        Copy.Members = Source.Members;
        if (Source.Runs)
            for (const auto& Run : *Source.Runs)
            {
                auto C = Run.First;
                for (int32 I=0; I<Run.Count; ++I, ++C.U)
                    for (int32 Side=0; Side<6; ++Side)
                    {
                        const int32 N = Side == 1 ? SplitCount(C) : 1;
                        for (int32 X=0; X<N; ++X)
                            for (int32 Y=0; Y<N; ++Y)
                            {
                                const auto Other = Neighbour(C,Side,X,Y);
                                if (const auto* R = Cells.Find(Other); R && BatchKey(R->Key)!=Parent)
                                    Out.Cells.Add(Other,*R);
                            }
                    }
            }
        for (const auto& Cell : Copy.Members)
        {
            Out.Cells.Add(Cell, Cells.FindChecked(Cell));
            for (int32 Side = 0; Side < 6; ++Side)
            {
                const int32 Split = Side == 1 ? SplitCount(Cell) : 1;
                for (int32 X = 0; X < Split; ++X)
                    for (int32 Y = 0; Y < Split; ++Y)
                    {
                        const auto Adjacent = Neighbour(Cell, Side, X, Y);
                        if (const auto* Record = Cells.Find(Adjacent);
                            Record && BatchKey(Record->Key) != BatchKey(Key))
                            Out.Cells.Add(Adjacent, *Record);
                    }
            }
        }
        for (const auto& Shape : Source.Shapes)
        {
            auto* Native = Shape.Native.Get();
            const auto* Section = Native ? Native->GetProcMeshSection(Shape.SectionIndex) : nullptr;
            if (!Section) return false;
            auto& S = Copy.Shapes.AddDefaulted_GetRef();
            S.Material = Shape.Material;
            S.Center = Shape.Center;
            S.SphereOrigin = Shape.SphereOrigin;
            S.Snapshot = MakeShared<FProcMeshSection>(*Section);
        }
    }
    return CaptureGlassBorder(Children,Out.GlassBorder.Emplace());
}

void FArchitectRegions::ExpandRuns()
{
    // Worker-private occupancy lives only for a single mesh build or cache lookup.
    TSet<FCell> Wanted;
    for (auto& Pair : Regions)
    {
        auto& R = Pair.Value;
        if (R.Runs)
            for (const auto& Run : *R.Runs)
            {
                auto C = Run.First;
                for (int32 I=0; I<Run.Count; ++I, ++C.U)
                {
                    if (Cells.Contains(C)) continue;
                    R.Members.Add(C);
                    Cells.Add(C,FRecord{FGuid(),Run.Material,Pair.Key});
                }
            }
        if (Borders.IsEmpty()) continue;
        for (const auto& C : R.Members)
            for (int32 Side=0; Side<6; ++Side)
            {
                const int32 N = Side == 1 ? SplitCount(C) : 1;
                for (int32 X=0; X<N; ++X)
                    for (int32 Y=0; Y<N; ++Y)
                    {
                        const auto Other = Neighbour(C,Side,X,Y);
                        if (!Cells.Contains(Other)) Wanted.Add(Other);
                    }
            }
    }
    for (const auto& Border : Borders)
        for (const auto& Run : *Border.Value)
        {
            auto C = Run.First;
            for (int32 I=0; I<Run.Count; ++I, ++C.U)
                if (Wanted.Contains(C)) Cells.Add(C,FRecord{FGuid(),Run.Material,Border.Key});
        }
    Borders.Empty();
}

void UArchitectBlockWorld::SetSurfaceRuns(AActor& Planet, FIntVector Parent, TArray<FArchitectSurfaceRun> Runs)
{
    EnableRegionStreaming(Planet);
    auto& Data = *Planets.FindChecked(FObjectKey(&Planet)).Stored;
    const auto Key = Parent*4;
    auto& R = Data.Regions.FindOrAdd(Key);
    R.Runs.Reset();
    if (!Runs.IsEmpty()) R.Runs = MakeShared<TArray<FArchitectSurfaceRun>>(MoveTemp(Runs));
    if (!R.Runs && R.Members.IsEmpty() && R.Shapes.IsEmpty()) Data.Regions.Remove(Key);
    else
    {
        RefitBounds(R);
        R.bResidencyDirty = true;
    }
    Data.bChanged = true;
    // Both sides of a changed seam must reconstruct face occupancy.
    for (auto& Pair : Data.Regions)
    {
        const auto Delta = BatchKey(Pair.Key) - Parent;
        if (Delta.GetAbsMax() <= 1) Pair.Value.bDirty = true;
    }
}

bool UArchitectBlockWorld::UnloadPlacement(AActor& Planet, const FArchitectBlockTarget& Target, FGuid Id)
{
    auto* State = Planets.Find(FObjectKey(&Planet));
    if (!State || !State->Stored) return false;
    const auto* Accepted = State->Accepted.Find(Target);
    if (!Accepted || Accepted->Id != Id) return false;
    if (auto* Actor = State->Slots.FindRef(Target).Get()) RetirePiece(Planet,Target,*Actor);
    else
    {
        if (Target.GridId().IsValid()) return false;
        State->Accepted.Remove(Target);
        State->Stored->Remove(Target.Cell);
    }
    PreparedTarget.Reset();
    PreparedMesh.Reset();
    return true;
}

bool UArchitectBlockWorld::SetPlacementOrder(AActor& Planet, const FArchitectBlockTarget& Target, FGuid Id, int32 Order)
{
    auto* State = Planets.Find(FObjectKey(&Planet));
    auto* Accepted = State ? State->Accepted.Find(Target) : nullptr;
    if (!Accepted || Accepted->Id != Id || Order < 0 || Order == MAX_int32) return false;
    Accepted->Order = Order;
    State->NextOrder = FMath::Max(State->NextOrder, Order+1);
    return true;
}

void FArchitectRegions::Build(FBatch& Region)
{
    Region.Sections.Reset();
    Region.Positions.Reset();
    Region.Exposed = Region.Quads = 0;
    Region.bDistant = !Region.Children.ContainsByPredicate([&](const auto& Key)
        { return Regions.FindChecked(Key).Detail != EDetail::Distant; });
    TMap<FVector, int32> Vertices;
    TMap<FName, int32> Materials;
    TMap<FCell, uint8> Consumed;
    const auto SectionFor = [&](FName Material) -> FSection&
    {
        if (const auto* Index = Materials.Find(Material)) return Region.Sections[*Index];
        const int32 Index = Region.Sections.AddDefaulted();
        Materials.Add(Material, Index);
        Region.Sections[Index].Material = Material;
        return Region.Sections[Index];
    };
    const auto Corner = [&](const FVector& Point)
    {
        if (const auto* Index = Vertices.Find(Point)) return *Index;
        const int32 NewIndex = Region.Positions.Add(Point);
        Vertices.Add(Point, NewIndex);
        return NewIndex;
    };
    FGlassBorder Immediate;
    if (!GlassBorder) CaptureGlassBorder(Region.Children,Immediate);
    const auto& Border = GlassBorder ? *GlassBorder : Immediate;
    FArchitectGlassSkin Skin;
    const bool bFittedGlass = !Border.Shapes.IsEmpty() || Region.Children.ContainsByPredicate([&](const auto& K)
    {
        return Regions.FindChecked(K).Shapes.ContainsByPredicate([](const FShape& S)
            { return UArchitectBlockWorld::IsTranslucentSurface(S.Material); });
    });
    const auto BuildCell = [&](const FCell& C, const FRecord& Record, bool bBorder)
    {
        const bool bClip = bFittedGlass && UArchitectBlockWorld::IsTranslucentSurface(Record.Material);
        const int32 Split = SplitCount(C);
        // Keep the stone reveal behind a transparent neighbour. Two glass
        // blocks still share a single interior and need no internal faces.
        const auto Occluded = [&](const FCell& Next)
        {
            if (bBorder) return false;
            const auto* Other = Cells.Find(Next);
            return Other && (Other->Material == Record.Material ||
                !UArchitectBlockWorld::IsTranslucentSurface(Other->Material) ||
                UArchitectBlockWorld::IsTranslucentSurface(Record.Material));
        };
        const FVector Centre = C.Center();
        const double Lower = C.RadiusMeters * 100.;
        const auto Quad = [&](FVector A, FVector B, FVector D, FVector E)
        {
            // Four corners in perimeter order. Keep a separate UV seam for each
            // face, but project each shared native position only once per chart.
            if (bClip)
            {
                FVector N = ((D-A) ^ (B-A)).GetSafeNormal();
                if ((N | (A-Centre)) < 0.) { Swap(B,E); N = -N; }
                const FArchitectGlassSkin::FVertex V[] = {
                    {A,N,{0.,0.}},{B,N,{1.,0.}},{D,N,{1.,1.}},{E,N,{0.,1.}}};
                Skin.Add(Record.Material,{{V[0],V[1],V[2]}},bBorder);
                Skin.Add(Record.Material,{{V[0],V[2],V[3]}},bBorder);
                return;
            }
            auto& S = SectionFor(Record.Material);
            const int32 Base = S.Corners.Num();
            for (const FVector& Point : {A,B,D,E}) S.Corners.Add(Corner(Point));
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
                        if (Occluded(Above)) continue;
                        const double U = Above.U, V = Above.V, R = Lower+100.;
                        Quad(Above.Point(U,V,R), Above.Point(U+1,V,R), Above.Point(U+1,V+1,R), Above.Point(U,V+1,R));
                        if (!bBorder) ++Region.Exposed;
                    }
                continue;
            }
            if (Occluded(Neighbour(C, Side))) continue;
            if (!bBorder) ++Region.Exposed;
            const uint8 Flag = 1 << Side;
            if (!bBorder && (Consumed.FindRef(C) & Flag)) continue;

            // Horizon parents can merge across child boundaries. Extend a
            // rectangle only if every face is exposed and has the same stock.
            int32 Run = 1, Rows = 1;
            if (!bClip && Regions.FindChecked(Record.Key).Detail == EDetail::Distant && Split == 1)
            {
                const auto At = [&](int32 X, int32 Y)
                {
                    auto Next = C;
                    if (Side < 2) { Next.U += X; Next.V += Y; }
                    else
                    {
                        Next.RadiusMeters += X;
                        if (Side & 1) Next.V += Y;
                        else Next.U += Y;
                    }
                    return Next;
                };
                const auto CanMerge = [&](const FCell& Next)
                {
                    const auto* Other = Cells.Find(Next);
                    return Other && Other->Material == Record.Material &&
                        (Other->Key == Record.Key || (Region.bDistant && BatchKey(Other->Key) == BatchKey(Record.Key))) &&
                        SplitCount(Next) == 1 && !Occluded(Neighbour(Next, Side)) && !(Consumed.FindRef(Next) & Flag);
                };
                while (Run < 4 && CanMerge(At(Run,0))) ++Run;
                while (Region.bDistant && Rows < 4)
                {
                    int32 X = 0;
                    while (X < Run && CanMerge(At(X,Rows))) ++X;
                    if (X != Run) break;
                    ++Rows;
                }
                for (int32 Y = 0; Y < Rows; ++Y)
                    for (int32 X = 0; X < Run; ++X) Consumed.FindOrAdd(At(X,Y)) |= Flag;
            }
            if (!bBorder) Consumed.FindOrAdd(C) |= Flag;
            const double U = C.U, V = C.V;
            if (Side < 2)
            {
                const double R = Lower + 100.*Side;
                Quad(C.Point(U,V,R), C.Point(U+Run,V,R), C.Point(U+Run,V+Rows,R), C.Point(U,V+Rows,R));
            }
            else
            {
                const double W = Side & 1 ? 1 : Rows, H = Side & 1 ? Rows : 1;
                const FVector2D Corners[] = {{U,V},{U+W,V},{U+W,V+H},{U,V+H}};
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
    };
    for (const auto& Key : Region.Children)
        for (const auto& Cell : Regions.FindChecked(Key).Members) BuildCell(Cell,Cells.FindChecked(Cell),false);
    const auto AddGlass = [&](const FShape& Shape, const FProcMeshSection& Mesh, bool bBorder)
    {
        const auto Vertex = [&](int32 I)
        {
            const auto& V = Mesh.ProcVertexBuffer[Mesh.ProcIndexBuffer[I]];
            return FArchitectGlassSkin::FVertex{Shape.Center+V.Position,V.Normal,V.UV0};
        };
        for (int32 I=0; I<Mesh.ProcIndexBuffer.Num(); I+=3)
            Skin.Add(Shape.Material,{{Vertex(I),Vertex(I+1),Vertex(I+2)}},bBorder);
    };
    if (bFittedGlass)
    {
        for (const auto& Pair : Border.Cells) BuildCell(Pair.Key,FRecord{FGuid(),Pair.Value,FIntVector::ZeroValue},true);
        for (const auto& Shape : Border.Shapes) AddGlass(Shape,*Shape.Snapshot,true);
    }
    for (auto& Section : Region.Sections) Section.QuadVertices = Section.Corners.Num();
    for (const auto& Key : Region.Children)
    {
        auto& Source = Regions.FindChecked(Key);
        for (auto& Shape : Source.Shapes)
        {
            const FProcMeshSection* Geometry = Shape.Snapshot.Get();
            if (!Geometry)
            {
                auto* Native = Shape.Native.Get();
                if (!Native) continue;
                Geometry = Native->GetProcMeshSection(Shape.SectionIndex);
            }
            const auto& Mesh = *Geometry;
            if (UArchitectBlockWorld::IsTranslucentSurface(Shape.Material))
            {
                // Clip the exact common skin at every detail level. Independent
                // sphere decimation can change a neighbouring contact patch.
                AddGlass(Shape,Mesh,false);
                continue;
            }
            auto& S = SectionFor(Shape.Material);
            const auto Emit = [&](const FProcMeshVertex& V)
            {
                S.Indices.Add(S.Corners.Num());
                S.Corners.Add(Corner(Shape.Center + V.Position));
                S.UV.Add(V.UV0);
                S.SourceNormals.Add(V.Normal);
            };
            if (Shape.SphereOrigin && Source.Detail != EDetail::Full)
            {
                auto& LOD = Source.Detail == EDetail::Distant ? Shape.DistantIndices : Shape.MiddleIndices;
                if (LOD.IsEmpty()) SphereIndices(Mesh, *Shape.SphereOrigin - Shape.Center, Source.Detail, LOD);
                for (int32 I : LOD) Emit(Mesh.ProcVertexBuffer[I]);
            }
            else
                for (uint32 I : Mesh.ProcIndexBuffer) Emit(Mesh.ProcVertexBuffer[I]);
        }
    }
    Skin.Emit([&](FName Material, const FArchitectGlassSkin::FTriangle& Triangle)
    {
        auto& S = SectionFor(Material);
        for (const auto& V : Triangle.V)
        {
            S.Indices.Add(S.Corners.Num());
            S.Corners.Add(Corner(V.P));
            S.UV.Add(V.UV);
            S.SourceNormals.Add(V.N);
        }
    });
}

void FArchitectRegions::FBatch::IndexRays()
{
    Samples.Reset();
    Between.Reset();
    struct FEnds { int32 Low, High; };
    TMap<FVector3f,FEnds> Rays;
    Rays.Reserve(Positions.Num());
    for (int32 I = 0; I < Positions.Num(); ++I)
    {
        const FVector3f Key(Positions[I].GetSafeNormal());
        auto& Ends = Rays.FindOrAdd(Key, FEnds{I,I});
        const double R2 = Positions[I].SizeSquared();
        if (R2 < Positions[Ends.Low].SizeSquared()) Ends.Low = I;
        if (R2 > Positions[Ends.High].SizeSquared()) Ends.High = I;
    }
    for (int32 I = 0; I < Positions.Num(); ++I)
    {
        const auto [Low, High] = Rays.FindChecked(FVector3f(Positions[I].GetSafeNormal()));
        if (I != Low && I != High)
        {
            const auto& A = Positions[Low];
            const auto& B = Positions[High];
            const double Length = B.Size() - A.Size();
            if (Length > 1.e-6 && (A.GetSafeNormal() - B.GetSafeNormal()).SizeSquared() < 1.e-28)
            {
                const double Alpha = (Positions[I].Size() - A.Size()) / Length;
                if (FMath::Lerp(A,B,Alpha).Equals(Positions[I], 1.e-8))
                {
                    Between.Add({I,Low,High,Alpha});
                    continue;
                }
            }
        }
        Samples.Add(I);
    }
}

void FArchitectRegions::FBatch::PresentBody(const FTransform& Frame, bool bRebuild)
{
    // Small coordinates for Nanite quantization. A view change never enters
    // this coordinate frame, even for tilted or nested grids.
    if (bRebuild) BodyPivot = Positions[0];
    Pose = FTransform(BodyPivot) * Frame;
    bUpload = bRebuild;
    if (!bUpload) return;
    Projected.SetNumUninitialized(Positions.Num());
    for (int32 I = 0; I < Positions.Num(); ++I) Projected[I] = Positions[I] - BodyPivot;
}

void FArchitectRegions::FBatch::ProjectVertices(const FTransform& Frame,
    TFunctionRef<bool(const FVector&, FVector&)> Project, bool bRebuild, bool bAllowReuse, bool bRadial)
{
    // Only plain buffers and an immutable projection enter the parallel pass.
    const bool bWasInChart = bInChart;
    bInChart = true;
    Projected.SetNumUninitialized(Positions.Num());
    if (bRebuild) { Samples.Reset(); Between.Reset(); }
    if (bRadial && Samples.IsEmpty()) IndexRays();
    const int32 Count = bRadial ? Samples.Num() : Positions.Num();
    for (int32 K = 0; K < Count; ++K)
    {
        const int32 I = bRadial ? Samples[K] : K;
        if (Project(Frame.TransformPosition(Positions[I]), Projected[I])) continue;
        // Treat the whole batch consistently at the chart boundary.
        bInChart = false;
        for (int32 J = 0; J < Positions.Num(); ++J)
            Projected[J] = Frame.TransformPosition(Positions[J]);
        break;
    }

    if (bRadial && bInChart)
        for (const auto& P : Between)
            Projected[P.Index] = FMath::Lerp(Projected[P.Low], Projected[P.High], P.Alpha);

    // Chart motion often amounts to a rigid transform over one batch. Estimate
    // it using a wide triangle, then check every vertex against this chart.
    bUpload = true;
    const auto Orientation = [&](const TArray<FVector>& V)
    {
        return FRotationMatrix::MakeFromXY(V[Basis.Y]-V[Basis.X], V[Basis.Z]-V[Basis.X]).ToQuat();
    };
    if (bAllowReuse && !bRebuild && bWasInChart && bInChart && Basis.Z >= 0)
    {
        const FQuat Rotation = Orientation(Projected) * Orientation(Uploaded).Inverse();
        FVector Translation = FVector::ZeroVector;
        for (int32 I = 0; I < Uploaded.Num(); ++I)
            Translation += Projected[I] - Rotation.RotateVector(Uploaded[I]);
        Translation /= Uploaded.Num();
        const FTransform Candidate(Rotation, Translation);
        const double ToleranceSq = FMath::Square(MaxReuseErrorCm>0. ? MaxReuseErrorCm : (bDistant ? .3 : .05));
        int32 I = 0;
        for (; I < Uploaded.Num(); ++I)
            if (FVector::DistSquared(Candidate.TransformPosition(Uploaded[I]), Projected[I]) > ToleranceSq)
                break;
        if (I == Uploaded.Num())
        {
            Pose = Candidate;
            bUpload = false;
            return;
        }
    }

    // An anchor has no CPU sections to upload. Keep its last verified
    // transform and vertex reference until the source is reloaded.
    if (bRootOnly) { bInChart = bWasInChart; return; }
    const FVector Pivot = Projected[0];
    Pose = FTransform(Pivot);
    for (auto& P : Projected) P -= Pivot;
    Uploaded = Projected;
    if (bRebuild)
    {
        Basis = FIntVector(0,0,-1);
        for (int32 I = 1; I < Uploaded.Num(); ++I)
            if (Uploaded[I].SizeSquared() > Uploaded[Basis.Y].SizeSquared()) Basis.Y = I;
        const FVector Axis = Uploaded[Basis.Y].GetSafeNormal();
        double WidthSq = UE_DOUBLE_KINDA_SMALL_NUMBER;
        for (int32 I = 1; I < Uploaded.Num(); ++I)
        {
            const double D = (Axis ^ Uploaded[I]).SizeSquared();
            if (D > WidthSq) { WidthSq = D; Basis.Z = I; }
        }
    }
}

void FArchitectRegions::Present(const AActor& Planet, bool bChartChanged,
    TFunctionRef<bool(const FVector&, FVector&)> Project, bool bParallelProjection, const FArchitectPresentation* Presentation)
{
    const bool bAll = bChartChanged || !bChart;
    bChart = true;
    if (Stream && Stream->bNativeHierarchy != (Presentation && Presentation->bNativeHierarchy))
    {
        Stream->bNativeHierarchy = Presentation && Presentation->bNativeHierarchy;
        bChanged = true;
    }
    if (!bAll && !bChanged && !(Stream && Stream->NeedsTick())) return;
    const double Start = TraceRegions.GetValueOnGameThread() ? FPlatformTime::Seconds() : 0.;
    double BuildSeconds = 0.;
    int32 Built = 0;
    const auto Frame = RelativeFrame * Planet.GetActorTransform();
    if (Stream)
    {
        if (bChanged || Stream->NeedsTick())
        {
            const int32 Before = Stream->Hits + Stream->Misses;
            Stream->Tick(*this, bChanged);
            if (Start)
                UE_LOG(LogTemp, Display, TEXT("Architect stream accepted=%d hits=%d misses=%d jobs=%d gameMs=%.4f"),
                    Stream->Hits + Stream->Misses - Before, Stream->Hits, Stream->Misses,
                    Stream->Jobs.Num(), (FPlatformTime::Seconds()-Start)*1000.);
        }
    }
    else if (bChanged)
    {
        for (auto& Pair : Batches) Pair.Value.Children.Reset();
        for (auto& Pair : Regions)
        {
            auto& R = Pair.Value;
            if (R.bResidencyDirty) continue;
            auto& Batch = Batches.FindOrAdd(BatchKey(Pair.Key));
            Batch.bDirty |= R.bDirty;
            R.bDirty = false;
            Batch.Children.Add(Pair.Key);
        }
    }
    struct FWork
    {
        FBatch* Batch;
        bool bRebuild;
        FIntVector Key;
        TArray<UMaterialInterface*, TInlineAllocator<6>> Materials;
    };
    TArray<FWork, TInlineAllocator<128>> Work;
    for (auto It = Batches.CreateIterator(); It; ++It)
    {
        auto& R = It.Value();
        if (!bAll && !R.bDirty) continue;
        const bool bRebuild = R.bDirty || !R.Mesh.IsValid();
        R.bDirty = false;
        if (R.Children.IsEmpty())
        {
            if (auto* Old = R.Mesh.Get()) Old->DestroyComponent();
            It.RemoveCurrent();
            continue;
        }
        if (bRebuild && !Stream)
        {
            const double Before = Start ? FPlatformTime::Seconds() : 0.;
            Build(R);
            if (Start) BuildSeconds += FPlatformTime::Seconds() - Before;
            ++Built;
        }
        auto* Mesh = R.Mesh.Get();
        if (R.bRootOnly && R.bBodySpace)
        {
            // Chart motion changes only the transform and shader packet.
            // The source was released after the native proxy was verified.
            if (Mesh)
            {
                R.PresentBody(Frame,false);
                Mesh->SetWorldTransform(R.Pose);
            }
            continue;
        }
        if (R.Positions.IsEmpty())
        {
            if (Mesh) Mesh->DestroyComponent();
            R.Mesh.Reset();
            continue;
        }

        auto& Item = Work.Emplace_GetRef(FWork{&R, bRebuild, It.Key(), {}});
        if (bRebuild)
        {
            R.bBodySpace = Presentation && Presentation->ProjectedMaterial && !R.Sections.IsEmpty();
            for (const auto& S : R.Sections)
            {
                auto* Original = UArchitectBlockWorld::SurfaceMaterial(S.Material);
                auto* Material = R.bBodySpace && Original ? Presentation->ProjectedMaterial(Original) : nullptr;
                if (!Material) { R.bBodySpace = false; Item.Materials.Reset(); break; }
                Item.Materials.Add(Material);
            }
        }
        if (R.bBodySpace && (!Presentation || !Presentation->ProjectedMaterial))
        {
            R.bBodySpace = false;
            Item.bRebuild = true;
        }
        if (Stream && Stream->bNativeHierarchy && !R.bBodySpace)
        {
            double Nearest = TNumericLimits<double>::Max();
            for (const auto& Child : R.Children)
                if (const auto* Region = Regions.Find(Child))
                    Nearest = FMath::Min(Nearest, Region->DistanceSq);
            R.SetObserverDistance(Nearest);
        }
        else R.MaxReuseErrorCm = 0.;
    }

    const double ProjectStart = Start ? FPlatformTime::Seconds() : 0.;
    const bool bRadial = Presentation && Presentation->RadialCenter &&
        Frame.GetLocation().Equals(*Presentation->RadialCenter, 1.e-8);
    ParallelFor(Work.Num(), [&](int32 Index)
    {
        const auto& Item = Work[Index];
        if (Item.Batch->bBodySpace) Item.Batch->PresentBody(Frame,Item.bRebuild);
        else Item.Batch->ProjectVertices(Frame, Project, Item.bRebuild, bParallelProjection, bRadial);
    }, bParallelProjection ? EParallelForFlags::Unbalanced : EParallelForFlags::ForceSingleThread);
    const double ProjectSeconds = Start ? FPlatformTime::Seconds() - ProjectStart : 0.;
    int32 Uploads = 0, Reused = 0;
    TArray<FVector> Points, Normals;
    TArray<FProcMeshTangent> Tangents;
    for (const auto& Item : Work)
    {
        auto& R = *Item.Batch;
        const bool bRebuild = Item.bRebuild;
        if (R.bRootOnly && R.bUpload)
        {
            // Retain the last verified chart until the original source is back.
            Stream->RequestSource(Item.Key);
            continue;
        }
        auto* Mesh = R.Mesh.Get();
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
        Mesh->SetWorldTransform(R.Pose);
        if (!R.bUpload)
        {
            ++Reused;
            continue;
        }
        Uploads += R.Sections.Num();
        const auto& NormalFrame = R.bBodySpace ? FTransform::Identity : Frame;
        for (int32 I = 0; I < R.Sections.Num(); ++I)
        {
            auto& S = R.Sections[I];
            const int32 Count = S.Corners.Num();
            Points.SetNumUninitialized(Count);
            Normals.SetNumUninitialized(Count);
            Tangents.SetNumUninitialized(Count);
            for (int32 J = 0; J < Count; ++J) Points[J] = R.Projected[S.Corners[J]];
            for (int32 J = 0, K = 0; J < S.QuadVertices; J += 4, K += 6)
            {
                const FVector& A = Points[J];
                const FVector N = FVector::CrossProduct(Points[S.Indices[K+2]] - A,
                    Points[S.Indices[K+1]] - A).GetSafeNormal();
                const FVector T = FVector::VectorPlaneProject(Points[J+1] - A,N).GetSafeNormal();
                const FProcMeshTangent Basis(T, FVector::DotProduct(FVector::CrossProduct(N,T), Points[J+3]-A) < 0.);
                for (int32 L = J; L < J + 4; ++L)
                {
                    Normals[L] = N;
                    Tangents[L] = Basis;
                }
            }
            for (int32 J = S.QuadVertices; J < Count; J += 3)
            {
                const int32 Base = J - S.QuadVertices;
                const FVector X = Points[J+1] - Points[J];
                const FVector Y = Points[J+2] - Points[J];
                const FVector N = (Y ^ X).GetSafeNormal(TNumericLimits<double>::Min());
                const FVector2D U = S.UV[J+1] - S.UV[J], V = S.UV[J+2] - S.UV[J];
                const FVector Tangent = (X*V.Y - Y*U.Y) * FMath::Sign(FVector2D::CrossProduct(U, V));
                const FVector A = R.Positions[S.Corners[J]];
                const FVector NativeN = NormalFrame.TransformVectorNoScale(
                    ((R.Positions[S.Corners[J+2]] - A) ^ (R.Positions[S.Corners[J+1]] - A)).GetSafeNormal(TNumericLimits<double>::Min()));
                const auto Rotation = FQuat::FindBetweenNormals(NativeN, N);
                for (int32 L = 0; L < 3; ++L)
                {
                    const auto Normal = Rotation.RotateVector(NormalFrame.TransformVectorNoScale(S.SourceNormals[Base+L]));
                    Normals[J+L] = Normal;
                    Tangents[J+L] = FProcMeshTangent(FVector::VectorPlaneProject(Tangent,Normal).GetSafeNormal(),false);
                }
            }
            if (bRebuild)
            {
                const auto Grid = UArchitectBlockWorld::IsTranslucentSurface(S.Material)
                    ? S.GridCoordinates(R.Positions) : TArray<FVector2D>();
                Mesh->CreateMeshSection(I, Points, S.Indices, Normals, S.UV, Grid, {}, {}, {}, Tangents, false);
                Mesh->SetMaterial(I, R.bBodySpace ? Item.Materials[I] : UArchitectBlockWorld::SurfaceMaterial(S.Material));
            }
            else Mesh->UpdateMeshSection(I, Points, Normals, {}, {}, Tangents);
        }
        if (R.bBodySpace)
        {
            Mesh->ComponentTags.AddUnique(TEXT("ArchitectBodySpace"));
            R.Projected.Empty();
        }
        else Mesh->ComponentTags.Remove(TEXT("ArchitectBodySpace"));
        if (!Mesh->IsRegistered()) Mesh->RegisterComponent();
        if (Presentation && Presentation->OnUpload) Presentation->OnUpload(*Mesh);
    }
    if (Start)
        UE_LOG(LogTemp, Display, TEXT("Architect presentation rebuilt=%d buildMs=%.4f totalMs=%.4f projectMs=%.4f reused=%d uploads=%d"),
            Built, BuildSeconds*1000., (FPlatformTime::Seconds()-Start)*1000., ProjectSeconds*1000., Reused, Uploads);
    bChanged = false;
}

void FArchitectRegions::PresentNative(const AActor& Planet)
{
    Present(Planet, true, [](const FVector& P, FVector& Out) { Out = P; return true; });
    bChart = false;
}

FString FArchitectRegions::Stats() const
{
    int32 Shapes = 0, NearCount = 0, MidCount = 0, FarCount = 0, Meshes = 0, Sections = 0, Exposed = 0, Quads = 0;
    for (const auto& Pair : Regions)
    {
        const auto& R = Pair.Value;
        Shapes += R.Shapes.Num();
        if (R.Detail == EDetail::Full) NearCount += R.Members.Num();
        else if (R.Detail == EDetail::Surface) MidCount += R.Members.Num();
        else FarCount += R.Members.Num();
    }
    int32 Triangles = 0;
    for (const auto& Pair : Batches)
    {
        const auto& R = Pair.Value;
        for (const auto& S : R.Sections) Triangles += S.Indices.Num() / 3;
        Meshes += R.Mesh.IsValid();
        Sections += R.bRootOnly ? R.InstalledSections : R.Sections.Num();
        if (R.bRootOnly) Triangles += R.InstalledTriangles;
        Exposed += R.Exposed;
        Quads += R.Quads;
    }
    return FString::Printf(TEXT("cells=%d regions=%d near=%d mid=%d far=%d meshes=%d sections=%d exposed=%d quads=%d batchedShapes=%d triangles=%d"),
        Cells.Num(), Regions.Num(), NearCount, MidCount, FarCount, Meshes, Sections, Exposed, Quads, Shapes, Triangles)
        + (Stream ? Stream->Stats(*this) : FString());
}

FString UArchitectBlockWorld::RegionalStats(const AActor& Planet) const
{
    const auto* State = Planets.Find(FObjectKey(&Planet));
    if (!State || !State->Stored) return TEXT("cells=0");
    return State->Stored->Stats() + FString::Printf(TEXT(" active=%d idle=%d spawned=%lld reused=%lld destroyed=%lld"),
        State->ActiveProxies.Num(), State->IdleProxies.Num()+State->RetiringProxies.Num(),
        State->Spawned, State->Reused, State->Destroyed);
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
