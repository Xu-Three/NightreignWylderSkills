#pragma once

namespace SkillStow
{
    // 动作把左右手的装备骨沿自身手骨坐标移到角色下方 1500。
    // 距离按骨架局部空间取样，融合刚开始和即将回手时留少量滞回。
    struct Track
    {
        enum Phase { idle, waiting, away };
        enum Change { keep, attach, detach };
        Phase phase{ idle };
        float elapsed{};

        void Arm()
        {
            if (phase == idle) phase = waiting;
            elapsed = 0.f;
        }

        Change Step(float dt, float squaredDistance)
        {
            if (phase == idle) return keep;
            elapsed += dt;
            if (elapsed > 6.f || !(squaredDistance >= 0.f) ||
                (phase == waiting && elapsed > 1.6f) ||
                (phase == away && squaredDistance < 90.f * 90.f)) {
                phase = idle;
                return detach;
            }
            if (phase == waiting && squaredDistance >= 165.f * 165.f) {
                phase = away;
                return attach;
            }
            return keep;
        }
    };
}
