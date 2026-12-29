#pragma once

// 前一招仍占用冲刺重击或跳跃重击时，临时选用 BFCO 的独立入口。仅主线程接触玩家和图变量。
namespace SkillEntry
{
    bool Register(RE::BSScript::IVirtualMachine* vm);
    void Install(RE::TESDataHandler* data);
    void Observe(const RE::TESMagicEffectApplyEvent& event);
    void Reset();
    void Tick();

    // Papyrus 的快速判断只读提示。0 走普通入口，1 有占用，2 地面桩柱需要先退出上一记重击。
    std::int32_t Hint(RE::StaticFunctionTag*, bool air);
    bool TryAlternate(RE::StaticFunctionTag*, RE::Actor* actor, bool hook, bool air);
}
