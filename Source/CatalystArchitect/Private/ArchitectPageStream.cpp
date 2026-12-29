#include "ArchitectPageStream.h"

#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
constexpr int32 MaxFile = 48 * 1024 * 1024;
constexpr int32 Version = 1;
constexpr int32 MaxJobs = 4;
constexpr int32 MaxPerFrame = 2;
TAutoConsoleVariable<int32> MaxPages(TEXT("Architect.StreamPages"), 192, TEXT("Resident CPU source pages. Installed Nanite roots have a separate payload budget."));
TAutoConsoleVariable<int32> MaxCorners(TEXT("Architect.StreamCorners"), 1500000, TEXT("Maximum resident regional vertex references."));
TAutoConsoleVariable<int32> MaxSections(TEXT("Architect.StreamSections"), 640, TEXT("Maximum resident regional material sections."));

FIntVector Parent(const FIntVector& Child)
{
    return FIntVector(FMath::FloorToInt(Child.X/4.),FMath::FloorToInt(Child.Y/4.),FMath::FloorToInt(Child.Z/4.));
}

template<typename T>
void WriteArray(FMemoryWriter& Writer, const TArray<T>& Values)
{
    int32 Count = Values.Num();
    Writer << Count;
    if (Count) Writer.Serialize(const_cast<T*>(Values.GetData()), int64(Count) * sizeof(T));
}

template<typename T>
bool ReadArray(FMemoryReader& Reader, TArray<T>& Values)
{
    int32 Count = 0;
    Reader << Count;
    if (Reader.IsError() || Count < 0 || Count > (Reader.TotalSize()-Reader.Tell()) / int64(sizeof(T))) return false;
    Values.SetNumUninitialized(Count);
    if (Count) Reader.Serialize(Values.GetData(), int64(Count)*sizeof(T));
    return !Reader.IsError();
}
}

void FArchitectRegions::FBatch::ReleaseSource()
{
    check(!bRootOnly);
    InstalledSections = Sections.Num();
    InstalledTriangles = 0;
    for (const auto& Section : Sections) InstalledTriangles += Section.Indices.Num()/3;
    Sections.Empty();
    Projected.Empty();
    // Body-space presentation needs only the pivot after registration.
    // The CPU projector still needs its original position samples.
    if (bBodySpace)
    {
        Positions.Empty();
        Samples.Empty();
        Between.Empty();
        Uploaded.Empty();
        bUpload = false;
    }
    bRootOnly = true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectSeamTest, "Catalyst.Architect.Stream.EditedSeam",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FArchitectSeamTest::RunTest(const FString&)
{
    FArchitectPageStream Stream;
    const FIntVector A(-20,21,31), B(-19,21,31);
    Stream.Edited.Add(A);
    Stream.Edited.Add(B);
    Stream.Targets.Add(A);
    Stream.Targets.Add(B);
    Stream.Targets.Add(FIntVector::ZeroValue);
    Stream.Staged.Add(B,MakeUnique<FArchitectPageStream::FResult>());
    TestFalse(TEXT("One side cannot publish"), Stream.CanPublishEdits());
    Stream.Staged.Add(A,MakeUnique<FArchitectPageStream::FResult>());
    TestTrue(TEXT("Unrelated page is independent"), Stream.CanPublishEdits());
    Stream.Staged.Remove(B);
    TestFalse(TEXT("Superseded side blocks publication"), Stream.CanPublishEdits());
    Stream.Targets.Remove(B);
    TestTrue(TEXT("Deleting the last block needs no mesh"), Stream.CanPublishEdits());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectRetireSourceTest, "Catalyst.Architect.Stream.Release",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FArchitectRetireSourceTest::RunTest(const FString&)
{
    FArchitectRegions::FBatch B;
    B.Children.Add(FIntVector(1,2,-3));
    B.Positions.Add(FVector(3400.,8500.,-8000.));
    B.Sections.AddDefaulted_GetRef().Indices = {0,1,2};
    B.bBodySpace = true;
    B.PresentBody(FTransform::Identity,true);
    const auto Before = B.Pose;
    B.ReleaseSource();
    B.PresentBody(FTransform::Identity,false);
    TestTrue(TEXT("Body-space anchor survives"), B.bRootOnly && B.Pose.Equals(Before) && !B.bUpload);
    TestTrue(TEXT("Released all vertex arrays"), B.Positions.IsEmpty() && B.Projected.IsEmpty() &&
        B.Sections.IsEmpty() && B.Uploaded.IsEmpty());
    TestTrue(TEXT("Logical counts preserved"), B.InstalledSections==1 && B.InstalledTriangles==1 && B.Children.Num()==1);
    FArchitectRegions::FBatch CPU;
    CPU.Positions.Add(FVector::UpVector);
    CPU.ReleaseSource();
    TestEqual(TEXT("Non-anchored reprojection keeps samples"),CPU.Positions.Num(),1);
    return !HasAnyErrors();
}
#endif

int32 FArchitectRegions::FBatch::Corners() const
{
    int32 Total = 0;
    for (const auto& S : Sections) Total += S.Corners.Num();
    return Total;
}

int64 FArchitectRegions::FBatch::Bytes() const
{
    int64 Total = Positions.GetAllocatedSize() + Projected.GetAllocatedSize() + Uploaded.GetAllocatedSize()
        + Samples.GetAllocatedSize() + Between.GetAllocatedSize() + Children.GetAllocatedSize() + Sections.GetAllocatedSize();
    for (const auto& S : Sections)
        Total += S.Corners.GetAllocatedSize() + S.UV.GetAllocatedSize() + S.Indices.GetAllocatedSize()
            + S.SourceNormals.GetAllocatedSize();
    return Total;
}

FBlake3Hash FArchitectPageStream::Signature(const FArchitectRegions& Input, const TArray<FIntVector>& Keys)
{
    FBlake3 Hash;
    const auto Add = [&](const auto& Value) { Hash.Update(&Value,sizeof(Value)); };
    const auto Material = [&](FName Name)
    {
        const auto S = Name.ToString();
        Add(S.Len());
        Hash.Update(*S, S.Len()*sizeof(TCHAR));
    };
    Add(Version);
    // Full geometry has no cross-cell simplification. Identity, interest
    // level and the grouping of cells into runs do not affect its surface.
    // Include neighbour occupancy and the complete fitted geometry below.
    const bool Full = !Keys.IsEmpty() && Input.Regions.FindChecked(Keys[0]).Detail == EDetail::Full;
    Add(Full);
    if (Full)
    {
        const auto Root = Parent(Keys[0]);
        Add(Root);
        TArray<FArchitectCell> Cells;
        Input.Cells.GenerateKeyArray(Cells);
        Cells.Sort([](const auto& A,const auto& B)
        {
            return A.Face!=B.Face ? A.Face<B.Face : A.RadiusMeters!=B.RadiusMeters ?
                A.RadiusMeters<B.RadiusMeters : A.U!=B.U ? A.U<B.U : A.V<B.V;
        });
        Add(Cells.Num());
        for (const auto& Cell : Cells)
        {
            const auto& Record = Input.Cells.FindChecked(Cell);
            Add(Cell.Face); Add(Cell.RadiusMeters); Add(Cell.U); Add(Cell.V);
            const bool Local = Parent(Record.Key)==Root;
            Add(Local);
            if (Local || UArchitectBlockWorld::IsTranslucentSurface(Record.Material)) Material(Record.Material);
        }
    }
    else Add(Keys.Num());
    for (const auto& Key : Keys)
    {
        const auto& R = Input.Regions.FindChecked(Key);
        if (Full && R.Shapes.IsEmpty()) continue;
        Add(Key);
        Add(R.Detail);
        if (!Full)
        {
            Add(R.Members.Num());
            for (const auto& Cell : R.Members)
            {
                const auto& Record = Input.Cells.FindChecked(Cell);
                Add(Cell.Face); Add(Cell.RadiusMeters); Add(Cell.U); Add(Cell.V);
                Add(Record.Id);
                Material(Record.Material);
            }
        }
        Add(R.Shapes.Num());
        for (const auto& Shape : R.Shapes)
        {
            Material(Shape.Material);
            Add(Shape.Center);
            Add(Shape.SphereOrigin.IsSet());
            if (Shape.SphereOrigin) Add(*Shape.SphereOrigin);
            const auto& Mesh = *Shape.Snapshot;
            Add(Mesh.ProcIndexBuffer.Num());
            for (uint32 Index : Mesh.ProcIndexBuffer)
            {
                const auto& V = Mesh.ProcVertexBuffer[Index];
                Add(V.Position); Add(V.Normal); Add(V.UV0);
            }
        }
    }
    // Old pages emitted the internal faces of fitted glass. Include its
    // neighbours even for full-detail pages, without evicting opaque pages.
    if (Input.GlassBorder)
    {
        const auto& Border = *Input.GlassBorder;
        if (!Border.Shapes.IsEmpty() || !Border.Cells.IsEmpty() || Keys.ContainsByPredicate([&](const auto& K)
            {
                return Input.Regions.FindChecked(K).Shapes.ContainsByPredicate([](const auto& S)
                    { return UArchitectBlockWorld::IsTranslucentSurface(S.Material); });
            }))
        {
            constexpr int32 GlassSkinVersion = 1;
            Add(GlassSkinVersion);
            Add(Border.Cells.Num());
            for (const auto& Pair : Border.Cells)
            {
                const auto& C = Pair.Key;
                Add(C.Face); Add(C.RadiusMeters); Add(C.U); Add(C.V);
                Material(Pair.Value);
            }
            Add(Border.Shapes.Num());
            for (const auto& S : Border.Shapes)
            {
                Material(S.Material);
                Add(S.Center);
                Add(S.Snapshot->ProcIndexBuffer.Num());
                for (uint32 I : S.Snapshot->ProcIndexBuffer) Add(S.Snapshot->ProcVertexBuffer[I].Position);
            }
        }
    }
    if (Full) return Hash.Finalize();
    // Only face occupancy outside the parent affects its output. The
    // snapshot inserts neighbours in deterministic traversal order.
    const auto Root = Parent(Keys[0]);
    for (const auto& Pair : Input.Cells)
    {
        if (Parent(Pair.Value.Key) == Root) continue;
        const auto& C = Pair.Key;
        Add(C.Face); Add(C.RadiusMeters); Add(C.U); Add(C.V);
        if (UArchitectBlockWorld::IsTranslucentSurface(Pair.Value.Material)) Material(Pair.Value.Material);
    }
    return Hash.Finalize();
}

bool FArchitectPageStream::Encode(const FBatch& Batch, const FBlake3Hash& Id, TArray<uint8>& Bytes)
{
    // Local disposable format. Store only body-local inputs to projection.
    Bytes.Reset();
    if (Batch.Bytes() > MaxFile || Batch.Sections.Num() > 1024) return false;
    FMemoryWriter Writer(Bytes);
    auto Key = Id;
    int32 Faces = Batch.Exposed, Quads = Batch.Quads, Sections = Batch.Sections.Num();
    uint8 Far = Batch.bDistant;
    Writer << Key << Faces << Quads << Far << Sections;
    WriteArray(Writer, Batch.Positions);
    for (const auto& S : Batch.Sections)
    {
        auto Name = S.Material.ToString();
        int32 N = S.QuadVertices;
        WriteArray(Writer,Name.GetCharArray());
        Writer << N;
        WriteArray(Writer,S.Corners);
        WriteArray(Writer,S.UV);
        WriteArray(Writer,S.Indices);
        WriteArray(Writer,S.SourceNormals);
    }
    auto Digest = FBlake3::HashBuffer(Bytes.GetData(), Bytes.Num());
    Writer << Digest;
    return !Writer.IsError() && Bytes.Num() <= MaxFile;
}

bool FArchitectPageStream::Decode(const TArray<uint8>& Bytes, const FBlake3Hash& Id, FBatch& Out)
{
    if (Bytes.Num() < 80 || Bytes.Num() > MaxFile) return false;
    const int32 Len = Bytes.Num() - sizeof(FBlake3Hash);
    const auto Sum = FBlake3::HashBuffer(Bytes.GetData(), Len);
    if (FMemory::Memcmp(Sum.GetBytes(), Bytes.GetData()+Len, sizeof(Sum))) return false;
    FMemoryReader Reader(Bytes);
    FBatch B;
    int32 Count = 0;
    uint8 Far = 0;
    FBlake3Hash Key;
    Reader << Key << B.Exposed << B.Quads << Far << Count;
    if (Key != Id || Count < 0 || Count > 1024 || Far > 1 || B.Exposed < 0 || B.Quads < 0 ||
        !ReadArray(Reader, B.Positions)) return false;
    for (const auto& P : B.Positions) if (P.ContainsNaN()) return false;
    B.bDistant = Far != 0;
    B.Sections.SetNum(Count);
    for (auto& S : B.Sections)
    {
        FString Name;
        if (!ReadArray(Reader,Name.GetCharArray()) || Name.GetCharArray().IsEmpty() ||
            Name.GetCharArray().Last() != 0) return false;
        Reader << S.QuadVertices;
        if (Reader.IsError() || Name.IsEmpty() || Name.Len() >= NAME_SIZE ||
            !ReadArray(Reader,S.Corners) || !ReadArray(Reader,S.UV) ||
            !ReadArray(Reader,S.Indices) || !ReadArray(Reader,S.SourceNormals)) return false;
        S.Material = FName(*Name);
        const int32 N = S.Corners.Num(), Q = S.QuadVertices;
        if (Q < 0 || Q > N || Q%4 || (N-Q)%3 || S.SourceNormals.Num()!=N-Q ||
            S.UV.Num()!=N || S.Indices.Num()!=Q/4*6+N-Q) return false;
        for (int32 I : S.Corners) if (!B.Positions.IsValidIndex(I)) return false;
        for (int32 I : S.Indices) if (!S.Corners.IsValidIndex(I)) return false;
        for (const auto& V : S.UV) if (V.ContainsNaN()) return false;
        for (const auto& V : S.SourceNormals) if (V.ContainsNaN()) return false;
    }
    if (Reader.IsError() || Reader.Tell()!=Len) return false;
    Out = MoveTemp(B);
    return true;
}

namespace
{
TUniquePtr<FArchitectPageStream::FResult> LoadPage(FArchitectRegions& Input, const TArray<FIntVector>& Children,
    const FString& Directory)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Architect_ReadOrBuildPage);
    auto Result = MakeUnique<FArchitectPageStream::FResult>();
    Input.ExpandRuns();
    const auto Id = FArchitectPageStream::Signature(Input,Children);
    const FString Path = Directory / (LexToString(Id) + TEXT(".page"));
    auto& Files = IFileManager::Get();
    TArray<uint8> Bytes;
    const int64 Size = Files.FileSize(*Path);
    if (Size > 0 && Size <= MaxFile && FFileHelper::LoadFileToArray(Bytes,*Path) &&
        FArchitectPageStream::Decode(Bytes,Id,Result->Batch))
    {
        Result->bHit = true;
        Result->Batch.Children = Children;
        Result->Batch.SurfaceKey = Id;
        return Result;
    }
    Result->Batch.Children = Children;
    Result->Batch.SurfaceKey = Id;
    const double Start = FPlatformTime::Seconds();
    Input.Build(Result->Batch);
    Result->BuildMs = (FPlatformTime::Seconds()-Start)*1000.;
    if (FArchitectPageStream::Encode(Result->Batch,Id,Bytes))
    {
        Files.MakeDirectory(*Directory,true);
        const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
        Result->bSaved = FFileHelper::SaveArrayToFile(Bytes,*Temp) && Files.Move(*Path,*Temp,true);
        if (!Result->bSaved) Files.Delete(*Temp);
    }
    return Result;
}
}

void FArchitectPageStream::RequestSource(const FIntVector& Key)
{
    if (auto* Target = Targets.Find(Key))
    {
        Target->bDirty = true;
        bPending = true;
    }
}

bool FArchitectPageStream::NeedsTick() const
{
    return bPending || PageLimit != FMath::Max(1,MaxPages.GetValueOnGameThread()) ||
        CornerLimit != FMath::Max(1,MaxCorners.GetValueOnGameThread()) ||
        SectionLimit != FMath::Max(1,MaxSections.GetValueOnGameThread());
}

bool FArchitectPageStream::CanPublishEdits() const
{
    for (const auto& K : Edited)
    {
        const auto* T = Targets.Find(K);
        if (T && T->bDirty && !Staged.Contains(K)) return false;
    }
    return true;
}

void FArchitectPageStream::Tick(FArchitectRegions& Data, bool bChanged)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Architect_StreamPages);
    // A Gateway reply can land between UpdateResidency and the render view.
    // An unclassified child is not an empty page. Defer the target swap and
    // any completed jobs until UpdateResidency publishes the complete set.
    // That pass marks Data.bChanged when it clears the last dirty child.
    for (const auto& Pair : Data.Regions)
        if (Pair.Value.bResidencyDirty) return;
    PageLimit = FMath::Max(1,MaxPages.GetValueOnGameThread());
    CornerLimit = FMath::Max(1,MaxCorners.GetValueOnGameThread());
    SectionLimit = FMath::Max(1,MaxSections.GetValueOnGameThread());

    if (bChanged)
    {
        TMap<FIntVector,FTarget> Next;
        for (auto& Pair : Data.Regions)
        {
            auto& Child = Pair.Value;
            auto& Target = Next.FindOrAdd(Parent(Pair.Key));
            if (Target.Children.IsEmpty()) Target.bDirty = false;
            Target.Children.Add(Pair.Key);
            Target.DistanceSq = FMath::Min(Target.DistanceSq,Child.DistanceSq);
            if (Child.Detail != EDetail::Distant && Target.Detail == EDetail::Distant)
                Target.Detail = EDetail::Surface;
            if (Child.Detail == EDetail::Full && Child.Shapes.ContainsByPredicate(
                [](const auto& Shape){return Shape.SphereOrigin.IsSet();}))
                Target.Detail = EDetail::Full;
            Target.bDirty |= Child.bDirty;
            Child.bDirty = false;
        }
        for (auto& Pair : Next)
        {
            auto& T = Pair.Value;
            // One input for native Nanite at every distance. Moving the player
            // should not regenerate a differently simplified source mesh.
            if (bNativeHierarchy) T.Detail = EDetail::Full;
            const auto* Before = Targets.Find(Pair.Key);
            if (!T.bDirty && Before && Before->Children == T.Children && Before->Detail == T.Detail)
            {
                T.Serial = Before->Serial;
                T.Corners = Before->Corners;
                T.Sections = Before->Sections;
                T.bDirty = Before->bDirty;
                T.bLimited = Before->bLimited;
            }
            else
            {
                T.Serial = ++Serial;
                T.bDirty = true;
                // Retain the previous surface until the replacement is ready.
                if (const auto* Current = Data.Batches.Find(Pair.Key))
                {
                    T.Corners = Current->Corners();
                    T.Sections = Current->Sections.Num();
                }
            }
        }
        for (auto It = Staged.CreateIterator(); It; ++It)
        {
            const auto* New = Next.Find(It.Key());
            if (!New || New->Serial != Targets.FindChecked(It.Key()).Serial)
            {
                It.RemoveCurrent();
                ++Stale;
            }
        }
        Targets = MoveTemp(Next);
        Targets.GenerateKeyArray(Order);
        Order.Sort([&](const auto& A, const auto& B)
        {
            const double L = Targets.FindChecked(A).DistanceSq, R = Targets.FindChecked(B).DistanceSq;
            return L != R ? L < R : A.X != B.X ? A.X < B.X : A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z;
        });
    }

    // Consume at most two results. Account for the replacement before
    // installation so a newly loaded near page can displace an older far one.
    TArray<TPair<FIntVector,TUniquePtr<FResult>>> Ready;
    int32 Consumed = 0;
    for (int32 I = Jobs.Num()-1; I >= 0 && Consumed < MaxPerFrame; --I)
    {
        auto& Job = Jobs[I];
        if (!Job.Work.IsReady()) continue;
        auto Result = Job.Work.Consume();
        ++Consumed;
        auto* T = Targets.Find(Job.Key);
        if (T && T->Serial == Job.Serial)
        {
            T->Corners = Result->Batch.Corners();
            T->Sections = Result->Batch.Sections.Num();
            Hits += Result->bHit;
            Misses += !Result->bHit;
            Writes += Result->bSaved;
            PeakBuildMs = FMath::Max(PeakBuildMs,Result->BuildMs);
            if (Edited.Contains(Job.Key)) Staged.Add(Job.Key,MoveTemp(Result));
            else Ready.Emplace(Job.Key,MoveTemp(Result));
        }
        else ++Stale;
        Jobs.RemoveAtSwap(I);
    }
    int32 Pages = PageLimit, Corners = CornerLimit, Sections = SectionLimit;
    Deferred = 0;
    for (const auto& K : Order)
    {
        auto& T = Targets.FindChecked(K);
        // A body-space anchor already has full native geometry. Don't spend
        // a source slot (or hit disk) just because the camera moved closer.
        if (const auto* B = Data.Batches.Find(K); B && B->bRootOnly && B->bBodySpace)
        {
            const bool bInstalled = bNativeHierarchy && B->Mesh.IsValid() &&
                (B->Mesh->ComponentHasTag(TEXT("ArchitectNaniteReady")) ||
                 B->Mesh->ComponentHasTag(TEXT("ArchitectTranslucentOnly")));
            if (!bInstalled) T.bDirty = true;
            else if (!T.bDirty) { T.bSelected = false; continue; }
        }
        T.bSelected = Pages > 0 && T.Corners <= Corners && T.Sections <= Sections;
        if (!T.bSelected) { ++Deferred; continue; }
        --Pages;
        Corners -= T.Corners;
        Sections -= T.Sections;
    }
    // Each page culls faces against its neighbours. Putting just one new
    // page on screen can remove the old face before the new face exists.
    // Keep the installed editions (including a page becoming empty) until
    // all required snapshots can be presented in this game frame.
    // If travel removes a page from admission, it must not keep local edits
    // waiting for a job the scheduler cannot start. Keep at most MaxJobs
    // additional native sources, matching the ordinary staging budget.
    int32 Extra = 0;
    for (auto It = Edited.CreateIterator(); It; ++It)
    {
        const auto* T = Targets.Find(*It);
        if (!T || T->bSelected) continue;
        if (bNativeHierarchy && !T->bLimited && Extra < MaxJobs) { ++Extra; continue; }
        Staged.Remove(*It);
        It.RemoveCurrent();
    }
    int32 Staging = 0;
    bool bWaiting = false;
    for (auto It = Data.Batches.CreateIterator(); It; ++It)
    {
        auto* T = Targets.Find(It.Key());
        if (Edited.Contains(It.Key())) continue;
        if (T && T->bSelected)
        {
            T->bLimited = false;
            if (It.Value().bRootOnly) T->bDirty = true;
            continue;
        }
        if (T && bNativeHierarchy && It.Value().Positions.IsEmpty() && !T->bDirty) continue;
        if (T && bNativeHierarchy && It.Value().Mesh.IsValid())
        {
            auto& B = It.Value();
            if (B.bRootOnly) continue;
            auto* Mesh = B.Mesh.Get();
            if (!T->bDirty && (Mesh->ComponentHasTag(TEXT("ArchitectNaniteReady")) ||
                Mesh->ComponentHasTag(TEXT("ArchitectTranslucentOnly"))))
            {
                // Only retire an installed page. Preserve its registered
                // transform anchor, identity and separately owned colliders.
                // Glass still draws from the projected procedural section.
                // Release only the opaque sections superseded by Nanite.
                if (!Mesh->IsVisible()) Mesh->ClearAllMeshSections();
                else
                    for (int32 I=0; I<Mesh->GetNumSections(); ++I)
                        if (!Mesh->IsMeshSectionVisible(I)) Mesh->ClearMeshSection(I);
                B.ReleaseSource();
                ++Evictions;
                continue;
            }
            if (!Mesh->ComponentHasTag(TEXT("ArchitectNaniteLimited")))
            {
                if (!T->bDirty) ++Staging;
                bWaiting = true;
                continue;
            }
            // Do not turn an encoding/admission failure into a visible hole.
            // Charge this procedural source against staging and stop further
            // admissions at the limit. A successful retry releases it.
            T->bLimited = true;
            ++Staging;
            bWaiting = true;
            continue;
        }
        if (auto* Mesh = It.Value().Mesh.Get()) Mesh->DestroyComponent();
        if (T) T->bDirty = true;
        It.RemoveCurrent();
        ++Evictions;
    }
    // Reserve all staging slots together before spending any on unrelated
    // completions. Ordinary non-native eviction has no visible distant page.
    int32 Required = 0;
    for (const auto& Pair : Staged)
        if (bNativeHierarchy && !Targets.FindChecked(Pair.Key).bSelected) ++Required;
    if (!Edited.IsEmpty() && CanPublishEdits() && Staging+Required <= MaxJobs)
    {
        UE_LOG(LogTemp, Verbose, TEXT("Architect seam publish pages=%d ready=%d"),Edited.Num(),Staged.Num());
        for (const auto& K : Edited)
        {
            if (Targets.Contains(K)) continue;
            if (auto* B = Data.Batches.Find(K))
            {
                if (auto* Mesh = B->Mesh.Get()) Mesh->DestroyComponent();
                Data.Batches.Remove(K);
                ++Evictions;
            }
        }
        for (auto& Pair : Staged) Ready.EmplaceAt(0,Pair.Key,MoveTemp(Pair.Value));
        Edited.Reset();
        Staged.Reset();
    }
    for (auto& Pair : Ready)
    {
        auto& T = Targets.FindChecked(Pair.Key);
        if (!T.bSelected && (!bNativeHierarchy || Staging>=MaxJobs)) { T.bDirty = true; continue; }
        if (!T.bSelected) { ++Staging; bWaiting=true; }
        auto& B = Data.Batches.FindOrAdd(Pair.Key);
        if (bNativeHierarchy && B.bBodySpace && B.Mesh.IsValid() && !B.bDirty &&
            (!B.bRootOnly || B.Mesh->ComponentHasTag(TEXT("ArchitectNaniteReady")) ||
                B.Mesh->ComponentHasTag(TEXT("ArchitectTranslucentOnly"))) &&
            B.SurfaceKey == Pair.Value->Batch.SurfaceKey)
        {
            // An exact checkout may replace a run. Preserve the component,
            // its installed hierarchy and any in-flight work for this key.
            B.Children = MoveTemp(Pair.Value->Batch.Children);
            T.bDirty = false;
            continue;
        }
        Pair.Value->Batch.Mesh = B.Mesh;
        B = MoveTemp(Pair.Value->Batch);
        B.bDirty = true;
        T.bDirty = false;
    }
    int32 Started = 0;
    bPending = !Jobs.IsEmpty() || bWaiting || !Edited.IsEmpty();
    const double Until = FPlatformTime::Seconds()+.001;
    for (const auto& K : Order)
    {
        auto& T = Targets.FindChecked(K);
        if (!T.bDirty || Staged.Contains(K)) continue;
        if (!T.bSelected && (!bNativeHierarchy || T.bLimited || Staging+Jobs.Num()>=MaxJobs)) continue;
        bPending = true;
        if (Started >= MaxPerFrame || Jobs.Num() >= MaxJobs || FPlatformTime::Seconds() > Until) break;
        if (Jobs.ContainsByPredicate([&](const FJob& Job){ return Job.Key == K; })) continue;
        auto Input = MakeUnique<FArchitectRegions>();
        if (!Data.Snapshot(T.Children,T.Detail,*Input)) continue;
        const auto Directory = FPaths::ProjectSavedDir() / TEXT("Architect/Geometry");
        Jobs.Add(FJob{K,T.Serial,Async(EAsyncExecution::ThreadPool,
            [Input=MoveTemp(Input),Keys=T.Children,Directory](){ return LoadPage(*Input,Keys,Directory); })});
        ++Started;
    }
}

FString FArchitectPageStream::Stats(const FArchitectRegions& Data) const
{
    int32 Corners = 0, Far = 0, Sections = 0, Roots = 0;
    int64 Bytes = 0;
    for (const auto& Pair : Data.Batches)
    {
        Corners += Pair.Value.Corners();
        Roots += Pair.Value.bRootOnly;
        Far += Pair.Value.bDistant;
        Sections += Pair.Value.Sections.Num();
        Bytes += Pair.Value.Bytes();
    }
    return FString::Printf(TEXT(" pages=%d/%d horizon=%d pending=%d jobs=%d deferred=%d hits=%d misses=%d writes=%d stale=%d evicted=%d cpuBytes=%lld corners=%d/%d parts=%d/%d cap=%d peakBuildMs=%.3f"),
        Data.Batches.Num(),Targets.Num(),Far,int32(bPending),Jobs.Num(),Deferred,Hits,Misses,Writes,Stale,
        Evictions,Bytes,Corners,CornerLimit,Sections,SectionLimit,PageLimit,PeakBuildMs)
        + FString::Printf(TEXT(" sourcePages=%d rootsOnly=%d hierarchy=%d"),Data.Batches.Num()-Roots,Roots,int32(bNativeHierarchy));
}
