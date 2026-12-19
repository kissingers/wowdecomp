#pragma once

#include "Engine/Source/Tempest/C2iVector.h"

// Presentation surface in pixels, independent of the currently bound render target.
C2iVector GxGetDisplaySize();
void GxSetBackBufferSize(const C2iVector& size);
