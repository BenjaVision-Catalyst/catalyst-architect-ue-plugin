#if WITH_DEV_AUTOMATION_TESTS
#include "ArchitectBlockWorld.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectBlocksTest, "Catalyst.Architect.Blocks.StockPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FArchitectBlocksTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Blocks = World->GetSubsystem<UArchitectBlockWorld>();
    auto* Planet = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Architect is installed in the world"), Blocks)
        || !TestNotNull(TEXT("Planet actor"), Planet))
    {
        return false;
    }

    TestEqual(TEXT("The 1 m core has one address"), FArchitectCell::At(FVector(10., -10., 0.)).RadiusMeters, 0);
    TestEqual(TEXT("1000 m resolution"), FArchitectCell::Resolution(1000), 2048);
    TestEqual(TEXT("A radial transition doubles angular resolution"), FArchitectCell::Resolution(1366), 4096);
    const FArchitectCell Lower = FArchitectCell::At(FVector(136550., 1., 1.));
    const FArchitectCell Upper = FArchitectCell::At(FVector(136650., 1., 1.));
    TestTrue(TEXT("The upper cell shares the parent's radial boundary"),
        Lower.Point(Lower.U, Lower.V, 136600.).Equals(Upper.Point(Upper.U, Upper.V, 136600.)));
    TestEqual(TEXT("Stacking advances one radial course"), Upper.RadiusMeters - Lower.RadiusMeters, 1);

    const FGuid Refused = FGuid::NewGuid();
    const FGuid Sandstone = FGuid::NewGuid();
    const FGuid Granite = FGuid::NewGuid();
    if (!TestTrue(TEXT("Sandstone material resolves and creates a reservation"),
        Blocks->Reserve(*Planet, FTransform::Identity, Lower, TEXT("SandstoneBlock"), Refused)))
    {
        return false;
    }
    TestFalse(TEXT("An awaiting debit locks the target cell"),
        Blocks->Reserve(*Planet, FTransform::Identity, Lower, TEXT("GraniteBlock"), Granite));
    Blocks->Finish(Refused, false);
    TestFalse(TEXT("A refused debit releases the cell"), Blocks->IsOccupied(*Planet, Lower));
    TestTrue(TEXT("The cell can be reserved again"),
        Blocks->Reserve(*Planet, FTransform::Identity, Lower, TEXT("SandstoneBlock"), Sandstone));
    Blocks->Finish(Sandstone, true);
    TestTrue(TEXT("A confirmed debit occupies the cell"), Blocks->IsOccupied(*Planet, Lower));

    FHitResult Hit;
    const FVector Origin = Lower.Center().GetSafeNormal() * 136610.;
    const FVector End = Lower.Center();
    TestTrue(TEXT("Confirmed sandstone blocks trace as solid"),
        World->LineTraceSingleByChannel(Hit, Origin, End, ECC_Visibility) && Blocks->IsPlacedBlock(Hit.GetActor(), *Planet));
    TestTrue(TEXT("Granite material resolves for the cell above"),
        Blocks->Reserve(*Planet, FTransform::Identity, Upper, TEXT("GraniteBlock"), Granite));
    Blocks->Finish(Granite, true);
    TestTrue(TEXT("Confirmed granite occupies the cell above"), Blocks->IsOccupied(*Planet, Upper));
    return true;
}
#endif
