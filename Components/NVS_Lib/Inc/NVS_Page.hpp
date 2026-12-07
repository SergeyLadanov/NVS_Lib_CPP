#pragma once

#include "NVS_Config.h"

namespace NVS_Page
{
// Copied between flash bytes and a local object. Never overlay a page with this type.
#pragma pack(push, 1)
struct Header_t {
    NVS_Tag_t StartTag;
    uint32_t Number;
    NVS_State_t Reserved;
    NVS_State_t State;
};
#pragma pack(pop)
}
