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
Bytes objectBytes(const T &value)
{
    static_assert(std::is_trivially_copyable_v<T>);
    return {reinterpret_cast<const uint8_t *>(&value), sizeof(value)};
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

// During flash programming any subset of the requested bit changes may finish.
template<class T>
bool onTransition(T value, T from, T to)
{
    return ((value ^ from) & ~(from ^ to)) == 0;
}

// The visitor receives only committed records. The returned offset also includes
// released records and complete headers whose final commit was interrupted.
template<class Visitor>
std::optional<std::size_t> walk(Bytes page, Visitor visit)
{
    std::size_t offset = pageHeaderSize;
    while (offset < page.size()) {
        const auto rest = page.subspan(offset);
        if (rest.size() < MEMORY_CELL_SIZE)
            return isErased(rest) ? std::optional{offset} : std::nullopt;
        const auto tag = readObject<NVS_Tag_t>(rest.data());
        if (tag == STATE_ERASED && isErased(rest))
            break;

        const auto header = readObject<Header_t>(rest.data());
        const auto count = header.BlockCount;
        // Older writers allocated an extra block for exact multiples, including zero.
        const auto state = readObject<NVS_State_t>(rest.data() + sizeof(Header_t));
        if (tag != TAG_START || count == 0 || count == 0xff ||
            count > NVS_CONF_MAXBINARYCELLS_COUNT + 2 || count > rest.size() / MEMORY_CELL_SIZE) {
            // Only the header write can have started. Keep its confirmed prefix
            // readable, but force the next writer to move to an erased page.
            if (state == STATE_ERASED && onTransition(tag, STATE_ERASED, TAG_START) &&
                isErased(rest.subspan(MEMORY_CELL_SIZE)))
                return page.size();
            return std::nullopt;
        }
        const std::size_t extent = count * MEMORY_CELL_SIZE;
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
        } else if (!onTransition(state, STATE_ERASED, STATE_VALID) &&
                   !onTransition(state, STATE_VALID, STATE_RELEASED)) {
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

std::optional<std::size_t> newestPage(std::span<const NVS::FlashDesc_t> pages)
{
    std::optional<std::size_t> newest;
    uint32_t generation = 0;
    for (std::size_t i = 0; i < pages.size(); ++i) {
        const auto h = readObject<NVS_Page::Header_t>(pages[i].MemPtr);
        if (h.StartTag != TAG_START || h.State != STATE_VALID)
            continue;
        if (!newest || (h.Number != generation && h.Number - generation < 0x80000000u)) {
            newest = i;
            generation = h.Number;
        }
    }
    return newest;
}

bool canInitialize(std::span<const NVS::FlashDesc_t> pages)
{
    const NVS_Page::Header_t initial{TAG_START, 0, STATE_ERASED, STATE_VALID};
    const auto first = pageBytes(pages.front());
    const auto expected = objectBytes(initial);
    constexpr auto stateOffset = offsetof(NVS_Page::Header_t, State);
    if (!isErased(first.subspan(stateOffset, sizeof(NVS_State_t))) &&
        !std::ranges::equal(first.first(stateOffset), expected.first(stateOffset)))
        return false;
    const auto erased = objectBytes(STATE_ERASED);
    for (std::size_t i = 0; i < pageHeaderSize; ++i) {
        if (!onTransition(first[i], erased[i % erased.size()], expected[i]))
            return false;
    }
    return isErased(first.subspan(pageHeaderSize)) &&
           std::ranges::all_of(pages.subspan(1), [](const auto &p) { return isErased(pageBytes(p)); });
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
    status = Status::Closed;
    descriptors = {};
    if (!validPages(pages))
        return -1;
    descriptors = pages;
    if (auto active = newestPage(pages)) {
        current = *active;
        generation = readObject<NVS_Page::Header_t>(pages[current].MemPtr).Number;
    } else {
        current = 0;
        generation = 0;
        if (!canInitialize(pages) || !ErasePage(current) || !PreparePage(current, generation))
            return -1;
    }
    const auto page = pageBytes(pages[current]);
    const auto end = walk(page, [](auto&&...) {});
    if (!end)
        return -1;
    status = Status::Ready;
    NVS_LOG("NVS page {} ready\r\n", static_cast<uint32_t>(current));
    return 0;
}

int8_t NVS::Init()
{
    return Init(descriptors);
}

bool NVS::IsCurrent() const
{
    return status == Status::Ready && newestPage(descriptors) == current &&
           readObject<NVS_Page::Header_t>(descriptors[current].MemPtr).Number == generation;
}

bool NVS::ErasePage(std::size_t index)
{
    const auto &p = descriptors[index];
    if (flash.PageErase(p.MemPtr, p.Sector, p.Size))
        return true;
    status = Status::FlashError;
    return false;
}

bool NVS::Write(uint8_t *destination, Bytes bytes)
{
    if (flash.WriteData(destination, bytes.data(), static_cast<uint32_t>(bytes.size())))
        return true;
    status = Status::FlashError;
    return false;
}

bool NVS::PreparePage(std::size_t index, uint32_t number)
{
    const NVS_Page::Header_t header{TAG_START, number, STATE_ERASED, STATE_VALID};
    constexpr auto stateOffset = offsetof(NVS_Page::Header_t, State);
    auto *dest = descriptors[index].MemPtr;
    return Write(dest, objectBytes(header).first(stateOffset)) &&
           Write(dest + stateOffset, objectBytes(STATE_VALID));
}

std::optional<NVS::Record> NVS::FindCell(NVS_Key_t key) const
{
    Header_t search{};
    if (!IsCurrent() || !setKey(search, key))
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
    if (!IsCurrent() || !setKey(header, key))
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
        if (!ErasePage(target))
            return -1;
        offset = pageHeaderSize;
        walk(source, [&](std::size_t, const Header_t &old, Bytes raw, Bytes) {
            if (status == Status::Ready && !sameKey(old, header) &&
                Write(descriptors[target].MemPtr + offset, raw)) {
                offset += raw.size();
            }
        });
        if (status == Status::FlashError)
            return -1;
    } else if (!isErased(source.subspan(offset, size))) {
        return -1;
    }

    auto *dest = descriptors[target].MemPtr + offset;
    if (!Write(dest, objectBytes(header)) ||
        (!payload.empty() && !Write(dest + MEMORY_CELL_SIZE, payload)) ||
        !Write(dest + sizeof(Header_t), objectBytes(STATE_VALID)))
        return -1;

    if (target != current) {
        if (!PreparePage(target, generation + 1) ||
            !Write(descriptors[current].MemPtr + offsetof(NVS_Page::Header_t, State), objectBytes(STATE_RELEASED)))
            return -1;
        current = target;
        ++generation;
        NVS_LOG("NVS migrated to page {}\r\n", static_cast<uint32_t>(target));
    } else if (previous) {
        if (!Write(descriptors[current].MemPtr + *previous + sizeof(Header_t), objectBytes(STATE_RELEASED)))
            return -1;
    }
    return 0;
}

int8_t NVS::RemoveValue(NVS_Key_t key)
{
    Header_t search{};
    if (!IsCurrent() || !setKey(search, key))
        return -1;
    const auto page = pageBytes(descriptors[current]);
    if (!walk(page, [](auto&&...) {}))
        return -1;
    walk(page, [&](std::size_t offset, const Header_t &header, Bytes, Bytes) {
        if (status == Status::Ready && sameKey(header, search))
            Write(descriptors[current].MemPtr + offset + sizeof(Header_t), objectBytes(STATE_RELEASED));
    });
    return status == Status::Ready ? 0 : -1;
}

uint32_t NVS::GetAvaliableSpaceInBytes() const
{
    if (!IsCurrent())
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

int8_t NVS::Clear()
{
    if (!validPages(descriptors) || status == Status::FlashError ||
        (status == Status::Ready && !IsCurrent()))
        return -1;
    const auto active = newestPage(descriptors);
    const auto next = active ? (*active + 1) % descriptors.size() : 0;
    const uint32_t seq = active ? readObject<NVS_Page::Header_t>(descriptors[*active].MemPtr).Number + 1u : 0u;
    if (!ErasePage(next) || !PreparePage(next, seq))
        return -1;
    if (active && *active != next &&
        !Write(descriptors[*active].MemPtr + offsetof(NVS_Page::Header_t, State), objectBytes(STATE_RELEASED)))
        return -1;
    for (std::size_t i = 0; i < descriptors.size(); ++i) {
        if (i != next && !ErasePage(i))
            return -1;
    }
    current = next;
    generation = seq;
    status = Status::Ready;
    return 0;
}
