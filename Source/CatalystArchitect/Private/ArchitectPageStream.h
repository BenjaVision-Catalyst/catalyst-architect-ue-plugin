#pragma once

#include "ArchitectRegions.h"
#include "Async/Future.h"

struct FArchitectPageStream
{
    using FBatch = FArchitectRegions::FBatch;
    using EDetail = FArchitectRegions::EDetail;
    struct FTarget
    {
        TArray<FIntVector> Children;
        double DistanceSq = TNumericLimits<double>::Max();
        EDetail Detail = EDetail::Distant;
        uint64 Serial = 0;
        int32 Corners = 0, Sections = 0;
        bool bDirty = true, bSelected = false, bLimited = false;
    };
    struct FResult
    {
        FBatch Batch;
        bool bHit = false, bSaved = false;
        double BuildMs = 0.;
    };
    struct FJob
    {
        FIntVector Key;
        uint64 Serial;
        TFuture<TUniquePtr<FResult>> Work;
    };

    TMap<FIntVector, FTarget> Targets;
    // Only live seam edits participate. Initial checkout and movement keep
    // their normal independent page scheduling and residency budgets.
    TSet<FIntVector> Edited;
    TMap<FIntVector, TUniquePtr<FResult>> Staged;
    bool CanPublishEdits() const;
    TArray<FJob> Jobs;
    TArray<FVector> Priorities;
    TArray<FIntVector> Order;
    uint64 Serial = 0;
    int32 Hits = 0, Misses = 0, Writes = 0, Stale = 0, Evictions = 0, Deferred = 0;
    int32 PageLimit = 0, CornerLimit = 0, SectionLimit = 0;
    double PeakBuildMs = 0.;
    bool bPending = false;
    bool bNativeHierarchy = false;
    // Native roots stay on their transform anchors when a CPU source is retired.
    void RequestSource(const FIntVector& Key);
    bool NeedsTick() const;
    void Tick(FArchitectRegions& Data, bool bChanged);
    FString Stats(const FArchitectRegions& Data) const;

    static FBlake3Hash Signature(const FArchitectRegions& Input, const TArray<FIntVector>& Keys);
    static bool Encode(const FBatch& Batch, const FBlake3Hash& Id, TArray<uint8>& Bytes);
    static bool Decode(const TArray<uint8>& Bytes, const FBlake3Hash& Id, FBatch& Out);
};
