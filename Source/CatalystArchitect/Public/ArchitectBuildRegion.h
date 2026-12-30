#pragma once

#include "ArchitectBlockWorld.h"
#include "GameFramework/Actor.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "ArchitectBuildRegion.generated.h"

USTRUCT()
struct CATALYSTARCHITECT_API FArchitectAddress
{
    GENERATED_BODY()

    UPROPERTY()
    FArchitectCell Cell;
    UPROPERTY()
    FArchitectCircleTarget Circle;
    UPROPERTY()
    FArchitectSurveyCellGrid SurveyGrid;
    UPROPERTY()
    int32 FixtureDepth = INDEX_NONE;
    UPROPERTY()
    int32 FixtureAxis = INDEX_NONE;
    UPROPERTY()
    int32 FixtureJamb = INDEX_NONE;
    // A queued fit may keep the same anchor while its footprint changes.
    UPROPERTY()
    TArray<FArchitectCell> FixtureCells;

    static FArchitectAddress FromTarget(const FArchitectBlockTarget& Target);
    FArchitectBlockTarget ToTarget() const;
    bool Matches(const FArchitectBlockTarget& Target) const;
};

/** A committed piece. Only clipped pieces carry surface data. */
USTRUCT()
struct FArchitectPiece : public FFastArraySerializerItem
{
    GENERATED_BODY()

    UPROPERTY()
    FGuid Id;
    UPROPERTY()
    FName Definition;
    UPROPERTY()
    FArchitectAddress Address;
    UPROPERTY()
    TArray<FVector3f> CutVertices;
    UPROPERTY()
    TArray<FVector3f> CutNormals;
    UPROPERTY()
    TArray<FVector2f> CutUV;
    UPROPERTY()
    int32 GlassCorners = 0;
    UPROPERTY()
    FName FrameMaterial;
};

class AArchitectBuildRegion;

USTRUCT()
struct FArchitectPieces : public FFastArraySerializer
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<FArchitectPiece> Items;

    AArchitectBuildRegion* Region = nullptr;

    bool NetDeltaSerialize(FNetDeltaSerializeInfo& Parameters)
    {
        return FastArrayDeltaSerialize<FArchitectPiece, FArchitectPieces>(Items, Parameters, *this);
    }

    void PostReplicatedReceive(const FPostReplicatedReceiveParameters& Parameters);
};

template<> struct TStructOpsTypeTraits<FArchitectPieces> : TStructOpsTypeTraitsBase2<FArchitectPieces>
{
    enum { WithNetDeltaSerializer = true };
};

USTRUCT()
struct FArchitectRegionFrame
{
    GENERATED_BODY()

    UPROPERTY()
    TObjectPtr<AActor> Planet;
    UPROPERTY()
    FTransform BodyRelativeToActor;
};

/** One replication channel for a spatial group of bricks. */
UCLASS(NotPlaceable)
class AArchitectBuildRegion final : public AActor
{
    GENERATED_BODY()

public:
    AArchitectBuildRegion();
    void SetFrame(AActor& Planet, const FTransform& PlanetFrame);
    void AddPiece(FArchitectPiece Piece);
    void Reconcile();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& Out) const override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    UFUNCTION()
    void OnRep_Frame();

    UPROPERTY(ReplicatedUsing=OnRep_Frame)
    FArchitectRegionFrame Frame;
    UPROPERTY(Replicated)
    FArchitectPieces Pieces;

    struct FReplica
    {
        FArchitectBlockTarget Target;
        TWeakObjectPtr<AActor> Actor;
    };
    TMap<FGuid, FReplica> LocalPieces;
};
