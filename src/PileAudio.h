#pragma once

// 机械轨由实际生效的装具驱动。爆炸、地火和钩爪均由原有路径管理。
namespace PileAudio
{
    void Install();
    void Reset(bool inGame);
    void Tick();
}
