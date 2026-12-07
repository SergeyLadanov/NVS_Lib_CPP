#pragma once

#include "NVS_Cell.hpp"
#include "NVS_IFlash.hpp"
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

class NVS
{
public:
    struct FlashDesc_t {
        uint8_t *MemPtr;
        uint32_t Size;
        uint16_t Sector;
    };

    explicit NVS(NVS_IFlash &driver) : flash(driver) {}
    NVS(NVS_IFlash &driver, const FlashDesc_t *pages, uint32_t count);
    int8_t Init(std::span<const FlashDesc_t> pages);
    int8_t Init(const FlashDesc_t *pages, uint32_t count);
    int8_t Init();

    template<NVS_Cell::Scalar T>
    int8_t SetValue(NVS_Key_t key, T value)
    {
        NVS_Cell::Header_t header{};
        header.Type = NVS_Cell::type_tag<T>;
        if constexpr (std::is_same_v<T, bool>)
            header.Value[0] = value ? 1 : 0;
        else
            std::memcpy(header.Value.data(), &value, sizeof(T));
        return WriteCell(key, header, {});
    }

    template<NVS_Cell::Scalar T>
    int8_t GetValue(NVS_Key_t key, T &out) const
    {
        auto record = FindCell(key);
        if (!record || record->header.Type != NVS_Cell::type_tag<T>)
            return -1;
        if constexpr (std::is_same_v<T, bool>) {
            if (record->header.Value[0] > 1)
                return -1;
            out = record->header.Value[0] != 0;
        } else {
            std::memcpy(&out, record->header.Value.data(), sizeof(T));
        }
        return 0;
    }

    int8_t SetValue(NVS_Key_t key, std::string_view value);
    int8_t SetValue(NVS_Key_t key, const char *value);
    int8_t SetValue(NVS_Key_t key, std::span<const uint8_t> value);
    int8_t SetValue(NVS_Key_t key, const uint8_t *value, std::size_t size);

    // Views borrow flash storage until the next mutation of the underlying pages.
    std::optional<std::string_view> GetString(NVS_Key_t key) const;
    std::optional<std::span<const uint8_t>> GetArray(NVS_Key_t key) const;
    int8_t GetArray(NVS_Key_t key, std::span<uint8_t> destination, uint16_t *size = nullptr) const;

    int8_t RemoveValue(NVS_Key_t key);
    uint32_t GetAvaliableSpaceInBytes() const;
    uint32_t GetAvaliableSpaceInBlocks() const;
    int8_t Clear();

private:
    struct Record {
        NVS_Cell::Header_t header;
        std::span<const uint8_t> payload;
    };

    std::optional<Record> FindCell(NVS_Key_t key) const;
    int8_t WriteCell(NVS_Key_t key, NVS_Cell::Header_t header, std::span<const uint8_t> payload);
    int8_t WriteArray(NVS_Key_t key, std::span<const uint8_t> input, bool appendNul);
    bool IsCurrent() const;
    bool PreparePage(std::size_t index, uint32_t number);
    bool ErasePage(std::size_t index);
    bool Write(std::uint8_t *destination, std::span<const uint8_t> bytes);

    NVS_IFlash &flash;
    std::span<const FlashDesc_t> descriptors;
    std::size_t current = 0;
    uint32_t generation = 0;
    enum class Status { Closed, Ready, FlashError };
    Status status = Status::Closed;
};
