#include "TrainerCore.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

extern "C" {
#include "vendor/puff.h"
}

namespace dsr {
namespace {

using ByteView = std::span<const unsigned char>;
using Rows = std::unordered_map<int, ByteView>;
using Names = std::unordered_map<int, std::wstring>;
constexpr std::array catalogArchives{
    L"param/GameParam/GameParam.parambnd.dcx",
    L"msg/SCHINESE/item.msgbnd.dcx",
    L"msg/ENGLISH/item.msgbnd.dcx",
};

using CatalogStamp = std::array<std::uint64_t, 2 * catalogArchives.size()>;

std::optional<CatalogStamp> ReadCatalogStamp(const std::filesystem::path& root) {
    CatalogStamp stamp{};
    for (std::size_t index = 0; index < catalogArchives.size(); ++index) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        const auto archive = root / catalogArchives[index];
        if (!GetFileAttributesExW(archive.c_str(), GetFileExInfoStandard, &data)) {
            const auto error = GetLastError();
            if (index && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND))
                continue; // Either localization can be missing.
            return std::nullopt;
        }
        stamp[2 * index] = (std::uint64_t{data.ftLastWriteTime.dwHighDateTime} << 32) | data.ftLastWriteTime.dwLowDateTime;
        stamp[2 * index + 1] = (std::uint64_t{data.nFileSizeHigh} << 32) | data.nFileSizeLow;
    }
    return stamp;
}

struct Binder {
    std::vector<unsigned char> bytes;
    Rows entries;
};

struct ItemTable {
    ItemCategory category;
    int paramId;
    std::string_view type;
    int sortOffset;
    int nameId;
    int updatedNameId;
};

constexpr std::array tables{
    ItemTable{ItemCategory::Weapon, 0, "EQUIP_PARAM_WEAPON_ST", 0x04, 11, 115},
    ItemTable{ItemCategory::Armor, 1, "EQUIP_PARAM_PROTECTOR_ST", 0x00, 12, 117},
    ItemTable{ItemCategory::Accessory, 2, "EQUIP_PARAM_ACCESSORY_ST", 0x18, 13, 113},
    ItemTable{ItemCategory::Goods, 3, "EQUIP_PARAM_GOODS_ST", 0x1C, 10, 111},
};

[[noreturn]] void InvalidFile(std::string_view label) {
    throw std::runtime_error("无法识别物品数据文件或格式不匹配。" + std::string(label));
}

std::string Utf8Path(const std::filesystem::path& path) {
    auto utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

ByteView Slice(ByteView bytes, std::size_t offset, std::size_t length) {
    if (offset > bytes.size() || length > bytes.size() - offset)
        InvalidFile("字段边界");
    return bytes.subspan(offset, length);
}

bool HasTag(ByteView bytes, std::size_t offset, std::string_view tag) {
    return offset <= bytes.size() && tag.size() <= bytes.size() - offset &&
        std::equal(tag.begin(), tag.end(), bytes.begin() + offset);
}

std::uint16_t U16(ByteView bytes, std::size_t offset) {
    auto data = Slice(bytes, offset, 2);
    return static_cast<std::uint16_t>(data[0] | (data[1] << 8));
}

std::uint32_t U32(ByteView bytes, std::size_t offset) {
    auto data = Slice(bytes, offset, 4);
    return static_cast<std::uint32_t>(data[0]) |
        (static_cast<std::uint32_t>(data[1]) << 8) |
        (static_cast<std::uint32_t>(data[2]) << 16) |
        (static_cast<std::uint32_t>(data[3]) << 24);
}

int I32(ByteView bytes, std::size_t offset) {
    return std::bit_cast<std::int32_t>(U32(bytes, offset));
}

std::uint32_t BigU32(ByteView bytes, std::size_t offset) {
    auto data = Slice(bytes, offset, 4);
    std::uint32_t result = 0;
    for (auto byte : data)
        result = (result << 8) | byte;
    return result;
}

std::uint32_t Adler32(ByteView bytes) {
    constexpr std::uint32_t modulus = 65521;
    constexpr std::size_t blockSize = 4096;
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    // Both running sums fit in 32 bits for this many bytes between reductions.
    while (!bytes.empty()) {
        const auto block = bytes.first(std::min(bytes.size(), blockSize));
        for (auto byte : block) {
            a += byte;
            b += a;
        }
        a %= modulus;
        b %= modulus;
        bytes = bytes.subspan(block.size());
    }
    return (b << 16) | a;
}

std::vector<unsigned char> InflateDcx(const std::filesystem::path& path) {
    constexpr std::uint32_t maxArchiveBytes = 16 * 1024 * 1024;
    std::array<unsigned char, 76> header{};
    std::ifstream source(path, std::ios::binary | std::ios::ate);
    const auto fileSize = source.tellg();
    source.seekg(0);
    if (!source.read(reinterpret_cast<char*>(header.data()), header.size()) ||
        !HasTag(header, 0, {"DCX\0", 4}) || !HasTag(header, 24, {"DCS\0", 4}) ||
        !HasTag(header, 36, {"DCP\0DFLT", 8}) || !HasTag(header, 68, {"DCA\0", 4}) ||
        BigU32(header, 72) != 8)
        InvalidFile(Utf8Path(path));

    const std::uint32_t size = BigU32(header, 28);
    const std::uint32_t compressedSize = BigU32(header, 32);
    if (size == 0 || size > maxArchiveBytes || compressedSize <= 6 || compressedSize > maxArchiveBytes ||
        fileSize != static_cast<std::streamoff>(header.size() + compressedSize))
        InvalidFile(Utf8Path(path));

    std::vector<unsigned char> compressed(compressedSize);
    if (!source.read(reinterpret_cast<char*>(compressed.data()), compressed.size()))
        InvalidFile(Utf8Path(path));

    // DCX DFLT contains a single zlib stream. puff handles the raw DEFLATE payload.
    const unsigned int cmf = compressed[0];
    const unsigned int flg = compressed[1];
    if ((cmf & 0x0f) != 8 || (cmf >> 4) > 7 || (flg & 0x20) || ((cmf << 8) + flg) % 31 != 0)
        InvalidFile(Utf8Path(path));

    std::vector<unsigned char> result(size);
    unsigned long inputLength = compressedSize - 6;
    unsigned long outputLength = size;
    // The upstream decoder initializes its fixed Huffman tables on first use.
    static SRWLOCK decoderLock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&decoderLock);
    const int status = puff(result.data(), &outputLength, compressed.data() + 2, &inputLength);
    ReleaseSRWLockExclusive(&decoderLock);
    if (status != 0 || inputLength != compressedSize - 6 || outputLength != size ||
        Adler32(result) != BigU32(compressed, compressedSize - 4))
        InvalidFile(Utf8Path(path));
    return result;
}

Binder ReadBinder(const std::filesystem::path& path) {
    Binder result{InflateDcx(path), {}};
    ByteView bytes = result.bytes;
    if (bytes.size() < 32 || !HasTag(bytes, 0, "BND3") || bytes[12] != 0x74 || bytes[13] || bytes[14])
        InvalidFile(Utf8Path(path));

    const std::uint32_t count = U32(bytes, 16);
    const std::uint32_t dataStart = U32(bytes, 20);
    if (count == 0 || count > 1024 || dataStart < 32 + count * 24 || dataStart > bytes.size())
        InvalidFile(Utf8Path(path));

    result.entries.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t entry = 32 + i * 24;
        const std::uint32_t size = U32(bytes, entry + 4);
        const std::uint32_t offset = U32(bytes, entry + 8);
        const int id = I32(bytes, entry + 12);
        if (U32(bytes, entry) != 0x40 || size == 0 || offset < dataStart ||
            offset > bytes.size() || size > bytes.size() - offset ||
            !result.entries.try_emplace(id, bytes.subspan(offset, size)).second)
            InvalidFile(Utf8Path(path));
    }
    return result;
}

Rows ReadParams(const Binder& binder, int id, std::string_view expectedType) {
    const auto found = binder.entries.find(id);
    if (found == binder.entries.end())
        throw std::runtime_error("找不到物品参数表 " + std::string(expectedType) + "。");

    ByteView bytes = found->second;
    ByteView header = Slice(bytes, 0, 0x30);
    const std::uint16_t count = U16(header, 0xA);
    const std::uint32_t nameOffset = U32(header, 0);
    const std::uint32_t first = 0x30 + count * 12;
    if (!HasTag(header, 0xC, expectedType) || header[0xC + expectedType.size()] != 0 ||
        header[0x2C] != 0 || count == 0 || nameOffset < first || nameOffset > bytes.size())
        InvalidFile(expectedType);

    Rows rows;
    rows.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t entry = 0x30 + i * 12;
        const int rowId = I32(bytes, entry);
        const std::uint32_t start = U32(bytes, entry + 4);
        const std::uint32_t end = i + 1 == count ? nameOffset : U32(bytes, entry + 16);
        if (start < first || end <= start || end > nameOffset ||
            !rows.try_emplace(rowId, bytes.subspan(start, end - start)).second)
            InvalidFile(expectedType);
    }
    return rows;
}

bool IsWhitespace(wchar_t ch) {
    return (ch >= L'\t' && ch <= L'\r') || ch == L' ' || ch == 0x85 || ch == 0xA0 || ch == 0x1680 ||
        (ch >= 0x2000 && ch <= 0x200A) || ch == 0x2028 || ch == 0x2029 || ch == 0x202F ||
        ch == 0x205F || ch == 0x3000;
}

std::wstring ReadFmgName(ByteView bytes, std::size_t offset) {
    static_assert(sizeof(wchar_t) == 2 && std::endian::native == std::endian::little);
    const auto characterAt = [bytes](std::size_t index) {
        return static_cast<wchar_t>(bytes[index] | (bytes[index + 1] << 8));
    };
    auto end = offset;
    while (end + 1 < bytes.size() && characterAt(end))
        end += 2;
    if (end + 1 >= bytes.size())
        InvalidFile("FMG");

    while (offset < end && IsWhitespace(characterAt(offset)))
        offset += 2;
    while (offset < end && IsWhitespace(characterAt(end - 2)))
        end -= 2;
    std::wstring name((end - offset) / sizeof(wchar_t), L'\0');
    std::memcpy(name.data(), bytes.data() + offset, end - offset);
    return name;
}

void ReadFmg(ByteView bytes, Names& names) {
    if (!HasTag(bytes, 0, {"\0\0\1\0", 4}) || U32(bytes, 4) != bytes.size())
        InvalidFile("FMG");

    const std::uint32_t groups = U32(bytes, 12);
    const std::uint32_t strings = U32(bytes, 16);
    const std::uint32_t offsets = U32(bytes, 20);
    if (groups > 20000 || strings > 100000 || offsets < 28 + groups * 12 ||
        offsets > bytes.size() || strings * 4 > bytes.size() - offsets)
        InvalidFile("FMG");

    const std::uint32_t textStart = offsets + strings * 4;
    if (names.empty())
        names.reserve(strings);
    for (std::uint32_t group = 0; group < groups; ++group) {
        const std::size_t entry = 28 + group * 12;
        const std::uint32_t index = U32(bytes, entry);
        const int first = I32(bytes, entry + 4);
        const int last = I32(bytes, entry + 8);
        const std::int64_t length = static_cast<std::int64_t>(last) - first + 1;
        if (length <= 0 || index > strings || length > strings - index)
            InvalidFile("FMG");

        for (int i = 0; i < length; ++i) {
            const std::uint32_t start = U32(bytes, offsets + (index + i) * 4);
            if (start == 0)
                continue;
            if (start < textStart || start >= bytes.size() - 1 || (start & 1))
                InvalidFile("FMG");
            auto name = ReadFmgName(bytes, start);
            if (!name.empty())
                names.insert_or_assign(first + i, std::move(name));
        }
    }
}

std::optional<Binder> LoadNames(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(path))
        return std::nullopt;
    return ReadBinder(path);
}

Names ReadNames(const std::optional<Binder>& binder, int baseId, int updatedId) {
    if (!binder)
        return {};

    ByteView base;
    if (const auto found = binder->entries.find(baseId); found != binder->entries.end())
        base = found->second;
    Names names;
    if (!base.empty())
        ReadFmg(base, names);
    if (const auto update = binder->entries.find(updatedId); update != binder->entries.end() &&
        !std::ranges::equal(base, update->second))
        ReadFmg(update->second, names);
    return names;
}

const std::wstring* FindName(const Names& names, int id) {
    const auto found = names.find(id);
    return found == names.end() ? nullptr : &found->second;
}

struct ItemNames {
    const std::wstring* name;
    const std::wstring* alias;
};

ItemNames GetNames(int id, const Names& names, const Names& aliases) {
    const auto* name = FindName(names, id);
    const auto* alias = FindName(aliases, id);
    return {name ? name : alias, alias};
}

bool IsPlaceholder(const std::wstring& name, const std::wstring* alias) {
    const auto& check = alias ? *alias : name;
    if ((check.size() == 7 && CompareStringOrdinal(check.data(), 7, L"[ERROR]", 7, TRUE) == CSTR_EQUAL) ||
        (check.size() >= 5 && CompareStringOrdinal(check.data(), 5, L"Dummy", 5, TRUE) == CSTR_EQUAL))
        return true;

    return !std::ranges::any_of(name, [](wchar_t character) {
        WORD type = 0;
        return GetStringTypeW(CT_CTYPE1, &character, 1, &type) && (type & (C1_ALPHA | C1_DIGIT));
    });
}

void AddReinforcements(std::vector<GameItem>& items, const Rows& rows, std::unordered_set<int>& additional,
    const Names& names, const Names& aliases, ItemCategory category, int baseId, ByteView row, const Rows& levels,
    std::size_t originOffset, std::size_t reinforcementOffset, int maximum) {
    const int origin = I32(row, originOffset);
    const int first = std::bit_cast<std::int16_t>(U16(row, reinforcementOffset));
    if (origin < 0 || !levels.contains(first))
        return;

    for (int increment = 1; increment <= maximum && levels.contains(first + increment); ++increment) {
        const int id = baseId + increment;
        const auto [name, alias] = GetNames(id, names, aliases);
        if (name && !IsPlaceholder(*name, alias) && !rows.contains(id) && additional.insert(id).second)
            items.push_back(GameItem{category, id, *name, 1, false, alias ? *alias : std::wstring{}});
    }
}

} // namespace

std::vector<GameItem> LoadItemCatalog(const std::filesystem::path& exePath) {
    if (exePath.empty())
        throw std::invalid_argument("请提供游戏可执行文件路径。");
    const auto root = std::filesystem::absolute(exePath).parent_path();
    const auto parameters = ReadBinder(root / catalogArchives[0]);
    const auto chinese = LoadNames(root / catalogArchives[1]);
    const auto english = LoadNames(root / catalogArchives[2]);
    if (!chinese && !english)
        throw std::runtime_error("找不到游戏的简体中文或英文物品名称文件。");

    const auto weaponLevels = ReadParams(parameters, 4, "REINFORCE_PARAM_WEAPON_ST");
    const auto armorLevels = ReadParams(parameters, 5, "REINFORCE_PARAM_PROTECTOR_ST");
    const auto spells = ReadParams(parameters, 15, "MAGIC_PARAM_ST");
    const auto chineseSpells = ReadNames(chinese, 14, 118);
    const auto englishSpells = ReadNames(english, 14, 118);
    std::vector<GameItem> items;

    for (const auto& table : tables) {
        const auto rows = ReadParams(parameters, table.paramId, table.type);
        const auto names = ReadNames(chinese, table.nameId, table.updatedNameId);
        const auto aliases = ReadNames(english, table.nameId, table.updatedNameId);
        std::unordered_set<int> additional;

        for (const auto& [id, row] : rows) {
            if (id < 0 || id > 0x0FFF'FFFF)
                continue;
            auto [name, alias] = GetNames(id, names, aliases);
            bool isSpell = false;
            bool isKey = false;
            int cap = 1;
            if (table.category == ItemCategory::Goods) {
                const int magicId = I32(row, 0x28);
                isSpell = magicId >= 0 && spells.contains(magicId);
                if (isSpell) {
                    if (!FindName(names, id)) {
                        if (const auto* spell = FindName(chineseSpells, magicId))
                            name = spell;
                    }
                    if (!alias)
                        alias = FindName(englishSpells, magicId);
                    if (!name)
                        name = alias;
                }
                isKey = Slice(row, 0x3A, 1)[0] == 1;
                const int goodsCap = std::bit_cast<std::int16_t>(U16(row, 0x36));
                const bool unique = (Slice(row, 0x45, 1)[0] & 0x08) != 0;
                cap = isKey || unique ? 1 : goodsCap > 0 ? std::min(goodsCap, 999) : 99;
            } else if (table.category == ItemCategory::Weapon) {
                const auto category = Slice(row, 0xE2, 1)[0];
                if (category == 13 || category == 14)
                    cap = 999;
            }

            const bool appearance = table.category == ItemCategory::Armor && Slice(row, 0xD2, 1)[0] == 4;
            const bool unarmed = table.category == ItemCategory::Weapon && id == 900000;
            const bool internal = !name || I32(row, table.sortOffset) < 0 || IsPlaceholder(*name, alias) || appearance || unarmed;
            items.push_back(GameItem{table.category, id, name ? *name : L"无游戏内名称 #" + std::to_wstring(id),
                cap, internal, alias ? *alias : std::wstring{}, isSpell, isKey});

            if (internal || cap != 1 || id % 100 != 0)
                continue;
            if (table.category == ItemCategory::Weapon) {
                AddReinforcements(items, rows, additional, names, aliases, table.category, id, row,
                    weaponLevels, 0x5C, 0xD6, 15);
            } else if (table.category == ItemCategory::Armor) {
                AddReinforcements(items, rows, additional, names, aliases, table.category, id, row,
                    armorLevels, 0x3C, 0xC8, 10);
            }
        }
    }

    std::ranges::sort(items, [](const GameItem& left, const GameItem& right) {
        return std::tie(left.isInternal, left.category, left.id) < std::tie(right.isInternal, right.category, right.id);
    });
    return items;
}

std::shared_ptr<const std::vector<GameItem>> LoadSharedItemCatalog(const std::filesystem::path& exePath) {
    if (exePath.empty())
        throw std::invalid_argument("请提供游戏可执行文件路径。");
    const auto root = std::filesystem::absolute(exePath).parent_path();
    struct Cache {
        std::mutex mutex;
        std::filesystem::path root;
        std::optional<CatalogStamp> stamp;
        std::weak_ptr<const std::vector<GameItem>> items;
    };
    // A worker may still be reading a slow disk after the window closes.
    // Keep this bounded cache valid until Windows terminates the process.
    static auto& cache = *new Cache;
    const auto stamp = ReadCatalogStamp(root);
    if (stamp) {
        std::lock_guard lock(cache.mutex);
        if (stamp == cache.stamp && CompareStringOrdinal(root.c_str(), -1, cache.root.c_str(), -1, TRUE) == CSTR_EQUAL) {
            if (auto items = cache.items.lock()) return items;
        }
    }

    auto items = std::make_shared<const std::vector<GameItem>>(LoadItemCatalog(exePath));
    if (stamp && stamp == ReadCatalogStamp(root)) {
        std::lock_guard lock(cache.mutex);
        cache.root = root;
        cache.stamp = stamp;
        cache.items = items;
    }
    return items;
}

} // namespace dsr
