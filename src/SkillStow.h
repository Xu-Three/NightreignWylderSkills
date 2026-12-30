#pragma once

namespace SkillStow
{
    // 动作事件可从其他线程到达，只通知开播和结束，不碰场景对象。
    void HookClip(bool playing);
    void Begin(bool both);
    void Tick();
    void Reset();
}
