#pragma once

#include "ArchitectSurvey.h"

class UCanvas;

namespace ArchitectSurveyDraw
{
/** Project converts a body-fixed point to rendered world space. */
CATALYSTARCHITECT_API void Guide(UCanvas& Canvas, const FArchitectSurveyGuide& Survey,
    TFunctionRef<FVector(const FVector&)> Project, bool bLive, const FVector* MountPoint = nullptr);

CATALYSTARCHITECT_API void Radial(UCanvas& Canvas, FVector2D Reticle, const FArchitectSurveySession& Survey);
}
