#pragma once
#include "FrameRoute.h"

namespace FrameRoute
{
    Choice Selected();
    bool Confirm();
    bool ConfirmLate();
    bool Install(void (*update)());
    void Report(const char* phase);
}
