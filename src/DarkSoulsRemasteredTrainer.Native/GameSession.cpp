#include "TrainerCore.hpp"

#include <bcrypt.h>
#include <tlhelp32.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <string_view>

namespace dsr {
namespace {
static_assert(sizeof(Address) == 8 && sizeof(int) == 4 && std::endian::native == std::endian::little);

struct Anchor { DWORD rva; std::string_view bytes; };
constexpr std::array anchors{
    Anchor{0x7C4626, "488B0523384B01488B4868"}, // WorldChrMan / player
    Anchor{0x24FC5B, "488B0526A8A20148894860"}, // Camera / follow target
    Anchor{0x755D40, "488B05E9475301488B4058C3"}, // GameDataMan / network options
    Anchor{0x14B0B7, "488B0572F4B301488B4810"}, // GameDataMan / player data
    Anchor{0x2CB0E0, "488B05219D9A010FB6807D0B0000C3"}, // Network mode getter
    Anchor{0x803D8E, "80783F00751F33C9E82573ACFF488B05FE6B4801C6400A00"}, // Offline startup path
    Anchor{0x339B30, "8B81EC030000C3"}, // Maximum health getter
    Anchor{0x339B60, "8B81FC030000C3"}, // Maximum stamina getter
    Anchor{0x322919, "F6812405000040488BD97536"}, // Damage suppression
    Anchor{0x29E5D9C, "80BA2405000080515F55"}, // Character hit suppression
    Anchor{0x3C403D, "8BD085C00F84DA00000083EA010F84BC000000"}, // Combat source dispatch
    Anchor{0x3C412E, "32C0488B5C24404883C4205EC3"}, // Common rejected hit result
    Anchor{0x402B77, "80B8560100008E751D4885C07408"}, // Terrain effect behavior dispatch
    Anchor{0x402B90, "488B4F184183C8FFE87315F2FF"}, // Owner passed to the terrain attack
    Anchor{0x3C406A, "4C897424384C8BB338010000498BCE"}, // Projectile contact target selection
    Anchor{0x3C40DE, "4C8B742438400FB6C7"}, // Projectile contact result
    Anchor{0x2C58024, "488B5C243032C0488B7424384883C420"}, // Rejected character hit result
    Anchor{0x132C348, "50C2374001000000"}, // Player controller animation update slot
    Anchor{0x37C276, "488B4B18488DB370010000"}, // Player controller animation object
    Anchor{0x435AC5, "F30F1081A8000000"}, // Animation-wide rate override
    Anchor{0x435AE8, "7A077505F30F104178F30F59F04532FF"}, // Native playback rate fallback and time scaling
    Anchor{0x37918B, "488B4748440FB680E0010000"}, // Controller's native ladder phase
    Anchor{0x32BDB0, "488B81C8010000C3"}, // Character's ladder rung state
    Anchor{0x84C581, "F30F104110F30F59495C"}, // Animation clip elapsed time and playback scale
    Anchor{0x2BB08A, "410F2848100F298B80000000"}, // Root-motion rotation passed to movement
    Anchor{0x2BC435, "F30F585B04"}, // Root-motion yaw applied to the current heading
    Anchor{0x322CFC, "F6812505000004753F"}, // Stamina usage guard
    Anchor{0x2D07961, "803DF604F7FE000F94C084C0"}, // Spell usage guard
    Anchor{0x2D9D517, "440FB68327050000"}, // Item usage guard
    Anchor{0x15CEC9, "F30F1035A7FD16010F28CE"}, // Shared simulation time step
    Anchor{0x15D551, "0F28CE488B0D8D17B101E8B0D90E00"}, // Step passed to world tasks
    Anchor{0x15D584, "0F28CE488B0DE272B101E83D5C1400"}, // Step passed to Havok
    Anchor{0x12CCC78, "8988883C"}, // Unmodified 1/60-second step
    Anchor{0xCE2EB2, "48F73507600101"}, // Frame clock elapsed time
    Anchor{0xCE348A, "48F7352F5A0101"}, // Frame clock wait loop
    Anchor{0xCE34C0, "48F735F9590101"}, // Frame clock wait loop refresh
    Anchor{0xCE35DA, "48F735DF580101"}, // Frame clock next scheduled frame
    Anchor{0x74A28D, "4D8BF1488BF983F8FF745B4584C07529"}, // Queued inventory use guard
    Anchor{0x6A0DF0, "488B0539975E01488B48104885C974078B8190000000C3"}, // Local character level getter
    Anchor{0x5322D9, "4C8B0520BD74014863C9488D04C9413B54C010"}, // Parameter manager getter
    Anchor{0x2E2937, "4885D27416BA42000000E83A1C120084C07408F30F103D3A887401"}, // Item discovery equipment bonus
    Anchor{0x2E2952, "F30F1005123333010F2FC67776F30F100D65B3FF00"}, // Item discovery base calculation
    Anchor{0x2E29CD, "F30F1005CB2F03010F28742430F30F58C70F287C24204883C448C3"}, // Item discovery maximum base
    Anchor{0x1A2B18C, "00000040"}, // Item discovery equipment bonus value
    Anchor{0x6B2EA3, "E848FBC2FF4533ED44896C24204183C9FF448BC0"}, // Item discovery status-panel read
    Anchor{0x3FC6C9, "E8128BFFFF41B1010F28D08BD7488D4C2438"}, // Item discovery drop calculation
    Anchor{0x2FC4A0, "44383DB3B99701751C488B05A0B99701488B4868483B8E30010000"}, // Local-player damage override
    Anchor{0x4051CE, "E85D4700000F2EF07A027405F3440F59E0"}, // Attacker damage-rate accumulation
    Anchor{0x323200, "4C63CA488D91280400004489442418"}, // Remaining status resistance clamp
    Anchor{0x323347, "4833D2442BC5488BCBE8ABFEFFFF"}, // Poison subtracts remaining resistance
    Anchor{0x35C1BC, "448B8500010000E83870FCFF448B8504010000BA02000000"}, // Status type mapping
    Anchor{0x35C8B4, "448B872804000033D2488BCFE83B69FCFF"}, // Native refill to the resistance limit
    Anchor{0x31B750, "83FA1377084863C28B448124C3"}, // Equipment slot getter
    Anchor{0x74E760, "48895C24084C63D2458BD9418BD885D20F88A500"}, // Equipment durability routine
    Anchor{0x7479E0, "48895C2418895424105556574154415541564157488D6C24F9"}, // Native inventory insertion
    Anchor{0x74E8E9, "80791001750A4439317505396904"}, // Active inventory item predicate
    Anchor{0x74EA9C, "0FB74A36B8630000006685C97E030FBFC1394308"}, // Inventory goods stack cap
    Anchor{0x74F928, "0FB688E200000080F90D740980F90E0F853DFFFFFF488B5C2470B8E7030000"}, // Inventory ammunition stack cap
};
constexpr std::string_view supportedHash = "A45AAA36DD2F6CC151670A639EA5547043CF38EA79FF4178B963C6ED71F98D7B";

bool MatchesHex(std::span<const std::uint8_t> bytes, std::string_view hex) {
    if (bytes.size() * 2 != hex.size()) return false;
    constexpr std::string_view digits = "0123456789ABCDEF";
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (digits[bytes[i] >> 4] != hex[2 * i] || digits[bytes[i] & 15] != hex[2 * i + 1])
            return false;
    }
    return true;
}

template<class T>
bool ReadFileValue(std::span<const std::uint8_t> bytes, std::size_t offset, T& value) {
    if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) return false;
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return true;
}

bool VerifyImage(std::span<const std::uint8_t> file) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!ReadFileValue(file, 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0
        || !ReadFileValue(file, static_cast<std::size_t>(dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE
        || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64
        || nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64)
        || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC
        || nt.OptionalHeader.SizeOfImage != Build::ImageSize)
        return false;

    auto sections = static_cast<std::size_t>(dos.e_lfanew) + offsetof(IMAGE_NT_HEADERS64, OptionalHeader)
        + nt.FileHeader.SizeOfOptionalHeader;
    for (auto anchor : anchors) {
        bool matched = false;
        for (unsigned i = 0; i < nt.FileHeader.NumberOfSections; ++i) {
            IMAGE_SECTION_HEADER section{};
            if (!ReadFileValue(file, sections + i * sizeof(section), section)) return false;
            if (anchor.rva < section.VirtualAddress) continue;
            auto relative = anchor.rva - section.VirtualAddress;
            auto length = anchor.bytes.size() / 2;
            if (relative >= section.SizeOfRawData || length > section.SizeOfRawData - relative) continue;
            auto offset = static_cast<std::size_t>(section.PointerToRawData) + relative;
            matched = offset <= file.size() && length <= file.size() - offset
                && MatchesHex(file.subspan(offset, length), anchor.bytes);
            break;
        }
        if (!matched) return false;
    }

    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    std::array<std::uint8_t, 32> hash{};
    auto result = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(file.data()),
        static_cast<ULONG>(file.size()), hash.data(), static_cast<ULONG>(hash.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return result >= 0 && MatchesHex(hash, supportedHash);
}

bool VerifyLoadedImage(const ProcessMemory& memory, Address image) {
    std::array<std::uint8_t, 32> bytes{};
    for (auto anchor : anchors) {
        auto region = std::span(bytes).first(anchor.bytes.size() / 2);
        if (!memory.TryRead(image + anchor.rva, region) || !MatchesHex(region, anchor.bytes)) return false;
    }
    return true;
}

UniqueHandle Snapshot(DWORD flags, DWORD pid) {
    for (int retry = 0; retry < 4; ++retry) {
        UniqueHandle result(CreateToolhelp32Snapshot(flags, pid));
        if (result || GetLastError() != ERROR_BAD_LENGTH) return result;
    }
    return UniqueHandle{};
}

UniqueHandle OpenProcessHandle(DWORD processId, DWORD access) {
    UniqueHandle result(OpenProcess(access, FALSE, processId));
    if (!result) throw std::runtime_error("无法访问游戏进程，请检查权限后重试。");
    return result;
}

DWORD FindGameProcess() {
    auto snapshot = Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Process32FirstW(snapshot.get(), &entry))
        throw std::runtime_error("暂时无法枚举游戏进程，请重试。");

    DWORD id = 0;
    do {
        if (_wcsicmp(entry.szExeFile, Build::ExeName) != 0) continue;
        if (id) throw std::runtime_error("检测到多个游戏实例，请保留一个实例后重试。");
        id = entry.th32ProcessID;
    } while (Process32NextW(snapshot.get(), &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES) throw std::runtime_error("无法确认游戏进程，请重试。");
    return id;
}
}

bool IsSupportedExe(const std::filesystem::path& path) {
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER fileSize{};
    if (!file || !GetFileSizeEx(file.get(), &fileSize) || fileSize.QuadPart <= 0 || fileSize.QuadPart > 256 * 1024 * 1024)
        return false;
    UniqueHandle mapping(CreateFileMappingW(file.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
    if (!mapping) return false;
    auto bytes = static_cast<const std::uint8_t*>(MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, 0));
    if (!bytes) return false;
    bool verified = VerifyImage({bytes, static_cast<std::size_t>(fileSize.QuadPart)});
    UnmapViewOfFile(bytes);
    return verified;
}

std::filesystem::path FindInstalledExe() {
    constexpr wchar_t key[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App 570940";
    for (DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
        std::vector<wchar_t> directory(32768);
        DWORD size = static_cast<DWORD>(directory.size() * sizeof(wchar_t));
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"InstallLocation", RRF_RT_REG_SZ | view,
            nullptr, directory.data(), &size) != ERROR_SUCCESS || !directory.front())
            continue;
        auto path = std::filesystem::path(directory.data()) / Build::ExeName;
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error)) return path;
    }
    return {};
}

ProcessMemory::ProcessMemory(DWORD processId)
    : processId_(processId), readHandle_(OpenProcessHandle(processId, PROCESS_VM_READ | SYNCHRONIZE)) {}

bool ProcessMemory::IsRunning() const {
    return WaitForSingleObject(readHandle_.get(), 0) == WAIT_TIMEOUT;
}

bool ProcessMemory::TryRead(Address address, std::span<std::uint8_t> buffer) const {
    SIZE_T read = 0;
    return address >= 0x10000 && ReadProcessMemory(readHandle_.get(), reinterpret_cast<const void*>(address),
        buffer.data(), buffer.size(), &read) && read == buffer.size();
}

Address ProcessMemory::ReadPointer(Address address) const {
    Address value{};
    if (!TryRead(address, {reinterpret_cast<std::uint8_t*>(&value), sizeof(value)})) return 0;
    return value >= 0x10000 && value < 0x8000'0000'0000 ? value : 0;
}

int ProcessMemory::ReadByte(Address address) const {
    std::uint8_t value{};
    return TryRead(address, {&value, 1}) ? value : -1;
}

bool ProcessMemory::TryReadInt32(Address address, int& value) const {
    int candidate = 0;
    bool read = TryRead(address, {reinterpret_cast<std::uint8_t*>(&candidate), sizeof(candidate)});
    value = read ? candidate : 0;
    return read;
}

bool ProcessMemory::TryReadSingle(Address address, float& value) const {
    int bits;
    bool read = TryReadInt32(address, bits);
    value = std::bit_cast<float>(bits);
    return read;
}

bool ProcessMemory::CanVerifyNoCoopModule() const {
    auto snapshot = Snapshot(TH32CS_SNAPMODULE, processId_);
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Module32FirstW(snapshot.get(), &entry)) return false;
    do {
        if (_wcsicmp(entry.szModule, L"ds1sc.dll") == 0) return false;
    } while (Module32NextW(snapshot.get(), &entry));
    return GetLastError() == ERROR_NO_MORE_FILES && IsRunning();
}

UniqueHandle ProcessMemory::Open(DWORD access) const {
    if (!IsRunning()) throw std::runtime_error("游戏已退出。");
    auto handle = OpenProcessHandle(processId_, access);
    if (!IsRunning()) throw std::runtime_error("游戏已退出。");
    return handle;
}

UniqueHandle ProcessMemory::OpenWriter() const {
    return Open(PROCESS_VM_OPERATION | PROCESS_VM_WRITE);
}

void ProcessMemory::Write(HANDLE writer, Address address, std::span<const std::uint8_t> data) {
    SIZE_T written = 0;
    if (address < 0x10000 || !WriteProcessMemory(writer, reinterpret_cast<void*>(address),
        data.data(), data.size(), &written))
        throw std::runtime_error("无法写入游戏的角色数值。");
    if (written != data.size()) throw std::runtime_error("写入结果不完整，请重新读取角色数值。");
}

void ProcessMemory::WriteInt32(HANDLE writer, Address address, int value) {
    Write(writer, address, {reinterpret_cast<const std::uint8_t*>(&value), sizeof(value)});
}

void ProcessMemory::WriteByte(HANDLE writer, Address address, std::uint8_t value) {
    Write(writer, address, {&value, 1});
}

GameSession::GameSession(ProcessMemory memory, Address image, std::filesystem::path executablePath)
    : memory_(std::move(memory)), image_(image), executablePath_(std::move(executablePath)) {}

std::unique_ptr<GameSession> GameSession::Connect(bool allowMissing) {
    DWORD pid = FindGameProcess();
    if (!pid) {
        if (allowMissing) return {};
        throw std::runtime_error("未找到游戏。请先从 Steam 启动《黑暗之魂：重制版》。");
    }
    ProcessMemory memory(pid);
    auto snapshot = Snapshot(TH32CS_SNAPMODULE, pid);
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (!snapshot || !Module32FirstW(snapshot.get(), &module))
        throw std::runtime_error("暂时无法读取游戏模块，请重试。");
    auto queryHandle = memory.Open(PROCESS_QUERY_LIMITED_INFORMATION);
    std::wstring executable(32768, L'\0');
    DWORD chars = static_cast<DWORD>(executable.size());
    if (!QueryFullProcessImageNameW(queryHandle.get(), 0, executable.data(), &chars))
        throw std::runtime_error("暂时无法读取游戏路径，请重试。");
    executable.resize(chars);
    std::filesystem::path path(std::move(executable));
    Address image = reinterpret_cast<Address>(module.modBaseAddr);
    if (_wcsicmp(module.szModule, Build::ExeName) != 0 || module.modBaseSize != Build::ImageSize
        || _wcsicmp(path.filename().c_str(), Build::ExeName) != 0
        || !IsSupportedExe(path) || !VerifyLoadedImage(memory, image))
        throw std::runtime_error("当前游戏版本未适配。支持 Steam Build 10943698。");
    if (!memory.IsRunning()) throw std::runtime_error("连接时游戏已退出。");
    return std::unique_ptr<GameSession>(new GameSession(std::move(memory), image, std::move(path)));
}

SessionState GameSession::ReadState() const {
    if (!IsRunning()) return {};
    auto data = memory_.ReadPointer(image_ + Build::DataManager);
    auto player = ReadPlayer(data);
    auto options = memory_.ReadPointer(data + Build::NetworkOptions);
    auto network = memory_.ReadPointer(image_ + Build::NetworkManager);
    auto login = memory_.ReadPointer(image_ + Build::LoginManager);
    int launch = memory_.ReadByte(options + Build::LaunchSetting);
    int enabled = memory_.ReadByte(network + Build::NetworkEnabled);
    int loggedIn = memory_.ReadByte(login + Build::LoggedIn);
    const bool onlineConfirmed = launch == 1 || loggedIn == 1;
    if (onlineConfirmed || enabled == 1)
        return {SessionMode::Online, player, onlineConfirmed};
    const auto mode = launch == 0 && enabled == 0 && loggedIn == 0 && memory_.CanVerifyNoCoopModule()
        ? SessionMode::Offline : SessionMode::Unknown;
    return {mode, player};
}

std::optional<PlayerState> GameSession::ReadPlayer(Address data) const {
    auto camera = memory_.ReadPointer(image_ + Build::CameraManager);
    auto focus = memory_.ReadPointer(camera + Build::FollowCameraTarget);
    auto world = memory_.ReadPointer(image_ + Build::WorldManager);
    auto player = memory_.ReadPointer(world + Build::Player);
    auto playerData = memory_.ReadPointer(data + Build::PlayerData);
    if (!focus || !player || !playerData) return std::nullopt;

    std::array<int, (Build::MaxStamina - Build::Health) / sizeof(int) + 1> stats{};
    auto bytes = std::span(reinterpret_cast<std::uint8_t*>(stats.data()), sizeof(stats));
    int souls;
    if (!memory_.TryRead(player + Build::Health, bytes) || !memory_.TryReadInt32(playerData + Build::Souls, souls))
        return std::nullopt;

    int hp = stats[0];
    int maxHp = stats[(Build::MaxHealth - Build::Health) / sizeof(int)];
    int stamina = stats[(Build::Stamina - Build::Health) / sizeof(int)];
    int maxStamina = stats[(Build::MaxStamina - Build::Health) / sizeof(int)];
    if (maxHp <= 0 || maxHp > 100000 || maxStamina <= 0 || maxStamina > 10000 || hp < 0 || hp > maxHp
        || stamina < -10000 || stamina > maxStamina || souls < 0)
        return std::nullopt;
    if (memory_.ReadPointer(image_ + Build::WorldManager) != world || memory_.ReadPointer(world + Build::Player) != player
        || memory_.ReadPointer(image_ + Build::DataManager) != data || memory_.ReadPointer(data + Build::PlayerData) != playerData
        || memory_.ReadPointer(image_ + Build::CameraManager) != camera || memory_.ReadPointer(camera + Build::FollowCameraTarget) != focus)
        return std::nullopt;
    return PlayerState{hp, maxHp, stamina, maxStamina, souls, player, playerData};
}

bool GameSession::SamePlayer(const PlayerState& left, const PlayerState& right) {
    return left.player == right.player && left.playerData == right.playerData;
}

PlayerState GameSession::RequirePlayer(const PlayerState& expected, bool requireAlive) const {
    auto state = ReadState();
    if (state.mode != SessionMode::Offline)
        throw std::runtime_error("请在游戏的网络设置中选择离线启动，重进游戏后再连接。");
    if (!state.player || (requireAlive && state.player->health <= 0) || !SamePlayer(*state.player, expected))
        throw std::runtime_error("角色已切换或暂未就绪，请进入游戏后重试。");
    return *state.player;
}

void GameSession::SetSouls(int souls, const PlayerState& expected) {
    if (souls < 0 || souls > MaxSouls) throw std::invalid_argument("魂数量须为 0 到 999999999 的整数。");
    auto current = RequirePlayer(expected);
    auto writer = memory_.OpenWriter();
    current = RequirePlayer(current);
    if (current.souls != expected.souls)
        throw std::runtime_error("游戏中的魂数量已变化，请核对当前值后重试。");
    ProcessMemory::WriteInt32(writer.get(), current.playerData + Build::Souls, souls);
    auto updated = ReadState().player;
    if (!updated || !SamePlayer(*updated, current) || updated->souls != souls)
        throw std::runtime_error("已写入，游戏状态随后发生变化。请核对屏幕上的当前值。");
}

}
