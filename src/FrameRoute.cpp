#include "FrameRoute.h"

namespace FrameRoute
{
    namespace
    {
        Address Relative(Bytes code, Address start, std::size_t operand)
        {
            std::int32_t distance{};
            std::memcpy(&distance, code.data() + operand, sizeof(distance));
            return start + operand + sizeof(distance) + distance;
        }

        bool Unique(Bytes code, Address start, std::size_t expected, Address target)
        {
            if (!target || Direct(code, start, expected) != target) return false;
            for (std::size_t i = 0; i + 5 <= code.size(); ++i) {
                if (i != expected && Direct(code, start, i) == target) return false;
            }
            return true;
        }

        // 21400 读取 TLS 索引并清空当前线程状态，不读取调用者参数。
        bool ClearsThreadState(Bytes c)
        {
            return c.size() == 0x34 && c[0] == 0x8B && c[1] == 0x0D &&
                c[6] == 0x65 && c[7] == 0x48 && c[8] == 0x8B && c[9] == 0x04 &&
                c[0x13] == 0x33 && c[0x14] == 0xC9 && c[0x33] == 0xC3;
        }

        // 100571 只接收 RCX 中的对象，递增该对象的 DWORD 计数后返回。
        bool Counts(Bytes c)
        {
            return c.size() == 7 && c[0] == 0xFF && c[1] == 0x81 && c[2] == 0xC8 &&
                !c[3] && !c[4] && !c[5] && c[6] == 0xC3;
        }
    }

    Address Direct(Bytes code, Address start, std::size_t offset)
    {
        if (offset > code.size() || code.size() - offset < 5 || code[offset] != 0xE8) return 0;
        return Relative(code, start, offset + 1);
    }

    Choice Alternate(RuntimeLayout::Build build, Bytes code, Address start, Address original,
                     const Neighbors& n)
    {
        // 三次连续调用、读取同一全局对象、末次调用、函数收尾。只处理主帧被改向的情形，
        // 不为模糊匹配、原调用重复或不认识的指令布局放行。
        if (build != RuntimeLayout::Build::SE || !start || !original || code.size() != 0x764 ||
            code[mainOffset-10] != 0xE8 || code[clearOffset] != 0xE8 || code[countOffset] != 0xE8 ||
            code[mainOffset+5] != 0x48 || code[mainOffset+6] != 0x8B || code[mainOffset+7] != 0x0D ||
            !n.context || Relative(code, start, mainOffset+8) != n.context ||
            code[countOffset+5] != 0x48 || code[countOffset+6] != 0x8B ||
            code[countOffset+10] != 0x48 || code[countOffset+11] != 0x83 ||
            code[code.size()-2] != 0x5F || code.back() != 0xC3) return {};
        const auto current = Direct(code, start, mainOffset);
        if (!current || current == original || current == n.clear || current == n.count) return {};
        for (std::size_t i = 0; i + 5 <= code.size(); ++i) {
            if (Direct(code, start, i) == original) return {};
        }
        // 优先沿用无参数的更新方式。清理返回到原主帧之间没有分支、条件判断或取参。
        if (ClearsThreadState(n.clearCode) && Unique(code, start, clearOffset, n.clear))
            return { Kind::AfterClear, start + clearOffset, n.clear };
        // 前一处也被占用时，只能在已核准的计数调用前更新，保留对象和计数次数。
        if (Counts(n.countCode) && Unique(code, start, countOffset, n.count))
            return { Kind::BeforeCount, start + countOffset, n.count };
        return {};
    }
}
