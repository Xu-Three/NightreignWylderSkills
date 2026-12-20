#include "RuntimeLayout.h"
#include <cstring>
#include <hde64.h>

namespace RuntimeLayout
{
    Address Find(Point point, Build build, std::span<const std::uint8_t> code, Address start, Address target)
    {
        const auto index = static_cast<std::size_t>(point);
        if (build == Build::Unknown || index >= calls.size() || !start || !target ||
            code.empty() || code.size() > 0x2000) return 0;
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
        // 主帧在主循环尾部。1.6 / 1.7 的参考位置分别为 C26 / C38，允许小版本调整。
        if (build != Build::SE && point == Point::Frame && code.size() - offset > 0x60) return 0;
        return match;
    }
}
