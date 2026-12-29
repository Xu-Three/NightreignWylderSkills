#include "FrameProbe.h"

namespace FrameRoute
{
    void Stats::Log(const char* phase) const
    {
        logger::info("[帧诊断] {}，累计入队 {}，其中空输入 {}，合并 {}，失效 {}，累计更新 {}",
            phase, queued.load(), empty.load(), merged.load(), stale.load(), updates.load());
    }
}
