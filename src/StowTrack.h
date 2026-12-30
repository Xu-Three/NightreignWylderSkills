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
        float elapsed{}, clipTime{};
        bool moving{}, inherited{};

        void Arm()
        {
            inherited = phase == away;
            if (!inherited) phase = waiting;
            moving = false;
            elapsed = clipTime = 0.f;
        }

        Change Step(float dt, float squaredDistance, bool hookClip = false)
        {
            if (phase == idle) return keep;
            elapsed += dt;
            // 某些双持姿势会固定左手装备骨。只在收到本发真实开播后补齐原动作
            // 2.35 - 0.30 秒的收纳区间。只要骨轨已接管，就完全跟随实际回手。
            if (hookClip) clipTime += dt;
            const bool shifted = squaredDistance >= 165.f * 165.f;
            if (shifted) moving = true;
            const bool clip = !moving && hookClip && clipTime < 2.05f;
            if (shifted || clip || elapsed > .25f) inherited = false;
            if (elapsed > 6.f || !(squaredDistance >= 0.f) ||
                (phase == waiting && elapsed > 1.6f) ||
                (phase == away && !inherited && !clip && squaredDistance < 90.f * 90.f)) {
                phase = idle;
                return detach;
            }
            if (phase == waiting && (shifted || clip)) {
                phase = away;
                return attach;
            }
            return keep;
        }
    };
}
