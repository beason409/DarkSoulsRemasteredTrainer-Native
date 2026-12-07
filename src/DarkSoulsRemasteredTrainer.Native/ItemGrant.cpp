#include "TrainerCore.hpp"

#include <algorithm>
#include <bit>
#include <climits>
#include <cstring>
#include <mutex>
#include <set>
#include <tuple>

namespace dsr {
namespace {
constexpr int inventoryOffset = 0x3A0;
constexpr int entrySize = 0x1C;
constexpr int inventoryLimit = 16'384;
constexpr int insertionRva = 0x7479E0;
constexpr int insertionInventoryOffset = 0x280;
constexpr DWORD contextChanged = 0xE3510001;
constexpr std::array<std::uint8_t, 25> grantPrologue{
    0x48, 0x89, 0x5C, 0x24, 0x18, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57,
    0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xF9,
};

template<class T>
T Field(const std::uint8_t* bytes, std::size_t offset) {
    T result;
    std::memcpy(&result, bytes + offset, sizeof(T));
    return result;
}

struct InventoryLayout {
    int capacity, split, lastIndex;
    Address keyBank, carryBank;
    bool operator==(const InventoryLayout&) const = default;
};

std::optional<InventoryLayout> ReadLayout(const ProcessMemory& memory, Address address) {
    std::array<std::uint8_t, 0x64> header{};
    if (!memory.TryRead(address, header)) return std::nullopt;
    InventoryLayout layout{
        Field<int>(header.data(), 0x10), Field<int>(header.data(), 0x20), Field<int>(header.data(), 0x60),
        Field<Address>(header.data(), 0x30), Field<Address>(header.data(), 0x38),
    };
    if (layout.capacity <= 0 || layout.capacity > inventoryLimit || layout.split < 0 || layout.split > layout.capacity
        || layout.lastIndex < -1 || layout.lastIndex >= layout.capacity)
        return std::nullopt;
    return layout;
}

bool ReadEntries(const ProcessMemory& memory, Address bank, int first, int end, std::vector<InventoryItem>& items) {
    if (end <= first) return true;
    if (bank < 0x10000 || bank >= 0x8000'0000'0000) return false;
    // The carry bank pointer is already biased for global inventory indexes.
    std::vector<std::uint8_t> records(static_cast<std::size_t>(end - first) * entrySize);
    if (!memory.TryRead(bank + static_cast<Address>(first) * entrySize, records)) return false;
    for (std::size_t offset = 0; offset < records.size(); offset += entrySize) {
        auto record = records.data() + offset;
        if (record[0x10] != 1)
            continue;
        items.push_back({static_cast<ItemCategory>(Field<int>(record, 0)), Field<int>(record, 4), Field<int>(record, 8)});
    }
    return true;
}

std::vector<std::uint8_t> BuildGrant(Address image, const PlayerState& player, const GameItem& item, int quantity) {
    // Call only the verified Steam build's inventory insertion routine. The
    // worker checks the current player and offline bytes immediately before the call.
    std::vector<std::uint8_t> code;
    std::vector<std::size_t> rejections;
    const auto op = [&](std::initializer_list<std::uint8_t> bytes) { code.insert(code.end(), bytes); };
    const auto immediate = [&]<class T>(T value) {
        auto bytes = std::bit_cast<std::array<std::uint8_t, sizeof(T)>>(value);
        code.insert(code.end(), bytes.begin(), bytes.end());
    };
    const auto reject = [&](std::uint8_t condition) {
        op({0x0F, condition});
        rejections.push_back(code.size());
        immediate(0);
    };
    const auto loadGlobal = [&](int rva) {
        op({0x49, 0x8B, 0x83}); // mov rax, [r11+rva]
        immediate(rva);
        op({0x48, 0x85, 0xC0});
        reject(0x84);
    };
    const auto requireZeroByte = [&](int offset) {
        op({0x80, 0xB8}); // cmp byte [rax+offset], 0
        immediate(offset);
        op({0});
        reject(0x85);
    };

    op({0x49, 0xBB}); // mov r11, image base
    immediate(image);
    loadGlobal(Build::WorldManager);
    op({0x48, 0x8B, 0x40, 0x68, 0x49, 0xBA});
    immediate(player.player);
    op({0x4C, 0x39, 0xD0});
    reject(0x85);
    op({0x83, 0xB8}); // cmp dword [rax+health], 0
    immediate(Build::Health);
    op({0});
    reject(0x8E);
    loadGlobal(Build::CameraManager);
    op({0x48, 0x83, 0x78, 0x60, 0});
    reject(0x84);
    loadGlobal(Build::DataManager);
    op({0x48, 0x8B, 0x50, 0x10, 0x49, 0xBA});
    immediate(player.playerData);
    op({0x4C, 0x39, 0xD2});
    reject(0x85);
    op({0x48, 0x8B, 0x40, 0x58, 0x48, 0x85, 0xC0});
    reject(0x84);
    requireZeroByte(Build::LaunchSetting);
    loadGlobal(Build::NetworkManager);
    requireZeroByte(Build::NetworkEnabled);
    loadGlobal(Build::LoginManager);
    requireZeroByte(Build::LoggedIn);

    // Windows x64 shadow space and the pickup routine's four stack flags.
    op({0x48, 0x83, 0xEC, 0x48, 0xC6, 0x44, 0x24, 0x20, 1, 0xC6, 0x44, 0x24, 0x28, 1,
        0xC6, 0x44, 0x24, 0x30, 0, 0xC6, 0x44, 0x24, 0x38, 1, 0x48, 0xB9});
    immediate(player.playerData + insertionInventoryOffset);
    op({0xBA});
    immediate(static_cast<int>(item.category));
    op({0x41, 0xB8});
    immediate(item.id);
    op({0x41, 0xB9});
    immediate(quantity);
    op({0x49, 0x8D, 0x83});
    immediate(insertionRva);
    op({0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x48, 0xC3});
    const auto abort = code.size();
    op({0xB8});
    immediate(contextChanged);
    op({0xC3});
    for (auto location : rejections) {
        auto offset = static_cast<std::int32_t>(abort - location - sizeof(std::int32_t));
        std::memcpy(code.data() + location, &offset, sizeof(offset));
    }
    return code;
}

struct PendingGrants {
    std::mutex mutex;
    std::set<DWORD> processes;
};

class Insertion {
public:
    explicit Insertion(DWORD process) : process_(process) {
        static const auto pending = std::make_shared<PendingGrants>();
        pending_ = pending;
        std::scoped_lock lock(pending_->mutex);
        if (!pending_->processes.insert(process_).second)
            throw std::runtime_error("上一次发放仍在处理，请稍后先核对背包。");
    }
    ~Insertion() {
        if (cleanup) CloseThreadpoolWait(cleanup);
        if (worker && WaitForSingleObject(worker.get(), 0) != WAIT_OBJECT_0) return;
        if (page) VirtualFreeEx(handle.get(), page, 0, MEM_RELEASE);
        std::scoped_lock lock(pending_->mutex);
        pending_->processes.erase(process_);
    }

    UniqueHandle handle;
    UniqueHandle worker;
    void* page = nullptr;
    PTP_WAIT cleanup = nullptr;

private:
    DWORD process_;
    std::shared_ptr<PendingGrants> pending_;
};

struct ClearGrantFlag {
    std::atomic_flag& flag;
    ~ClearGrantFlag() { flag.clear(); }
};
}

std::optional<std::vector<InventoryItem>> GameSession::ReadInventory(const PlayerState& expected) const {
    const auto manager = memory_.ReadPointer(image_ + Build::DataManager);
    const auto sameOwner = [&] {
        const auto player = ReadPlayer(manager);
        return player && SamePlayer(*player, expected);
    };
    if (!IsRunning() || !manager || !sameOwner()) return std::nullopt;

    const auto inventory = expected.playerData + inventoryOffset;
    const auto layout = ReadLayout(memory_, inventory);
    if (!layout) return std::nullopt;

    std::vector<InventoryItem> items;
    items.reserve(static_cast<std::size_t>(std::max(layout->split, layout->lastIndex + 1)));
    if (!ReadEntries(memory_, layout->keyBank, 0, layout->split, items)
        || !ReadEntries(memory_, layout->carryBank, layout->split, layout->lastIndex + 1, items)
        || ReadLayout(memory_, inventory) != layout || !sameOwner() || !IsRunning())
        return std::nullopt;
    return items;
}

int GameSession::CountInventoryItem(const GameItem& item, const PlayerState& player) const {
    const char* failed = "暂时无法核对当前角色的背包。";
    const auto inventory = ReadInventory(player);
    if (!inventory) throw std::runtime_error(failed);

    const bool countStacks = item.category == ItemCategory::Goods || item.maxQuantity > 1;
    int total = 0;
    for (const auto& entry : *inventory) {
        if (entry.category != item.category || entry.id != item.id) continue;
        const int quantity = countStacks ? entry.quantity : 1;
        if (quantity <= 0 || quantity > SHRT_MAX) throw std::runtime_error(failed);
        total += quantity;
    }
    return total;
}

int GameSession::ClampGrantQuantity(const GameItem& item, int requested, int owned) {
    const int limit = item.isKeyItem ? 1 : item.maxQuantity;
    // Ordinary equipment uses separate inventory records, so its catalog
    // quantity is a limit per grant. Stacks and key items share a carried limit.
    const bool carriedLimit = item.isKeyItem || item.category == ItemCategory::Goods || limit > 1;
    return std::min(requested, carriedLimit ? std::max(0, limit - owned) : limit);
}

void GameSession::InsertInventoryItem(const GameItem& item, int quantity, const PlayerState& player) {
    if (executablePath_.empty()) throw std::runtime_error("无法核对当前游戏版本的物品发放入口。");
    auto current = RequirePlayer(player);
    std::array<std::uint8_t, grantPrologue.size()> bytes{};
    if (!memory_.TryRead(image_ + insertionRva, bytes) || bytes != grantPrologue)
        throw std::runtime_error("游戏物品发放入口已变化，请重新启动游戏后再试。");
    auto insertion = std::make_unique<Insertion>(memory_.ProcessId());
    // Reserve timeout cleanup before starting an operation that can add items.
    insertion->cleanup = CreateThreadpoolWait(
        [](PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) noexcept {
            const std::unique_ptr<Insertion> completed(static_cast<Insertion*>(context));
        }, insertion.get(), nullptr);
    if (!insertion->cleanup) throw std::runtime_error("游戏未能准备本次物品发放。");
    auto code = BuildGrant(image_, current, item, quantity);
    insertion->handle = memory_.Open(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION
        | PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE | SYNCHRONIZE);
    HANDLE handle = insertion->handle.get();
    insertion->page = VirtualAllocEx(handle, nullptr, code.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!insertion->page) throw std::runtime_error("游戏未能准备本次物品发放。");
    ProcessMemory::Write(handle, reinterpret_cast<Address>(insertion->page), code);
    DWORD protection;
    if (!VirtualProtectEx(handle, insertion->page, code.size(), PAGE_EXECUTE_READ, &protection)
        || !FlushInstructionCache(handle, insertion->page, code.size()))
        throw std::runtime_error("游戏未能准备本次物品发放。");

    RequirePlayer(current);
    insertion->worker = UniqueHandle(CreateRemoteThread(handle, nullptr, 0,
        reinterpret_cast<LPTHREAD_START_ROUTINE>(insertion->page), nullptr, 0, nullptr));
    if (!insertion->worker) throw std::runtime_error("游戏未能启动本次物品发放。");
    if (WaitForSingleObject(insertion->worker.get(), 2000) != WAIT_OBJECT_0) {
        // A timed-out worker can still be using its page. Its cleanup owns the
        // original process handle and blocks overlapping grants until it exits.
        auto pending = insertion.release();
        SetThreadpoolWait(pending->cleanup, pending->worker.get(), nullptr);
        throw std::runtime_error("已发出物品发放请求，结果暂未确认。请先检查背包。");
    }
    DWORD result;
    if (!GetExitCodeThread(insertion->worker.get(), &result))
        throw std::runtime_error("已完成发放请求，请检查游戏背包核对结果。");
    if (result == contextChanged)
        throw std::runtime_error("发放前角色情况或离线状态发生变化，请重新确认。");
    if ((result & 0x80000000u) != 0)
        throw std::runtime_error("游戏未确认发放，请核对背包容量和当前数量。");
}

ItemGrantResult GameSession::GrantItem(const GameItem& requested, int quantity, const PlayerState& expected) {
    if (grantingItem_.test_and_set()) throw std::runtime_error("已有一条物品发放请求正在处理。");
    const ClearGrantFlag guard{grantingItem_};
    auto current = RequirePlayer(expected);
    if (executablePath_.empty()) throw std::runtime_error("游戏安装位置暂不可读。");
    if (!itemCatalog_) itemCatalog_ = LoadSharedItemCatalog(executablePath_);
    const auto key = [](const GameItem& item) { return std::tuple{item.isInternal, item.category, item.id}; };
    const auto wanted = std::tuple{false, requested.category, requested.id};
    const auto match = std::ranges::lower_bound(*itemCatalog_, wanted, {}, key);
    if (match == itemCatalog_->end() || key(*match) != wanted)
        throw std::runtime_error("当前版本的物品目录未找到可发放的这一项。");
    const GameItem& item = *match;
    if (quantity < 1) throw std::invalid_argument("发放数量必须至少为 1。");
    current = RequirePlayer(current);
    const int before = CountInventoryItem(item, current);
    const int accepted = ClampGrantQuantity(item, quantity, before);
    if (!accepted) {
        RequirePlayer(current);
        return {item, quantity, 0, before, 0};
    }
    InsertInventoryItem(item, accepted, current);
    auto result = ReadState().player;
    if (!result || !SamePlayer(*result, current))
        throw std::runtime_error("已提交发放，暂时无法核对结果。请先检查游戏背包。");
    int after;
    try {
        after = CountInventoryItem(item, *result);
    } catch (const std::runtime_error&) {
        throw std::runtime_error("已提交发放，暂时无法核对结果。请先检查游戏背包。");
    }
    return {item, quantity, std::max(0, after - before), after, accepted};
}

}
