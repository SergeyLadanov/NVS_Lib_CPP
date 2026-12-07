#include "NVS.hpp"
#include "NVS_Tinylog.hpp"
#include <array>
#include <bit>

namespace {
using Page = std::array<uint8_t, 256>;
Page firstPage, secondPage;

class SettingsFlash final : public NVS_IFlash {
    bool PageErase(uint8_t *address, uint16_t, uint32_t size) override {
        std::memset(address, 0xff, size);
        return true;
    }
    bool WriteData(uint8_t *address, const uint8_t *source, uint32_t size) override {
        std::memcpy(address, source, size);
        return true;
    }
};

const NVS::FlashDesc_t pages[]{
    {firstPage.data(), firstPage.size(), 0}, {secondPage.data(), secondPage.size(), 1}
};

#if NVS_CONF_USE_STRING_KEY
constexpr NVS_Key_t stringKey = "test_string", structKey = "test_struct", u16Key = "test_u16";
#else
constexpr NVS_Key_t stringKey = 1, structKey = 2, u16Key = 3;
#endif

struct Probe {
    uint32_t a, b;
    bool operator==(const Probe &) const = default;
};
constexpr Probe probe{35, 35};
using ProbeBytes = std::array<uint8_t, sizeof(Probe)>;
constexpr std::string_view greeting = "hello, world";

bool check(const NVS &storage)
{
    uint16_t number{};
    ProbeBytes bytes{};
    uint16_t size{};
    return storage.GetString(stringKey) == greeting &&
           storage.GetValue(u16Key, number) == 0 && number == 0x35 &&
           storage.GetArray(structKey, bytes, &size) == 0 && size == bytes.size() &&
           std::bit_cast<Probe>(bytes) == probe;
}
} // namespace

int main()
{
    firstPage.fill(0xff);
    secondPage.fill(0xff);
    SettingsFlash driver;
    NVS storage(driver);
    if (storage.Init(pages) != 0)
        return 1;

    const auto bytes = std::bit_cast<ProbeBytes>(probe);
    for (unsigned i = 0; i < 35; ++i) {
        if (storage.SetValue(stringKey, greeting) || storage.SetValue(structKey, bytes) ||
            storage.SetValue(u16Key, uint16_t{0x35}))
            return 1;
    }
    if (!check(storage))
        return 1;
    TINYLOG_PRINT("Readback passed\r\n");

    NVS reopened(driver);
    if (reopened.Init(pages) || !check(reopened))
        return 1;
    TINYLOG_PRINT("Readback after restart passed\r\n");
}
