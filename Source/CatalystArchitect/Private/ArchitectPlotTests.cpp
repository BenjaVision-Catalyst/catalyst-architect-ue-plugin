#if WITH_DEV_AUTOMATION_TESTS
#include "ArchitectBlockWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectPlotTest, "Catalyst.Architect.Plots.Contacts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectPlotTest::RunTest(const FString&)
{
    using FCell = FArchitectCell;
    using EEdge = EArchitectPlotEdge;
    const FCell Core{};
    TestFalse(TEXT("The core is spherical"), Core.PlotCorners().IsSet());
    TestFalse(TEXT("No plot below the core"), Core.PlotBelow().IsSet());
    TestFalse(TEXT("No lateral core neighbour"), Core.PlotNeighbour(EEdge::PositiveU).IsSet());
    TSet<FCell> First;
    Core.PlotsAbove([&](const FCell& A) { First.Add(A); });
    TestEqual(TEXT("First band"), First.Num(), 6);
    for (const FCell& A : First)
    {
        TestTrue(TEXT("First band begins at radius 5"), A == FCell{A.Face,5,0,0});
        TSet<FCell> Second;
        A.PlotsAbove([&](const FCell& B) { Second.Add(B); });
        TestEqual(TEXT("Two subdivisions within first band"), Second.Num(), 16);
    }
    const FCell Last{4,1372,1807,2431};
    TestTrue(TEXT("Fine cell retains coarse footprint"), Last.PlotAnchor() == FCell{4,1365,896,1208});
    TestTrue(TEXT("Adjacent fine column"), FCell{4,1366,1808,2431}.PlotAnchor() == FCell{4,1365,904,1208});
    TestTrue(TEXT("V1211 upper slot"), FCell{4,1327,901,1211}.PlotAnchor() == FCell{4,1325,896,1208});
    TestTrue(TEXT("V1207 to V1208"), FCell{4,1326,901,1207}.PlotNeighbour(EEdge::PositiveV)
        == FCell{4,1325,896,1208});

    // GT addressAtX:y:z: followed by plotAnchorFor: on the exact twelve
    // edge midpoints and eight three-face ties at radius 1326.5 metres.
    const FIntVector Expected[] = {
        {1,2040,0}, {1,2040,1024}, {1,2040,2040}, {1,1024,0}, {1,1024,2040},
        {1,0,0}, {1,0,1024}, {1,0,2040}, {3,1024,0}, {3,1024,2040},
        {2,1024,0}, {2,1024,2040}, {0,0,0}, {0,0,1024}, {0,0,2040},
        {0,1024,0}, {0,1024,2040}, {0,2040,0}, {0,2040,1024}, {0,2040,2040}};
    int32 Index = 0;
    for (int32 X = -1; X <= 1; ++X)
        for (int32 Y = -1; Y <= 1; ++Y)
            for (int32 Z = -1; Z <= 1; ++Z)
            {
                const FVector Ray(X,Y,Z);
                if (Ray.SizeSquared() <= 1.) continue;
                const auto& P = Expected[Index++];
                const auto A = FCell::At(Ray.GetSafeNormal() * 132650.).PlotAnchor();
                TestTrue(*FString::Printf(TEXT("GT seam %d,%d,%d"), X,Y,Z), A == FCell{P.X,1325,P.Y,P.Z});
            }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectPlotParityTest, "Catalyst.Architect.Plots.GTParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectPlotParityTest::RunTest(const FString&)
{
    using FCell = FArchitectCell;
    using EEdge = EArchitectPlotEdge;
    constexpr EEdge Edges[] = {EEdge::PositiveU, EEdge::NegativeU, EEdge::PositiveV, EEdge::NegativeV};
    FString Rows;
    TSet<FCell> Seen;
    TSet<FCell> Anchors;
    const auto Emit = [&](const FCell& C)
    {
        Rows.Appendf(TEXT("%d %d %d %d "), C.Face, C.RadiusMeters, C.U, C.V);
    };
    const auto Visit = [&](const FCell& C)
    {
        if (Seen.Contains(C)) return;
        Seen.Add(C);
        const FCell A = C.PlotAnchor();
        const bool bCheckGeometry = A.RadiusMeters && !Anchors.Contains(A);
        if (bCheckGeometry) Anchors.Add(A);
        if (FCell::At(C.Center()) != C || A.PlotAnchor() != A)
            AddError(FString::Printf(TEXT("Round trip failed at %d %d %d %d"), C.Face,C.RadiusMeters,C.U,C.V));
        Emit(C);
        Emit(A);
        if (const auto Below = C.PlotBelow()) Emit(*Below);
        else Rows += TEXT("-1 ");
        for (EEdge Edge : Edges)
        {
            if (const auto Next = C.PlotNeighbour(Edge))
            {
                Emit(*Next);
                bool bReverse = false;
                for (EEdge Back : Edges) bReverse |= Next->PlotNeighbour(Back) == A;
                if (!bReverse || *Next == A) AddError(TEXT("Lateral plot contact is not reciprocal"));
                if (bCheckGeometry)
                {
                    const auto Here = A.PlotCorners();
                    const auto There = Next->PlotCorners();
                    int32 Shared = 0;
                    if (Here && There)
                        for (const FVector& P : *Here)
                            for (const FVector& Q : *There)
                                if (P.Equals(Q, 0.0001)) ++Shared;
                    if (Shared != 4) AddError(TEXT("Adjacent plots must share four corners"));
                }
            }
            else Rows += TEXT("-1 ");
        }
        C.PlotsAbove([&](const FCell& Above)
        {
            Emit(Above);
            if (Above.PlotBelow() != A) AddError(TEXT("Upper contact has the wrong parent"));
        });
        Rows.AppendChar('\n');
    };

    // First integer radius with 3r >= 2n. Cover both sides of every
    // dyadic split through the placement limit, plus band and fixture edges.
    TArray<int32> Radii{4,5,12,13,1326,1327,1364,1365,1372,1373,100000000};
    for (int32 N = 2; N < FCell::Resolution(100000000); N *= 2)
    {
        const int32 Split = (2 * N + 2) / 3;
        TestEqual(TEXT("Before split"), FCell::Resolution(Split - 1), N);
        TestEqual(TEXT("After split"), FCell::Resolution(Split), 2 * N);
        Radii.AddUnique(Split - 1);
        Radii.AddUnique(Split);
    }
    Radii.Sort();
    Visit(FCell{});
    for (int32 R : Radii)
    {
        const int32 N = FCell::Resolution(R);
        TArray<int32> Along{0,1,7,8,N/3,N/2-1,N/2,N-9,N-8,N-2,N-1};
        Along.Sort();
        for (int32 Face = 0; Face < 6; ++Face)
            for (int32 I : Along)
            {
                if (I < 0 || I >= N) continue;
                Visit({Face,R,0,I});
                Visit({Face,R,N-1,I});
                Visit({Face,R,I,0});
                Visit({Face,R,I,N-1});
                Visit({Face,R,I,N-1-I});
            }
    }
    for (int32 R : {1326,1327})
        for (int32 V : {1207,1208,1211}) Visit({4,R,901,V});

    // Reference from BVCArchitectPlanetGrid f350967. Keep a compact regression
    // check and allow a full byte comparison on a fresh live GT export.
    TestEqual(TEXT("Unique cells"), Seen.Num(), 17155);
    TestEqual(TEXT("Distinct shell plots"), Anchors.Num(), 4700);
    FTCHARToUTF8 Bytes(*Rows);
    TestEqual(TEXT("GT contact transcript"), FCrc::MemCrc32(Bytes.Get(), Bytes.Length()), 0x508882cdu);
    if (FParse::Param(FCommandLine::Get(), TEXT("ArchitectPlotReference")))
    {
        FString Reference;
        const FString Path = FPaths::ProjectSavedDir() / TEXT("Verification/architect-gt-plots.txt");
        if (!FFileHelper::LoadFileToString(Reference, *Path))
        {
            AddError(TEXT("Missing GT reference"));
            return false;
        }
        if (Rows != Reference)
        {
            int32 Offset = 0;
            while (Offset < FMath::Min(Reference.Len(), Rows.Len()) && Rows[Offset] == Reference[Offset]) ++Offset;
            AddError(FString::Printf(TEXT("Plot mismatch at %d, GT %.100s UE %.100s"),
                Offset, *Reference.Mid(Offset), *Rows.Mid(Offset)));
        }
        else AddInfo(FString::Printf(TEXT("Matched live GT for %d cells across %d radii"), Seen.Num(), Radii.Num()));

        TArray<FString> Geometry;
        const FString CornerPath = FPaths::ProjectSavedDir() / TEXT("Verification/architect-gt-corners.txt");
        if (!FFileHelper::LoadFileToStringArray(Geometry, *CornerPath))
        {
            AddError(TEXT("Missing GT corner reference"));
            return false;
        }
        double WorstCm = 0.;
        for (const FString& Line : Geometry)
        {
            TArray<FString> Values;
            Line.ParseIntoArrayWS(Values);
            if (Values.Num() != 28)
            {
                AddError(TEXT("Expected an anchor and eight GT corner triples"));
                return false;
            }
            const FCell Anchor{FCString::Atoi(*Values[0]), FCString::Atoi(*Values[1]),
                FCString::Atoi(*Values[2]), FCString::Atoi(*Values[3])};
            if (!Anchors.Remove(Anchor))
            {
                AddError(TEXT("Unexpected or repeated GT anchor"));
                return false;
            }
            const auto Corners = Anchor.PlotCorners();
            if (!TestTrue(TEXT("Shell has corners"), Corners.IsSet())) return false;
            for (int32 I = 0; I < 24; ++I)
            {
                double Expected;
                if (!LexTryParseString(Expected, *Values[I + 4]) || !FMath::IsFinite(Expected))
                {
                    AddError(TEXT("Invalid GT coordinate"));
                    return false;
                }
                WorstCm = FMath::Max(WorstCm, FMath::Abs((*Corners)[I / 3][I % 3] - Expected));
            }
        }
        TestTrue(TEXT("GT covers every shell plot"), Anchors.IsEmpty());
        AddInfo(FString::Printf(TEXT("Compared %d corners, maximum component error %.12f cm"),
            Geometry.Num() * 8, WorstCm));
        TestTrue(TEXT("GT corners within one micrometre"), WorstCm <= 0.0001);
    }
    return true;
}
#endif
