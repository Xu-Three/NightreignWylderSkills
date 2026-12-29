#pragma once

namespace FrameRoute
{
    bool Install(void (*update)());
    void Begin();
    void Stop();
    void Pulse(bool empty);
    void Report(const char* phase);
}
