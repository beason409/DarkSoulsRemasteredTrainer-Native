#include "TrainerCore.hpp"

#include <tlhelp32.h>

#include <chrono>
#include <cstring>
#include <iostream>
#include <limits>
#include <string_view>
#include <thread>

namespace {
using namespace dsr;
using namespace std::chrono;

constexpr auto interval = milliseconds(25);
constexpr int missing = std::numeric_limits<int>::min();
constexpr Address sessionManagerRva = 0x1C7D010;
constexpr int memberStride = 0x40;
constexpr int rosterStride = 0x660;

struct Observation {
    std::array<Address, 12> owners{};
    int launch = missing;
    int enabled = missing;
    int loggedIn = missing;
    int stage = missing;
    int members = missing;
    int eventCount = missing;
    int registeredSlots = missing;
    int joinKind = missing;
    int actorReadable = missing;
    bool operator==(const Observation&) const = default;
};

int ReadInt(const ProcessMemory& memory, Address address, int min, int max) {
    int value = 0;
    return memory.TryReadInt32(address, value) && value >= min && value <= max ? value : missing;
}

int ReadFlag(const ProcessMemory& memory, Address address) {
    const int value = memory.ReadByte(address);
    return value >= 0 && value <= 1 ? value : missing;
}

int MemberCount(const ProcessMemory& memory, Address session, std::span<Address, 2> bounds) {
    if (!memory.TryRead(session + 0x1F0, {reinterpret_cast<std::uint8_t*>(bounds.data()), bounds.size_bytes()}))
        return missing;
    const auto begin = bounds[0];
    const auto end = bounds[1];
    if (!begin && !end) return 0;
    if (begin < 0x10000 || end < begin || end >= 0x8000'0000'0000 || (end - begin) % memberStride != 0
        || end - begin > 6 * memberStride)
        return missing;
    return static_cast<int>((end - begin) / memberStride);
}

int RegisteredSlots(const ProcessMemory& memory, Address roster) {
    int count = 0;
    for (int slot = 0; slot < 5; ++slot) {
        int entry = 0;
        if (!memory.TryReadInt32(roster + slot * rosterStride + 0x10, entry)) return missing;
        count += entry != -1;
    }
    return count;
}

Observation Observe(const ProcessMemory& memory, Address image) {
    const auto data = memory.ReadPointer(image + Build::DataManager);
    const auto options = memory.ReadPointer(data + Build::NetworkOptions);
    const auto network = memory.ReadPointer(image + Build::NetworkManager);
    const auto login = memory.ReadPointer(image + Build::LoginManager);
    const auto session = memory.ReadPointer(image + sessionManagerRva);
    const auto eventParty = memory.ReadPointer(network + 0xCC8);
    const auto roster = memory.ReadPointer(data + 0x18);
    const auto world = memory.ReadPointer(image + Build::WorldManager);
    const auto player = memory.ReadPointer(world + Build::Player);
    const auto playerData = memory.ReadPointer(data + Build::PlayerData);
    Observation sample;
    sample.owners = {data, options, network, login, session, eventParty, roster, world, player, playerData};
    sample.launch = ReadFlag(memory, options + Build::LaunchSetting);
    sample.enabled = ReadFlag(memory, network + Build::NetworkEnabled);
    sample.loggedIn = ReadFlag(memory, login + Build::LoggedIn);
    sample.stage = ReadInt(memory, session + 0xF8, 0, 8);
    sample.members = MemberCount(memory, session, std::span<Address, 2>{sample.owners.data() + 10, 2});
    // The event count includes native helpers or other character records.
    // It is distinct from the session member vector and registered data slots.
    sample.eventCount = ReadInt(memory, eventParty + 0x18, 0, 12);
    sample.registeredSlots = RegisteredSlots(memory, roster);
    sample.joinKind = ReadInt(memory, network + 0xCC0, -128, 128);
    if (world && data) sample.actorReadable = player && playerData ? 1 : 0;
    return sample;
}

void RequireAnchor(const ProcessMemory& memory, Address address, std::string_view hex) {
    std::array<std::uint8_t, 32> buffer{};
    const auto bytes = std::span(buffer).first(hex.size() / 2);
    constexpr std::string_view digits = "0123456789ABCDEF";
    if (!memory.TryRead(address, bytes)) throw std::runtime_error("无法读取联机观察点。请关闭已有修改后再试。");
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (digits[bytes[i] >> 4] != hex[2 * i] || digits[bytes[i] & 15] != hex[2 * i + 1])
            throw std::runtime_error("游戏的联机观察点与已验证的版本不符。");
    }
}

Address GetImage(DWORD pid) {
    UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid));
    MODULEENTRY32W module{};
    module.dwSize = sizeof(module);
    if (!snapshot || !Module32FirstW(snapshot.get(), &module)
        || _wcsicmp(module.szModule, Build::ExeName) != 0 || module.modBaseSize != Build::ImageSize)
        throw std::runtime_error("无法确认当前游戏的模块版本。");
    return reinterpret_cast<Address>(module.modBaseAddr);
}

std::atomic_bool stop{};
BOOL WINAPI StopOnControl(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    stop.store(true, std::memory_order_relaxed);
    return TRUE;
}

void WriteLog(HANDLE log, std::string_view text) {
    DWORD written = 0;
    if (!WriteFile(log, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) || written != text.size())
        throw std::runtime_error("无法保存只读记录。请检查输出目录或可用空间。");
}

std::filesystem::path DefaultOutput() {
    std::wstring exe(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (!size || size == exe.size()) throw std::runtime_error("无法确定记录目录。请指定 --output。");
    exe.resize(size);
    SYSTEMTIME now{};
    GetSystemTime(&now);
    std::array<wchar_t, 64> name{};
    swprintf_s(name.data(), name.size(), L"DSR-session-%04u%02u%02u-%02u%02u%02u-%03uZ.csv",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
    return std::filesystem::path(exe).parent_path() / name.data();
}

int ParseSeconds(std::wstring_view value) {
    int seconds = 0;
    if (value.empty() || value.size() > 5) throw std::invalid_argument("记录时间须为 1 到 86400 秒。");
    for (const auto digit : value) {
        if (digit < L'0' || digit > L'9') throw std::invalid_argument("记录时间须为 1 到 86400 秒。");
        seconds = seconds * 10 + static_cast<int>(digit - L'0');
    }
    if (seconds <= 0 || seconds > 86400) throw std::invalid_argument("记录时间须为 1 到 86400 秒。");
    return seconds;
}

std::string CsvRow(long long begin, long long end, const Observation& sample, bool stable) {
    auto row = "10943698," + std::to_string(begin) + ',' + std::to_string(end) + (stable ? ",1" : ",0");
    for (const int value : {sample.launch, sample.enabled, sample.loggedIn, sample.stage, sample.members,
             sample.eventCount, sample.registeredSlots, sample.joinKind, sample.actorReadable}) {
        row += ',';
        if (stable && value != missing) row += std::to_string(value);
    }
    row += "\r\n";
    return row;
}

void Record(int seconds, std::filesystem::path output) {
    const auto game = GameSession::Connect();
    ProcessMemory memory(game->ProcessId());
    const auto image = GetImage(game->ProcessId());
    if (!game->IsRunning()) throw std::runtime_error("游戏已退出。");
    RequireAnchor(memory, image + 0x4A7B70, "488B0D99547D01E914540600");
    RequireAnchor(memory, image + 0x50CDE0, "83B9F8000000030F94C0C3");
    RequireAnchor(memory, image + 0x50CF90, "83B9F8000000040F94C0C3");
    RequireAnchor(memory, image + 0x50CE80, "83B9F8000000060F94C0C3");
    RequireAnchor(memory, image + 0x50BD90, "488B81F8010000482B81F001000048C1F806C3");
    RequireAnchor(memory, image + 0x2C9C90, "488B0571B19A01488B80C80C0000C3");
    RequireAnchor(memory, image + 0x4AC279, "837818010F9FC0");
    RequireAnchor(memory, image + 0x2CAD30, "488B05D1A09A018B80C00C0000C3");
    RequireAnchor(memory, image + 0x7555D5, "4863C1488B0D514F53014869C06006000048034118C3");
    RequireAnchor(memory, image + 0x48F8D2, "837810FF740D0FB68818010000");

    if (output.empty()) output = DefaultOutput();
    UniqueHandle log(CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!log) throw std::runtime_error("无法创建新的记录文件。请检查目录权限或使用新文件名。");
    WriteLog(log.get(), "build,begin_us,end_us,stable,launch_online,network_enabled,logged_in,session_stage,"
        "session_members,event_member_count,registered_slots,join_kind,actor_readable\r\n");
    SetConsoleCtrlHandler(StopOnControl, TRUE);
    std::cout << "正在只读记录。可继续正常游玩，按 Ctrl+C 停止。\n" << std::flush;
    const auto start = steady_clock::now();
    const auto deadline = start + std::chrono::seconds(seconds);
    int samples = 0, unstable = 0;
    while (!stop.load(std::memory_order_relaxed) && memory.IsRunning()) {
        const auto began = steady_clock::now();
        if (began >= deadline) break;
        const auto sample = Observe(memory, image);
        const bool stable = sample == Observe(memory, image);
        const auto ended = steady_clock::now();
        WriteLog(log.get(), CsvRow(duration_cast<microseconds>(began - start).count(),
            duration_cast<microseconds>(ended - start).count(), sample, stable));
        ++samples;
        unstable += !stable;
        std::this_thread::sleep_until(began + interval);
    }
    SetConsoleCtrlHandler(StopOnControl, FALSE);
    if (!FlushFileBuffers(log.get())) throw std::runtime_error("无法确认记录文件已经保存。");
    const auto filename = output.filename().u8string();
    std::cout << "记录已保存。" << reinterpret_cast<const char*>(filename.c_str())
              << "，共 " << samples << " 次采样，" << unstable << " 次读数发生变化。\n";
}

void SelfTest() {
    // A local fixture and the same read-only handle validate offset, bound and missing-data handling.
    std::vector<std::uint8_t> image(Build::ImageSize);
    std::array<std::uint8_t, 0x250> session{};
    std::array<std::uint8_t, 0xE00> network{};
    std::array<std::uint8_t, 0x30> eventParty{};
    std::array<std::uint8_t, 2 * memberStride> members{};
    const auto address = [](const auto& object) { return reinterpret_cast<Address>(object.data()); };
    const auto put = [](auto& object, std::size_t offset, const auto& value) {
        std::memcpy(object.data() + offset, &value, sizeof(value));
    };
    put(image, sessionManagerRva, address(session));
    put(image, Build::NetworkManager, address(network));
    put(network, 0xCC8, address(eventParty));
    put(network, 0xCC0, -2);
    put(network, Build::NetworkEnabled, std::uint8_t{1});
    put(eventParty, 0x18, 3);
    put(session, 0xF8, 4);
    put(session, 0x1F0, address(members));
    put(session, 0x1F8, address(members) + members.size());
    ProcessMemory reader(GetCurrentProcessId());
    const auto sample = Observe(reader, address(image));
    if (sample.stage != 4 || sample.members != 2 || sample.eventCount != 3 || sample.joinKind != -2
        || sample.enabled != 1 || sample.actorReadable != missing || sample.registeredSlots != missing
        || CsvRow(0, 10, sample, true) != "10943698,0,10,1,,1,,4,2,3,,-2,\r\n")
        throw std::runtime_error("只读记录测试失败。");
    put(session, 0x1F8, address(members) + 1);
    put(session, 0xF8, 9);
    const auto invalid = Observe(reader, address(image));
    if (invalid.stage != missing || invalid.members != missing || invalid == sample
        || CsvRow(10, 20, invalid, false) != "10943698,10,20,0,,,,,,,,,\r\n")
        throw std::runtime_error("无效或不稳定读数测试失败。");
    std::cout << "PASS read-only session recording fixture, invalid samples and privacy-safe CSV\n";
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        std::cout << "DsrSessionWatch.exe [--seconds 600] [--output 新文件.csv]\n"
                     "只读记录游戏联机信号。默认记录 10 分钟，保存到程序所在目录。\n";
        return 0;
    }
    int result = 0;
    try {
        if (argc == 2 && std::wstring_view(argv[1]) == L"--self-test") {
            SelfTest();
            return 0;
        }
        int seconds = 600;
        std::filesystem::path output;
        for (int arg = 1; arg < argc; ++arg) {
            const std::wstring_view option(argv[arg]);
            if (option == L"--seconds" && arg + 1 < argc) seconds = ParseSeconds(argv[++arg]);
            else if (option == L"--output" && arg + 1 < argc) output = argv[++arg];
            else throw std::invalid_argument("参数无法识别。使用 --help 查看用法。");
        }
        Record(seconds, std::move(output));
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    if (argc == 1 && GetConsoleWindow()) {
        std::cout << "按 Enter 关闭。\n" << std::flush;
        std::cin.get();
    }
    return result;
}
