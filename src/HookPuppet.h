#pragma once
// 取出膛点 → 发布轨迹 → 重新收集特效 → HookRope 解算 → 在同一次主线程更新中写入。
// NWS_PHead 始终是拴绳端；长节 NWS_PRope 和短节 NWS_DockRope 共用一条中心线。
namespace HookPuppet
{
    bool Install();
    void Reset();
    bool ReadLaunchPoint(RE::PlayerCharacter* player, std::uint32_t serial, RE::NiPoint3& out, bool requireFlight);
}
