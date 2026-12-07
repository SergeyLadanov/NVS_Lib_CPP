#pragma once

#include "NVS_Config.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace NVS_Cell
{
constexpr auto STATE_ERASED = static_cast<NVS_State_t>(NVS_CONF_ERASED_STATE_VALUE);
constexpr auto STATE_VALID = static_cast<NVS_State_t>(NVS_CONF_VALID_STATE_VALUE);
constexpr auto STATE_RELEASED = static_cast<NVS_State_t>(NVS_CONF_RELEASED_STATE_VALUE);
constexpr auto TAG_START = static_cast<NVS_Tag_t>(NVS_CONF_TAG_START_VALUE);

// Numeric tags and field offsets are part of the existing flash format.
enum NVS_DataType : uint8_t {
    TYPE_FLOAT = 1, TYPE_INT8, TYPE_INT16, TYPE_INT32, TYPE_INT64,
    TYPE_UINT8, TYPE_UINT16, TYPE_UINT32, TYPE_UINT64, TYPE_BOOL, TYPE_DOUBLE, TYPE_ARRAY
};

static_assert(NVS_CONF_MAXSIZE_OF_CELL_VALUES == 2 || NVS_CONF_MAXSIZE_OF_CELL_VALUES == 4 ||
              NVS_CONF_MAXSIZE_OF_CELL_VALUES == 8);
static_assert(std::is_unsigned_v<NVS_State_t>);
#if NVS_CONF_USE_STRING_KEY
static_assert(NVS_CONF_KEY_SIZE > 0);
#endif

#pragma pack(push, 1)
struct Header_t {
    NVS_Tag_t StartTag;
#if NVS_CONF_USE_STRING_KEY
    char Key[NVS_CONF_KEY_SIZE];
#else
    NVS_Key_t Key;
#endif
    uint8_t BlockCount;
    uint8_t Type;
    std::array<uint8_t, NVS_CONF_MAXSIZE_OF_CELL_VALUES> Value;
};
#pragma pack(pop)

static_assert(sizeof(Header_t) % sizeof(NVS_State_t) == 0);
constexpr std::size_t MEMORY_CELL_SIZE = sizeof(Header_t) + sizeof(NVS_State_t);
static_assert(NVS_CONF_MAXBINARYCELLS_COUNT >= 0 && NVS_CONF_MAXBINARYCELLS_COUNT <= 253);
constexpr std::size_t MAX_BINARY_BYTES = NVS_CONF_MAXBINARYCELLS_COUNT * MEMORY_CELL_SIZE;
static_assert(MAX_BINARY_BYTES <= std::numeric_limits<uint16_t>::max());

template<class T> inline constexpr uint8_t type_tag = 0;
template<> inline constexpr auto type_tag<float> = TYPE_FLOAT;
template<> inline constexpr auto type_tag<int8_t> = TYPE_INT8;
template<> inline constexpr auto type_tag<int16_t> = TYPE_INT16;
template<> inline constexpr auto type_tag<int32_t> = TYPE_INT32;
template<> inline constexpr auto type_tag<int64_t> = TYPE_INT64;
template<> inline constexpr auto type_tag<uint8_t> = TYPE_UINT8;
template<> inline constexpr auto type_tag<uint16_t> = TYPE_UINT16;
template<> inline constexpr auto type_tag<uint32_t> = TYPE_UINT32;
template<> inline constexpr auto type_tag<uint64_t> = TYPE_UINT64;
template<> inline constexpr auto type_tag<bool> = TYPE_BOOL;
template<> inline constexpr auto type_tag<double> = TYPE_DOUBLE;

template<class T>
concept Scalar = type_tag<T> != 0 && sizeof(T) <= NVS_CONF_MAXSIZE_OF_CELL_VALUES;

} // namespace NVS_Cell
