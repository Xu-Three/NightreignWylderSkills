#pragma once
// 可选空中转向的进程内接口。只在数据载入时同步交换，跨模块不传递 C++ 对象所有权。
#include <stdint.h>
#include <stdbool.h>

#define NWS_AIR_MESSAGE 0x4E574101u
typedef struct {
    float x, y, body;
    float moveX, moveY;
} NWSAirView;

typedef struct {
    uint32_t version;
    uint32_t size;
    void* (*player)(void);
    bool (*view)(void* actor, NWSAirView* out);
    void (*begin)(void* actor);
} NWSAirInterface;

#ifdef __cplusplus
static_assert(sizeof(NWSAirInterface) == 32 && sizeof(NWSAirView) == 20);
namespace AirInterface { void Install(); }
#endif
