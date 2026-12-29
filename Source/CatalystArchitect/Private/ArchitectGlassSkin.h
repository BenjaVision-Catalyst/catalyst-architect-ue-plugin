#pragma once

#include "CoreMinimal.h"

// Body-space presentation only. A face may meet several differently
// triangulated pieces, some of which belong to a neighbouring render page.
class FArchitectGlassSkin
{
public:
    struct FVertex
    {
        FVector P, N;
        FVector2D UV;
    };
    struct FTriangle { FVertex V[3]; };
    void Add(FName Material, const FTriangle& Triangle, bool bBorder);
    void Emit(TFunctionRef<void(FName, const FTriangle&)> Output) const;

private:
    struct FFace
    {
        FName Material;
        FTriangle Triangle;
        FVector Normal;
        FBox Bounds;
        bool bBorder;
    };
    TArray<FFace> Faces;
    TMap<FIntVector,TArray<int32>> Bins;
};
