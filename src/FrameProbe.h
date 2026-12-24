#pragma once
#include "FrameRoute.h"
#include <string>

namespace FrameRoute
{
    // 只用于判断原调用是否已经交给外部代码。前序入口永远由游戏原位调用。
    bool ExternalCode(Address address);
    std::string Describe(Address address);
}
