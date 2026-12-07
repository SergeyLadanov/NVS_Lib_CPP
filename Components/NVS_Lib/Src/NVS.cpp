#include "NVS.hpp"
#include "NVS_Log.h"
#include "NVS_Page.hpp"
#include <algorithm>
#include <bit>
#include <limits>

namespace {
using namespace NVS_Cell;
using Bytes = std::span<const uint8_t>;
constexpr auto pageHeaderSize = sizeof(NVS_Page::Header_t);

template<class T>
T readObject(const uint8_t *data)
{
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

template<class T>
void writeObject(NVS_IFlash &flash, uint8_t *destination, const T &value)
{
    static_assert(std::is_trivially_copyable_v<T>);
    flash.WriteData(destination, reinterpret_cast<const uint8_t *>(&value), sizeof(value));
}

Bytes pageBytes(const NVS::FlashDesc_t &page)
{
    return {page.MemPtr, page.Size};
}

std::optional<std::string_view> boundedString(const char *text, std::size_t capacity)
{
    if (text) {
        for (std::size_t i = 0; i < capacity; ++i)
            if (text[i] == '\0')
                return std::string_view(text, i);
    }
    return std::nullopt;
}

bool isErased(Bytes bytes)
{
    const auto pattern = std::bit_cast<std::array<uint8_t, sizeof(STATE_ERASED)>>(STATE_ERASED);
    for (std::size_t i = 0; i < bytes.size(); ++i)
        if (bytes[i] != pattern[i % pattern.size()])
            return false;
    return true;
}

bool setKey(Header_t &header, NVS_Key_t key)
{
#if NVS_CONF_USE_STRING_KEY
    const auto text = boundedString(key, sizeof(header.Key));
    if (!text)
        return false;
    std::memcpy(header.Key, key, text->size() + 1);
#else
    header.Key = key;
#endif
    return true;
}

bool sameKey(const Header_t &left, const Header_t &right)
{
#if NVS_CONF_USE_STRING_KEY
    return std::strncmp(left.Key, right.Key, sizeof(left.Key)) == 0;
#else
    return left.Key == right.Key;
#endif
}

// The visitor receives only committed records. The returned offset also includes
// released records and complete headers whose final commit was interrupted.
template<class Visitor>
std::optional<std::size_t> walk(Bytes page, Visitor visit)
{
    std::size_t offset = pageHeaderSize;
    while (offset < page.size()) {
        const auto rest = page.subspan(offset);
        if (rest.size() < sizeof(NVS_Tag_t))
            break;
        const auto tag = readObject<NVS_Tag_t>(rest.data());
        if (tag == STATE_ERASED)
            break;
        if (tag != TAG_START || rest.size() < MEMORY_CELL_SIZE)
            return std::nullopt;

        const auto header = readObject<Header_t>(rest.data());
        const auto count = header.BlockCount;
        // Older writers allocated an extra block for exact multiples, including zero.
        if (count == 0 || count == 0xff || count > NVS_CONF_MAXBINARYCELLS_COUNT + 2 ||
            count > rest.size() / MEMORY_CELL_SIZE)
            return std::nullopt;
        const std::size_t extent = count * MEMORY_CELL_SIZE;
        const auto state = readObject<NVS_State_t>(rest.data() + sizeof(Header_t));
        if (state == STATE_VALID) {
#if NVS_CONF_USE_STRING_KEY
            if (!std::memchr(header.Key, '\0', sizeof(header.Key)))
                return std::nullopt;
#endif
            std::size_t length = 0;
            if (header.Type == TYPE_ARRAY) {
                length = readObject<uint16_t>(header.Value.data());
                const auto capacity = extent - MEMORY_CELL_SIZE;
                const auto minimal = length / MEMORY_CELL_SIZE + (length % MEMORY_CELL_SIZE != 0);
                const auto legacy = length / MEMORY_CELL_SIZE + 1;
                if (length > MAX_BINARY_BYTES || length > capacity ||
                    (count != 1 + minimal && count != 1 + legacy))
                    return std::nullopt;
            } else if (count != 1 || header.Type < TYPE_FLOAT || header.Type > TYPE_DOUBLE) {
                return std::nullopt;
            }
            visit(offset, header, rest.first(extent), rest.subspan(MEMORY_CELL_SIZE, length));
        } else if (state != STATE_RELEASED && state != STATE_ERASED) {
            return std::nullopt;
        }
        offset += extent;
    }
    return offset;
}

bool validPages(std::span<const NVS::FlashDesc_t> pages)
{
    for (std::size_t i = 0; i < pages.size(); ++i) {
        const auto &page = pages[i];
        const auto start = reinterpret_cast<std::uintptr_t>(page.MemPtr);
        if (!page.MemPtr || page.Size < pageHeaderSize ||
            page.Size > std::numeric_limits<std::uintptr_t>::max() - start)
            return false;
        for (const auto &other : pages.first(i)) {
            const auto otherStart = reinterpret_cast<std::uintptr_t>(other.MemPtr);
            if (start < otherStart + other.Size && otherStart < start + page.Size)
                return false;
        }
    }
    return !pages.empty();
}
} // namespace

NVS::NVS(NVS_IFlash &driver, const FlashDesc_t *pages, uint32_t count) : flash(driver)
{
    if (pages)
        descriptors = {pages, count};
}

int8_t NVS::Init(const FlashDesc_t *pages, uint32_t count)
{
    if (!pages && count == 0)
        return Init();
    return Init(pages ? std::span<const FlashDesc_t>{pages, count} : std::span<const FlashDesc_t>{});
}

int8_t NVS::Init(std::span<const FlashDesc_t> pages)
{
    ready = false;
    descriptors = {};
    if (!validPages(pages))
        return -1;
    descriptors = pages;
    bool found = false;
    for (std::size_t i = 0; i < pages.size(); ++i) {
        const auto header = readObject<NVS_Page::Header_t>(pages[i].MemPtr);
        if (header.StartTag != TAG_START || header.State != STATE_VALID)
            continue;
        // Adjacent generations may both be committed after a reset, including at wrap.
        if (!found || (header.Number != generation && header.Number - generation < 0x80000000u)) {
            current = i;
            generation = header.Number;
            found = true;
        }
    }
    if (!found) {
        current = 0;
        generation = 0;
        if (!isErased(pageBytes(pages[0])))
            return -1;
        ErasePage(current);
        PreparePage(current, generation);
    }
    const auto page = pageBytes(pages[current]);
    const auto end = walk(page, [](auto&&...) {});
    // A torn header can leave an erased tag followed by programmed bytes.
    ready = end && isErased(page.subspan(*end));
    NVS_LOG("NVS page {} ready: {}\r\n", static_cast<uint32_t>(current), static_cast<unsigned>(ready));
    return ready ? 0 : -1;
}

int8_t NVS::Init()
{
    return Init(descriptors);
}

void NVS::ErasePage(std::size_t index)
{
    const auto &p = descriptors[index];
    flash.PageErase(p.MemPtr, p.Sector, p.Size);
}

void NVS::PreparePage(std::size_t index, uint32_t number)
{
    const NVS_Page::Header_t header{TAG_START, number, STATE_ERASED, STATE_VALID};
    writeObject(flash, descriptors[index].MemPtr, header);
}

std::optional<NVS::Record> NVS::FindCell(NVS_Key_t key) const
{
    Header_t search{};
    if (!ready || !setKey(search, key))
        return std::nullopt;
    std::optional<Record> result;
    const auto end = walk(pageBytes(descriptors[current]),
        [&](std::size_t, const Header_t &header, Bytes, Bytes payload) {
            if (sameKey(header, search))
                result = Record{header, payload};
        });
    return end ? result : std::nullopt;
}

std::optional<std::span<const uint8_t>> NVS::GetArray(NVS_Key_t key) const
{
    auto record = FindCell(key);
    if (!record || record->header.Type != TYPE_ARRAY)
        return std::nullopt;
    return record->payload;
}

int8_t NVS::GetArray(NVS_Key_t key, std::span<uint8_t> destination, uint16_t *size) const
{
    const auto value = GetArray(key);
    if (!value)
        return -1;
    if (size)
        *size = static_cast<uint16_t>(value->size());
    if (destination.size() < value->size())
        return -1;
    if (!value->empty())
        std::memmove(destination.data(), value->data(), value->size());
    return 0;
}

std::optional<std::string_view> NVS::GetString(NVS_Key_t key) const
{
    auto data = GetArray(key);
    if (!data || data->empty() || data->back() != 0)
        return std::nullopt;
    return std::string_view(reinterpret_cast<const char *>(data->data()), data->size() - 1);
}

int8_t NVS::SetValue(NVS_Key_t key, const uint8_t *value, std::size_t size)
{
    if ((!value && size) || size > MAX_BINARY_BYTES)
        return -1;
    return SetValue(key, Bytes{value, size});
}

int8_t NVS::SetValue(NVS_Key_t key, std::span<const uint8_t> value)
{
    return WriteArray(key, value, false);
}

int8_t NVS::SetValue(NVS_Key_t key, const char *value)
{
    const auto text = boundedString(value, MAX_BINARY_BYTES);
    return text ? SetValue(key, *text) : -1;
}

int8_t NVS::SetValue(NVS_Key_t key, std::string_view value)
{
    return WriteArray(key, {reinterpret_cast<const uint8_t *>(value.data()), value.size()}, true);
}

int8_t NVS::WriteArray(NVS_Key_t key, Bytes input, bool appendNul)
{
    if (input.size() > MAX_BINARY_BYTES || (appendNul && input.size() == MAX_BINARY_BYTES))
        return -1;
    const auto length = static_cast<uint16_t>(input.size() + appendNul);
    Header_t header{};
    header.Type = TYPE_ARRAY;
    std::memcpy(header.Value.data(), &length, sizeof(length));
    // Snapshot borrowed input before migration and initialize the terminal NUL and padding.
    std::array<uint8_t, MAX_BINARY_BYTES> buffer{};
    if (!input.empty())
        std::memcpy(buffer.data(), input.data(), input.size());
    const auto blocks = length / MEMORY_CELL_SIZE + (length % MEMORY_CELL_SIZE != 0);
    return WriteCell(key, header, Bytes(buffer).first(blocks * MEMORY_CELL_SIZE));
}

int8_t NVS::WriteCell(NVS_Key_t key, Header_t header, Bytes payload)
{
    if (!ready || !setKey(header, key))
        return -1;
    header.StartTag = TAG_START;
    header.BlockCount = static_cast<uint8_t>(1 + payload.size() / MEMORY_CELL_SIZE);
    const auto size = MEMORY_CELL_SIZE + payload.size();
    const auto source = pageBytes(descriptors[current]);
    std::size_t live = 0;
    std::optional<std::size_t> previous;
    const auto end = walk(source, [&](std::size_t offset, const Header_t &old, Bytes raw, Bytes) {
        if (sameKey(old, header))
            previous = offset;
        else
            live += raw.size();
    });
    if (!end)
        return -1;

    auto target = current;
    auto offset = *end;
    if (size > source.size() - offset) {
        target = (current + 1) % descriptors.size();
        const auto capacity = descriptors[target].Size - pageHeaderSize;
        if (target == current || live > capacity || size > capacity - live)
            return -1;
        ErasePage(target);
        offset = pageHeaderSize;
        walk(source, [&](std::size_t, const Header_t &old, Bytes raw, Bytes) {
            if (!sameKey(old, header)) {
                flash.WriteData(descriptors[target].MemPtr + offset, raw.data(), static_cast<uint32_t>(raw.size()));
                offset += raw.size();
            }
        });
    } else if (!isErased(source.subspan(offset, size))) {
        return -1;
    }

    auto *dest = descriptors[target].MemPtr + offset;
    writeObject(flash, dest, header);
    if (!payload.empty())
        flash.WriteData(dest + MEMORY_CELL_SIZE, payload.data(), static_cast<uint32_t>(payload.size()));
    writeObject(flash, dest + sizeof(Header_t), STATE_VALID);

    if (target != current) {
        PreparePage(target, generation + 1);
        writeObject(flash, descriptors[current].MemPtr + offsetof(NVS_Page::Header_t, State), STATE_RELEASED);
        current = target;
        ++generation;
        NVS_LOG("NVS migrated to page {}\r\n", static_cast<uint32_t>(target));
    } else if (previous) {
        writeObject(flash, descriptors[current].MemPtr + *previous + sizeof(Header_t), STATE_RELEASED);
    }
    return 0;
}

void NVS::RemoveValue(NVS_Key_t key)
{
    Header_t search{};
    if (!ready || !setKey(search, key))
        return;
    const auto page = pageBytes(descriptors[current]);
    if (!walk(page, [](auto&&...) {}))
        return;
    walk(page, [&](std::size_t offset, const Header_t &header, Bytes, Bytes) {
        if (sameKey(header, search))
            writeObject(flash, descriptors[current].MemPtr + offset + sizeof(Header_t), STATE_RELEASED);
    });
}

uint32_t NVS::GetAvaliableSpaceInBytes() const
{
    if (!ready)
        return 0;
    const auto page = pageBytes(descriptors[current]);
    std::size_t live = 0;
    const auto end = walk(page, [&](std::size_t, const Header_t &, Bytes raw, Bytes) { live += raw.size(); });
    if (!end)
        return 0;
    const auto next = (current + 1) % descriptors.size();
    const auto nextCapacity = pageBytes(descriptors[next]).size() - pageHeaderSize;
    const auto compacted = next != current && nextCapacity >= live ? nextCapacity - live : 0;
    return static_cast<uint32_t>(std::max(page.size() - *end, compacted));
}

uint32_t NVS::GetAvaliableSpaceInBlocks() const
{
    return GetAvaliableSpaceInBytes() / MEMORY_CELL_SIZE;
}

void NVS::Clear()
{
    if (!validPages(descriptors))
        return;
    ready = false;
    for (std::size_t i = 0; i < descriptors.size(); ++i)
        ErasePage(i);
    current = 0;
    generation = 0;
    PreparePage(current, generation);
    ready = true;
}
