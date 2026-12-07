#include "NVS.hpp"
#include "NVS_Page.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace {
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #test); std::abort(); } } while (false)

#if NVS_CONF_USE_STRING_KEY
constexpr NVS_Key_t key = "a", other = "b", missing = "c";
#else
constexpr NVS_Key_t key = 10, other = 11, missing = 12;
#endif
using namespace NVS_Cell;
constexpr auto block = MEMORY_CELL_SIZE;
constexpr auto prefix = sizeof(NVS_Page::Header_t);
constexpr auto limit = MAX_BINARY_BYTES;

class RamFlash final : public NVS_IFlash {
public:
    unsigned erases = 0;
    std::size_t remaining = SIZE_MAX;
    bool PageErase(uint8_t *ptr, uint16_t, uint32_t size) override {
        ++erases;
        const auto written = std::min<std::size_t>(remaining, size);
        std::memset(ptr, 0xff, written);
        remaining -= written;
        return written == size;
    }
    bool WriteData(uint8_t *dst, const uint8_t *src, uint32_t size) override {
        const auto written = std::min<std::size_t>(remaining, size);
        for (std::size_t i = 0; i < written; ++i) {
            CHECK((dst[i] & src[i]) == src[i]);
            dst[i] = src[i];
        }
        remaining -= written;
        return written == size;
    }
};

template<std::size_t N, std::size_t M = N>
struct Store {
    std::array<uint8_t, N> a;
    std::array<uint8_t, M> b;
    const NVS::FlashDesc_t pages[2]{{a.data(), N, 0}, {b.data(), M, 1}};
    RamFlash driver;
    NVS nvs{driver};
    Store() {
        a.fill(0xff);
        b.fill(0xff);
        CHECK(nvs.Init(pages) == 0);
    }
};

void arraysAndTypes()
{
    Store<prefix + 6 * block + limit> s;
    std::array<uint8_t, limit + 1> input{};
    input.fill(42);
    CHECK(s.nvs.SetValue(key, std::span(input).first(limit)) == 0);
    CHECK(s.nvs.SetValue(key, input) != 0);
    std::array<uint8_t, limit> out{};
    uint16_t required{};
    if constexpr (limit > 0) {
        CHECK(s.nvs.GetArray(key, std::span(out).first(limit - 1), &required) != 0);
        CHECK(required == limit && std::ranges::all_of(out, [](auto v) { return v == 0; }));
        CHECK(!s.nvs.GetString(key));
    }
    CHECK(s.nvs.GetArray(key, out, &required) == 0 && required == limit);
    CHECK(std::ranges::all_of(out, [](auto v) { return v == 42; }));
    CHECK(s.nvs.SetValue(key, std::span<const uint8_t>{}) == 0);
    CHECK(s.nvs.GetArray(key) && s.nvs.GetArray(key)->empty());
    CHECK(!s.nvs.GetString(key));
    if constexpr (limit > 0) {
        const std::string_view text(reinterpret_cast<const char *>(input.data()), limit - 1);
        CHECK(s.nvs.SetValue(key, text) == 0 && s.nvs.GetString(key) == text);
        CHECK(s.nvs.SetValue(key, std::string_view(text.data(), limit)) != 0);
        CHECK(s.nvs.SetValue(key, "ok") == 0 && s.nvs.GetString(key) == "ok");
    }
    CHECK(s.nvs.SetValue(key, uint16_t{0x1234}) == 0);
    uint8_t small = 35;
    CHECK(s.nvs.GetValue(key, small) != 0 && small == 35);
    CHECK(s.nvs.SetValue(other, true) == 0);
    s.nvs.RemoveValue(key);
    uint16_t value{};
    bool flag{};
    CHECK(s.nvs.GetValue(key, value) != 0);
    CHECK(s.nvs.GetValue(other, flag) == 0 && flag);
}

void pageBounds()
{
    Store<prefix + 2 * block, prefix + block> s;
    CHECK(s.nvs.SetValue(key, uint16_t{1}) == 0);
    CHECK(s.nvs.SetValue(other, uint16_t{2}) == 0);
    uint16_t value{};
    CHECK(s.nvs.GetValue(missing, value) != 0);
    const auto before = s.driver.erases;
    CHECK(s.nvs.SetValue(key, uint16_t{3}) != 0);
    CHECK(s.driver.erases == before);
    CHECK(s.nvs.GetValue(key, value) == 0 && value == 1);
    s.nvs.RemoveValue(other);
    CHECK(s.nvs.SetValue(key, uint16_t{3}) == 0);
    NVS reopened(s.driver);
    CHECK(reopened.Init(s.pages) == 0 && reopened.GetValue(key, value) == 0 && value == 3);
}

template<class T>
void put(uint8_t *dst, T value) { std::memcpy(dst, &value, sizeof(value)); }

void legacyFormat()
{
    // Historical field order, independent of the new writer. Old arrays at an
    // exact block boundary occupied an extra block. A later scalar must remain visible.
    if constexpr (limit < block)
        return;
    Store<prefix + 4 * block> s;
    auto *cell = s.a.data() + prefix;
    const auto keySize = sizeof(Header_t::Key);
    const auto countAt = sizeof(NVS_Tag_t) + keySize;
    auto writeLegacyHeader = [&](uint8_t *dst, NVS_Key_t id, uint8_t count, uint8_t type, uint16_t value) {
        put(dst, TAG_START);
#if NVS_CONF_USE_STRING_KEY
        std::memcpy(dst + sizeof(NVS_Tag_t), id, std::strlen(id) + 1);
#else
        put(dst + sizeof(NVS_Tag_t), id);
#endif
        dst[countAt] = count;
        dst[countAt + 1] = type;
        put(dst + countAt + 2, value);
        put(dst + block - sizeof(NVS_State_t), STATE_VALID);
    };
    writeLegacyHeader(cell, key, 3, TYPE_ARRAY, static_cast<uint16_t>(block));
    std::fill_n(cell + block, block, uint8_t{0x22});
    writeLegacyHeader(cell + 3 * block, other, 1, TYPE_UINT16, 19);
    NVS reopened(s.driver);
    CHECK(reopened.Init(s.pages) == 0);
    auto data = reopened.GetArray(key);
    CHECK(data && data->size() == block && data->back() == 0x22);
    uint16_t scalar{};
    CHECK(reopened.GetValue(other, scalar) == 0 && scalar == 19);
}

void invalidRecords()
{
    Store<prefix + 3 * block> s;
    CHECK(s.nvs.SetValue(key, true) == 0);
    auto *cell = s.a.data() + prefix;
    cell[offsetof(Header_t, Value)] = 2;
    bool out = true;
    CHECK(s.nvs.GetValue(key, out) != 0 && out);
    const auto saved = s.a;
    const auto reject = [&] {
        const auto before = s.a;
        CHECK(s.nvs.Init(s.pages) != 0);
        CHECK(s.nvs.SetValue(other, true) != 0);
        CHECK(s.a == before);
        s.a = saved;
    };
    for (uint8_t count : {0, 4, 255}) {
        cell[offsetof(Header_t, BlockCount)] = count;
        reject();
    }
    cell[offsetof(Header_t, Type)] = TYPE_ARRAY;
    put(cell + offsetof(Header_t, Value), uint16_t{5});
    reject();
#if NVS_CONF_USE_STRING_KEY
    std::memset(cell + offsetof(Header_t, Key), 'x', sizeof(Header_t::Key));
    reject();
#endif
}

void deterministicPadding()
{
    Store<prefix + 4 * block> s;
    CHECK(s.nvs.SetValue(key, uint8_t{42}) == 0);
    auto *cell = s.a.data() + prefix;
    for (std::size_t i = 1; i < sizeof(Header_t::Value); ++i)
        CHECK(cell[offsetof(Header_t, Value) + i] == 0);
#if NVS_CONF_USE_STRING_KEY
    for (std::size_t i = 2; i < sizeof(Header_t::Key); ++i)
        CHECK(cell[offsetof(Header_t, Key) + i] == 0);
#endif
    CHECK(std::memcmp(s.a.data() + offsetof(NVS_Page::Header_t, Reserved), &STATE_ERASED,
                      sizeof(STATE_ERASED)) == 0);
    if constexpr (limit > 0) {
        std::array<uint8_t, 1> data{0xf1};
        CHECK(s.nvs.SetValue(other, data) == 0);
        auto *payload = cell + 2 * block;
        CHECK(payload[0] == data[0]);
        CHECK(std::all_of(payload + 1, payload + block, [](auto b) { return b == 0; }));
    }
}

void initialization()
{
    RamFlash driver;
    std::array<uint8_t, prefix - 1> shortPage{};
    const NVS::FlashDesc_t invalid{shortPage.data(), shortPage.size(), 0};
    NVS storage(driver, &invalid, 1);
    storage.Clear();
    CHECK(driver.erases == 0 && storage.Init() != 0);
    CHECK(storage.SetValue(key, true) != 0);

    // A mapped page need not be aligned like a native integer or structure.
    std::array<uint8_t, 1 + prefix + block> backing;
    backing.fill(0xff);
    const NVS::FlashDesc_t page{backing.data() + 1, prefix + block, 0};
    CHECK(storage.Init(&page, 1) == 0);
    CHECK(storage.SetValue(key, uint16_t{19}) == 0);
    uint16_t value{};
    CHECK(storage.GetValue(key, value) == 0 && value == 19);
    CHECK(storage.SetValue(other, true) != 0);
    CHECK(backing.front() == 0xff);
}

void rejectOccupiedRegion()
{
    Store<prefix + block> s;
    s.a.fill(0xff);
    s.b.back() = 0;
    const auto before = s.driver.erases;
    CHECK(s.nvs.Init() != 0);
    CHECK(s.driver.erases == before && s.b.back() == 0);
    CHECK(s.nvs.Clear() == 0);
    CHECK(s.nvs.Init() == 0);
}

void staleHandle()
{
    Store<prefix + 2 * block> s;
    CHECK(s.nvs.SetValue(key, uint16_t{1}) == 0);
    NVS second(s.driver);
    CHECK(second.Init(s.pages) == 0);
    CHECK(s.nvs.SetValue(other, true) == 0);
    CHECK(s.nvs.SetValue(key, uint16_t{2}) == 0);
    const auto before = s.driver.erases;
    CHECK(second.SetValue(key, uint16_t{3}) != 0);
    CHECK(second.RemoveValue(other) != 0 && second.Clear() != 0);
    CHECK(s.driver.erases == before);
    uint16_t value{};
    CHECK(second.GetValue(key, value) != 0);
    CHECK(second.Init() == 0 && second.GetValue(key, value) == 0 && value == 2);
}

void interruptedUpdate(bool rotate)
{
    if constexpr (limit < block)
        return;
    constexpr std::size_t capacity = prefix + 5 * block;
    for (std::size_t cut = 0; cut < 4 * capacity; ++cut) {
        Store<capacity> s;
        CHECK(s.nvs.SetValue(other, true) == 0);
        CHECK(s.nvs.SetValue(key, uint16_t{19}) == 0);
        if (rotate) {
            for (int i = 0; i < 3; ++i)
                CHECK(s.nvs.SetValue(key, uint16_t{19}) == 0);
        }
        NVS peer(s.driver);
        CHECK(peer.Init(s.pages) == 0);
        std::array<uint8_t, block> replacement{};
        replacement.fill(42);
        s.driver.remaining = cut;
        const auto result = s.nvs.SetValue(key, replacement);
        s.driver.remaining = SIZE_MAX;
        if (result != 0) {
            CHECK(s.nvs.SetValue(other, false) != 0);
            CHECK(s.nvs.Clear() != 0);
        }
        CHECK(s.nvs.Init() == 0);
        bool keep{};
        CHECK(s.nvs.GetValue(other, keep) == 0 && keep);
        uint16_t old{};
        auto data = s.nvs.GetArray(key);
        if (data) {
            CHECK(std::ranges::equal(*data, replacement));
            if (rotate) {
                // The new page can be committed even if releasing the old one failed.
                CHECK(peer.SetValue(other, false) != 0 && peer.Clear() != 0);
            }
        } else {
            CHECK(result != 0 && s.nvs.GetValue(key, old) == 0 && old == 19);
        }
        CHECK(s.nvs.SetValue(key, uint16_t{20}) == 0);
        CHECK(s.nvs.GetValue(key, old) == 0 && old == 20);
        if (result == 0)
            return;
    }
    CHECK(false);
}

void interruptedInitialization()
{
    constexpr std::size_t capacity = prefix + block;
    for (std::size_t cut = 0; cut <= capacity + prefix; ++cut) {
        std::array<uint8_t, capacity> bytes;
        bytes.fill(0xff);
        const NVS::FlashDesc_t page{bytes.data(), capacity, 0};
        RamFlash driver;
        driver.remaining = cut;
        NVS nvs(driver, &page, 1);
        const auto result = nvs.Init();
        CHECK((result == 0) == (cut == capacity + prefix));
        driver.remaining = SIZE_MAX;
        CHECK(nvs.Init() == 0 && nvs.SetValue(key, true) == 0);
    }
}

void interruptedClear()
{
    constexpr std::size_t capacity = prefix + 2 * block;
    for (std::size_t cut = 0; cut < 4 * capacity; ++cut) {
        Store<capacity> s;
        CHECK(s.nvs.SetValue(key, true) == 0 && s.nvs.SetValue(other, true) == 0);
        s.driver.remaining = cut;
        const auto result = s.nvs.Clear();
        s.driver.remaining = SIZE_MAX;
        if (result != 0)
            CHECK(s.nvs.RemoveValue(key) != 0);
        CHECK(s.nvs.Init() == 0);
        bool value{};
        const bool hasKey = s.nvs.GetValue(key, value) == 0;
        CHECK(hasKey == (s.nvs.GetValue(other, value) == 0));
        if (result == 0) {
            CHECK(!hasKey);
            return;
        }
    }
    CHECK(false);
}

void failedRemoval()
{
    Store<prefix + block> s;
    CHECK(s.nvs.SetValue(key, true) == 0);
    s.driver.remaining = 0;
    CHECK(s.nvs.RemoveValue(key) != 0);
    s.driver.remaining = SIZE_MAX;
    CHECK(s.nvs.RemoveValue(key) != 0 && s.nvs.Init() == 0);
    bool present{};
    CHECK(s.nvs.GetValue(key, present) == 0 && present);
    CHECK(s.nvs.RemoveValue(key) == 0 && s.nvs.GetValue(key, present) != 0);
}
} // namespace

int main()
{
    arraysAndTypes();
    pageBounds();
    legacyFormat();
    invalidRecords();
    deterministicPadding();
    initialization();
    rejectOccupiedRegion();
    staleHandle();
    interruptedUpdate(false);
    interruptedUpdate(true);
    interruptedInitialization();
    interruptedClear();
    failedRemoval();
}
