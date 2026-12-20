#include "RuntimeLayout.h"
#include <cstring>
#include <hde64.h>

namespace RuntimeLayout
{
    namespace
    {
        // 整合可能已改写主循环入口。只核对帧调用自身及紧邻的完整指令，
        // 不依赖入口到调用点之间的代码，也不追随其他插件的跳板。
        Address FrameCall(Point point, Build build, std::span<const std::uint8_t> code,
                          Address start, Address target)
        {
            const bool main = point == Point::Frame;
            const auto index = static_cast<std::size_t>(point);
            Address match = 0;
            for (std::size_t i = 10; i + 17 <= code.size(); ++i) {
                if (code[i] != 0xE8) continue;
                std::int32_t distance{};
                std::memcpy(&distance, code.data() + i + 1, sizeof(distance));
                if (start + i + 5 + distance != target) continue;
                const auto* p = code.data() + i;
                if (main) {
                    // 连续三个直接调用，随后读取全局指针并调用。
                    if (p[-10] != 0xE8 || p[-5] != 0xE8 || p[5] != 0x48 || p[6] != 0x8B ||
                        p[7] != 0x0D || p[12] != 0xE8) continue;
                } else {
                    // mov rcx,[rip+...] / call / cmp byte ptr [rip+...],0
                    if (p[-7] != 0x48 || p[-6] != 0x8B || p[-5] != 0x0D ||
                        p[5] != 0x80 || p[6] != 0x3D || p[11] != 0) continue;
                }
                if (match) return 0;
                match = start + i;
            }
            if (!match) return 0;
            const auto offset = match - start;
            if (main && code.size() - offset > 0x60) return 0;
            if (build == Build::SE && offset != calls[index].seOffset) return 0;
            if (build == Build::AE17 && offset != (main ? 0xC3D : 0x9EE)) return 0;
            return match;
        }
    }

    Address Find(Point point, Build build, std::span<const std::uint8_t> code, Address start, Address target)
    {
        const auto index = static_cast<std::size_t>(point);
        if (build == Build::Unknown || index >= calls.size() || !start || !target ||
            code.empty() || code.size() > 0x2000) return 0;
        if (point == Point::Frame || point == Point::Late)
            return FrameCall(point, build, code, start, target);
        const auto& rule = calls[index];
        Address match = 0;
        std::size_t entryEnd = 0, magnitudeEnd = 0;
        // 从函数入口沿指令边界寻找唯一的直接调用。不能把其他指令的操作数认作 E8。
        for (std::size_t i = 0; i < code.size();) {
            std::uint8_t bytes[32]{};
            const auto remaining = code.size() - i;
            std::memcpy(bytes, code.data() + i, remaining < 15 ? remaining : 15);
            hde64s decoded{};
            const auto n = hde64_disasm(bytes, &decoded);
            if (!n || n > remaining || (decoded.flags & F_ERROR)) return 0;
            if (bytes[0] == 0xB9 && n == 5) {  // mov ecx, ENTRY_POINT
                entryEnd = decoded.imm.imm32 == rule.entry ? i + n : 0;
            }
            if (decoded.opcode == 0x8D && decoded.rex_w &&
                ((decoded.modrm_mod == 1 && decoded.disp.disp8 == 0x78) ||
                 (decoded.modrm_mod == 2 && decoded.disp.disp32 == 0x78))) {
                magnitudeEnd = i + n;  // ActiveEffect::magnitude 的地址
            }
            if (bytes[0] == 0xE8 && n == 5) {
                const Address callee = start + i + n + static_cast<std::int32_t>(decoded.imm.imm32);
                if (callee == target && (!rule.entry || (entryEnd && i - entryEnd <= 32)) &&
                    (point != Point::Magnitude || (magnitudeEnd && i - magnitudeEnd <= 80))) {
                    if (match) return 0;
                    match = start + i;
                }
            }
            if (decoded.opcode == 0xE8 || (decoded.opcode == 0xFF && decoded.modrm_reg == 2)) {
                entryEnd = magnitudeEnd = 0;
            }
            i += n;
        }
        if (!match) return 0;
        const auto offset = match - start;
        if (build == Build::SE && offset != rule.seOffset) return 0;
        return match;
    }
}
