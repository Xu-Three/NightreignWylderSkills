#include "HookPull.h"
#include "RuntimeLayout.h"
#include "PhysicsChain.h"
#include "HookMotion.h"
#include "Carry.h"
#include "HookAttackGuard.h"
#include "Settings.h"

#include <xmmintrin.h>

namespace HookPull
{
    namespace
    {
        using HookMotion::Clock;
        using HookMotion::kUnitsPerHavok;
        using HookMotion::State;

        // 滑行时长随初速缩放（T = fLandSlideTime × clamp(v0/600, 0.25, 1)）
        constexpr float kSlideScaleRef = 600.0f;
        constexpr float kSlideMinScale = 0.25f;

        State              g_state;
        std::mutex         g_lock;
        std::atomic<bool>  g_active{ false };
        // 由空中 / 起跳状态物理模拟钩子维护的「是否离地」标志。
        //   不读 bInJumpState（0.4.1 实测 BfcoJumpStop 会清掉再置位，注入阶段会闪烁），
        //   这个标志每个物理步都由实际状态更新，供 HookAim 判定空中施放。
        std::atomic<bool>  g_airborne{ false };
        std::atomic<bool>  g_airDiagLogged{ false };   // 每次拉拽只打一条空中速度来源日志
        // 自本发施放以来是否落地过（不要求拉拽已 active，覆盖「落地早于出膛 / Begin」）
        std::atomic<bool>  g_castLanded{ false };

        using SetLinearVelocityFn = void (*)(RE::bhkCharacterController*, const RE::hkVector4&);
        using SimulateFn = void (*)(RE::bhkCharacterState*, RE::bhkCharacterController*);
        PhysicsChain::Slots slots{};
        bool publishGround{};
        std::atomic<PhysicsChain::Mode> mode{ PhysicsChain::Mode{} };

        float Seconds(Clock::time_point a_from)
        {
            return std::chrono::duration<float>(Clock::now() - a_from).count();
        }

        void EndLocked(const char* a_why)
        {
            if (!g_state.active) {
                return;
            }
            const auto serial = g_state.serial;
            const auto elapsed = Seconds(g_state.start);
            // 4.11.0/4.11.1：只接管「空中施放 + 落地过」这一发；4.11.2 加时长缩放与极短行程补足。
            const float last = std::sqrt(g_state.slideVX * g_state.slideVX + g_state.slideVY * g_state.slideVY) * kUnitsPerHavok;
            const bool  okCast = Settings::landSlide && g_state.wasAir && g_state.landed && !g_state.slide && !g_state.jump;
            float vx = g_state.slideVX, vy = g_state.slideVY;   // Havok 单位/s
            float v0 = last;                                     // 单位/s
            bool  floored = false;
            // 朝下扎地 / 极短行程时几乎没有速度可衔接，补一个最小启动速度；
            //   方向优先取拉拽末速度，零矢量时用拉拽目标方向、再兜底玩家朝向；只写水平速度。
            if (okCast && Settings::landSlideFloor && v0 < Settings::landSlideFloorSpeed &&
                g_state.travel < Settings::landSlideFloorTravel) {
                RE::NiPoint3 dir{ vx, vy, 0.0f };
                const float n = dir.Length();
                if (n > 1e-6f) {
                    dir = dir / n;
                } else {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    const auto pos = player ? player->GetPosition() : RE::NiPoint3{};
                    RE::NiPoint3 d{ g_state.target.x - pos.x, g_state.target.y - pos.y, 0.0f };
                    const float dn = d.Length();
                    if (dn > 1e-6f) {
                        dir = d / dn;
                    } else if (player) {
                        const float yaw = player->GetAngleZ();
                        dir = { std::sin(yaw), std::cos(yaw), 0.0f };
                    } else {
                        dir = { 0.0f, 1.0f, 0.0f };
                    }
                }
                vx = dir.x * Settings::landSlideFloorSpeed / kUnitsPerHavok;
                vy = dir.y * Settings::landSlideFloorSpeed / kUnitsPerHavok;
                v0 = Settings::landSlideFloorSpeed;
                floored = true;
            }
            if (okCast && v0 >= Settings::landSlideMinSpeed) {
                // 低速发短促滑行，避免把 0.5 s 的强制速度写入变成操作发黏
                g_state.slideTime = Settings::landSlideTime * std::clamp(v0 / kSlideScaleRef, kSlideMinScale, 1.0f);
                g_state.slideVX = vx;
                g_state.slideVY = vy;
                g_state.slide = true;
                g_state.slideStart = Clock::now();
                g_state.slideFrom = v0;
                g_state.lastLog = g_state.slideStart;
                if (Settings::hookLog) {
                    logger::info("[拉拽 #{}] 落地滑行：从 {:.0f} 单位/s 线性衰减（{:.2f} s）{}，衔接 {}",
                        serial, v0, g_state.slideTime, floored ? "（补足）" : "", a_why);
                }
                return;   // 保持 g_active=true，由 Apply 的 slide 分支继续写水平速度
            }
            g_state.active = false;
            g_active.store(false, std::memory_order_relaxed);
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 结束：{}（剪辑开始后 {:.2f} s）", serial, a_why, elapsed);
            }
        }
    }

    void Begin(RE::PlayerCharacter* a_player, const HookAim::Shot& a_shot, bool a_castAirborne)
    {
        if (!mode.load().pull || !a_player || !a_shot.serial) {
            return;
        }
        // 定稿：钩爪没命中场景或目标时不位移（地面同样生效）。
        //   人仍按原有跳跃 / 重力惯性运动，只是不被钩爪拉，不是定格。
        if (!a_shot.hit) {
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 未命中（停在空中）：不位移，保留原物理惯性", a_shot.serial);
            }
            return;
        }
        auto* cc = a_player->GetCharController();
        if (!cc) {
            return;
        }
        g_airDiagLogged.store(false, std::memory_order_relaxed);

        const auto pos = a_player->GetPosition();
        const auto anchor = a_shot.anchor;
        float dx = anchor.x - pos.x;
        float dy = anchor.y - pos.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 1.0f) {
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 钩点水平距离 {:.0f}，不拉", a_shot.serial, len);
            }
            return;
        }
        const float ux = dx / len, uy = dy / len;
        // 钩点水平距离小于停距时（空中朝下看、钩点几乎在脚下），原本「钩点 − 100」
        //   会把目标算到角色身后、把人反向拉走。这里把停距缩到水平距离的一半，
        //   保证始终是朝钩点方向的小幅水平位移，不会倒退。
        const float stop = a_shot.freeGround ? len - HookRange::Distance(len, Settings::range) :
            (std::min)(Settings::pullStopBefore, len * 0.5f);
        RE::NiPoint3 target{ anchor.x - ux * stop, anchor.y - uy * stop, pos.z };
        const float tx = target.x - pos.x, ty = target.y - pos.y;
        const float travel = std::sqrt(tx * tx + ty * ty);
        // 只有地面自由钩缩短近程停顿。锁敌与空中保持原时间轴。
        const float hitAt = a_shot.launch + a_shot.tEnd + 0.02f;
        const float startAt = a_shot.freeGround ?
            HookRange::TerrainStart(Settings::terrainPullStart, Settings::pullStart, a_shot.launch, a_shot.tEnd) :
            (std::max)(Settings::pullStart, (std::min)(hitAt, 0.90f));
        // 用时按行程估算（短距离快拉、长距离不超过动作的前冲段），再由 fPullEnd 封顶
        const float travelTime = a_shot.freeGround ?
            HookRange::Duration(travel, Settings::pullMinTime, Settings::pullMaxTime, Settings::pullSpeedNominal) :
            std::clamp(travel / Settings::pullSpeedNominal, Settings::pullMinTime, Settings::pullMaxTime);
        const float endAt = (std::max)(startAt + 0.1f, (std::min)(Settings::pullEnd, startAt + travelTime));

        {
            std::lock_guard l(g_lock);
            if (g_state.active && g_state.serial == a_shot.serial) {
                return;
            }
            g_state = State{};
            g_state.active = true;
            g_state.serial = a_shot.serial;
            // 施放瞬间（ResolveTarget）的 airborne，不在出膛帧才采 IsInAir()；
            //   landed 同时读「自本发施放以来落地过」全局标志，覆盖落地早于 Begin 的情形。
            g_state.ground = a_shot.freeGround;
            g_state.dirX = ux;
            g_state.dirY = uy;
            g_state.wasAir = a_castAirborne;
            g_state.landed = g_castLanded.load(std::memory_order_relaxed);
            g_state.start = a_shot.start;
            g_state.target = target;
            g_state.controller = cc;
            g_state.startAt = startAt;
            g_state.endAt = endAt;
            g_state.speedMax = Settings::pullSpeedMax;
            g_state.arrive = Settings::pullArrive;
            g_state.travel = travel;   // 补足冲量只用于极短行程（朝下扎地）
            g_state.lastLog = Clock::now();
            g_active.store(true, std::memory_order_relaxed);
        }
        Carry::Cancel("钩爪拉拽接管");   // 拉拽期间水平速度只由 HookPull 写
        if (Settings::hookLog) {
            logger::info("[拉拽 #{}] 开始：钩点 ({:.0f}, {:.0f}, {:.0f})，{}；目标 ({:.0f}, {:.0f}, {:.0f})，水平行程 {:.0f}，"
                         "剪辑 {:.2f}~{:.2f} s，最大 {:.0f} 单位/s",
                a_shot.serial, anchor.x, anchor.y, anchor.z, a_shot.hit ? "命中" : "未命中（空中钩点）",
                target.x, target.y, target.z, travel, startAt, endAt, Settings::pullSpeedMax);
        }
    }

    void End(const char* a_why)
    {
        std::lock_guard l(g_lock);
        EndLocked(a_why);
    }

    namespace
    {
        // NWS_HookJumpGo 时进入钩爪跳水平交接。即使自拉已提前到达目标（active=false），
        // 也从当前控制器水平速度开始过渡，保证钩爪跳始终有前冲。
        bool BeginJump()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* cc = player ? player->GetCharController() : nullptr;
            if (!player || !cc) {
                return false;
            }
            RE::hkVector4 v;
            cc->GetLinearVelocityImpl(v);
            const float hx = v.quad.m128_f32[0], hy = v.quad.m128_f32[1];
            const float from = std::sqrt(hx * hx + hy * hy) * kUnitsPerHavok;
            const float yaw = player->GetAngleZ();
            const auto now = Clock::now();
            std::uint32_t serial = HookAim::CurrentSerial();
            bool dirFromTarget = false;
            float dirDevDeg = 0.0f;
            float jumpSpeed = Settings::jumpForwardSpeed;
            {
                std::lock_guard l(g_lock);
                // 记录交接前的拉拽状态（下面会把 active 置 true / State{} 会清 target）
                const bool hadPull = g_state.active;
                if (g_state.ground && g_state.serial == serial)
                    jumpSpeed = HookRange::Jump(from, jumpSpeed);
                const RE::NiPoint3 pullTarget = g_state.target;
                if (!g_state.active) {
                    g_state = State{};
                    g_state.serial = serial;
                    g_state.start = now;
                } else {
                    serial = g_state.serial;
                }
                g_state.controller = cc;
                g_state.active = true;
                g_state.slide = false;   // 钩爪跳交接优先于落地滑行
                g_state.jump = true;
                g_state.jumpStart = now;
                g_state.jumpFrom = from;
                g_state.jumpSpeed = jumpSpeed;
                g_state.jumpBlend = Settings::jumpBlendTime;
                g_state.jumpUntil = Settings::jumpHandoffTime;
                // 空中钩爪命中派生钩爪跳时，交接方向对齐钩点前 100 的目标点，
                //   避免角色沿 GO 时刻 yaw 冲、钩索却指向 3D 判定钩点的斜拖；速度曲线与 0.45 s 时长不变。
                float dx = std::sin(yaw), dy = std::cos(yaw);
                if (Settings::jumpDeriveDirection && hadPull && g_state.wasAir) {
                    const auto p = player->GetPosition();
                    const float tx = pullTarget.x - p.x, ty = pullTarget.y - p.y;
                    const float n = std::sqrt(tx * tx + ty * ty);
                    if (n > 1e-3f) {
                        dx = tx / n;
                        dy = ty / n;
                        dirFromTarget = true;
                    }
                }
                g_state.jumpDirX = dx;
                g_state.jumpDirY = dy;
                const float dot = dx * std::sin(yaw) + dy * std::cos(yaw);
                dirDevDeg = std::acos(std::clamp(dot, -1.0f, 1.0f)) * 57.29578f;
                g_state.lastLog = now;
                g_active.store(true, std::memory_order_relaxed);
            }
            Carry::Cancel("钩爪跳交接接管");
            if (Settings::hookLog) {
                logger::info("[拉拽 #{}] 钩爪跳交接：{:.0f} → {:.0f} 单位/s（{:.3f} s），保持到 {:.2f} s，方向 {}（与朝向差 {:.1f}°）",
                    serial, from, jumpSpeed, Settings::jumpBlendTime, Settings::jumpHandoffTime,
                    dirFromTarget ? "钩点" : "玩家朝向", dirDevDeg);
            }
            return true;
        }
    }

    void OnGraphEvent(std::string_view tag)
    {
        if (tag == "NWS_HookJumpGo"sv) {
            if (!Settings::jumpHandoff || !mode.load().pull) End("NWS_HookJumpGo");
            else if (!BeginJump()) End("钩爪跳交接失败");
            return;
        }
        if (!g_active.load(std::memory_order_relaxed) || tag == "NWS_HookPullStart"sv) return;
        const auto& events = Settings::pullEndEvents;
        const auto event = std::find(events.begin(), events.end(), tag);
        if (event == events.end()) return;

        std::lock_guard l(g_lock);
        // 动作自身的 attackStop 不能中断已经交接的跳跃或滑行。
        if (tag == "attackStop"sv && (g_state.jump || g_state.slide)) return;
        EndLocked(event->c_str());
    }

    namespace
    {
        void Apply(RE::bhkCharacterController* cc, RE::hkVector4& velocity)
        {
            if (!g_active.load(std::memory_order_relaxed)) return;
            // 一个物理步只锁一次。结束判定、水平速度与峰值采样必须属于同一发。
            std::lock_guard l(g_lock);
            auto& state = g_state;
            if (!state.active || state.controller != cc) return;
            const auto now = Clock::now();
            RE::NiPoint3 position{};
            auto* player = state.jump || state.slide ? nullptr : RE::PlayerCharacter::GetSingleton();
            if (player) position = player->GetPosition();
            const auto step = state.Evaluate(now, player ? &position : nullptr);
            if (step.stop) {
                EndLocked(step.stop);
                return;
            }
            float* q = velocity.quad.m128_f32;
            q[0] = step.x;
            q[1] = step.y;
            if (!Settings::hookLog || (!state.jump && !state.slide && step.time < state.startAt)) return;
            const float interval = state.jump || state.slide ? .2f : .25f;
            if (std::chrono::duration<float>(now - state.lastLog).count() < interval) return;
            state.lastLog = now;
            if (state.jump || state.slide) {
                logger::info("[拉拽 #{}] {} {:.2f} s：水平 {:.0f} 单位/s（引擎竖直 {:.0f}）",
                    state.serial, state.jump ? "钩爪跳交接" : "落地滑行", step.time, step.speed, q[2] * kUnitsPerHavok);
            } else {
                logger::info("[拉拽 #{}] {:.2f} s：距目标 {:.0f}，写入 {:.0f} 单位/s（引擎竖直 {:.0f}）",
                    state.serial, step.time, step.distance, step.speed, q[2] * kUnitsPerHavok);
            }
        }

        template <std::size_t I>
        void VelocityHook(RE::bhkCharacterController* cc, const RE::hkVector4& velocity)
        {
            RE::hkVector4 v;
            v.quad = velocity.quad;
            if (mode.load().pull && !PhysicsChain::Dispatch<I>::busy) Apply(cc, v);
            PhysicsChain::Dispatch<I>::template Call<SetLinearVelocityFn>(slots[I], cc, v);
        }

        // 空中、起跳各只写一次槽。前一个插件先算，随后处理惯性，最后交给自拉。
        void AirHookCommon(RE::bhkCharacterController* a_cc, const char* a_state)
        {
            const bool wasAir = g_airborne.exchange(true, std::memory_order_relaxed);
            if (!wasAir && Settings::airDiag && Settings::hookLog) {
                logger::info("[空中] 进入{}状态（物理步），钩爪自拉只写水平速度", a_state);
            }
            if (!g_active.load(std::memory_order_relaxed)) {
                return;
            }
            RE::hkVector4 v;
            v.quad = a_cc->outVelocity.quad;
            Apply(a_cc, v);
            a_cc->outVelocity.quad = v.quad;
            if (Settings::airDiag && Settings::hookLog &&
                !g_airDiagLogged.exchange(true, std::memory_order_relaxed)) {
                logger::info("[空中] {}状态水平速度由 HookPull 写入（Carry 惯性 / 引擎竖直保留）", a_state);
            }
        }

        // 地面状态算完本步速度后再做水平速度兜底。
        void GroundHook(RE::bhkCharacterController* a_cc)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            bool landed = false;
            if (a_cc && player && player->GetCharController() == a_cc) {
                landed = g_airborne.exchange(false, std::memory_order_relaxed);
                if (landed && Settings::airDiag && Settings::hookLog) {
                    logger::info("[空中] 落地：回到地面状态（离地标志清除）");
                }
            }
            if (landed) {
                // 不要求 g_state.active —— 落地早于出膛 / Begin 时也要记下
                g_castLanded.store(true, std::memory_order_relaxed);
                HookAttackGuard::OnLanding();   // 保护「落地立刻再射」不被攻击守卫仲裁
                std::lock_guard l(g_lock);
                if (g_state.active && !g_state.jump) {
                    g_state.landed = true;   // 拉拽活跃期间落地（4.11.0 原有路径）
                }
            }
            if (!g_active.load(std::memory_order_relaxed)) {
                return;
            }
            if (!a_cc || !player || player->GetCharController() != a_cc) {
                return;
            }
            RE::hkVector4 v;
            v.quad = a_cc->outVelocity.quad;
            Apply(a_cc, v);
            a_cc->outVelocity.quad = v.quad;
        }
        template <std::size_t I>
        void Simulate(RE::bhkCharacterState* state, RE::bhkCharacterController* cc)
        {
            if (!PhysicsChain::Dispatch<I>::template Call<SimulateFn>(slots[I], state, cc)) return;
            const auto active = mode.load();
            if constexpr (I == 2) {
                if (active.pull) GroundHook(cc);
            } else {
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!cc || !player || player->GetCharController() != cc) return;
                if (active.carry) Carry::AfterAir(cc);
                if (active.pull) AirHookCommon(cc, I == 3 ? "空中" : "起跳");
            }
        }
    }

    void PublishGround()
    {
        // 自愿接入的地面转发协议 NWG1。只在 1.5.97 的已知原版前序下通知，
        // 不请求接管，不在这里改槽位。对端必须再核对本体、槽、模块及当前函数。
        if (!publishGround || !GetModuleHandleW(L"WylderGSLayers.dll")) return;
        const auto& slot = slots[2];
        using PhysicsChain::Address;
        const auto entry = reinterpret_cast<Address>(&Simulate<2>);
        if (!slot.cell || !slot.original || slot.previous != slot.original ||
            std::atomic_ref<Address>(*slot.cell).load() != entry) return;
        // 版本、地面槽地址、原版函数、本插件同签名且转发一次的入口。消息同步传递。
        std::array<Address, 4> record{ 1, reinterpret_cast<Address>(slot.cell), slot.original, entry };
        auto* messages = SKSE::GetMessagingInterface();
        if (messages && messages->Dispatch(0x4E574731u, record.data(), sizeof(record), "WylderGSLayers"))
            logger::info("[共存] 已向大剑动作库提供地面转发信息 NWG1");
    }

    void Install(std::uint32_t runtime)
    {
        using PhysicsChain::Address;
        const auto build = RuntimeLayout::Select(runtime);
        const PhysicsChain::Mode requested{ Settings::enabled, Settings::pullEnabled };
        const PhysicsChain::Hooks hooks{
            reinterpret_cast<Address>(&VelocityHook<0>), reinterpret_cast<Address>(&VelocityHook<1>),
            reinterpret_cast<Address>(&Simulate<2>), reinterpret_cast<Address>(&Simulate<3>),
            reinterpret_cast<Address>(&Simulate<4>)
        };
        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (requested.pull || (requested.carry && i >= 3)) RuntimeLayout::InspectPhysics(i, build, slots[i]);
        }
        const auto active = PhysicsChain::Install(slots, hooks, requested);
        mode.store(active);
        publishGround = active.pull && build == RuntimeLayout::Build::SE;
        constexpr const char* names[]{ "代理速度", "刚体速度", "地面", "空中", "起跳" };
        for (std::size_t i = 0; i < slots.size(); ++i) {
            const auto& s = slots[i];
            const auto& row = RuntimeLayout::physics[i];
            if (s.error) {
                logger::warn("[兼容] {} 物理虚表 {} 槽 {}，原目标 {}，当前 {}，{}",
                    names[i], row.table.Id(build), row.slot, row.callee.Id(build),
                    s.owner.empty() ? "未识别" : s.owner.c_str(), s.error);
            } else if (!s.owner.empty()) {
                logger::info("[兼容] {} 物理虚表 {} 槽 {}，前序 {}，{}",
                    names[i], row.table.Id(build), row.slot, s.owner,
                    (active.pull || (i >= 3 && active.carry)) ? "已串接" : "保留原入口");
            }
        }
        if (requested.pull && !active.pull)
            logger::warn("[兼容] 停用自拉、钩爪跳速度交接和滑行，离地判定改读角色控制器");
        if (requested.carry && !active.carry)
            logger::warn("[兼容] 停用空中惯性和桩柱上冲，保留空中选招与伤害");
        logger::info("[兼容] 物理状态：自拉={}，惯性={}", active.pull, active.carry);
    }

    bool CarryActive() { return mode.load().carry; }

    bool IsInAir()
    {
        if (mode.load().pull) return g_airborne.load(std::memory_order_relaxed);
        // 无完整物理步监听时不能使用永远为假的缓存，也不读 BFCO 会短暂清除的动画变量。
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cc = player ? player->GetCharController() : nullptr;
        if (!cc) return false;
        const auto state = cc->context.currentState;
        return state == RE::hkpCharacterStateType::kInAir || state == RE::hkpCharacterStateType::kJumping;
    }

    void OnCast()
    {
        // 追加时立即撤掉上一发的运动所有权，不经 EndLocked 再开落地滑行。
        std::lock_guard l(g_lock);
        g_state = {};
        g_active = false;
        g_castLanded.store(false, std::memory_order_relaxed);
    }

    void Reset()
    {
        // 读档是硬重置。走正常收招路径可能给旧控制器再续一段落地滑行。
        std::lock_guard l(g_lock);
        g_state = {};
        g_active = false;
        g_airborne = false;
        g_castLanded = false;
        g_airDiagLogged = false;
    }
}
