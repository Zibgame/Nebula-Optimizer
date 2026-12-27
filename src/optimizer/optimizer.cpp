#include <winsock2.h>
#include "optimizer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>
#include <atomic>
#include <cstdint>
#include <unordered_set>
#include <tlhelp32.h>
#include <shellapi.h>
#include <shlobj.h>
#include <powrprof.h>
#include <objbase.h>
#include <winsvc.h>
#include <iphlpapi.h>
#include <psapi.h>
#include <ws2tcpip.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <chrono>
#include <cwctype>
#include "json.hpp"
#include "power_qos.hpp"

namespace {

// Set when the console closes: the session must not start again behind the exit.
std::atomic<bool> shutting_down{false};

// Tweaks that are applied and undone together.
const std::vector<size_t> GAME_TWEAKS = {13, 14, 26, 27, 54, 55};
const std::vector<size_t> BACKGROUND_TWEAKS = {11, 19, 20, 21, 22, 29, 30, 31,
    32, 33, 34, 35, 36, 56, 60, 61, 62, 63, 64, 65, 66};
const std::vector<size_t> POWER_TWEAKS = {0, 23, 24, 25, 44, 37, 38, 39, 71, 72, 73};
const std::vector<size_t> REGISTRY_TWEAKS = {2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 16,
    17, 18, 70, 76, 77};
const std::vector<size_t> INPUT_TWEAKS = {40, 41, 42, 43, 75};
const std::vector<size_t> DESKTOP_TWEAKS = {68, 69};
const std::vector<size_t> DRIVER_TWEAKS = {46, 47, 48, 49, 50, 51, 52, 53, 74};
const std::vector<size_t> NETWORK_TWEAKS = {45, 46, 47, 48, 49, 50, 51, 52, 53, 74};
const std::vector<size_t> LAUNCH_TWEAKS = {28, 45, 46, 47, 48, 49, 50, 51, 52, 53,
    74, 58, 59, 67};
constexpr size_t POWER_KIND_TWEAK[] = {23, 24, 25, 37, 37, 38, 39, 44, 71, 72, 72, 73};

constexpr const char* MMCSS_PROFILE =
    "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
constexpr const char* MMCSS_GAMES =
    "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";
constexpr GUID CPU_EPP = {0x36687f9e, 0xe3a5, 0x4dbf,
                          {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63}};
constexpr GUID CPU_SUBGROUP = {0x54533251, 0x82be, 0x4824,
                               {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00}};
constexpr GUID PCIE_ASPM = {0xee12f906, 0xd277, 0x404b,
                            {0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5}};
constexpr GUID PCIE_SUBGROUP = {0x501a4d13, 0x42af, 0x4429,
                                {0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20}};
constexpr GUID CPU_BOOST = {0xbe337238, 0x0d82, 0x4146,
                            {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7}};
constexpr GUID CPU_MINIMUM = {0x893dee8e, 0x2bef, 0x41e0,
                              {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c}};
constexpr GUID CORE_PARKING = {0x0cc5b647, 0xc1df, 0x4637,
                               {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83}};
constexpr GUID CORE_PARKING_1 = {0x0cc5b647, 0xc1df, 0x4637,
                                 {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x84}};
constexpr GUID WIFI_SUBGROUP = {0x19cbb8fa, 0x5279, 0x450e,
                                {0x9f, 0xac, 0x8a, 0x3d, 0x5f, 0xed, 0xd0, 0xc1}};
constexpr GUID WIFI_POWER = {0x12bbebe6, 0x58d6, 0x4636,
                             {0x95, 0xbb, 0x32, 0x17, 0xef, 0x86, 0x7c, 0x1a}};
constexpr GUID USB_SUBGROUP = {0x2a737441, 0x1930, 0x4402,
                               {0x8d, 0x77, 0xb2, 0xbe, 0xbb, 0xa3, 0x08, 0xa3}};
constexpr GUID USB_SUSPEND = {0x48e6b7a6, 0x50f5, 0x4782,
                              {0xa5, 0xd4, 0x53, 0xbb, 0x8f, 0x07, 0xe2, 0x26}};
constexpr GUID DISK_SUBGROUP = {0x0012ee47, 0x9041, 0x4b5d,
                                {0x9b, 0x77, 0x53, 0x5f, 0xba, 0x8b, 0x14, 0x42}};
constexpr GUID AHCI_LINK_POWER = {0x0b2d69d7, 0xa2a1, 0x449c,
                                  {0x96, 0x80, 0xf9, 0x1c, 0x70, 0x52, 0x1c, 0x60}};
constexpr GUID NVME_PRIMARY_LATENCY = {0xfc95af4d, 0x40e7, 0x4b6d,
                                       {0x83, 0x5a, 0x56, 0xd1, 0x31, 0xdb, 0xc8, 0x0e}};
constexpr GUID NVME_SECONDARY_LATENCY = {0xdbc9e238, 0x6de9, 0x49e3,
                                         {0x92, 0xcd, 0x8c, 0x2b, 0x49, 0x46, 0xb4, 0x72}};
constexpr GUID DISK_IDLE_TIMEOUT = {0x6738e2c4, 0xe8a5, 0x4a42,
                                    {0xb1, 0x6a, 0xe0, 0x40, 0xe7, 0x69, 0x75, 0x6e}};

const GUID* power_subgroup(unsigned int kind)
{
    return kind == 0 || kind == 2 || kind == 3 || kind == 4 || kind == 7 ?
           &CPU_SUBGROUP :
           kind == 1 ? &PCIE_SUBGROUP :
           kind == 5 ? &WIFI_SUBGROUP :
           kind == 6 ? &USB_SUBGROUP :
           (kind >= 8 && kind <= 11) ? &DISK_SUBGROUP : nullptr;
}

const GUID* power_setting(unsigned int kind)
{
    return kind == 0 ? &CPU_EPP : kind == 1 ? &PCIE_ASPM :
           kind == 2 ? &CPU_BOOST : kind == 3 ? &CORE_PARKING :
           kind == 4 ? &CORE_PARKING_1 : kind == 5 ? &WIFI_POWER :
           kind == 6 ? &USB_SUSPEND : kind == 7 ? &CPU_MINIMUM :
           kind == 8 ? &AHCI_LINK_POWER :
           kind == 9 ? &NVME_PRIMARY_LATENCY :
           kind == 10 ? &NVME_SECONDARY_LATENCY :
           kind == 11 ? &DISK_IDLE_TIMEOUT : nullptr;
}

std::string guid_text(const GUID& guid)
{
    wchar_t wide[40]{};
    char narrow[40]{};
    if (!StringFromGUID2(guid, wide, 40) ||
        !WideCharToMultiByte(CP_ACP, 0, wide, -1, narrow, 40, nullptr, nullptr))
        return {};
    return narrow;
}

bool parse_guid(const std::string& value, GUID& guid)
{
    wchar_t wide[40]{};
    if (!MultiByteToWideChar(CP_ACP, 0, value.c_str(), -1, wide, 40))
        return false;
    return CLSIDFromString(wide, &guid) == S_OK;
}

bool write_registry(HKEY root, const char* path, const char* name,
                    DWORD type, const void* data, DWORD size)
{
    HKEY key = nullptr;
    if (RegCreateKeyExA(root, path, 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    const LONG result = RegSetValueExA(key, name, 0, type,
                                      static_cast<const BYTE*>(data), size);
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

bool read_registry_value(HKEY root, const char* path, const char* name,
                         DWORD& type, std::vector<unsigned char>& data)
{
    HKEY key = nullptr;
    if (RegOpenKeyExA(root, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
    {
        return false;
    }
    DWORD size = 0;
    bool found = RegQueryValueExA(key, name, nullptr, &type, nullptr, &size) ==
                 ERROR_SUCCESS;
    if (found)
    {
        data.resize(size);
        found = RegQueryValueExA(key, name, nullptr, &type, data.data(), &size) ==
                ERROR_SUCCESS;
        data.resize(found ? size : 0);
    }
    RegCloseKey(key);
    return found;
}

void save_power_plan(char* output, size_t output_size)
{
    output[0] = '\0';
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) != ERROR_SUCCESS || !active)
        return;
    const std::string value = guid_text(*active);
    LocalFree(active);
    if (value.size() + 1 <= output_size)
        std::memcpy(output, value.c_str(), value.size() + 1);
}

std::string executable_directory(const std::string& path)
{
    const size_t separator = path.find_last_of("\\/");
    return separator == std::string::npos ? std::string() : path.substr(0, separator);
}

bool is_admin()
{
    BOOL member = FALSE;
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
    PSID administrators = nullptr;
    if (AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                                 &administrators)) {
        CheckTokenMembership(nullptr, administrators, &member);
        FreeSid(administrators);
    }
    return member == TRUE;
}

ULONGLONG filetime_ticks(const FILETIME& time)
{
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) |
           time.dwLowDateTime;
}

}

struct Optimizer::ActiveAdapter
{
    GUID id{};
    DWORD index = 0;
    ULONG type = 0;
    std::string registry_path;
    std::string device_instance;
};

namespace
{

struct DnsInterfaceSettingsV1 {
    ULONG Version;
    ULONG64 Flags;
    PWSTR Domain;
    PWSTR NameServer;
    PWSTR SearchList;
    ULONG RegistrationEnabled;
    ULONG RegisterAdapterName;
    ULONG EnableLLMNR;
    ULONG QueryAdapterName;
    PWSTR ProfileNameServer;
};
using GetInterfaceDnsSettingsFn = DWORD (WINAPI*)(GUID, DnsInterfaceSettingsV1*);
using SetInterfaceDnsSettingsFn = DWORD (WINAPI*)(GUID, const DnsInterfaceSettingsV1*);
using FreeInterfaceDnsSettingsFn = VOID (WINAPI*)(DnsInterfaceSettingsV1*);
constexpr ULONG DNS_INTERFACE_SETTINGS_VERSION_1 = 1;
constexpr ULONG64 DNS_SETTING_NAME_SERVER = 0x0002;

template<class Function>
Function load_ip_helper(const char* name)
{
    HMODULE module = GetModuleHandleA("iphlpapi.dll");
    if (!module) module = LoadLibraryA("iphlpapi.dll");
    FARPROC address = module ? GetProcAddress(module, name) : nullptr;
    Function function = nullptr;
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

std::string narrow_utf8(const std::wstring& value)
{
    if (value.empty()) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()),
                                          nullptr, 0, nullptr, nullptr);
    std::string result(bytes, '\0');
    if (bytes) WideCharToMultiByte(CP_UTF8, 0, value.c_str(),
                                   static_cast<int>(value.size()), result.data(),
                                   bytes, nullptr, nullptr);
    return result;
}

std::wstring widen_utf8(const std::string& value)
{
    if (value.empty()) return {};
    const int chars = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                          static_cast<int>(value.size()),
                                          nullptr, 0);
    std::wstring result(chars, L'\0');
    if (chars) MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                   static_cast<int>(value.size()), result.data(),
                                   chars);
    return result;
}

bool dns_api(GetInterfaceDnsSettingsFn& get, SetInterfaceDnsSettingsFn& set,
             FreeInterfaceDnsSettingsFn& release)
{
    get = load_ip_helper<GetInterfaceDnsSettingsFn>("GetInterfaceDnsSettings");
    set = load_ip_helper<SetInterfaceDnsSettingsFn>("SetInterfaceDnsSettings");
    release = load_ip_helper<FreeInterfaceDnsSettingsFn>("FreeInterfaceDnsSettings");
    return get && set && release;
}

// False means "could not be read", which is not the same as "automatic".
bool current_dns_servers(const GUID& id, std::wstring& servers)
{
    GetInterfaceDnsSettingsFn get = nullptr;
    SetInterfaceDnsSettingsFn set = nullptr;
    FreeInterfaceDnsSettingsFn release = nullptr;
    DnsInterfaceSettingsV1 settings{};
    settings.Version = DNS_INTERFACE_SETTINGS_VERSION_1;
    if (!dns_api(get, set, release) || get(id, &settings) != NO_ERROR)
    {
        return false;
    }
    servers = settings.NameServer ? settings.NameServer : L"";
    release(&settings);
    return true;
}

bool set_dns_servers(const GUID& id, const std::wstring& servers)
{
    GetInterfaceDnsSettingsFn get = nullptr;
    SetInterfaceDnsSettingsFn set = nullptr;
    FreeInterfaceDnsSettingsFn release = nullptr;
    if (!dns_api(get, set, release)) return false;
    DnsInterfaceSettingsV1 settings{};
    settings.Version = DNS_INTERFACE_SETTINGS_VERSION_1;
    settings.Flags = DNS_SETTING_NAME_SERVER;
    settings.NameServer = servers.empty() ? nullptr :
        const_cast<PWSTR>(servers.c_str());
    return set(id, &settings) == NO_ERROR;
}

bool same_dns_servers(const std::wstring& left, const std::wstring& right)
{
    auto normalize = [](const std::wstring& input) {
        std::wstring output;
        bool separator = false;
        for (wchar_t character : input) {
            if (character == L',' || character == L';' || iswspace(character)) {
                separator = !output.empty();
            } else {
                if (separator && output.back() != L',') output.push_back(L',');
                separator = false;
                output.push_back(static_cast<wchar_t>(towlower(character)));
            }
        }
        while (!output.empty() && output.back() == L',') output.pop_back();
        return output;
    };
    return normalize(left) == normalize(right);
}

int dns_latency_ms(const char* server)
{
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(53);
    if (inet_pton(AF_INET, server, &target.sin_addr) != 1) return -1;
    std::vector<int> samples;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        SOCKET socket_handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (socket_handle == INVALID_SOCKET) break;
        DWORD timeout = 700;
        setsockopt(socket_handle, SOL_SOCKET, SO_RCVTIMEO,
                   reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        unsigned char query[64]{};
        const USHORT id = static_cast<USHORT>((GetTickCount() + attempt * 7919) & 0xffff);
        query[0] = static_cast<unsigned char>(id >> 8); query[1] = static_cast<unsigned char>(id);
        query[2] = 1; query[5] = 1;
        size_t position = 12;
        for (const char* label : {"www", "epicgames", "com"}) {
            const size_t length = std::strlen(label);
            query[position++] = static_cast<unsigned char>(length);
            std::memcpy(query + position, label, length); position += length;
        }
        query[position++] = 0; query[position++] = 0; query[position++] = 1;
        query[position++] = 0; query[position++] = 1;
        const auto start = std::chrono::steady_clock::now();
        const int sent = sendto(socket_handle,
            reinterpret_cast<const char*>(query), static_cast<int>(position), 0,
            reinterpret_cast<const sockaddr*>(&target), sizeof(target));
        unsigned char response[512]{}; sockaddr_in from{}; int from_size = sizeof(from);
        const int received = sent > 0 ? recvfrom(socket_handle,
            reinterpret_cast<char*>(response), sizeof(response), 0,
            reinterpret_cast<sockaddr*>(&from), &from_size) : -1;
        const auto stop = std::chrono::steady_clock::now();
        closesocket(socket_handle);
        if (received >= 12 && response[0] == query[0] && response[1] == query[1])
            samples.push_back(static_cast<int>(
                std::chrono::duration_cast<std::chrono::milliseconds>(stop-start).count()));
    }
    if (samples.size() < 2) return -1;
    std::sort(samples.begin(), samples.end());
    return samples[samples.size()/2];
}

bool read_registry_string(HKEY root, const std::string& path,
                          const char* name, std::string& value)
{
    HKEY key = nullptr;
    if (RegOpenKeyExA(root, path.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, bytes = 0;
    LONG result = RegQueryValueExA(key, name, nullptr, &type, nullptr, &bytes);
    if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        RegCloseKey(key); return false;
    }
    std::vector<char> buffer(bytes + 1, 0);
    result = RegQueryValueExA(key, name, nullptr, &type,
                             reinterpret_cast<BYTE*>(buffer.data()), &bytes);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS) return false;
    value.assign(buffer.data());
    return true;
}

} // namespace

bool Optimizer::active_adapter(ActiveAdapter& out)
{
    IPAddr destination = inet_addr("1.1.1.1");
    if (GetBestInterface(destination, &out.index) != NO_ERROR)
        return false;
    ULONG bytes = 0;
    GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, nullptr, &bytes);
    std::vector<unsigned char> storage(bytes);
    auto* first = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(storage.data());
    if (!bytes || GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX,
                                       nullptr, first, &bytes) != NO_ERROR)
        return false;
    std::string adapter_name;
    for (auto* item = first; item; item = item->Next) {
        if (item->IfIndex == out.index || item->Ipv6IfIndex == out.index) {
            adapter_name = item->AdapterName ? item->AdapterName : "";
            out.type = item->IfType;
            break;
        }
    }
    if (adapter_name.empty()) return false;
    std::wstring wide(adapter_name.begin(), adapter_name.end());
    if (wide.empty() || wide.front() != L'{') wide = L"{" + wide + L"}";
    if (CLSIDFromString(wide.c_str(), &out.id) != S_OK) return false;

    const std::string base =
        "SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";
    HKEY root = nullptr;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, base.c_str(), 0,
                      KEY_ENUMERATE_SUB_KEYS, &root) != ERROR_SUCCESS)
        return false;
    for (DWORD number = 0;; ++number) {
        char name[256]{}; DWORD length = sizeof(name);
        if (RegEnumKeyExA(root, number, name, &length, nullptr, nullptr,
                          nullptr, nullptr) != ERROR_SUCCESS)
            break;
        const std::string path = base + "\\" + name;
        std::string id;
        if (read_registry_string(HKEY_LOCAL_MACHINE, path,
                                 "NetCfgInstanceId", id) &&
            _stricmp(id.c_str(), adapter_name.c_str()) == 0) {
            out.registry_path = path;
            read_registry_string(HKEY_LOCAL_MACHINE, path,
                                 "DeviceInstanceID", out.device_instance);
            break;
        }
    }
    RegCloseKey(root);
    return !out.registry_path.empty();
}

namespace
{
std::string effective_dns_server(DWORD interface_index)
{
    ULONG bytes = 0;
    GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, nullptr, &bytes);
    std::vector<unsigned char> storage(bytes);
    auto* first = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(storage.data());
    if (!bytes || GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, first, &bytes) != NO_ERROR)
        return {};
    for (auto* item = first; item; item = item->Next) {
        if (item->IfIndex != interface_index && item->Ipv6IfIndex != interface_index)
            continue;
        for (auto* dns = item->FirstDnsServerAddress; dns; dns = dns->Next) {
            if (!dns->Address.lpSockaddr ||
                dns->Address.lpSockaddr->sa_family != AF_INET) continue;
            char host[NI_MAXHOST]{};
            if (getnameinfo(dns->Address.lpSockaddr,
                            static_cast<socklen_t>(dns->Address.iSockaddrLength),
                            host, sizeof(host), nullptr, 0, NI_NUMERICHOST) == 0)
                return host;
        }
    }
    return {};
}

} // namespace

namespace {
using NtQueryInformationProcessFn = LONG (NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
using NtSetInformationProcessFn = LONG (NTAPI*)(HANDLE, ULONG, PVOID, ULONG);
using NtSetTimerResolutionFn = LONG (NTAPI*)(ULONG, BOOLEAN, PULONG);
using NtQueryTimerResolutionFn = LONG (NTAPI*)(PULONG, PULONG, PULONG);
constexpr ULONG PROCESS_IO_PRIORITY_CLASS = 33;

NtQueryInformationProcessFn nt_query_process()
{
    static NtQueryInformationProcessFn fn = [] {
        FARPROC address = GetProcAddress(GetModuleHandleA("ntdll.dll"),
                                         "NtQueryInformationProcess");
        NtQueryInformationProcessFn value = nullptr;
        static_assert(sizeof(value) == sizeof(address));
        std::memcpy(&value, &address, sizeof(value));
        return value;
    }();
    return fn;
}

NtSetInformationProcessFn nt_set_process()
{
    static NtSetInformationProcessFn fn = [] {
        FARPROC address = GetProcAddress(GetModuleHandleA("ntdll.dll"),
                                         "NtSetInformationProcess");
        NtSetInformationProcessFn value = nullptr;
        static_assert(sizeof(value) == sizeof(address));
        std::memcpy(&value, &address, sizeof(value));
        return value;
    }();
    return fn;
}

bool query_io_priority(HANDLE process, ULONG& value)
{
    auto query = nt_query_process();
    return query && query(process, PROCESS_IO_PRIORITY_CLASS, &value,
                          sizeof(value), nullptr) >= 0;
}

bool set_io_priority(HANDLE process, ULONG value)
{
    auto set = nt_set_process();
    return set && set(process, PROCESS_IO_PRIORITY_CLASS, &value,
                      sizeof(value)) >= 0;
}

bool process_identity(HANDLE process, ULONGLONG& created_at)
{
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user))
        return false;
    created_at = filetime_ticks(created);
    return true;
}

bool same_live_process(HANDLE process, ULONGLONG created_at)
{
    ULONGLONG identity = 0;
    DWORD exit_code = 0;
    return process_identity(process, identity) && identity == created_at &&
           GetExitCodeProcess(process, &exit_code) && exit_code == STILL_ACTIVE;
}

bool query_cpu_sets(HANDLE process, std::vector<ULONG>& sets)
{
    ULONG count = 0;
    if (GetProcessDefaultCpuSets(process, nullptr, 0, &count))
    {
        sets.clear();
        return true;
    }
    sets.resize(count);
    return count && GetProcessDefaultCpuSets(process, sets.data(), count, &count);
}

std::string process_image(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
    {
        return {};
    }
    char image[MAX_PATH * 4]{};
    DWORD size = sizeof(image);
    const bool okay = QueryFullProcessImageNameA(process, 0, image, &size) != FALSE;
    CloseHandle(process);
    return okay ? image : std::string();
}

std::unordered_set<DWORD> visible_processes()
{
    std::unordered_set<DWORD> result;
    EnumWindows([](HWND window, LPARAM value) -> BOOL
    {
        if (IsWindowVisible(window) && !GetWindow(window, GW_OWNER))
        {
            DWORD owner = 0;
            GetWindowThreadProcessId(window, &owner);
            reinterpret_cast<std::unordered_set<DWORD>*>(value)->insert(owner);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    return result;
}

// Bytes read and written by the Epic launcher: grows while a game updates.
ULONGLONG epic_io_bytes()
{
    ULONGLONG total = 0;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return 0;
    }
    PROCESSENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32First(snapshot, &entry); more;
         more = Process32Next(snapshot, &entry))
    {
        if (_stricmp(entry.szExeFile, "EpicGamesLauncher.exe") != 0)
        {
            continue;
        }
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                     entry.th32ProcessID);
        IO_COUNTERS counters{};
        if (process && GetProcessIoCounters(process, &counters))
        {
            total += counters.ReadTransferCount + counters.WriteTransferCount;
        }
        if (process)
        {
            CloseHandle(process);
        }
    }
    CloseHandle(snapshot);
    return total;
}

// False when Windows could not tell who is playing sound.
bool add_audible_processes(std::unordered_set<DWORD>& result)
{
    bool known = false;
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* devices = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
        CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&devices))) || !devices) {
        if (initialized == S_OK || initialized == S_FALSE) CoUninitialize();
        return known;
    }

    IMMDeviceCollection* endpoints = nullptr;
    if (SUCCEEDED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE,
                                               &endpoints)) && endpoints) {
        known = true;
        UINT endpoint_count = 0;
        endpoints->GetCount(&endpoint_count);
        for (UINT endpoint_index = 0; endpoint_index < endpoint_count;
             ++endpoint_index) {
            IMMDevice* endpoint = nullptr;
            if (FAILED(endpoints->Item(endpoint_index, &endpoint)) || !endpoint)
                continue;
            IAudioSessionManager2* manager = nullptr;
            if (SUCCEEDED(endpoint->Activate(__uuidof(IAudioSessionManager2),
                CLSCTX_INPROC_SERVER, nullptr,
                reinterpret_cast<void**>(&manager))) && manager) {
                IAudioSessionEnumerator* sessions = nullptr;
                if (SUCCEEDED(manager->GetSessionEnumerator(&sessions)) && sessions) {
                    int session_count = 0;
                    sessions->GetCount(&session_count);
                    for (int session_index = 0; session_index < session_count;
                         ++session_index) {
                        IAudioSessionControl* control = nullptr;
                        if (FAILED(sessions->GetSession(session_index, &control)) ||
                            !control) continue;
                        AudioSessionState state = AudioSessionStateInactive;
                        IAudioSessionControl2* control2 = nullptr;
                        if (SUCCEEDED(control->GetState(&state)) &&
                            state == AudioSessionStateActive &&
                            SUCCEEDED(control->QueryInterface(
                                __uuidof(IAudioSessionControl2),
                                reinterpret_cast<void**>(&control2))) && control2) {
                            DWORD pid = 0;
                            if (SUCCEEDED(control2->GetProcessId(&pid)) && pid)
                                result.insert(pid);
                        }
                        if (control2) control2->Release();
                        control->Release();
                    }
                    sessions->Release();
                }
                manager->Release();
            }
            endpoint->Release();
        }
        endpoints->Release();
    }
    devices->Release();
    if (initialized == S_OK || initialized == S_FALSE) CoUninitialize();
    return known;
}

bool name_in(const char* name, const std::vector<const char*>& names)
{
    for (const char* candidate : names)
        if (_stricmp(name, candidate) == 0) return true;
    return false;
}

std::vector<ULONG> cpu_sets_by_efficiency(HANDLE process, bool performance)
{
    ULONG bytes = 0;
    GetSystemCpuSetInformation(nullptr, 0, &bytes, process, 0);
    if (!bytes) return {};
    std::vector<unsigned char> data(bytes);
    if (!GetSystemCpuSetInformation(
        reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(data.data()), bytes,
        &bytes, process, 0)) return {};
    BYTE minimum = 255, maximum = 0;
    for (ULONG offset = 0; offset < bytes;) {
        const auto* info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(
            data.data() + offset);
        if (!info->Size) break;
        if (info->Type == CpuSetInformation) {
            minimum = (std::min)(minimum, info->CpuSet.EfficiencyClass);
            maximum = (std::max)(maximum, info->CpuSet.EfficiencyClass);
        }
        offset += info->Size;
    }
    if (minimum == maximum) return {};
    const BYTE selected = performance ? maximum : minimum;
    std::vector<ULONG> result;
    for (ULONG offset = 0; offset < bytes;) {
        const auto* info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(
            data.data() + offset);
        if (!info->Size) break;
        if (info->Type == CpuSetInformation &&
            info->CpuSet.EfficiencyClass == selected &&
            !info->CpuSet.Parked &&
            (!info->CpuSet.Allocated || info->CpuSet.AllocatedToTargetProcess))
            result.push_back(info->CpuSet.Id);
        offset += info->Size;
    }
    return result;
}

bool query_service(SC_HANDLE service, SERVICE_STATUS_PROCESS& status)
{
    DWORD needed = 0;
    return QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO,
        reinterpret_cast<BYTE*>(&status), sizeof(status), &needed) != FALSE;
}

bool wait_service_state(SC_HANDLE service, DWORD desired, DWORD timeout_ms)
{
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    do {
        SERVICE_STATUS_PROCESS status{};
        DWORD needed = 0;
        if (!QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO,
                                  reinterpret_cast<BYTE*>(&status), sizeof(status),
                                  &needed))
            return false;
        if (status.dwCurrentState == desired)
            return true;
        Sleep(50);
    } while (GetTickCount64() < deadline);
    return false;
}
}

Optimizer::Optimizer()
    : _is_optimized(false),
      _power_request_active(false),
      _game_process(nullptr),
      _game_pid(0),
      _waiting_for_game(false),
      _launch_started(0),
      _last_helper_scan(0),
      _recovery_failed(false),
      _restoration_succeeded(false)
{
    for (size_t index = 0; index < TWEAK_COUNT; ++index)
        _tweaks_enabled[index] = TWEAK_CATALOG[index].default_enabled;
    _tweak_status.fill(TweakStatus::On);
    _saved_power_plan_guid[0] = '\0';
    char local_app_data[MAX_PATH]{};
    const DWORD app_data_length = GetEnvironmentVariableA(
        "LOCALAPPDATA", local_app_data, sizeof(local_app_data));
    if (app_data_length && app_data_length < sizeof(local_app_data)) {
        _journal_path = std::string(local_app_data) +
                        "\\NebulaOptimizer\\session-journal.json";
        _preferences_path = std::string(local_app_data) +
                            "\\NebulaOptimizer\\tweaks.json";
        _validation_path = std::string(local_app_data) +
                           "\\NebulaOptimizer\\validation.json";
        _validation_fingerprint = hardware_fingerprint();
        load_preferences();
        load_validation();
        _saved_tweaks = std::make_unique<SavedTweaks>(
            std::string(local_app_data) + "\\NebulaOptimizer");
        _saved_tweaks->set_filter_repeat_ms(_filter_repeat_ms);
        _saved_tweaks->set_tunable_values(_mmcss_reserve_percent,
            _cpu_epp_percent, _core_parking_percent, _cpu_minimum_percent);
        // A damaged Saved file must not keep a crashed session applied.
        const bool saved_ready = _saved_tweaks->recover();
        recover_journal();
        if (!saved_ready)
        {
            _recovery_failed = true;
            _restoration_status = _saved_tweaks->error();
        }
    }
    for (size_t index = 0; index < _tweaks_enabled.size(); ++index)
        if (!_tweaks_enabled[index])
            _tweak_status[index] = TweakStatus::Off;
}

Optimizer::~Optimizer()
{
    restore();
}

bool Optimizer::any_enabled(const std::vector<size_t>& group) const
{
    return std::any_of(group.begin(), group.end(),
        [this](size_t index)
        {
            return enabled(index);
        });
}

bool Optimizer::enabled(size_t index) const
{
    return index < _tweaks_enabled.size() && _tweaks_enabled[index] &&
        !(_saved_tweaks && _saved_tweaks->info(index).drift);
}

std::vector<Optimizer::TweakSetting> Optimizer::tweak_settings() const
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    std::vector<TweakSetting> result;
    result.reserve(_tweaks_enabled.size());
    for (size_t index = 0; index < _tweaks_enabled.size(); ++index) {
        std::string value;
        if (index == 7) value=std::to_string(_mmcss_reserve_percent)+"%";
        if (index == 23) value=std::to_string(_cpu_epp_percent)+"%";
        if (index == 37) value=std::to_string(_core_parking_percent)+"%";
        if (index == 41) value=std::to_string(_filter_repeat_ms)+" ms";
        if (index == 44) value=std::to_string(_cpu_minimum_percent)+"%";
        if (index == 57) {
            if (_timer_resolution_actual_100ns) {
                std::ostringstream timer;
                timer << std::fixed << std::setprecision(3)
                      << static_cast<double>(_timer_resolution_actual_100ns) /
                             10000.0 << " ms";
                value = timer.str();
            } else {
                value = "Shortest supported";
            }
        }
        const bool adjustable=index==7 || index==23 || index==37 ||
                              index==41 || index==44;
        result.push_back({TWEAK_CATALOG[index].label, TWEAK_CATALOG[index].category,
                          _tweaks_enabled[index], _tweak_status[index],
                          _saved_tweaks ? _saved_tweaks->info(index) : SavedTweaks::Info{},
                          value, adjustable,
                          TWEAK_CATALOG[index].evidence == EvidenceTier::Experimental &&
                          !locally_validated(index)});
    }
    return result;
}

void Optimizer::load_preferences()
{
    if (_preferences_path.empty())
        return;
    try {
        std::ifstream file(_preferences_path);
        if (!file)
            return;
        nlohmann::json settings;
        file >> settings;
        const unsigned version = settings.value("_catalog_version", 1u);
        const DWORD repeat = settings.value("_filter_repeat_ms", DWORD(10));
        if (repeat >= 10 && repeat <= 50 && repeat % 5 == 0)
            _filter_repeat_ms = repeat;
        const auto percent=[](DWORD value,DWORD fallback) {
            return value<=100 && value%5==0 ? value : fallback;
        };
        _mmcss_reserve_percent=percent(settings.value("_mmcss_reserve_percent",DWORD(10)),10);
        _cpu_epp_percent=percent(settings.value("_cpu_epp_percent",DWORD(0)),0);
        _core_parking_percent=percent(settings.value("_core_parking_percent",DWORD(100)),100);
        _cpu_minimum_percent=percent(settings.value("_cpu_minimum_percent",DWORD(100)),100);
        if (version < 3) {
            _filter_repeat_ms = 10;
            _mmcss_reserve_percent = 10;
            _cpu_epp_percent = 0;
            _core_parking_percent = 100;
            _cpu_minimum_percent = 100;
        }
        for (size_t index = 0; index < _tweaks_enabled.size(); ++index)
            if (settings.contains(TWEAK_CATALOG[index].id) &&
                settings[TWEAK_CATALOG[index].id].is_boolean())
                _tweaks_enabled[index] = settings[TWEAK_CATALOG[index].id].get<bool>();
        if (version < 2)
            for (size_t index = 6; index <= 10; ++index)
                _tweaks_enabled[index] = false;
        if (version < 5)
            _tweaks_enabled[57] = true;
        if (version < 6)
        {
            // DNS has no effect on in-game ping: off once, then the user decides.
            _tweaks_enabled[45] = false;
            save_preferences();
        }
    } catch (...) {}
}

std::string Optimizer::hardware_fingerprint() const
{
    std::ostringstream raw;
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    raw << system.wProcessorArchitecture << ':' << system.dwNumberOfProcessors;
    std::string value;
    if (read_registry_string(HKEY_LOCAL_MACHINE,
        "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
        "CurrentBuildNumber", value)) raw << "|win:" << value;
    if (read_registry_string(HKEY_LOCAL_MACHINE,
        "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
        "ProcessorNameString", value)) raw << "|cpu:" << value;
    for (DWORD index = 0;; ++index) {
        DISPLAY_DEVICEA adapter{};
        adapter.cb = sizeof(adapter);
        if (!EnumDisplayDevicesA(nullptr, index, &adapter, 0)) break;
        if (adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)
            raw << "|gpu:" << adapter.DeviceID << ':' << adapter.DeviceString;
    }
    ActiveAdapter adapter{};
    if (active_adapter(adapter)) {
        raw << "|nic:" << adapter.device_instance;
        if (read_registry_string(HKEY_LOCAL_MACHINE, adapter.registry_path,
                                 "DriverVersion", value))
            raw << ':' << value;
    }
    uint64_t hash = 1469598103934665603ULL;
    for (unsigned char character : raw.str()) {
        hash ^= character;
        hash *= 1099511628211ULL;
    }
    std::ostringstream encoded;
    encoded << std::hex << std::setw(16) << std::setfill('0') << hash;
    return encoded.str();
}

void Optimizer::load_validation()
{
    _locally_validated.fill(false);
    if (_validation_path.empty() || _validation_fingerprint.empty()) return;
    try {
        std::ifstream file(_validation_path);
        if (!file) return;
        nlohmann::json state;
        file >> state;
        if (state.value("fingerprint", std::string()) != _validation_fingerprint)
            return;
        const auto& passed = state.at("passed");
        for (size_t index = 0; index < TWEAK_COUNT; ++index)
            if (passed.contains(TWEAK_CATALOG[index].id) &&
                passed[TWEAK_CATALOG[index].id].is_boolean())
                _locally_validated[index] =
                    passed[TWEAK_CATALOG[index].id].get<bool>();
    } catch (...) {
        _locally_validated.fill(false);
    }
}

bool Optimizer::save_validation() const
{
    if (_validation_path.empty() || _validation_fingerprint.empty()) return false;
    try {
        nlohmann::json state;
        state["version"] = 1;
        state["fingerprint"] = _validation_fingerprint;
        state["passed"] = nlohmann::json::object();
        for (size_t index = 0; index < TWEAK_COUNT; ++index)
            if (_locally_validated[index])
                state["passed"][TWEAK_CATALOG[index].id] = true;
        std::filesystem::create_directories(
            std::filesystem::path(_validation_path).parent_path());
        const std::string temporary = _validation_path + ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            if (!file) return false;
            file << state.dump(2);
            file.flush();
            if (!file) return false;
        }
        return MoveFileExA(temporary.c_str(), _validation_path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    } catch (...) {
        return false;
    }
}

bool Optimizer::locally_validated(size_t index) const
{
    return index < _locally_validated.size() && _locally_validated[index];
}

bool Optimizer::record_local_validation(bool passed)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    bool changed = false;
    for (size_t index = 0; index < TWEAK_COUNT; ++index) {
        if (!_tweaks_enabled[index] ||
            TWEAK_CATALOG[index].evidence != EvidenceTier::Experimental)
            continue;
        if (_locally_validated[index] != passed) {
            _locally_validated[index] = passed;
            changed = true;
        }
    }
    return !changed || save_validation();
}

bool Optimizer::save_preferences() const
{
    if (_preferences_path.empty())
        return false;
    try {
        nlohmann::json settings;
        settings["_catalog_version"] = 6;
        settings["_filter_repeat_ms"] = _filter_repeat_ms;
        settings["_mmcss_reserve_percent"] = _mmcss_reserve_percent;
        settings["_cpu_epp_percent"] = _cpu_epp_percent;
        settings["_core_parking_percent"] = _core_parking_percent;
        settings["_cpu_minimum_percent"] = _cpu_minimum_percent;
        for (size_t index = 0; index < _tweaks_enabled.size(); ++index)
            settings[TWEAK_CATALOG[index].id] = _tweaks_enabled[index];
        std::filesystem::create_directories(
            std::filesystem::path(_preferences_path).parent_path());
        const std::string temporary = _preferences_path + ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            if (!file)
                return false;
            file << settings.dump(2);
            file.flush();
            if (!file)
                return false;
        }
        return MoveFileExA(temporary.c_str(), _preferences_path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    } catch (...) {
        return false;
    }
}

bool Optimizer::toggle_tweak(size_t index)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (index >= _tweaks_enabled.size())
        return false;
    _tweaks_enabled[index] = !_tweaks_enabled[index];
    if (save_preferences())
    {
        _tweak_status[index] = _tweaks_enabled[index] ? TweakStatus::On : TweakStatus::Off;
        return true;
    }
    _tweaks_enabled[index] = !_tweaks_enabled[index];
    return false;
}

bool Optimizer::enable_all_tweaks()
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    const auto previous = _tweaks_enabled;
    const DWORD previous_repeat = _filter_repeat_ms;
    const DWORD previous_mmcss = _mmcss_reserve_percent;
    const DWORD previous_epp = _cpu_epp_percent;
    const DWORD previous_parking = _core_parking_percent;
    const DWORD previous_minimum = _cpu_minimum_percent;
    for (size_t index = 0; index < TWEAK_COUNT; ++index) {
        const auto& definition = TWEAK_CATALOG[index];
        const bool measured_experiment =
            definition.evidence == EvidenceTier::Experimental &&
            locally_validated(index);
        if (definition.evidence != EvidenceTier::Diagnostic &&
            (definition.apply_all || measured_experiment))
            _tweaks_enabled[index] = true;
    }
    _filter_repeat_ms = 10;
    _mmcss_reserve_percent = 10;
    _cpu_epp_percent = 0;
    _core_parking_percent = 100;
    _cpu_minimum_percent = 100;
    if (!save_preferences()) {
        _tweaks_enabled = previous;
        _filter_repeat_ms = previous_repeat;
        _mmcss_reserve_percent = previous_mmcss;
        _cpu_epp_percent = previous_epp;
        _core_parking_percent = previous_parking;
        _cpu_minimum_percent = previous_minimum;
        return false;
    }
    if (_saved_tweaks) {
        _saved_tweaks->set_filter_repeat_ms(_filter_repeat_ms);
        _saved_tweaks->set_tunable_values(_mmcss_reserve_percent,
            _cpu_epp_percent,_core_parking_percent,_cpu_minimum_percent);
    }
    for (size_t index=0;index<_tweak_status.size();++index)
        if (previous[index] != _tweaks_enabled[index])
            _tweak_status[index] = TweakStatus::On;
    return true;
}

bool Optimizer::adjust_tweak_value(size_t index, int direction)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (!direction) return false;
    DWORD* value=nullptr; DWORD minimum=0,maximum=100,step=5;
    if (index==7) value=&_mmcss_reserve_percent;
    else if (index==23) value=&_cpu_epp_percent;
    else if (index==37) {value=&_core_parking_percent; minimum=50;}
    else if (index==41) {
        value=&_filter_repeat_ms; minimum=10; maximum=50;
    }
    else if (index==44) {value=&_cpu_minimum_percent; minimum=50;}
    else return false;
    const DWORD previous=*value;
    *value=direction>0 ? (std::min)(maximum,*value+step) :
                         (*value<=minimum ? minimum : *value-step);
    if (*value==previous) return true;
    if (!save_preferences()) {*value=previous; return false;}
    if (_saved_tweaks) {
        _saved_tweaks->set_filter_repeat_ms(_filter_repeat_ms);
        _saved_tweaks->set_tunable_values(_mmcss_reserve_percent,
            _cpu_epp_percent,_core_parking_percent,_cpu_minimum_percent);
    }
    _tweak_status[index] = _tweaks_enabled[index] ? TweakStatus::On : TweakStatus::Off;
    return true;
}

bool Optimizer::scan_saved(const std::string& game_path)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    return _saved_tweaks && !_recovery_failed && _saved_tweaks->scan(game_path);
}

bool Optimizer::has_baseline_scan(const std::string& game_path) const
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    return _saved_tweaks && _saved_tweaks->has_baseline_for(game_path);
}

bool Optimizer::save_tweak(size_t index, const std::string& game_path,
                           bool confirmed, bool (*confirm_display)())
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    return _saved_tweaks && !_recovery_failed && !_is_optimized &&
           index < _tweaks_enabled.size() && _tweaks_enabled[index] &&
           _saved_tweaks->apply(index, game_path, confirmed, confirm_display);
}

bool Optimizer::unsave_tweak(size_t index)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    return _saved_tweaks && !_recovery_failed && _saved_tweaks->remove(index);
}

bool Optimizer::unsave_and_restore(size_t index)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (!_saved_tweaks || _recovery_failed ||
        !_saved_tweaks->remove_and_restore(index))
    {
        return false;
    }
    // The session treated the saved value as already set. Forget that, so the
    // next refresh applies the tweak again for the session only.
    _session_enabled[index] = false;
    return true;
}

bool Optimizer::reapply_saved_tweak(size_t index, const std::string& game_path,
                                    bool confirmed, bool (*confirm_display)())
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    return _saved_tweaks && !_recovery_failed && !_is_optimized &&
           _saved_tweaks->reapply(index, game_path, confirmed, confirm_display);
}

const std::string& Optimizer::saved_error() const
{
    static const std::string unavailable = "Saved settings unavailable";
    return _saved_tweaks ? _saved_tweaks->error() : unavailable;
}

void Optimizer::record(bool success, size_t tweak, const char* label)
{
    (success ? _applied : _failed).push_back(label);
    set_status(tweak, success ? TweakStatus::Applied : TweakStatus::Failed);
}

bool Optimizer::start_recovery_watchdog()
{
    if (_watchdog_started)
    {
        return true;
    }
    char executable[MAX_PATH * 4]{};
    if (!GetModuleFileNameA(nullptr, executable, sizeof(executable)))
    {
        return false;
    }
    // The child inherits a real handle on this process, so it cannot miss a
    // crash that happens before it had time to open us by PID.
    HANDLE self = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(),
                         GetCurrentProcess(), &self,
                         SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, TRUE, 0))
    {
        return false;
    }
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE ready = CreateEventA(&inheritable, TRUE, FALSE, nullptr);
    if (!ready)
    {
        CloseHandle(self);
        return false;
    }

    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<unsigned char> storage(bytes);
    auto* attributes =
        reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    HANDLE inherited[] = {self, ready};
    bool okay = false;
    if (InitializeProcThreadAttributeList(attributes, 1, 0, &bytes))
    {
        const std::string command = std::string("\"") + executable +
            "\" --watchdog " +
            std::to_string(reinterpret_cast<std::uintptr_t>(self)) + " " +
            std::to_string(reinterpret_cast<std::uintptr_t>(ready));
        std::vector<char> mutable_command(command.begin(), command.end());
        mutable_command.push_back('\0');
        STARTUPINFOEXA startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = attributes;
        PROCESS_INFORMATION child{};
        if (UpdateProcThreadAttribute(attributes, 0,
                PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited),
                nullptr, nullptr) &&
            CreateProcessA(executable, mutable_command.data(), nullptr, nullptr,
                TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                nullptr, &startup.StartupInfo, &child))
        {
            HANDLE signals[] = {ready, child.hProcess};
            okay = WaitForMultipleObjects(2, signals, FALSE, 10000) == WAIT_OBJECT_0;
            CloseHandle(child.hThread);
            CloseHandle(child.hProcess);
        }
        DeleteProcThreadAttributeList(attributes);
    }
    CloseHandle(ready);
    CloseHandle(self);
    _watchdog_started = okay;
    return okay;
}

void Optimizer::set_status(size_t index, TweakStatus status)
{
    if (index >= _tweak_status.size() || !_tweaks_enabled[index])
    {
        return;
    }
    const TweakStatus current = _tweak_status[index];
    if (current == TweakStatus::Failed && status != TweakStatus::Failed)
    {
        return;
    }
    // A later scan that finds nothing to do must not hide a real change.
    if ((current == TweakStatus::Applied || current == TweakStatus::Configured) &&
        (status == TweakStatus::Skipped ||
         status == TweakStatus::AlreadyConfigured ||
         status == TweakStatus::AccessDenied ||
         status == TweakStatus::Unsupported))
    {
        return;
    }
    _tweak_status[index] = status;
}

void Optimizer::reset_status(size_t index)
{
    _tweak_status[index] = enabled(index) ? TweakStatus::On : TweakStatus::Off;
}

bool Optimizer::save_journal() const
{
    if (_journal_path.empty())
        return false;
    try {
        nlohmann::json state;
        state["power_plan"] = _saved_power_plan_guid;
        state["baseline_game_path"] = NebulaStorage::to_utf8(_baseline_game_path);
        state["session_power_plan"] = _session_power_plan_guid;
        state["registry"] = nlohmann::json::array();
        state["background"] = nlohmann::json::array();
        state["ac_power_settings"] = nlohmann::json::array();
        state["advanced_processes"] = nlohmann::json::array();
        state["services"] = nlohmann::json::array();
        state["network_device_instance"] = _network_device_instance;
        state["network_restart_needed"] = _network_restart_needed;
        if (_dns_state.touched) {
            state["dns"] = {{"interface", guid_text(_dns_state.interface_id)},
                {"original", narrow_utf8(_dns_state.original)},
                {"applied", narrow_utf8(_dns_state.applied)},
                {"touched", true}};
        }
        if (_desktop_state.animations_touched ||
            _desktop_state.slideshow_touched) {
            state["desktop_effects"] = {
                {"animations_touched", _desktop_state.animations_touched},
                {"animations_original", _desktop_state.animations_original},
                {"animations_applied", _desktop_state.animations_applied},
                {"slideshow_touched", _desktop_state.slideshow_touched},
                {"slideshow_original", _desktop_state.slideshow_original},
                {"slideshow_applied", _desktop_state.slideshow_applied}
            };
        }
        if (!_display_state.device.empty())
            state["display"] = {{"device", _display_state.device},
                {"frequency", _display_state.frequency},
                {"width", _display_state.width}, {"height", _display_state.height},
                {"bits", _display_state.bits_per_pel},
                {"orientation", _display_state.orientation},
                {"fixed_output", _display_state.fixed_output},
                {"position_x", _display_state.position_x},
                {"position_y", _display_state.position_y},
                {"applied_frequency", _display_state.applied_frequency}};
        if (_accessibility_state.filter_touched ||
            _accessibility_state.sticky_touched ||
            _accessibility_state.toggle_touched) {
            const AccessibilityState& a = _accessibility_state;
            state["accessibility"] = {
                {"filter_flags", a.filter.dwFlags},
                {"filter_wait", a.filter.iWaitMSec},
                {"filter_delay", a.filter.iDelayMSec},
                {"filter_repeat", a.filter.iRepeatMSec},
                {"filter_bounce", a.filter.iBounceMSec},
                {"sticky_flags", a.sticky.dwFlags},
                {"toggle_flags", a.toggle.dwFlags},
                {"filter_applied", a.filter_applied_flags},
                {"sticky_applied", a.sticky_applied_flags},
                {"toggle_applied", a.toggle_applied_flags},
                {"filter_touched", a.filter_touched},
                {"sticky_touched", a.sticky_touched},
                {"toggle_touched", a.toggle_touched}
            };
        }
        const InputTuningState& tuning = _input_tuning_state;
        if (tuning.filter_touched || tuning.delay_touched ||
            tuning.speed_touched) {
            state["input_tuning"] = {
                {"filter_touched", tuning.filter_touched},
                {"filter_original", {tuning.filter.dwFlags, tuning.filter.iWaitMSec,
                    tuning.filter.iDelayMSec, tuning.filter.iRepeatMSec,
                    tuning.filter.iBounceMSec}},
                {"filter_applied", {tuning.filter_applied.dwFlags,
                    tuning.filter_applied.iWaitMSec, tuning.filter_applied.iDelayMSec,
                    tuning.filter_applied.iRepeatMSec,
                    tuning.filter_applied.iBounceMSec}},
                {"delay_touched", tuning.delay_touched},
                {"delay", tuning.delay}, {"delay_applied", tuning.delay_applied},
                {"speed_touched", tuning.speed_touched},
                {"speed", tuning.speed}, {"speed_applied", tuning.speed_applied}
            };
        }
        for (const RegistryState& entry : _registry_state) {
            state["registry"].push_back({
                {"root", entry.root == HKEY_LOCAL_MACHINE ? "HKLM" : "HKCU"},
                {"path", entry.path}, {"name", NebulaStorage::to_utf8(entry.name)},
                {"tweak", entry.tweak}, {"type", entry.type}, {"data", entry.data},
                {"existed", entry.existed},
                {"applied_type", entry.applied_type},
                {"applied_data", entry.applied_data},
                {"compare_and_swap", entry.compare_and_swap}
            });
        }
        for (const BackgroundState& entry : _background_state) {
            state["background"].push_back({
                {"pid", entry.pid}, {"created_at", entry.created_at},
                {"priority", entry.priority_class},
                {"throttling_known", entry.throttling_known},
                {"throttling_control", entry.throttling.ControlMask},
                {"throttling_state", entry.throttling.StateMask},
                {"memory_priority", entry.memory_priority},
                {"memory_known", entry.memory_known},
                {"boost_disabled", entry.priority_boost_disabled},
                {"boost_known", entry.boost_known},
                {"priority_touched", entry.priority_touched},
                {"throttling_touched", entry.throttling_touched},
                {"memory_touched", entry.memory_touched},
                {"boost_touched", entry.boost_touched},
                {"applied_priority", entry.applied_priority_class},
                {"applied_throttling_control", entry.applied_throttling_control},
                {"applied_throttling_state", entry.applied_throttling_state},
                {"applied_memory_priority", entry.applied_memory_priority},
                {"applied_boost_disabled", entry.applied_boost_disabled},
                {"adaptive", entry.adaptive}, {"game", entry.game}
            });
        }
        for (const PowerSettingState& entry : _power_settings) {
            state["ac_power_settings"].push_back({
                {"scheme", guid_text(entry.scheme)},
                {"kind", entry.kind}, {"original", entry.original},
                {"applied", entry.applied},
                {"compare_and_swap", entry.compare_and_swap}
            });
        }
        for (const AdvancedProcessState& entry : _advanced_processes) {
            state["advanced_processes"].push_back({
                {"pid", entry.pid}, {"created_at", entry.created_at},
                {"cpu_sets", entry.cpu_sets},
                {"applied_cpu_sets", entry.applied_cpu_sets},
                {"io_priority", entry.io_priority},
                {"applied_io_priority", entry.applied_io_priority},
                {"cpu_sets_touched", entry.cpu_sets_touched},
                {"io_touched", entry.io_touched},
                {"adaptive", entry.adaptive}, {"game", entry.game}
            });
        }
        for (const ServiceState& entry : _service_states) {
            state["services"].push_back({
                {"name", entry.name}, {"original_state", entry.original_state},
                {"applied_state", entry.applied_state}, {"touched", entry.touched}
            });
        }
        return NebulaStorage::write_durable(_journal_path, state.dump(), true);
    } catch (...) {
        return false;
    }
}

void Optimizer::recover_journal()
{
    if (!NebulaStorage::exists(_journal_path))
    {
        return;
    }
    _recovery_failed = false;
    clear_session_state();
    try {
        nlohmann::json state;
        if (!NebulaStorage::load_with_backup(_journal_path, state))
        {
            throw std::runtime_error("Unreadable recovery log");
        }
        const std::string power = state.value("power_plan", std::string());
        _baseline_game_path = NebulaStorage::from_utf8(
            state.value("baseline_game_path", std::string()));
        if (power.size() >= sizeof(_saved_power_plan_guid))
            throw std::runtime_error("Invalid original power scheme in recovery log");
        std::memcpy(_saved_power_plan_guid, power.c_str(), power.size() + 1);
        _session_power_plan_guid = state.value("session_power_plan", std::string());
        if (state.contains("desktop_effects")) {
            const auto& desktop = state.at("desktop_effects");
            _desktop_state.animations_touched =
                desktop.value("animations_touched", false);
            _desktop_state.animations_original =
                desktop.value("animations_original", false);
            _desktop_state.animations_applied =
                desktop.value("animations_applied", false);
            _desktop_state.slideshow_touched =
                desktop.value("slideshow_touched", false);
            _desktop_state.slideshow_original =
                desktop.value("slideshow_original", false);
            _desktop_state.slideshow_applied =
                desktop.value("slideshow_applied", false);
        }
        for (const auto& item : state.at("registry")) {
            RegistryState entry{};
            entry.root = item.at("root").get<std::string>() == "HKLM"
                ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
            entry.path = item.at("path").get<std::string>();
            entry.name = NebulaStorage::from_utf8(item.at("name").get<std::string>());
            entry.tweak = item.value("tweak", TWEAK_COUNT);
            entry.type = item.at("type").get<DWORD>();
            entry.data = item.at("data").get<std::vector<unsigned char>>();
            entry.existed = item.at("existed").get<bool>();
            entry.applied_type = item.value("applied_type", DWORD(0));
            entry.applied_data = item.value(
                "applied_data", std::vector<unsigned char>{});
            entry.compare_and_swap = item.value("compare_and_swap", false);
            _registry_state.push_back(std::move(entry));
        }
        for (const auto& item : state.value("background", nlohmann::json::array())) {
            BackgroundState entry{};
            entry.pid = item.at("pid").get<DWORD>();
            entry.created_at = item.at("created_at").get<ULONGLONG>();
            entry.priority_class = item.at("priority").get<DWORD>();
            entry.throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
            entry.throttling.ControlMask = item.at("throttling_control").get<DWORD>();
            entry.throttling.StateMask = item.at("throttling_state").get<DWORD>();
            entry.throttling_known = item.at("throttling_known").get<bool>();
            entry.memory_priority = item.value("memory_priority", DWORD(0));
            entry.memory_known = item.value("memory_known", false);
            entry.priority_boost_disabled = item.value("boost_disabled", false);
            entry.boost_known = item.value("boost_known", false);
            entry.priority_touched = item.value("priority_touched", true);
            entry.throttling_touched = item.value("throttling_touched", true);
            entry.memory_touched = item.value("memory_touched", false);
            entry.boost_touched = item.value("boost_touched", false);
            entry.applied_priority_class = item.value("applied_priority", DWORD(0));
            entry.applied_throttling_control = item.value(
                "applied_throttling_control",
                DWORD(PROCESS_POWER_THROTTLING_EXECUTION_SPEED));
            entry.applied_throttling_state = item.value("applied_throttling_state", DWORD(0));
            entry.applied_memory_priority = item.value("applied_memory_priority", DWORD(0));
            entry.applied_boost_disabled = item.value("applied_boost_disabled", false);
            entry.adaptive = item.value("adaptive", false);
            entry.game = item.value("game", false);
            _background_state.push_back(entry);
        }
        if (state.contains("display")) {
            const auto& display = state.at("display");
            _display_state.device = display.at("device").get<std::string>();
            _display_state.frequency = display.at("frequency").get<DWORD>();
            _display_state.width = display.at("width").get<DWORD>();
            _display_state.height = display.at("height").get<DWORD>();
            _display_state.bits_per_pel = display.at("bits").get<DWORD>();
            _display_state.orientation = display.value("orientation", DWORD(DMDO_DEFAULT));
            _display_state.fixed_output = display.value("fixed_output", DWORD(DMDFO_DEFAULT));
            _display_state.position_x = display.value("position_x", LONG(0));
            _display_state.position_y = display.value("position_y", LONG(0));
            _display_state.applied_frequency =
                display.value("applied_frequency", DWORD(0));
        }
        if (state.contains("accessibility")) {
            const auto& a = state.at("accessibility");
            _accessibility_state.filter.cbSize = sizeof(FILTERKEYS);
            _accessibility_state.sticky.cbSize = sizeof(STICKYKEYS);
            _accessibility_state.toggle.cbSize = sizeof(TOGGLEKEYS);
            _accessibility_state.filter.dwFlags = a.at("filter_flags").get<DWORD>();
            _accessibility_state.filter.iWaitMSec = a.at("filter_wait").get<DWORD>();
            _accessibility_state.filter.iDelayMSec = a.at("filter_delay").get<DWORD>();
            _accessibility_state.filter.iRepeatMSec = a.at("filter_repeat").get<DWORD>();
            _accessibility_state.filter.iBounceMSec = a.at("filter_bounce").get<DWORD>();
            _accessibility_state.sticky.dwFlags = a.at("sticky_flags").get<DWORD>();
            _accessibility_state.toggle.dwFlags = a.at("toggle_flags").get<DWORD>();
            _accessibility_state.filter_applied_flags = a.at("filter_applied").get<DWORD>();
            _accessibility_state.sticky_applied_flags = a.at("sticky_applied").get<DWORD>();
            _accessibility_state.toggle_applied_flags = a.at("toggle_applied").get<DWORD>();
            _accessibility_state.filter_touched = a.at("filter_touched").get<bool>();
            _accessibility_state.sticky_touched = a.at("sticky_touched").get<bool>();
            _accessibility_state.toggle_touched = a.at("toggle_touched").get<bool>();
        }
        if (state.contains("input_tuning")) {
            const auto& t = state.at("input_tuning");
            InputTuningState& tuning = _input_tuning_state;
            const auto original = t.at("filter_original").get<std::array<DWORD, 5>>();
            const auto applied = t.at("filter_applied").get<std::array<DWORD, 5>>();
            tuning.filter = {sizeof(FILTERKEYS), original[0], original[1],
                             original[2], original[3], original[4]};
            tuning.filter_applied = {sizeof(FILTERKEYS), applied[0], applied[1],
                                     applied[2], applied[3], applied[4]};
            tuning.filter_touched = t.at("filter_touched").get<bool>();
            tuning.delay_touched = t.at("delay_touched").get<bool>();
            tuning.delay = t.at("delay").get<UINT>();
            tuning.delay_applied = t.at("delay_applied").get<UINT>();
            tuning.speed_touched = t.at("speed_touched").get<bool>();
            tuning.speed = t.at("speed").get<UINT>();
            tuning.speed_applied = t.at("speed_applied").get<UINT>();
        }
        for (const auto& item : state.value("ac_power_settings", nlohmann::json::array())) {
            PowerSettingState entry{};
            if (!parse_guid(item.at("scheme").get<std::string>(), entry.scheme))
                throw std::runtime_error("Invalid power scheme in recovery log");
            entry.kind = item.at("kind").get<unsigned int>();
            entry.original = item.at("original").get<DWORD>();
            entry.applied = item.value("applied", entry.original);
            entry.compare_and_swap = item.value("compare_and_swap", false);
            if (!power_setting(entry.kind))
                throw std::runtime_error("Invalid power setting in recovery log");
            _power_settings.push_back(entry);
        }
        for (const auto& item : state.value("advanced_processes", nlohmann::json::array())) {
            AdvancedProcessState entry{};
            entry.pid = item.at("pid").get<DWORD>();
            entry.created_at = item.at("created_at").get<ULONGLONG>();
            entry.cpu_sets = item.value("cpu_sets", std::vector<ULONG>{});
            entry.applied_cpu_sets = item.value("applied_cpu_sets",
                                                std::vector<ULONG>{});
            entry.io_priority = item.value("io_priority", ULONG(0));
            entry.applied_io_priority = item.value("applied_io_priority", ULONG(0));
            entry.cpu_sets_touched = item.value("cpu_sets_touched", false);
            entry.io_touched = item.value("io_touched", false);
            entry.adaptive = item.value("adaptive", false);
            entry.game = item.value("game", false);
            _advanced_processes.push_back(std::move(entry));
        }
        for (const auto& item : state.value("services", nlohmann::json::array())) {
            ServiceState entry{};
            entry.name = item.at("name").get<std::string>();
            entry.original_state = item.at("original_state").get<DWORD>();
            entry.applied_state = item.at("applied_state").get<DWORD>();
            entry.touched = item.value("touched", false);
            _service_states.push_back(std::move(entry));
        }
        _network_device_instance = state.value("network_device_instance", std::string());
        _network_restart_needed = state.value("network_restart_needed", false);
        if (state.contains("dns")) {
            const auto& dns = state.at("dns");
            if (!parse_guid(dns.at("interface").get<std::string>(),
                            _dns_state.interface_id))
                throw std::runtime_error("Invalid DNS interface in recovery log");
            _dns_state.original = widen_utf8(dns.value("original", std::string()));
            _dns_state.applied = widen_utf8(dns.value("applied", std::string()));
            _dns_state.touched = dns.value("touched", false);
        }
        settle_journal(restore_session_state(), "Previous session restored");
    }
    catch (...)
    {
        clear_session_state();
        _restoration_status = "Session log unreadable - manual restore needed";
        _recovery_failed = true;
    }
}

bool Optimizer::snapshot_registry(HKEY root, const char* path, const char* name,
                                  DWORD applied_type, const void* applied_data,
                                  DWORD applied_size, size_t tweak,
                                  bool& already_configured)
{
    already_configured = false;
    RegistryState state{root, path, name, 0, {}, false,
                        applied_type, {}, true, tweak};
    const auto* bytes = static_cast<const unsigned char*>(applied_data);
    state.applied_data.assign(bytes, bytes + applied_size);
    HKEY key = nullptr;
    const LONG opened = RegOpenKeyExA(root, path, 0, KEY_QUERY_VALUE, &key);
    if (opened == ERROR_SUCCESS) {
        DWORD size = 0;
        const LONG queried = RegQueryValueExA(key, name, nullptr,
                                               &state.type, nullptr, &size);
        if (queried == ERROR_SUCCESS) {
            state.data.resize(size);
            if (RegQueryValueExA(key, name, nullptr, &state.type,
                                 state.data.data(), &size) != ERROR_SUCCESS) {
                RegCloseKey(key);
                return false;
            }
            state.data.resize(size);
            state.existed = true;
        } else if (queried != ERROR_FILE_NOT_FOUND) {
            RegCloseKey(key);
            return false;
        }
        RegCloseKey(key);
    } else if (opened != ERROR_FILE_NOT_FOUND && opened != ERROR_PATH_NOT_FOUND)
        return false;
    already_configured = state.existed && state.type == applied_type &&
                         state.data == state.applied_data;
    if (already_configured)
        return true;
    _registry_state.push_back(std::move(state));
    if (save_journal())
        return true;
    _registry_state.pop_back();
    return false;
}

bool Optimizer::set_dword(HKEY root, const char* path, const char* name,
                          DWORD value, size_t tweak, const char* label)
{
    return set_registry(root, path, name, REG_DWORD, &value, sizeof(value),
                        tweak, label);
}

bool Optimizer::set_string(HKEY root, const char* path, const char* name,
                           const std::string& value, size_t tweak,
                           const char* label)
{
    return set_registry(root, path, name, REG_SZ, value.c_str(),
                        static_cast<DWORD>(value.size() + 1), tweak, label);
}

bool Optimizer::set_registry(HKEY root, const char* path, const char* name,
                             DWORD type, const void* data, DWORD size,
                             size_t tweak, const char* label)
{
    bool already = false;
    if (!snapshot_registry(root, path, name, type, data, size, tweak, already))
    {
        record(false, tweak, label);
        return false;
    }
    if (already)
    {
        set_status(tweak, TweakStatus::AlreadyConfigured);
        return true;
    }
    DWORD verified_type = 0;
    std::vector<unsigned char> verified;
    const auto* bytes = static_cast<const unsigned char*>(data);
    const bool success = write_registry(root, path, name, type, data, size) &&
        read_registry_value(root, path, name, verified_type, verified) &&
        verified_type == type &&
        verified == std::vector<unsigned char>(bytes, bytes + size);
    (success ? _applied : _failed).push_back(label);
    set_status(tweak, success ? TweakStatus::Configured : TweakStatus::Failed);
    return success;
}

bool Optimizer::set_directx_token(const std::string& name, const char* token,
                                  const char* value, size_t tweak,
                                  const char* label)
{
    constexpr const char* path = "Software\\Microsoft\\DirectX\\UserGpuPreferences";
    std::string current;
    read_registry_string(HKEY_CURRENT_USER, path, name.c_str(), current);
    const std::string merged = merge_directx_token(current, token, value);
    if (!current.empty() && merged == current)
    {
        set_status(tweak, TweakStatus::AlreadyConfigured);
        return true;
    }
    return set_string(HKEY_CURRENT_USER, path, name.c_str(), merged, tweak, label);
}

// Returns true once nothing is left to undo for this entry.
bool Optimizer::restore_registry_entry(const RegistryState& entry)
{
    HKEY key = nullptr;
    const LONG opened = RegOpenKeyExA(entry.root, entry.path.c_str(), 0,
                                      KEY_QUERY_VALUE | KEY_SET_VALUE, &key);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND)
    {
        return true; // Never existed, or removed by someone else.
    }
    if (opened != ERROR_SUCCESS)
    {
        return false;
    }
    RegCloseKey(key);

    DWORD type = 0;
    std::vector<unsigned char> data;
    const bool exists = read_registry_value(entry.root, entry.path.c_str(),
                                            entry.name.c_str(), type, data);
    if (exists == entry.existed &&
        (!exists || (type == entry.type && data == entry.data)))
    {
        return true;
    }
    if (entry.compare_and_swap &&
        (!exists || type != entry.applied_type || data != entry.applied_data))
    {
        return true; // Changed since by the user or Windows: their value wins.
    }
    if (!entry.existed)
    {
        return RegDeleteKeyValueA(entry.root, entry.path.c_str(),
                                  entry.name.c_str()) == ERROR_SUCCESS;
    }
    return write_registry(entry.root, entry.path.c_str(), entry.name.c_str(),
                          entry.type, entry.data.data(),
                          static_cast<DWORD>(entry.data.size())) &&
           read_registry_value(entry.root, entry.path.c_str(),
                               entry.name.c_str(), type, data) &&
           type == entry.type && data == entry.data;
}

// TWEAK_COUNT means every tweak. Entries that could not be undone are kept.
bool Optimizer::restore_registry(size_t tweak)
{
    bool okay = true;
    for (size_t index = _registry_state.size(); index > 0; --index)
    {
        const RegistryState& entry = _registry_state[index - 1];
        if (tweak != TWEAK_COUNT && entry.tweak != tweak)
        {
            continue;
        }
        if (restore_registry_entry(entry))
        {
            _registry_state.erase(_registry_state.begin() +
                                  static_cast<std::ptrdiff_t>(index - 1));
        }
        else
        {
            okay = false;
        }
    }
    return okay;
}

bool Optimizer::launch_game(const std::string& game_path, bool launch_if_missing)
{
    const DWORD attributes = GetFileAttributesA(game_path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
    {
        _last_error = "Game executable not found: " + game_path;
        return false;
    }

    const std::string file_name = game_path.substr(game_path.find_last_of("\\/") + 1);
    const bool fortnite = _stricmp(file_name.c_str(),
        "FortniteClient-Win64-Shipping_EAC_EOS.exe") == 0 ||
        _stricmp(file_name.c_str(), "FortniteLauncher.exe") == 0 ||
        _stricmp(file_name.c_str(), "FortniteClient-Win64-Shipping.exe") == 0;

    _target_game_path = GameProcess::target_path(game_path);
    if (fortnite && GetFileAttributesA(_target_game_path.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        _last_error = "Fortnite game executable not found";
        return false;
    }

    apply_gpu_preference();
    if (find_target_process())
    {
        _applied.push_back("Attached to running game");
        return true;
    }
    if (!launch_if_missing)
    {
        _last_error = "Game closed before attachment";
        return false;
    }

    if (fortnite)
    {
        char desktop[MAX_PATH]{};
        if (SHGetFolderPathA(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr,
                             SHGFP_TYPE_CURRENT, desktop) != S_OK)
        {
            _last_error = "Desktop folder not found";
            return false;
        }
        const std::string shortcut = std::string(desktop) + "\\Fortnite.url";
        if (GetFileAttributesA(shortcut.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            _last_error = "Create a Fortnite desktop shortcut in Epic Games";
            return false;
        }
        if (reinterpret_cast<INT_PTR>(ShellExecuteA(nullptr, "open",
                shortcut.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        {
            _last_error = "Epic Games could not launch Fortnite";
            return false;
        }
        _waiting_for_game = true;
        _launch_started = GetTickCount64();
        _launch_activity = _launch_started;
        _launch_sampled = _launch_started;
        _launch_io_bytes = epic_io_bytes();
        _applied.push_back("Launched through Epic Games");
        _applied.push_back("Anti-cheat excluded");
        return true;
    }

    STARTUPINFOA startup{};
    PROCESS_INFORMATION process{};
    startup.cb = sizeof(startup);
    std::vector<char> command(game_path.size() + 3, '\0');
    command[0] = '"';
    std::memcpy(command.data() + 1, game_path.data(), game_path.size());
    command[game_path.size() + 1] = '"';
    const std::string working_directory = executable_directory(game_path);

    const BOOL created = CreateProcessA(
        nullptr, command.data(), nullptr, nullptr, FALSE,
        CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP | NORMAL_PRIORITY_CLASS,
        nullptr, working_directory.empty() ? nullptr : working_directory.c_str(),
        &startup, &process);
    if (!created)
    {
        _last_error = "Game launch failed (code " +
                      std::to_string(GetLastError()) + ")";
        return false;
    }

    _game_pid = process.dwProcessId;
    tune_game_process(_game_pid);

    const bool resumed = ResumeThread(process.hThread) != static_cast<DWORD>(-1);
    if (!resumed)
    {
        TerminateProcess(process.hProcess, 1);
    }
    CloseHandle(process.hThread);
    // Keep a handle that can only observe the game, never modify it.
    if (resumed && !DuplicateHandle(GetCurrentProcess(), process.hProcess,
                                    GetCurrentProcess(), &_game_process,
                                    PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                                    FALSE, 0))
    {
        _game_process = nullptr;
    }
    CloseHandle(process.hProcess);
    if (!resumed || !_game_process)
    {
        _game_pid = 0;
        _last_error = resumed ? "Game could not be monitored" : "Game launch failed";
        return false;
    }
    _applied.push_back("Game launched");
    scan_background_processes();
    return true;
}

// Undoes one process entry. Returns true when nothing is left to undo, which
// includes a process that is gone or a value someone else changed.
bool Optimizer::restore_process(BackgroundState& entry)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION |
                                 PROCESS_SET_INFORMATION, FALSE, entry.pid);
    if (!process)
    {
        return GetLastError() == ERROR_INVALID_PARAMETER;
    }
    if (!same_live_process(process, entry.created_at))
    {
        CloseHandle(process);
        return true;
    }
    if (entry.priority_touched)
    {
        entry.priority_touched =
            GetPriorityClass(process) == entry.applied_priority_class &&
            entry.priority_class != entry.applied_priority_class &&
            !SetPriorityClass(process, entry.priority_class);
    }
    if (entry.throttling_touched)
    {
        PROCESS_POWER_THROTTLING_STATE current{};
        current.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        entry.throttling_touched =
            GetProcessInformation(process, ProcessPowerThrottling, &current,
                                  sizeof(current)) &&
            current.ControlMask == entry.applied_throttling_control &&
            current.StateMask == entry.applied_throttling_state &&
            !SetProcessInformation(process, ProcessPowerThrottling,
                                   &entry.throttling, sizeof(entry.throttling));
    }
    if (entry.memory_touched)
    {
        MEMORY_PRIORITY_INFORMATION current{};
        MEMORY_PRIORITY_INFORMATION original{};
        original.MemoryPriority = entry.memory_priority;
        entry.memory_touched =
            GetProcessInformation(process, ProcessMemoryPriority, &current,
                                  sizeof(current)) &&
            current.MemoryPriority == entry.applied_memory_priority &&
            !SetProcessInformation(process, ProcessMemoryPriority, &original,
                                   sizeof(original));
    }
    if (entry.boost_touched)
    {
        BOOL disabled = FALSE;
        entry.boost_touched =
            GetProcessPriorityBoost(process, &disabled) &&
            (disabled != FALSE) == entry.applied_boost_disabled &&
            !SetProcessPriorityBoost(process,
                                     entry.priority_boost_disabled ? TRUE : FALSE);
    }
    CloseHandle(process);
    return !entry.priority_touched && !entry.throttling_touched &&
           !entry.memory_touched && !entry.boost_touched;
}

bool Optimizer::restore_process(AdvancedProcessState& entry)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION |
                                 PROCESS_SET_INFORMATION, FALSE, entry.pid);
    if (!process)
    {
        return GetLastError() == ERROR_INVALID_PARAMETER;
    }
    if (!same_live_process(process, entry.created_at))
    {
        CloseHandle(process);
        return true;
    }
    if (entry.io_touched)
    {
        ULONG current = 0;
        entry.io_touched = query_io_priority(process, current) &&
            current == entry.applied_io_priority &&
            !set_io_priority(process, entry.io_priority);
    }
    if (entry.cpu_sets_touched)
    {
        std::vector<ULONG> current;
        entry.cpu_sets_touched = query_cpu_sets(process, current) &&
            current == entry.applied_cpu_sets &&
            !SetProcessDefaultCpuSets(process,
                entry.cpu_sets.empty() ? nullptr : entry.cpu_sets.data(),
                static_cast<ULONG>(entry.cpu_sets.size()));
    }
    CloseHandle(process);
    return !entry.io_touched && !entry.cpu_sets_touched;
}

// A process setting dies with its process, so a refusal never blocks Nebula:
// the entry stays in the journal until the process is gone.
void Optimizer::restore_processes(ProcessGroup group)
{
    const auto selected = [group](bool game)
    {
        return group == ProcessGroup::All ||
               game == (group == ProcessGroup::Game);
    };
    for (size_t index = _advanced_processes.size(); index > 0; --index)
    {
        AdvancedProcessState& entry = _advanced_processes[index - 1];
        if (selected(entry.game) && restore_process(entry))
        {
            _advanced_processes.erase(_advanced_processes.begin() +
                                      static_cast<std::ptrdiff_t>(index - 1));
        }
    }
    for (size_t index = _background_state.size(); index > 0; --index)
    {
        BackgroundState& entry = _background_state[index - 1];
        if (selected(entry.game) && restore_process(entry))
        {
            _background_state.erase(_background_state.begin() +
                                    static_cast<std::ptrdiff_t>(index - 1));
        }
    }
}

// Writes the touched fields and clears the flag of any field that was refused.
void Optimizer::apply_process(HANDLE process, BackgroundState& entry)
{
    if (entry.priority_touched)
    {
        entry.priority_touched =
            SetPriorityClass(process, entry.applied_priority_class) != FALSE;
    }
    if (entry.throttling_touched)
    {
        PROCESS_POWER_THROTTLING_STATE desired{};
        desired.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        desired.ControlMask = entry.applied_throttling_control;
        desired.StateMask = entry.applied_throttling_state;
        entry.throttling_touched = SetProcessInformation(process,
            ProcessPowerThrottling, &desired, sizeof(desired)) != FALSE;
    }
    if (entry.memory_touched)
    {
        MEMORY_PRIORITY_INFORMATION desired{};
        desired.MemoryPriority = entry.applied_memory_priority;
        entry.memory_touched = SetProcessInformation(process,
            ProcessMemoryPriority, &desired, sizeof(desired)) != FALSE;
    }
    if (entry.boost_touched)
    {
        entry.boost_touched = SetProcessPriorityBoost(process,
            entry.applied_boost_disabled ? TRUE : FALSE) != FALSE;
    }
}

void Optimizer::apply_process(HANDLE process, AdvancedProcessState& entry)
{
    if (entry.io_touched)
    {
        entry.io_touched = set_io_priority(process, entry.applied_io_priority);
    }
    if (entry.cpu_sets_touched)
    {
        entry.cpu_sets_touched = SetProcessDefaultCpuSets(process,
            entry.applied_cpu_sets.data(),
            static_cast<ULONG>(entry.applied_cpu_sets.size())) != FALSE;
    }
}

bool Optimizer::read_process(HANDLE process, DWORD pid, BackgroundState& entry)
{
    entry = {};
    entry.pid = pid;
    if (!process_identity(process, entry.created_at))
    {
        return false;
    }
    entry.priority_class = GetPriorityClass(process);
    entry.throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    entry.throttling_known = GetProcessInformation(process,
        ProcessPowerThrottling, &entry.throttling,
        sizeof(entry.throttling)) != FALSE;
    MEMORY_PRIORITY_INFORMATION memory{};
    entry.memory_known = GetProcessInformation(process, ProcessMemoryPriority,
        &memory, sizeof(memory)) != FALSE;
    entry.memory_priority = memory.MemoryPriority;
    BOOL boost_disabled = FALSE;
    entry.boost_known = GetProcessPriorityBoost(process, &boost_disabled) != FALSE;
    entry.priority_boost_disabled = boost_disabled != FALSE;
    return entry.priority_class != 0;
}

// Opens the game with write access once, only when something has to change, and
// closes it at once. The anti-cheat may refuse: that is reported, not retried.
void Optimizer::tune_game_process(DWORD pid)
{
    if (!any_enabled(GAME_TWEAKS))
    {
        return;
    }
    HANDLE query = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    BackgroundState basic{};
    if (!query || !read_process(query, pid, basic))
    {
        const TweakStatus status = !query && GetLastError() == ERROR_ACCESS_DENIED ?
            TweakStatus::AccessDenied : TweakStatus::Failed;
        for (size_t index : GAME_TWEAKS)
        {
            set_status(index, status);
        }
        if (query)
        {
            CloseHandle(query);
        }
        return;
    }
    basic.game = true;
    AdvancedProcessState advanced{};
    advanced.game = true;
    advanced.pid = pid;
    advanced.created_at = basic.created_at;

    // Above Normal keeps the foreground preference; High can starve audio,
    // network and storage workers while the game saturates the CPU.
    basic.applied_priority_class = ABOVE_NORMAL_PRIORITY_CLASS;
    basic.priority_touched = enabled(14) &&
        basic.priority_class != ABOVE_NORMAL_PRIORITY_CLASS &&
        basic.priority_class != HIGH_PRIORITY_CLASS;
    const auto high_qos = explicit_high_qos_masks(basic.throttling.ControlMask,
                                                  basic.throttling.StateMask);
    basic.applied_throttling_control = high_qos.control;
    basic.applied_throttling_state = high_qos.state;
    basic.throttling_touched = enabled(13) && basic.throttling_known &&
        explicit_high_qos_required(basic.throttling.ControlMask,
                                   basic.throttling.StateMask);
    basic.applied_boost_disabled = false;
    basic.boost_touched = enabled(26) && basic.boost_known &&
        basic.priority_boost_disabled;
    basic.applied_memory_priority = MEMORY_PRIORITY_NORMAL;
    basic.memory_touched = enabled(27) && basic.memory_known &&
        basic.memory_priority < MEMORY_PRIORITY_NORMAL;

    bool sets_known = false;
    if (enabled(54))
    {
        advanced.applied_cpu_sets = cpu_sets_by_efficiency(query, true);
        sets_known = !advanced.applied_cpu_sets.empty() &&
            query_cpu_sets(query, advanced.cpu_sets);
        advanced.cpu_sets_touched = sets_known && advanced.cpu_sets.empty();
    }
    bool io_known = false;
    if (enabled(55))
    {
        io_known = query_io_priority(query, advanced.io_priority);
        advanced.applied_io_priority = 3;
        advanced.io_touched = io_known && advanced.io_priority < 3;
    }
    CloseHandle(query);

    set_status(13, basic.throttling_known ? TweakStatus::AlreadyConfigured :
                                            TweakStatus::Unsupported);
    set_status(14, TweakStatus::AlreadyConfigured);
    set_status(26, basic.boost_known ? TweakStatus::AlreadyConfigured :
                                       TweakStatus::Unsupported);
    set_status(27, basic.memory_known ? TweakStatus::AlreadyConfigured :
                                        TweakStatus::Unsupported);
    set_status(54, sets_known ? TweakStatus::AlreadyConfigured :
                                TweakStatus::Unsupported);
    set_status(55, io_known ? TweakStatus::AlreadyConfigured :
                              TweakStatus::Unsupported);

    struct Change
    {
        size_t tweak;
        bool wanted;
        const char* label;
    };
    const std::array<Change, 6> changes{{
        {13, basic.throttling_touched, "Game power throttling off"},
        {14, basic.priority_touched, "Game CPU priority: above normal"},
        {26, basic.boost_touched, "Game dynamic priority boost"},
        {27, basic.memory_touched, "Game memory priority normal"},
        {54, advanced.cpu_sets_touched, "Game on performance cores"},
        {55, advanced.io_touched, "High game I/O priority"}
    }};
    const bool basic_needed = basic.priority_touched || basic.throttling_touched ||
                              basic.boost_touched || basic.memory_touched;
    const bool advanced_needed = advanced.cpu_sets_touched || advanced.io_touched;
    if (!basic_needed && !advanced_needed)
    {
        return;
    }

    if (basic_needed)
    {
        _background_state.push_back(basic);
    }
    if (advanced_needed)
    {
        _advanced_processes.push_back(advanced);
    }
    TweakStatus refused = TweakStatus::Failed;
    HANDLE process = save_journal() ?
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION,
                    FALSE, pid) : nullptr;
    if (process && same_live_process(process, basic.created_at))
    {
        SetLastError(ERROR_SUCCESS);
        apply_process(process, basic);
        if (GetLastError() == ERROR_ACCESS_DENIED)
        {
            refused = TweakStatus::AccessDenied;
        }
        apply_process(process, advanced);
    }
    else
    {
        if (!process && GetLastError() == ERROR_ACCESS_DENIED)
        {
            refused = TweakStatus::AccessDenied;
        }
        basic.priority_touched = basic.throttling_touched = false;
        basic.memory_touched = basic.boost_touched = false;
        advanced.io_touched = advanced.cpu_sets_touched = false;
    }
    if (process)
    {
        CloseHandle(process);
    }
    const std::array<bool, 6> written{{basic.throttling_touched,
        basic.priority_touched, basic.boost_touched, basic.memory_touched,
        advanced.cpu_sets_touched, advanced.io_touched}};
    for (size_t index = 0; index < changes.size(); ++index)
    {
        if (!changes[index].wanted)
        {
            continue;
        }
        _tweak_status[changes[index].tweak] =
            written[index] ? TweakStatus::Applied : refused;
        (written[index] ? _applied : _failed).push_back(changes[index].label);
    }
    if (basic_needed)
    {
        _background_state.back() = basic;
        if (!basic.priority_touched && !basic.throttling_touched &&
            !basic.memory_touched && !basic.boost_touched)
        {
            _background_state.pop_back();
        }
    }
    if (advanced_needed)
    {
        _advanced_processes.back() = advanced;
        if (!advanced.io_touched && !advanced.cpu_sets_touched)
        {
            _advanced_processes.pop_back();
        }
    }
}

// One pass over the process list for every background tweak: one snapshot, one
// window enumeration, one journal write, then the changes.
void Optimizer::scan_background_processes()
{
    _last_helper_scan = GetTickCount64();
    if (!any_enabled(BACKGROUND_TWEAKS))
    {
        return;
    }
    struct Helper
    {
        const char* name;
        size_t cpu_tweak;
        size_t memory_tweak;
    };
    static const Helper helpers[] = {
        {"OneDrive.exe", 11, 29}, {"Dropbox.exe", 11, 29},
        {"GoogleDriveFS.exe", 11, 29}, {"iCloudDrive.exe", 11, 29},
        {"SearchIndexer.exe", 19, 30}, {"SearchProtocolHost.exe", 19, 30},
        {"SearchFilterHost.exe", 19, 30},
        {"Widgets.exe", 20, 31}, {"WidgetService.exe", 20, 31},
        {"PhoneExperienceHost.exe", 21, 32},
        {"AdobeUpdateService.exe", 22, 33}, {"CCXProcess.exe", 22, 33},
        {"Creative Cloud.exe", 22, 33},
        {"MicrosoftEdgeUpdate.exe", 34, 36},
        {"GoogleUpdater.exe", 34, 36}, {"GoogleUpdate.exe", 34, 36}
    };
    static const std::vector<const char*> background_io = {
        "OneDrive.exe", "Dropbox.exe", "GoogleDriveFS.exe", "iCloudDrive.exe",
        "SearchIndexer.exe", "SearchProtocolHost.exe", "SearchFilterHost.exe",
        "CCXProcess.exe", "Creative Cloud.exe", "AdobeUpdateService.exe",
        "MicrosoftEdgeUpdate.exe", "GoogleUpdater.exe", "GoogleUpdate.exe"
    };
    static const std::vector<const char*> browsers = {
        "chrome.exe", "msedge.exe", "firefox.exe", "brave.exe",
        "opera.exe", "vivaldi.exe"
    };
    static const std::vector<const char*> maintenance = {
        "TiWorker.exe", "MoUsoCoreWorker.exe", "UsoClient.exe",
        "CompatTelRunner.exe", "MicrosoftEdgeUpdate.exe",
        "GoogleUpdater.exe", "GoogleUpdate.exe", "AdobeUpdateService.exe"
    };
    static const std::vector<const char*> gamebar = {
        "GameBar.exe", "GameBarFTServer.exe", "GameBarPresenceWriter.exe",
        "XboxGameBarWidgets.exe"
    };

    struct Running
    {
        DWORD pid;
        std::string name;
    };
    std::vector<Running> processes;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return;
    }
    PROCESSENTRY32 item{};
    item.dwSize = sizeof(item);
    for (BOOL more = Process32First(snapshot, &item); more;
         more = Process32Next(snapshot, &item))
    {
        if (item.th32ProcessID > 4 && item.th32ProcessID != _game_pid)
        {
            processes.push_back({item.th32ProcessID, item.szExeFile});
        }
    }
    CloseHandle(snapshot);

    // Guards need to know who is visible or audible. If the audio query fails,
    // no guard is applied rather than risking someone's music.
    std::unordered_set<DWORD> busy = visible_processes();
    const bool guards = _game_process && add_audible_processes(busy);
    std::unordered_set<std::string> busy_browsers;
    std::unordered_map<DWORD, std::string> browser_paths;
    for (const Running& running : processes)
    {
        if (!guards || !name_in(running.name.c_str(), browsers))
        {
            continue;
        }
        const std::string path = process_image(running.pid);
        browser_paths[running.pid] = path;
        if (busy.count(running.pid))
        {
            busy_browsers.insert(path);
        }
    }
    for (const auto& browser : browser_paths)
    {
        // A tab renderer has no window of its own: the family decides.
        if (browser.second.empty() || busy_browsers.count(browser.second))
        {
            busy.insert(browser.first);
        }
    }
    prune_background(guards ? &busy : nullptr);

    struct Work
    {
        HANDLE process = nullptr;
        BackgroundState basic;
        AdvancedProcessState advanced;
        std::vector<size_t> cpu;
        std::vector<size_t> eco;
        std::vector<size_t> memory;
        std::vector<size_t> io;
        std::vector<size_t> sets;
    };
    std::vector<Work> work;
    std::array<bool, TWEAK_COUNT> seen{};
    std::array<bool, TWEAK_COUNT> changed{};
    std::array<bool, TWEAK_COUNT> refused{};
    std::array<bool, TWEAK_COUNT> failed{};
    bool hybrid = false;

    for (const Running& running : processes)
    {
        Work job;
        const char* name = running.name.c_str();
        DWORD memory_level = MEMORY_PRIORITY_NORMAL;
        const auto want = [this, &seen](std::vector<size_t>& list, size_t tweak)
        {
            if (enabled(tweak))
            {
                list.push_back(tweak);
                seen[tweak] = true;
            }
        };
        for (const Helper& helper : helpers)
        {
            if (_stricmp(name, helper.name) != 0)
            {
                continue;
            }
            want(job.cpu, helper.cpu_tweak);
            want(job.memory, helper.memory_tweak);
            if (!job.memory.empty())
            {
                memory_level = helper.memory_tweak == 36 ?
                    MEMORY_PRIORITY_LOW : MEMORY_PRIORITY_BELOW_NORMAL;
            }
            if (helper.cpu_tweak == 34)
            {
                want(job.eco, 35);
            }
        }
        const bool helper = !job.cpu.empty() || !job.memory.empty() ||
            std::any_of(std::begin(helpers), std::end(helpers),
                [name](const Helper& known)
                {
                    return _stricmp(name, known.name) == 0;
                });
        if (name_in(name, background_io))
        {
            want(job.io, 56);
        }
        const bool browser = name_in(name, browsers);
        const bool worker = name_in(name, maintenance);
        const bool bar = name_in(name, gamebar);
        bool guarded = false;
        if (guards && (helper || browser || worker || bar) &&
            !busy.count(running.pid))
        {
            guarded = true;
            const auto guard = [&](size_t tweak)
            {
                want(job.cpu, tweak);
                want(job.eco, tweak);
            };
            guard(60);
            if (browser)
            {
                guard(64);
            }
            if (worker)
            {
                guard(65);
            }
            if (bar && enabled(2) && enabled(3))
            {
                guard(66);
            }
            want(job.memory, 62);
            if (!job.memory.empty())
            {
                memory_level = (std::min)(memory_level,
                                          DWORD(MEMORY_PRIORITY_BELOW_NORMAL));
            }
            want(job.io, 61);
            want(job.sets, 63);
        }
        std::vector<size_t> all;
        for (const auto* list : {&job.cpu, &job.eco, &job.memory, &job.io, &job.sets})
        {
            all.insert(all.end(), list->begin(), list->end());
        }
        if (all.empty())
        {
            continue;
        }

        job.process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION |
                                  PROCESS_SET_INFORMATION, FALSE, running.pid);
        if (!job.process || !read_process(job.process, running.pid, job.basic))
        {
            if (job.process)
            {
                CloseHandle(job.process);
            }
            else if (GetLastError() == ERROR_ACCESS_DENIED)
            {
                for (size_t tweak : all)
                {
                    refused[tweak] = true;
                }
            }
            continue;
        }
        BackgroundState& basic = job.basic;
        AdvancedProcessState& advanced = job.advanced;
        const auto tracked = [&basic](const auto& entry)
        {
            return entry.pid == basic.pid && entry.created_at == basic.created_at;
        };
        if (std::any_of(_background_state.begin(), _background_state.end(), tracked) ||
            std::any_of(_advanced_processes.begin(), _advanced_processes.end(), tracked))
        {
            for (size_t tweak : all)
            {
                changed[tweak] = changed[tweak] ||
                    _tweak_status[tweak] == TweakStatus::Applied;
            }
            CloseHandle(job.process);
            continue;
        }

        basic.adaptive = guarded;
        basic.applied_priority_class = BELOW_NORMAL_PRIORITY_CLASS;
        basic.priority_touched = !job.cpu.empty() &&
            basic.priority_class != BELOW_NORMAL_PRIORITY_CLASS &&
            basic.priority_class != IDLE_PRIORITY_CLASS;
        const auto eco = explicit_eco_qos_masks(basic.throttling.ControlMask,
                                                basic.throttling.StateMask);
        basic.applied_throttling_control = eco.control;
        basic.applied_throttling_state = eco.state;
        basic.throttling_touched = !job.eco.empty() && basic.throttling_known &&
            (basic.throttling.ControlMask != eco.control ||
             basic.throttling.StateMask != eco.state);
        basic.applied_memory_priority = memory_level;
        basic.memory_touched = !job.memory.empty() && basic.memory_known &&
            basic.memory_priority > memory_level;

        advanced.pid = basic.pid;
        advanced.created_at = basic.created_at;
        advanced.adaptive = guarded;
        advanced.io_touched = !job.io.empty() &&
            query_io_priority(job.process, advanced.io_priority) &&
            advanced.io_priority > 0;
        if (!job.sets.empty())
        {
            advanced.applied_cpu_sets = cpu_sets_by_efficiency(job.process, false);
            hybrid = hybrid || !advanced.applied_cpu_sets.empty();
            // An affinity someone already chose is left alone.
            advanced.cpu_sets_touched = !advanced.applied_cpu_sets.empty() &&
                query_cpu_sets(job.process, advanced.cpu_sets) &&
                advanced.cpu_sets.empty();
        }
        if (basic.priority_touched || basic.throttling_touched ||
            basic.memory_touched || advanced.io_touched || advanced.cpu_sets_touched)
        {
            work.push_back(std::move(job));
        }
        else
        {
            CloseHandle(job.process);
        }
    }

    const size_t first_basic = _background_state.size();
    const size_t first_advanced = _advanced_processes.size();
    for (const Work& job : work)
    {
        _background_state.push_back(job.basic);
        _advanced_processes.push_back(job.advanced);
    }
    const bool logged = work.empty() || save_journal();
    _background_state.resize(first_basic);
    _advanced_processes.resize(first_advanced);
    for (Work& job : work)
    {
        const BackgroundState planned = job.basic;
        const AdvancedProcessState planned_advanced = job.advanced;
        if (logged)
        {
            apply_process(job.process, job.basic);
            apply_process(job.process, job.advanced);
        }
        CloseHandle(job.process);
        const auto report = [&](const std::vector<size_t>& tweaks, bool wanted,
                                bool written)
        {
            for (size_t tweak : tweaks)
            {
                changed[tweak] = changed[tweak] || (wanted && logged && written);
                failed[tweak] = failed[tweak] || (wanted && !(logged && written));
            }
        };
        report(job.cpu, planned.priority_touched, job.basic.priority_touched);
        report(job.eco, planned.throttling_touched, job.basic.throttling_touched);
        report(job.memory, planned.memory_touched, job.basic.memory_touched);
        report(job.io, planned_advanced.io_touched, job.advanced.io_touched);
        report(job.sets, planned_advanced.cpu_sets_touched,
               job.advanced.cpu_sets_touched);
        if (!logged)
        {
            continue;
        }
        if (job.basic.priority_touched || job.basic.throttling_touched ||
            job.basic.memory_touched)
        {
            _background_state.push_back(job.basic);
        }
        if (job.advanced.io_touched || job.advanced.cpu_sets_touched)
        {
            _advanced_processes.push_back(job.advanced);
        }
    }

    for (size_t tweak : BACKGROUND_TWEAKS)
    {
        if (!enabled(tweak))
        {
            continue;
        }
        if (changed[tweak])
        {
            set_status(tweak, TweakStatus::Applied);
        }
        else if (failed[tweak])
        {
            set_status(tweak, TweakStatus::Failed);
        }
        else if (refused[tweak])
        {
            set_status(tweak, TweakStatus::AccessDenied);
        }
        else if (tweak == 63 && seen[tweak] && !hybrid)
        {
            set_status(tweak, TweakStatus::Unsupported);
        }
        else
        {
            set_status(tweak, seen[tweak] ? TweakStatus::AlreadyConfigured :
                                            TweakStatus::Skipped);
        }
    }
    if (!work.empty())
    {
        _applied.push_back("Background load reduced: " +
                           std::to_string(work.size()) + " processes");
    }
}

// Forgets dead processes and releases a guarded one that became visible or
// audible since the last pass.
void Optimizer::prune_background(const std::unordered_set<DWORD>* busy)
{
    const auto finished = [busy](auto& entry)
    {
        if (entry.game)
        {
            return false;
        }
        if (entry.adaptive && busy && busy->count(entry.pid))
        {
            return restore_process(entry);
        }
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                     entry.pid);
        if (!process)
        {
            return GetLastError() == ERROR_INVALID_PARAMETER;
        }
        const bool gone = !same_live_process(process, entry.created_at);
        CloseHandle(process);
        return gone;
    };
    _background_state.erase(std::remove_if(_background_state.begin(),
        _background_state.end(), finished), _background_state.end());
    _advanced_processes.erase(std::remove_if(_advanced_processes.begin(),
        _advanced_processes.end(), finished), _advanced_processes.end());
}

bool Optimizer::set_ac_power_setting(unsigned int kind, DWORD value,
                                     size_t tweak, const char* label)
{
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status) || status.ACLineStatus != 1) {
        set_status(tweak, TweakStatus::Skipped);
        return false;
    }
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) != ERROR_SUCCESS || !active) {
        set_status(tweak, TweakStatus::Failed);
        record(false, tweak, label);
        return false;
    }
    const GUID scheme = *active;
    LocalFree(active);
    GUID session{};
    if (!parse_guid(_session_power_plan_guid, session) ||
        !IsEqualGUID(scheme, session)) {
        set_status(tweak, TweakStatus::Skipped);
        return false;
    }
    const GUID* subgroup = power_subgroup(kind);
    const GUID* setting = power_setting(kind);
    DWORD original = 0;
    const DWORD read_result = subgroup && setting ?
        PowerReadACValueIndex(nullptr, &scheme, subgroup, setting, &original) :
        ERROR_INVALID_PARAMETER;
    if (read_result != ERROR_SUCCESS) {
        if (read_result == ERROR_FILE_NOT_FOUND ||
            read_result == ERROR_INVALID_PARAMETER)
            set_status(tweak, TweakStatus::Unsupported);
        else {
            set_status(tweak, read_result == ERROR_ACCESS_DENIED ?
                       TweakStatus::AccessDenied : TweakStatus::Failed);
            record(false, tweak, label);
        }
        return false;
    }
    // Never weaken a plan that is already at least as strong as our target.
    const bool stronger = (kind == 0 && original < value) ||
        ((kind == 3 || kind == 4 || kind == 7) && original > value);
    if (original == value || stronger || (kind == 2 && original != 0)) {
        set_status(tweak, TweakStatus::AlreadyConfigured);
        return true;
    }
    _power_settings.push_back({scheme, kind, original, value, true});
    if (!save_journal()) {
        _power_settings.pop_back();
        set_status(tweak, TweakStatus::Failed);
        record(false, tweak, label);
        return false;
    }
    DWORD verified = 0;
    const bool changed = PowerWriteACValueIndex(nullptr, &scheme, subgroup,
                                                 setting, value) == ERROR_SUCCESS &&
                         PowerSetActiveScheme(nullptr, &scheme) == ERROR_SUCCESS &&
                         PowerReadACValueIndex(nullptr, &scheme, subgroup,
                                               setting, &verified) == ERROR_SUCCESS &&
                         verified == value;
    set_status(tweak, changed ? TweakStatus::Applied : TweakStatus::Failed);
    record(changed, tweak, label);
    return changed;
}

bool Optimizer::restore_power_setting(const PowerSettingState& entry)
{
    const GUID* subgroup = power_subgroup(entry.kind);
    const GUID* setting = power_setting(entry.kind);
    DWORD current = 0;
    if (!subgroup || !setting ||
        PowerReadACValueIndex(nullptr, &entry.scheme, subgroup, setting,
                              &current) != ERROR_SUCCESS)
    {
        return false;
    }
    if (current == entry.original ||
        (entry.compare_and_swap && current != entry.applied))
    {
        return true;
    }
    if (PowerWriteACValueIndex(nullptr, &entry.scheme, subgroup, setting,
                               entry.original) != ERROR_SUCCESS)
    {
        return false;
    }
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) == ERROR_SUCCESS && active)
    {
        const bool in_effect = IsEqualGUID(*active, entry.scheme);
        LocalFree(active);
        if (in_effect)
        {
            PowerSetActiveScheme(nullptr, &entry.scheme);
        }
    }
    return PowerReadACValueIndex(nullptr, &entry.scheme, subgroup, setting,
                                 &current) == ERROR_SUCCESS &&
           current == entry.original;
}

bool Optimizer::restore_ac_power_settings(size_t tweak)
{
    bool okay = true;
    for (size_t index = _power_settings.size(); index > 0; --index)
    {
        const PowerSettingState& entry = _power_settings[index - 1];
        if (tweak != TWEAK_COUNT && POWER_KIND_TWEAK[entry.kind] != tweak)
        {
            continue;
        }
        if (restore_power_setting(entry))
        {
            _power_settings.erase(_power_settings.begin() +
                                  static_cast<std::ptrdiff_t>(index - 1));
        }
        else
        {
            okay = false;
        }
    }
    return okay;
}

void Optimizer::apply_power_tweak(size_t tweak)
{
    if (!enabled(tweak))
    {
        return;
    }
    switch (tweak)
    {
    case 23:
        set_ac_power_setting(0, _cpu_epp_percent, 23, "AC CPU performance preference");
        break;
    case 24:
        set_ac_power_setting(1, 0, 24, "AC PCIe link power saving off");
        break;
    case 25:
        set_ac_power_setting(2, 2, 25, "AC CPU boost: Aggressive");
        break;
    case 37:
        set_ac_power_setting(3, _core_parking_percent, 37, "Core parking minimum");
        set_ac_power_setting(4, _core_parking_percent, 37, "Core parking efficiency class");
        break;
    case 38:
        set_ac_power_setting(5, 0, 38, "AC Wi-Fi performance");
        break;
    case 39:
        set_ac_power_setting(6, 0, 39, "USB selective suspend off");
        break;
    case 44:
        set_ac_power_setting(7, _cpu_minimum_percent, 44, "AC CPU minimum");
        break;
    case 71:
        set_ac_power_setting(8, 0, 71, "AC AHCI link power saving off");
        break;
    case 72:
        set_ac_power_setting(9, 0, 72, "AC NVMe transition latency: 0 ms");
        set_ac_power_setting(10, 0, 72, "AC NVMe transition latency: 0 ms");
        break;
    case 73:
        set_ac_power_setting(11, 0, 73, "AC disk idle timeout off");
        break;
    default:
        break;
    }
}

void Optimizer::apply_registry_tweak(size_t tweak)
{
    if (!enabled(tweak))
    {
        return;
    }
    constexpr const char* game_bar = "Software\\Microsoft\\GameBar";
    constexpr const char* game_dvr =
        "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\GameDVR";
    constexpr const char* priority_control =
        "SYSTEM\\CurrentControlSet\\Control\\PriorityControl";
    constexpr const char* delivery =
        "SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization";
    DWORD type = 0;
    std::vector<unsigned char> data;
    DWORD current = 0;
    const auto read_number = [&](const char* path, const char* name)
    {
        const bool found = read_registry_value(HKEY_LOCAL_MACHINE, path, name,
                                               type, data) &&
                           type == REG_DWORD && data.size() == sizeof(current);
        if (found)
        {
            std::memcpy(&current, data.data(), sizeof(current));
        }
        return found;
    };
    switch (tweak)
    {
    case 2:
        set_dword(HKEY_CURRENT_USER, "System\\GameConfigStore", "GameDVR_Enabled",
                  0, 2, "Game DVR off");
        break;
    case 3:
        set_dword(HKEY_CURRENT_USER, game_dvr, "AppCaptureEnabled", 0, 3,
                  "Background capture off");
        break;
    case 4:
        set_dword(HKEY_CURRENT_USER, game_bar, "ShowStartupPanel", 0, 4,
                  "Game Bar popup off");
        break;
    case 5:
        set_dword(HKEY_CURRENT_USER, game_bar, "AllowAutoGameMode", 1, 5,
                  "Game Mode allowed");
        set_dword(HKEY_CURRENT_USER, game_bar, "AutoGameModeEnabled", 1, 5,
                  "Game Mode on");
        break;
    // MMCSS stays inside documented ranges. GPU Priority is documented as unused.
    case 6:
        set_dword(HKEY_LOCAL_MACHINE, MMCSS_PROFILE, "NetworkThrottlingIndex",
                  0xFFFFFFFF, 6, "MMCSS network throttling off");
        break;
    case 7:
        // Windows clamps values below 10, so only 10 and up can already be better.
        if (read_number(MMCSS_PROFILE, "SystemResponsiveness") && current >= 10 &&
            current <= _mmcss_reserve_percent)
        {
            set_status(7, TweakStatus::AlreadyConfigured);
            break;
        }
        set_dword(HKEY_LOCAL_MACHINE, MMCSS_PROFILE, "SystemResponsiveness",
                  _mmcss_reserve_percent, 7, "MMCSS system reserve");
        break;
    case 8:
        set_dword(HKEY_LOCAL_MACHINE, MMCSS_GAMES, "Priority", 6, 8,
                  "MMCSS game priority");
        break;
    case 9:
        set_string(HKEY_LOCAL_MACHINE, MMCSS_GAMES, "Scheduling Category",
                   "Medium", 9, "MMCSS game scheduling");
        break;
    case 10:
        // The client default 2 already means short, variable, high boost.
        if (read_number(priority_control, "Win32PrioritySeparation") && current == 2)
        {
            set_status(10, TweakStatus::AlreadyConfigured);
            break;
        }
        set_dword(HKEY_LOCAL_MACHINE, priority_control, "Win32PrioritySeparation",
                  0x26, 10, "Foreground CPU scheduling");
        break;
    case 15:
        set_dword(HKEY_CURRENT_USER, game_bar, "UseNexusForGameBarEnabled", 0, 15,
                  "Controller Game Bar shortcut off");
        break;
    case 16:
        set_dword(HKEY_CURRENT_USER, game_dvr, "VKMToggleRecording", 0, 16,
                  "Recording shortcut off");
        break;
    case 17:
        set_dword(HKEY_CURRENT_USER, game_dvr, "VKMSaveHistoricalVideo", 0, 17,
                  "Replay shortcut off");
        break;
    case 18:
        set_dword(HKEY_CURRENT_USER, game_dvr, "VKMToggleGameBar", 0, 18,
                  "Game Bar shortcut off");
        break;
    case 70:
        set_dword(HKEY_CURRENT_USER,
                  "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                  "EnableTransparency", 0, 70, "Session transparency off");
        break;
    case 76:
        set_directx_token("DirectXUserGlobalSettings", "SwapEffectUpgradeEnable",
                          "1", 76, "Windowed games: flip model");
        break;
    case 77:
        // Any existing policy was chosen by the user or an administrator.
        if (read_registry_value(HKEY_LOCAL_MACHINE, delivery, "DODownloadMode",
                                type, data))
        {
            set_status(77, TweakStatus::AlreadyConfigured);
            break;
        }
        set_dword(HKEY_LOCAL_MACHINE, delivery, "DODownloadMode", 0, 77,
                  "Update sharing off");
        break;
    default:
        break;
    }
    // DirectX reads this when a game starts.
    if (tweak == 76 && _tweak_status[76] == TweakStatus::Configured &&
        is_game_running_now())
    {
        _tweak_status[76] = TweakStatus::RestartRequired;
    }
}

void Optimizer::apply_gpu_preference()
{
    if (!enabled(12) || _target_game_path.empty())
    {
        return;
    }
    // Read by Windows when the game starts, so a running game keeps its GPU.
    set_directx_token(_target_game_path, "GpuPreference", "2", 12,
                      "High-performance GPU preference");
    if (_tweak_status[12] == TweakStatus::Configured && is_game_running_now())
    {
        _tweak_status[12] = TweakStatus::RestartRequired;
    }
}

bool Optimizer::begin_session_power_plan()
{
    GUID original{};
    if (!parse_guid(_saved_power_plan_guid, original))
        return false;
    GUID copy{};
    if (CoCreateGuid(&copy) != S_OK)
        return false;
    _session_power_plan_guid = guid_text(copy);
    if (_session_power_plan_guid.empty() || !save_journal()) {
        _session_power_plan_guid.clear();
        return false;
    }
    GUID* destination = &copy;
    const DWORD duplicated = PowerDuplicateScheme(nullptr, &original, &destination);
    if (duplicated != ERROR_SUCCESS) {
        if (duplicated == ERROR_ALREADY_EXISTS) {
            _session_power_plan_guid.clear();
            if (!save_journal()) {
                _recovery_failed = true;
                _restoration_status = "Power plan journal conflict";
            }
            return false;
        }
        if (!restore_session_power_plan()) {
            _recovery_failed = true;
            _restoration_status = "Temporary power plan cleanup incomplete";
        } else if (!save_journal()) {
            _recovery_failed = true;
            _restoration_status = "Temporary power plan journal incomplete";
        }
        return false;
    }
    if (PowerSetActiveScheme(nullptr, &copy) != ERROR_SUCCESS) {
        if (!restore_session_power_plan()) {
            _recovery_failed = true;
            _restoration_status = "Temporary power plan cleanup incomplete";
        }
        return false;
    }
    if (enabled(0)) {
        set_status(0, TweakStatus::Applied);
        _applied.push_back("Temporary session power plan");
    }
    return true;
}

bool Optimizer::restore_session_power_plan()
{
    if (_session_power_plan_guid.empty())
        return true;
    GUID copy{}, original{};
    if (!parse_guid(_session_power_plan_guid, copy) ||
        !parse_guid(_saved_power_plan_guid, original))
        return false;
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) != ERROR_SUCCESS || !active)
        return false;
    const bool ours_active = IsEqualGUID(*active, copy);
    LocalFree(active);
    if (ours_active && PowerSetActiveScheme(nullptr, &original) != ERROR_SUCCESS)
        return false;
    // If another application changed the active plan, preserve its choice.
    const DWORD deleted = PowerDeleteScheme(nullptr, &copy);
    if (deleted != ERROR_SUCCESS && deleted != ERROR_FILE_NOT_FOUND)
        return false;
    _session_power_plan_guid.clear();
    return true;
}

void Optimizer::optimize_accessibility_hotkeys()
{
    AccessibilityState state{};
    state.filter.cbSize = sizeof(FILTERKEYS);
    state.sticky.cbSize = sizeof(STICKYKEYS);
    state.toggle.cbSize = sizeof(TOGGLEKEYS);
    if (!SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(FILTERKEYS),
                               &state.filter, 0) ||
        !SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof(STICKYKEYS),
                               &state.sticky, 0) ||
        !SystemParametersInfoW(SPI_GETTOGGLEKEYS, sizeof(TOGGLEKEYS),
                               &state.toggle, 0)) {
        set_status(40, TweakStatus::Failed);
        return;
    }
    state.filter_applied_flags = state.filter.dwFlags;
    state.sticky_applied_flags = state.sticky.dwFlags;
    state.toggle_applied_flags = state.toggle.dwFlags;
    if (!(state.filter.dwFlags & FKF_FILTERKEYSON))
        state.filter_applied_flags &= ~(FKF_HOTKEYACTIVE | FKF_CONFIRMHOTKEY);
    if (!(state.sticky.dwFlags & SKF_STICKYKEYSON))
        state.sticky_applied_flags &= ~(SKF_HOTKEYACTIVE | SKF_CONFIRMHOTKEY);
    if (!(state.toggle.dwFlags & TKF_TOGGLEKEYSON))
        state.toggle_applied_flags &= ~(TKF_HOTKEYACTIVE | TKF_CONFIRMHOTKEY);
    state.filter_touched = state.filter_applied_flags != state.filter.dwFlags;
    state.sticky_touched = state.sticky_applied_flags != state.sticky.dwFlags;
    state.toggle_touched = state.toggle_applied_flags != state.toggle.dwFlags;
    if (!state.filter_touched && !state.sticky_touched && !state.toggle_touched) {
        set_status(40, TweakStatus::AlreadyConfigured);
        return;
    }
    _accessibility_state = state;
    if (!save_journal()) {
        _accessibility_state = {};
        set_status(40, TweakStatus::Failed);
        return;
    }
    bool okay = true;
    if (state.filter_touched) {
        FILTERKEYS desired = state.filter;
        desired.dwFlags = state.filter_applied_flags;
        FILTERKEYS verified{};
        verified.cbSize = sizeof(FILTERKEYS);
        okay = SystemParametersInfoW(SPI_SETFILTERKEYS, sizeof(FILTERKEYS),
                                     &desired, 0) &&
               SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(FILTERKEYS),
                                     &verified, 0) &&
               verified.dwFlags == desired.dwFlags && okay;
    }
    if (state.sticky_touched) {
        STICKYKEYS desired = state.sticky;
        desired.dwFlags = state.sticky_applied_flags;
        STICKYKEYS verified{};
        verified.cbSize = sizeof(STICKYKEYS);
        okay = SystemParametersInfoW(SPI_SETSTICKYKEYS, sizeof(STICKYKEYS),
                                     &desired, 0) &&
               SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof(STICKYKEYS),
                                     &verified, 0) &&
               verified.dwFlags == desired.dwFlags && okay;
    }
    if (state.toggle_touched) {
        TOGGLEKEYS desired = state.toggle;
        desired.dwFlags = state.toggle_applied_flags;
        TOGGLEKEYS verified{};
        verified.cbSize = sizeof(TOGGLEKEYS);
        okay = SystemParametersInfoW(SPI_SETTOGGLEKEYS, sizeof(TOGGLEKEYS),
                                     &desired, 0) &&
               SystemParametersInfoW(SPI_GETTOGGLEKEYS, sizeof(TOGGLEKEYS),
                                     &verified, 0) &&
               verified.dwFlags == desired.dwFlags && okay;
    }
    set_status(40, okay ? TweakStatus::Applied : TweakStatus::Failed);
    if (okay)
        _applied.push_back("Accessibility hotkeys off");
}

namespace {
bool same_filter(const FILTERKEYS& left, const FILTERKEYS& right)
{
    return left.dwFlags == right.dwFlags &&
           left.iWaitMSec == right.iWaitMSec &&
           left.iDelayMSec == right.iDelayMSec &&
           left.iRepeatMSec == right.iRepeatMSec &&
           left.iBounceMSec == right.iBounceMSec;
}
}

bool Optimizer::restore_accessibility_hotkeys()
{
    AccessibilityState& state = _accessibility_state;
    if (state.toggle_touched)
    {
        TOGGLEKEYS current{};
        current.cbSize = sizeof(current);
        state.toggle_touched =
            !SystemParametersInfoW(SPI_GETTOGGLEKEYS, sizeof(current), &current, 0) ||
            (current.dwFlags == state.toggle_applied_flags &&
             !SystemParametersInfoW(SPI_SETTOGGLEKEYS, sizeof(state.toggle),
                                    &state.toggle, 0));
    }
    if (state.sticky_touched)
    {
        STICKYKEYS current{};
        current.cbSize = sizeof(current);
        state.sticky_touched =
            !SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof(current), &current, 0) ||
            (current.dwFlags == state.sticky_applied_flags &&
             !SystemParametersInfoW(SPI_SETSTICKYKEYS, sizeof(state.sticky),
                                    &state.sticky, 0));
    }
    if (state.filter_touched)
    {
        FILTERKEYS applied = state.filter;
        applied.dwFlags = state.filter_applied_flags;
        FILTERKEYS current{};
        current.cbSize = sizeof(current);
        state.filter_touched =
            !SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(current), &current, 0) ||
            (same_filter(current, applied) &&
             !SystemParametersInfoW(SPI_SETFILTERKEYS, sizeof(state.filter),
                                    &state.filter, 0));
    }
    return !state.toggle_touched && !state.sticky_touched && !state.filter_touched;
}

void Optimizer::optimize_input_tuning()
{
    if (enabled(41)) {
        FILTERKEYS original{};
        original.cbSize = sizeof(original);
        if (!SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(original),
                                   &original, 0)) {
            set_status(41, TweakStatus::Failed);
        } else {
            FILTERKEYS desired = original;
            desired.dwFlags = (original.dwFlags | FKF_FILTERKEYSON) &
                              ~(FKF_HOTKEYACTIVE | FKF_CONFIRMHOTKEY);
            desired.iWaitMSec = 0;
            desired.iDelayMSec = 100;
            desired.iRepeatMSec = _filter_repeat_ms;
            desired.iBounceMSec = 0;
            if (same_filter(original, desired)) {
                set_status(41, TweakStatus::AlreadyConfigured);
            } else if (original.dwFlags & FKF_FILTERKEYSON) {
                set_status(41, TweakStatus::Skipped);
            } else {
                _input_tuning_state.filter = original;
                _input_tuning_state.filter_applied = desired;
                _input_tuning_state.filter_touched = true;
                if (!save_journal()) {
                    _input_tuning_state.filter_touched = false;
                    set_status(41, TweakStatus::Failed);
                } else {
                    FILTERKEYS verified{};
                    verified.cbSize = sizeof(verified);
                    const bool okay = SystemParametersInfoW(
                        SPI_SETFILTERKEYS, sizeof(desired), &desired, 0) &&
                        SystemParametersInfoW(
                            SPI_GETFILTERKEYS, sizeof(verified), &verified, 0) &&
                        same_filter(verified, desired);
                    set_status(41, okay ? TweakStatus::Applied :
                                         TweakStatus::Failed);
                    if (okay) _applied.push_back("FilterKeys fast repeat");
                }
            }
        }
    }

    if (enabled(42)) {
        UINT original = 0;
        if (!SystemParametersInfoW(SPI_GETKEYBOARDDELAY, 0, &original, 0)) {
            set_status(42, TweakStatus::Failed);
        } else if (original == 0) {
            set_status(42, TweakStatus::AlreadyConfigured);
        } else {
            _input_tuning_state.delay = original;
            _input_tuning_state.delay_applied = 0;
            _input_tuning_state.delay_touched = true;
            if (!save_journal()) {
                _input_tuning_state.delay_touched = false;
                set_status(42, TweakStatus::Failed);
            } else {
                UINT verified = 0;
                const bool okay = SystemParametersInfoW(
                    SPI_SETKEYBOARDDELAY, 0, nullptr, 0) &&
                    SystemParametersInfoW(
                        SPI_GETKEYBOARDDELAY, 0, &verified, 0) && verified == 0;
                set_status(42, okay ? TweakStatus::Applied : TweakStatus::Failed);
                if (okay) _applied.push_back("Keyboard repeat delay shortest");
            }
        }
    }

    if (enabled(43)) {
        UINT original = 0;
        if (!SystemParametersInfoW(SPI_GETKEYBOARDSPEED, 0, &original, 0)) {
            set_status(43, TweakStatus::Failed);
        } else if (original == 31) {
            set_status(43, TweakStatus::AlreadyConfigured);
        } else {
            _input_tuning_state.speed = original;
            _input_tuning_state.speed_applied = 31;
            _input_tuning_state.speed_touched = true;
            if (!save_journal()) {
                _input_tuning_state.speed_touched = false;
                set_status(43, TweakStatus::Failed);
            } else {
                UINT verified = 0;
                const bool okay = SystemParametersInfoW(
                    SPI_SETKEYBOARDSPEED, 31, nullptr, 0) &&
                    SystemParametersInfoW(
                        SPI_GETKEYBOARDSPEED, 0, &verified, 0) && verified == 31;
                set_status(43, okay ? TweakStatus::Applied : TweakStatus::Failed);
                if (okay) _applied.push_back("Keyboard repeat speed fastest");
            }
        }
    }
}

bool Optimizer::restore_input_tuning()
{
    InputTuningState& state = _input_tuning_state;
    if (state.speed_touched)
    {
        UINT current = 0;
        state.speed_touched =
            !SystemParametersInfoW(SPI_GETKEYBOARDSPEED, 0, &current, 0) ||
            (current == state.speed_applied &&
             !SystemParametersInfoW(SPI_SETKEYBOARDSPEED, state.speed, nullptr, 0));
    }
    if (state.delay_touched)
    {
        UINT current = 0;
        state.delay_touched =
            !SystemParametersInfoW(SPI_GETKEYBOARDDELAY, 0, &current, 0) ||
            (current == state.delay_applied &&
             !SystemParametersInfoW(SPI_SETKEYBOARDDELAY, state.delay, nullptr, 0));
    }
    if (state.filter_touched)
    {
        FILTERKEYS current{};
        current.cbSize = sizeof(current);
        state.filter_touched =
            !SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(current), &current, 0) ||
            (same_filter(current, state.filter_applied) &&
             !SystemParametersInfoW(SPI_SETFILTERKEYS, sizeof(state.filter),
                                    &state.filter, 0));
    }
    return !state.speed_touched && !state.delay_touched && !state.filter_touched;
}

// FilterKeys delays the acceptance of every key press. When it is on and the
// user asked for it, turn it off for the session only.
void Optimizer::optimize_filterkeys_delay()
{
    if (!enabled(75))
    {
        return;
    }
    if (enabled(41))
    {
        set_status(75, TweakStatus::Skipped);
        return;
    }
    FILTERKEYS original{};
    original.cbSize = sizeof(original);
    if (!SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(original), &original, 0))
    {
        set_status(75, TweakStatus::Failed);
        return;
    }
    if (!(original.dwFlags & FKF_FILTERKEYSON))
    {
        set_status(75, TweakStatus::AlreadyConfigured);
        return;
    }
    FILTERKEYS desired = original;
    desired.dwFlags &= ~FKF_FILTERKEYSON;
    _input_tuning_state.filter = original;
    _input_tuning_state.filter_applied = desired;
    _input_tuning_state.filter_touched = true;
    if (!save_journal())
    {
        _input_tuning_state.filter_touched = false;
        set_status(75, TweakStatus::Failed);
        return;
    }
    FILTERKEYS verified{};
    verified.cbSize = sizeof(verified);
    const bool okay =
        SystemParametersInfoW(SPI_SETFILTERKEYS, sizeof(desired), &desired, 0) &&
        SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(verified), &verified, 0) &&
        same_filter(verified, desired);
    record(okay, 75, "FilterKeys delay off");
}

void Optimizer::request_timer_resolution()
{
    if (!enabled(57) || _timer_resolution_active)
    {
        return;
    }
    // Since Windows 10 2004 a request only affects the process that makes it,
    // unless this opt-in is set. Without it the game would not benefit.
    DWORD type = 0;
    std::vector<unsigned char> data;
    DWORD global = 0;
    if (read_registry_value(HKEY_LOCAL_MACHINE,
            "SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel",
            "GlobalTimerResolutionRequests", type, data) &&
        type == REG_DWORD && data.size() == sizeof(global))
    {
        std::memcpy(&global, data.data(), sizeof(global));
    }
    if (global != 1)
    {
        set_status(57, TweakStatus::Skipped);
        return;
    }
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    FARPROC address = GetProcAddress(ntdll, "NtSetTimerResolution");
    FARPROC query_address = GetProcAddress(ntdll, "NtQueryTimerResolution");
    NtSetTimerResolutionFn set = nullptr;
    NtQueryTimerResolutionFn query = nullptr;
    static_assert(sizeof(set) == sizeof(address));
    static_assert(sizeof(query) == sizeof(query_address));
    std::memcpy(&set, &address, sizeof(set));
    std::memcpy(&query, &query_address, sizeof(query));
    ULONG minimum = 0;
    ULONG maximum = 0;
    ULONG current = 0;
    ULONG actual = 0;
    const bool queried = query && query(&minimum, &maximum, &current) >= 0 &&
                         maximum != 0 && maximum <= minimum;
    _timer_resolution_requested_100ns = queried ? maximum : 0;
    _timer_resolution_active = set && _timer_resolution_requested_100ns &&
        set(_timer_resolution_requested_100ns, TRUE, &actual) >= 0;
    _timer_resolution_actual_100ns = _timer_resolution_active ? actual : 0;
    set_status(57, _timer_resolution_active ? TweakStatus::Applied :
                                              TweakStatus::Unsupported);
    if (_timer_resolution_active)
    {
        std::ostringstream label;
        label << std::fixed << std::setprecision(3)
              << "System timer resolution: "
              << static_cast<double>(actual) / 10000.0 << " ms";
        _applied.push_back(label.str());
    }
}

void Optimizer::release_timer_resolution()
{
    if (!_timer_resolution_active)
        return;
    FARPROC address = GetProcAddress(GetModuleHandleA("ntdll.dll"),
                                     "NtSetTimerResolution");
    NtSetTimerResolutionFn set = nullptr;
    static_assert(sizeof(set) == sizeof(address));
    std::memcpy(&set, &address, sizeof(set));
    ULONG actual = 0;
    if (set && _timer_resolution_requested_100ns)
        set(_timer_resolution_requested_100ns, FALSE, &actual);
    _timer_resolution_active = false;
    _timer_resolution_requested_100ns = 0;
    _timer_resolution_actual_100ns = 0;
}

bool Optimizer::pause_service(const char* name, size_t tweak)
{
    SC_HANDLE manager = OpenSCManagerA(nullptr, nullptr, SC_MANAGER_CONNECT);
    SC_HANDLE service = manager ? OpenServiceA(manager, name,
        SERVICE_QUERY_STATUS | SERVICE_PAUSE_CONTINUE | SERVICE_STOP |
        SERVICE_START) : nullptr;
    if (!service)
    {
        const DWORD error = GetLastError();
        if (manager)
        {
            CloseServiceHandle(manager);
        }
        set_status(tweak, error == ERROR_SERVICE_DOES_NOT_EXIST ?
                   TweakStatus::Unsupported : error == ERROR_ACCESS_DENIED ?
                   TweakStatus::AccessDenied : TweakStatus::Failed);
        return false;
    }
    const auto close = [&]()
    {
        CloseServiceHandle(service);
        CloseServiceHandle(manager);
    };
    SERVICE_STATUS_PROCESS status{};
    if (!query_service(service, status))
    {
        close();
        set_status(tweak, TweakStatus::Failed);
        return false;
    }
    if (status.dwCurrentState != SERVICE_RUNNING)
    {
        close();
        set_status(tweak, status.dwCurrentState == SERVICE_STOPPED ||
                          status.dwCurrentState == SERVICE_PAUSED ?
                   TweakStatus::AlreadyConfigured : TweakStatus::Skipped);
        return false;
    }
    struct Step
    {
        DWORD accepted;
        DWORD control;
        DWORD target;
        DWORD timeout;
    };
    const Step steps[] = {
        {SERVICE_ACCEPT_PAUSE_CONTINUE, SERVICE_CONTROL_PAUSE, SERVICE_PAUSED, 5000},
        {SERVICE_ACCEPT_STOP, SERVICE_CONTROL_STOP, SERVICE_STOPPED, 10000}
    };
    bool changed = false;
    bool sent = false;
    for (const Step& step : steps)
    {
        if (!(status.dwControlsAccepted & step.accepted))
        {
            continue;
        }
        // Log the state we are about to cause before causing it.
        _service_states.push_back({name, SERVICE_RUNNING, step.target, true});
        SERVICE_STATUS result{};
        if (save_journal() && ControlService(service, step.control, &result))
        {
            sent = true;
            changed = wait_service_state(service, step.target, step.timeout);
            break;
        }
        _service_states.pop_back();
    }
    if (!sent)
    {
        save_journal();
    }
    close();
    set_status(tweak, changed ? TweakStatus::Applied : TweakStatus::Failed);
    if (changed)
    {
        _applied.push_back(std::string("Paused service: ") + name);
    }
    return changed;
}

// Returns true when nothing is left to undo.
bool Optimizer::restore_service(const ServiceState& entry)
{
    if (!entry.touched || entry.original_state != SERVICE_RUNNING)
    {
        return true;
    }
    SC_HANDLE manager = OpenSCManagerA(nullptr, nullptr, SC_MANAGER_CONNECT);
    SC_HANDLE service = manager ? OpenServiceA(manager, entry.name.c_str(),
        SERVICE_QUERY_STATUS | SERVICE_PAUSE_CONTINUE | SERVICE_START) : nullptr;
    if (!service)
    {
        const bool missing = manager &&
            GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST;
        if (manager)
        {
            CloseServiceHandle(manager);
        }
        return missing;
    }
    SERVICE_STATUS_PROCESS status{};
    bool okay = query_service(service, status);
    if (okay && (status.dwCurrentState == SERVICE_STOP_PENDING ||
                 status.dwCurrentState == SERVICE_PAUSE_PENDING))
    {
        okay = wait_service_state(service, entry.applied_state, 10000) &&
               query_service(service, status);
    }
    if (okay && status.dwCurrentState == entry.applied_state)
    {
        SERVICE_STATUS ignored{};
        if (entry.applied_state == SERVICE_PAUSED)
        {
            okay = ControlService(service, SERVICE_CONTROL_CONTINUE, &ignored) &&
                   wait_service_state(service, SERVICE_RUNNING, 5000);
        }
        else if (StartServiceA(service, 0, nullptr))
        {
            okay = wait_service_state(service, SERVICE_RUNNING, 10000);
        }
        else
        {
            // Disabled meanwhile is the user's decision.
            const DWORD error = GetLastError();
            okay = error == ERROR_SERVICE_ALREADY_RUNNING ||
                   error == ERROR_SERVICE_DISABLED;
        }
    }
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return okay;
}

bool Optimizer::restore_services()
{
    for (size_t index = _service_states.size(); index > 0; --index)
    {
        if (restore_service(_service_states[index - 1]))
        {
            _service_states.erase(_service_states.begin() +
                                  static_cast<std::ptrdiff_t>(index - 1));
        }
    }
    return _service_states.empty();
}

void Optimizer::optimize_dns(const ActiveAdapter& adapter)
{
    if (!enabled(45) || _dns_state.touched)
    {
        return;
    }
    std::wstring original;
    WSADATA winsock{};
    if (!current_dns_servers(adapter.id, original) ||
        WSAStartup(MAKEWORD(2, 2), &winsock) != 0)
    {
        set_status(45, TweakStatus::Unsupported);
        return;
    }
    struct Candidate
    {
        const char* primary;
        const wchar_t* pair;
    };
    static const Candidate candidates[] = {
        {"1.1.1.1", L"1.1.1.1,1.0.0.1"},
        {"8.8.8.8", L"8.8.8.8,8.8.4.4"},
        {"9.9.9.9", L"9.9.9.9,149.112.112.112"}
    };
    const std::string current = effective_dns_server(adapter.index);
    const int current_latency = current.empty() ? -1 : dns_latency_ms(current.c_str());
    int best_latency = current_latency;
    const Candidate* best = nullptr;
    // Without a measured reference there is nothing to compare with.
    for (const Candidate& candidate : candidates)
    {
        const int latency = current_latency < 0 ? -1 :
                            dns_latency_ms(candidate.primary);
        if (latency >= 0 && latency < best_latency)
        {
            best_latency = latency;
            best = &candidate;
        }
    }
    WSACleanup();
    if (current_latency < 0)
    {
        set_status(45, TweakStatus::Skipped);
        return;
    }
    if (!best || best_latency + 2 >= current_latency)
    {
        set_status(45, TweakStatus::AlreadyConfigured);
        return;
    }
    _dns_state.interface_id = adapter.id;
    _dns_state.original = original;
    _dns_state.applied = best->pair;
    _dns_state.touched = true;
    std::wstring verified;
    const bool okay = save_journal() &&
        set_dns_servers(adapter.id, _dns_state.applied) &&
        current_dns_servers(adapter.id, verified) &&
        same_dns_servers(verified, _dns_state.applied);
    if (!okay)
    {
        restore_dns();
        save_journal();
    }
    record(okay, 45, "Fastest DNS for active adapter");
}

// Returns false only when Nebula could not undo the settings it applied to the
// adapter; may_restart is false whenever a game could be running.
bool Optimizer::optimize_network(bool may_restart)
{
    if (!any_enabled(NETWORK_TWEAKS))
    {
        return true;
    }
    ActiveAdapter adapter{};
    bool found = active_adapter(adapter);
    // A session that just ended may still be reconnecting the adapter.
    while (!found && _network_restarted_at &&
           GetTickCount64() - _network_restarted_at < 15000)
    {
        Sleep(200);
        found = active_adapter(adapter);
    }
    if (!found)
    {
        for (size_t index : NETWORK_TWEAKS)
        {
            set_status(index, TweakStatus::Unsupported);
        }
        return true;
    }
    optimize_dns(adapter);
    if (!may_restart || _network_restart_needed)
    {
        return true; // Driver values need a reconnect: only before a launch.
    }
    bool changed = false;
    for (size_t tweak : DRIVER_TWEAKS)
    {
        if (!enabled(tweak))
        {
            continue;
        }
        const bool wifi_only = tweak == 52 || tweak == 53 || tweak == 74;
        const bool ethernet_only = tweak >= 46 && tweak <= 50;
        const std::vector<NetworkDriver::Setting> settings =
            (wifi_only && adapter.type != IF_TYPE_IEEE80211) ||
            (ethernet_only && adapter.type != IF_TYPE_ETHERNET_CSMACD) ?
            std::vector<NetworkDriver::Setting>{} :
            NetworkDriver::resolve(adapter.registry_path, tweak);
        if (settings.empty())
        {
            set_status(tweak, TweakStatus::Unsupported);
        }
        for (const NetworkDriver::Setting& setting : settings)
        {
            const size_t previous = _registry_state.size();
            if (setting.type == REG_DWORD)
            {
                set_dword(HKEY_LOCAL_MACHINE, adapter.registry_path.c_str(),
                    setting.keyword.c_str(),
                    std::strtoul(setting.value.c_str(), nullptr, 0), tweak,
                    TWEAK_CATALOG[tweak].label);
            }
            else
            {
                set_string(HKEY_LOCAL_MACHINE, adapter.registry_path.c_str(),
                    setting.keyword.c_str(), setting.value, tweak,
                    TWEAK_CATALOG[tweak].label);
            }
            changed = changed || _registry_state.size() > previous;
        }
    }
    if (!changed)
    {
        return true;
    }
    _network_device_instance = adapter.device_instance;
    _network_restart_needed = true;
    save_journal();
    bool connected = NetworkDriver::restart(_network_device_instance);
    const ULONGLONG deadline = GetTickCount64() + 15000;
    ActiveAdapter check{};
    while (connected && !active_adapter(check))
    {
        if (GetTickCount64() >= deadline)
        {
            connected = false;
            break;
        }
        Sleep(200);
    }
    if (connected)
    {
        return true;
    }
    bool restored = true;
    for (size_t tweak : DRIVER_TWEAKS)
    {
        if (enabled(tweak) && _tweak_status[tweak] == TweakStatus::Configured)
        {
            _tweak_status[tweak] = TweakStatus::Failed;
        }
        restored = restore_registry(tweak) && restored;
    }
    restored = restore_network() && restored;
    save_journal();
    return restored;
}

bool Optimizer::restore_dns()
{
    if (!_dns_state.touched)
    {
        return true;
    }
    std::wstring current;
    if (!current_dns_servers(_dns_state.interface_id, current))
    {
        // Adapter unplugged: keep the entry, it is retried when it is back.
        return true;
    }
    if (same_dns_servers(current, _dns_state.original) ||
        !same_dns_servers(current, _dns_state.applied))
    {
        _dns_state = {};
        return true;
    }
    if (!set_dns_servers(_dns_state.interface_id, _dns_state.original) ||
        !current_dns_servers(_dns_state.interface_id, current) ||
        !same_dns_servers(current, _dns_state.original))
    {
        return false;
    }
    _dns_state = {};
    return true;
}

// The registry values are already back. The adapter restart that makes the
// driver read them waits for the end of the game and stays in the journal.
bool Optimizer::restore_network()
{
    const bool okay = restore_dns();
    if (!_network_restart_needed || GameProcess::in_use(_baseline_game_path))
    {
        return okay;
    }
    if (NetworkDriver::present(_network_device_instance) &&
        !NetworkDriver::restart(_network_device_instance))
    {
        return false;
    }
    _network_restart_needed = false;
    _network_restarted_at = GetTickCount64();
    _network_device_instance.clear();
    return okay;
}

// Primary display only, and only before a launch: a mode change while a match
// is running would interrupt it.
void Optimizer::optimize_display_refresh()
{
    if (!enabled(28))
    {
        return;
    }
    DISPLAY_DEVICEA device{};
    device.cb = sizeof(device);
    bool found = false;
    for (DWORD index = 0; EnumDisplayDevicesA(nullptr, index, &device, 0); ++index)
    {
        if (device.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE)
        {
            found = true;
            break;
        }
        device = {};
        device.cb = sizeof(device);
    }
    DEVMODEA current{};
    current.dmSize = sizeof(current);
    if (!found || !EnumDisplaySettingsA(device.DeviceName, ENUM_CURRENT_SETTINGS,
                                        &current))
    {
        set_status(28, TweakStatus::Failed);
        return;
    }
    DEVMODEA best = current;
    for (DWORD index = 0; ; ++index)
    {
        DEVMODEA candidate{};
        candidate.dmSize = sizeof(candidate);
        if (!EnumDisplaySettingsA(device.DeviceName, index, &candidate))
        {
            break;
        }
        if (candidate.dmPelsWidth == current.dmPelsWidth &&
            candidate.dmPelsHeight == current.dmPelsHeight &&
            candidate.dmBitsPerPel == current.dmBitsPerPel &&
            candidate.dmDisplayOrientation == current.dmDisplayOrientation &&
            candidate.dmDisplayFixedOutput == current.dmDisplayFixedOutput &&
            candidate.dmDisplayFrequency > best.dmDisplayFrequency)
        {
            best = candidate;
        }
    }
    if (best.dmDisplayFrequency <= current.dmDisplayFrequency)
    {
        set_status(28, TweakStatus::AlreadyConfigured);
        return;
    }
    if (ChangeDisplaySettingsExA(device.DeviceName, &best, nullptr, CDS_TEST,
                                 nullptr) != DISP_CHANGE_SUCCESSFUL)
    {
        set_status(28, TweakStatus::Failed);
        return;
    }
    _display_state = {device.DeviceName, current.dmDisplayFrequency,
                      current.dmPelsWidth, current.dmPelsHeight,
                      current.dmBitsPerPel, current.dmDisplayOrientation,
                      current.dmDisplayFixedOutput, current.dmPosition.x,
                      current.dmPosition.y, best.dmDisplayFrequency};
    DEVMODEA verified{};
    verified.dmSize = sizeof(verified);
    const bool okay = save_journal() &&
        ChangeDisplaySettingsExA(device.DeviceName, &best, nullptr, 0,
                                 nullptr) == DISP_CHANGE_SUCCESSFUL &&
        EnumDisplaySettingsA(device.DeviceName, ENUM_CURRENT_SETTINGS, &verified) &&
        verified.dmDisplayFrequency == best.dmDisplayFrequency;
    if (!okay)
    {
        restore_display();
        save_journal();
    }
    record(okay, 28, "Display refresh rate raised");
}

bool Optimizer::restore_display()
{
    if (_display_state.device.empty())
    {
        return true;
    }
    DEVMODEA current{};
    current.dmSize = sizeof(current);
    const bool readable = EnumDisplaySettingsA(_display_state.device.c_str(),
                                               ENUM_CURRENT_SETTINGS, &current);
    // The change was temporary, so an unplugged display needs nothing. Any other
    // mode than ours was chosen by the user.
    if (!readable || !_display_state.applied_frequency ||
        current.dmPelsWidth != _display_state.width ||
        current.dmPelsHeight != _display_state.height ||
        current.dmBitsPerPel != _display_state.bits_per_pel ||
        current.dmDisplayOrientation != _display_state.orientation ||
        current.dmDisplayFixedOutput != _display_state.fixed_output ||
        current.dmPosition.x != _display_state.position_x ||
        current.dmPosition.y != _display_state.position_y ||
        current.dmDisplayFrequency != _display_state.applied_frequency)
    {
        _display_state = {};
        return true;
    }
    DEVMODEA original = current;
    original.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL |
                        DM_DISPLAYFREQUENCY | DM_DISPLAYORIENTATION |
                        DM_DISPLAYFIXEDOUTPUT | DM_POSITION;
    original.dmDisplayFrequency = _display_state.frequency;
    if (ChangeDisplaySettingsExA(_display_state.device.c_str(), &original, nullptr,
                                 0, nullptr) != DISP_CHANGE_SUCCESSFUL)
    {
        return false;
    }
    _display_state = {};
    return true;
}

void Optimizer::optimize_desktop_effects()
{
    if (enabled(69)) {
        ANIMATIONINFO current{};
        current.cbSize = sizeof(current);
        if (!SystemParametersInfoA(SPI_GETANIMATION, sizeof(current), &current, 0)) {
            set_status(69, TweakStatus::Failed);
        } else if (!current.iMinAnimate) {
            set_status(69, TweakStatus::AlreadyConfigured);
        } else {
            _desktop_state.animations_touched = true;
            _desktop_state.animations_original = current.iMinAnimate != FALSE;
            _desktop_state.animations_applied = false;
            if (!save_journal()) {
                _desktop_state.animations_touched = false;
                set_status(69, TweakStatus::Failed);
            } else {
                ANIMATIONINFO desired{sizeof(ANIMATIONINFO), FALSE};
                ANIMATIONINFO verified{};
                verified.cbSize = sizeof(verified);
                const bool okay = SystemParametersInfoA(
                    SPI_SETANIMATION, sizeof(desired), &desired,
                    SPIF_SENDCHANGE) != FALSE &&
                    SystemParametersInfoA(SPI_GETANIMATION, sizeof(verified),
                                          &verified, 0) != FALSE &&
                    verified.iMinAnimate == FALSE;
                set_status(69, okay ? TweakStatus::Applied : TweakStatus::Failed);
                if (okay) _applied.push_back("Session UI animations off");
            }
        }
    }

    if (enabled(68)) {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IDesktopWallpaper* wallpaper = nullptr;
        const HRESULT created = CoCreateInstance(CLSID_DesktopWallpaper, nullptr,
            CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wallpaper));
        if (SUCCEEDED(created) && wallpaper) {
            DESKTOP_SLIDESHOW_STATE state =
                static_cast<DESKTOP_SLIDESHOW_STATE>(DSS_DISABLED);
            const bool enabled_now = SUCCEEDED(wallpaper->GetStatus(&state)) &&
                                     (state & DSS_ENABLED) != 0;
            if (!enabled_now) {
                set_status(68, TweakStatus::AlreadyConfigured);
            } else {
                _desktop_state.slideshow_touched = true;
                _desktop_state.slideshow_original = true;
                _desktop_state.slideshow_applied = false;
                if (!save_journal() || FAILED(wallpaper->Enable(FALSE))) {
                    _desktop_state.slideshow_touched = false;
                    set_status(68, TweakStatus::Failed);
                } else {
                    DESKTOP_SLIDESHOW_STATE verified = DSS_ENABLED;
                    const bool okay = SUCCEEDED(wallpaper->GetStatus(&verified)) &&
                                      (verified & DSS_ENABLED) == 0;
                    set_status(68, okay ? TweakStatus::Applied : TweakStatus::Failed);
                    if (okay) _applied.push_back("Desktop slideshow paused");
                }
            }
            wallpaper->Release();
        } else {
            set_status(68, TweakStatus::Unsupported);
        }
        if (initialized == S_OK || initialized == S_FALSE) CoUninitialize();
    }
}

bool Optimizer::restore_desktop_effects()
{
    if (_desktop_state.animations_touched)
    {
        ANIMATIONINFO current{};
        current.cbSize = sizeof(current);
        ANIMATIONINFO original{sizeof(ANIMATIONINFO),
                               _desktop_state.animations_original ? TRUE : FALSE};
        _desktop_state.animations_touched =
            !SystemParametersInfoA(SPI_GETANIMATION, sizeof(current), &current, 0) ||
            ((current.iMinAnimate != FALSE) == _desktop_state.animations_applied &&
             !SystemParametersInfoA(SPI_SETANIMATION, sizeof(original), &original,
                                    SPIF_SENDCHANGE));
    }
    if (_desktop_state.slideshow_touched)
    {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IDesktopWallpaper* wallpaper = nullptr;
        DESKTOP_SLIDESHOW_STATE state =
            static_cast<DESKTOP_SLIDESHOW_STATE>(DSS_DISABLED);
        if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr,
                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wallpaper))) && wallpaper)
        {
            _desktop_state.slideshow_touched =
                FAILED(wallpaper->GetStatus(&state)) ||
                (((state & DSS_ENABLED) != 0) == _desktop_state.slideshow_applied &&
                 FAILED(wallpaper->Enable(
                     _desktop_state.slideshow_original ? TRUE : FALSE)));
            wallpaper->Release();
        }
        if (initialized == S_OK || initialized == S_FALSE)
        {
            CoUninitialize();
        }
    }
    return !_desktop_state.animations_touched && !_desktop_state.slideshow_touched;
}

bool Optimizer::optimize(const std::string& game_path, bool launch_if_missing)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (shutting_down)
    {
        _last_error = "Nebula is closing";
        return false;
    }
    settle_deferred();
    if (_recovery_failed || (_saved_tweaks && _saved_tweaks->blocked()))
    {
        _last_error = _restoration_status;
        if (_last_error.empty() && _saved_tweaks)
        {
            _last_error = _saved_tweaks->error();
        }
        return false;
    }
    if (_is_optimized)
    {
        _last_error = "A session is already active";
        return false;
    }

    _applied.clear();
    _failed.clear();
    for (size_t index = 0; index < TWEAK_COUNT; ++index)
    {
        reset_status(index);
    }
    // These depend on a running game or on a moment before its launch.
    for (const auto* group : {&GAME_TWEAKS, &BACKGROUND_TWEAKS, &LAUNCH_TWEAKS})
    {
        for (size_t index : *group)
        {
            set_status(index, TweakStatus::Skipped);
        }
    }
    _last_error.clear();
    _restoration_status.clear();
    _restoration_succeeded = false;
    _baseline_game_path = game_path;
    save_power_plan(_saved_power_plan_guid, sizeof(_saved_power_plan_guid));
    if (!save_journal())
    {
        _last_error = "Could not create recovery log";
        return false;
    }
    if (!start_recovery_watchdog())
    {
        _last_error = "Could not start recovery watchdog";
        if (!has_unrestored_state())
        {
            NebulaStorage::remove(_journal_path);
        }
        return false;
    }
    _is_optimized = true;
    const auto abandon = [this](const std::string& reason)
    {
        restore();
        _last_error = reason;
        return false;
    };

    const bool game_running = is_game_running_now();
    const bool before_launch = !game_running &&
                               (game_path.empty() || launch_if_missing);
    if (!optimize_network(before_launch))
    {
        return abandon("Network recovery incomplete");
    }
    if (before_launch)
    {
        optimize_display_refresh();
    }
    if (any_enabled(POWER_TWEAKS))
    {
        if (begin_session_power_plan())
        {
            for (size_t index : POWER_TWEAKS)
            {
                apply_power_tweak(index);
            }
        }
        else if (_recovery_failed)
        {
            return abandon(_restoration_status);
        }
        else
        {
            for (size_t index : POWER_TWEAKS)
            {
                set_status(index, TweakStatus::Failed);
            }
            _failed.push_back("Temporary power plan unavailable");
        }
    }
    apply_sleep_request();
    for (size_t index : REGISTRY_TWEAKS)
    {
        apply_registry_tweak(index);
    }
    optimize_desktop_effects();
    apply_input_tweaks();
    request_timer_resolution();
    if (enabled(58))
    {
        pause_service("WSearch", 58);
    }
    if (enabled(59))
    {
        pause_service("BITS", 59);
        pause_service("DoSvc", 59);
    }
    if (enabled(67) && !game_path.empty() && !game_running)
    {
        pause_service("SysMain", 67);
    }

    if (!is_admin())
    {
        _failed.push_back("Administrator rights required for system tweaks");
    }
    if (shutting_down)
    {
        return abandon("Nebula is closing");
    }
    if (game_path.empty())
    {
        scan_background_processes();
    }
    else if (!launch_game(game_path, launch_if_missing))
    {
        return abandon(_last_error);
    }
    remember_session();
    return true;
}

void Optimizer::apply_sleep_request()
{
    if (!enabled(1))
    {
        return;
    }
    _power_request_active = SetThreadExecutionState(
        ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) != 0;
    record(_power_request_active, 1, "Sleep paused during session");
}

void Optimizer::apply_input_tweaks()
{
    if (enabled(40))
    {
        optimize_accessibility_hotkeys();
    }
    optimize_input_tuning();
    optimize_filterkeys_delay();
}

DWORD Optimizer::tweak_value(size_t index) const
{
    switch (index)
    {
    case 7: return _mmcss_reserve_percent;
    case 23: return _cpu_epp_percent;
    case 37: return _core_parking_percent;
    case 41: return _filter_repeat_ms;
    case 44: return _cpu_minimum_percent;
    default: return 0;
    }
}

void Optimizer::remember_session()
{
    for (size_t index = 0; index < TWEAK_COUNT; ++index)
    {
        _session_enabled[index] = enabled(index);
        _session_values[index] = tweak_value(index);
    }
}

bool Optimizer::refresh_session(const std::string& game_path)
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (shutting_down || recovery_blocked())
    {
        return false;
    }
    if (!_is_optimized)
    {
        return optimize(game_path, false);
    }
    std::array<bool, TWEAK_COUNT> changed{};
    for (size_t index = 0; index < TWEAK_COUNT; ++index)
    {
        changed[index] = _session_enabled[index] != enabled(index) ||
                         _session_values[index] != tweak_value(index);
    }
    const auto any_changed = [&changed](const std::vector<size_t>& group)
    {
        return std::any_of(group.begin(), group.end(),
            [&changed](size_t index)
            {
                return changed[index];
            });
    };
    const auto reset_group = [this](const std::vector<size_t>& group)
    {
        for (size_t index : group)
        {
            reset_status(index);
        }
    };
    bool okay = true;
    const auto undone = [this, &okay](size_t index, bool success)
    {
        if (!success)
        {
            _tweak_status[index] = TweakStatus::RestoreIncomplete;
            okay = false;
        }
        return success;
    };

    if (changed[1])
    {
        SetThreadExecutionState(ES_CONTINUOUS);
        _power_request_active = false;
        reset_status(1);
        apply_sleep_request();
    }
    for (size_t index : REGISTRY_TWEAKS)
    {
        if (changed[index])
        {
            reset_status(index);
            if (undone(index, restore_registry(index)))
            {
                apply_registry_tweak(index);
            }
        }
    }
    if (changed[12])
    {
        reset_status(12);
        if (undone(12, restore_registry(12)))
        {
            apply_gpu_preference();
        }
    }
    if (any_changed(POWER_TWEAKS))
    {
        okay = refresh_power(changed) && okay;
    }
    if (any_changed(INPUT_TWEAKS))
    {
        reset_group(INPUT_TWEAKS);
        const bool input = restore_input_tuning();
        if (restore_accessibility_hotkeys() && input)
        {
            apply_input_tweaks();
        }
        else
        {
            okay = false;
        }
    }
    if (any_changed(DESKTOP_TWEAKS))
    {
        reset_group(DESKTOP_TWEAKS);
        if (restore_desktop_effects())
        {
            optimize_desktop_effects();
        }
        else
        {
            okay = false;
        }
    }
    if (changed[57])
    {
        reset_status(57);
        release_timer_resolution();
        request_timer_resolution();
    }
    if (_game_process && any_changed(GAME_TWEAKS))
    {
        restore_processes(ProcessGroup::Game);
        reset_group(GAME_TWEAKS);
        tune_game_process(_game_pid);
    }
    if (any_changed(BACKGROUND_TWEAKS))
    {
        restore_processes(ProcessGroup::Background);
        reset_group(BACKGROUND_TWEAKS);
        scan_background_processes();
    }
    // Adapter, display and services are only changed around a launch. Turning
    // one off now is honoured when the session ends; turning it on, next time.
    for (size_t index : LAUNCH_TWEAKS)
    {
        if (!changed[index])
        {
            continue;
        }
        if (index == 45 && !enabled(45) && !undone(45, restore_dns()))
        {
            continue;
        }
        const bool still_applied = enabled(index) && launch_tweak_active(index);
        reset_status(index);
        set_status(index, still_applied ? TweakStatus::Applied :
                                          TweakStatus::Skipped);
    }
    remember_session();
    return save_journal() && okay;
}

bool Optimizer::refresh_power(const std::array<bool, TWEAK_COUNT>& changed)
{
    for (size_t index : POWER_TWEAKS)
    {
        if (changed[index])
        {
            reset_status(index);
        }
    }
    if (!any_enabled(POWER_TWEAKS))
    {
        const bool restored = restore_session_power_plan();
        if (restored)
        {
            _power_settings.clear();
        }
        return restored;
    }
    bool okay = true;
    bool ready = !_session_power_plan_guid.empty();
    if (!ready)
    {
        save_power_plan(_saved_power_plan_guid, sizeof(_saved_power_plan_guid));
        ready = begin_session_power_plan();
    }
    else if (changed[0])
    {
        set_status(0, TweakStatus::Applied);
    }
    for (size_t index : POWER_TWEAKS)
    {
        if (!changed[index])
        {
            continue;
        }
        if (!ready)
        {
            set_status(index, TweakStatus::Failed);
        }
        else if (restore_ac_power_settings(index))
        {
            apply_power_tweak(index);
        }
        else
        {
            _tweak_status[index] = TweakStatus::RestoreIncomplete;
            okay = false;
        }
    }
    return ready && okay;
}

bool Optimizer::launch_tweak_active(size_t index) const
{
    if (index == 28)
    {
        return !_display_state.device.empty();
    }
    if (index == 45)
    {
        return _dns_state.touched;
    }
    if (index == 58 || index == 59 || index == 67)
    {
        return std::any_of(_service_states.begin(), _service_states.end(),
            [index](const ServiceState& entry)
            {
                return entry.name == (index == 58 ? "WSearch" :
                                      index == 67 ? "SysMain" : "BITS") ||
                       (index == 59 && entry.name == "DoSvc");
            });
    }
    return std::any_of(_registry_state.begin(), _registry_state.end(),
        [index](const RegistryState& entry)
        {
            return entry.tweak == index;
        });
}

void Optimizer::restore()
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (!_is_optimized)
    {
        return;
    }
    if (_game_process)
    {
        CloseHandle(_game_process);
        _game_process = nullptr;
    }
    _game_pid = 0;
    _waiting_for_game = false;
    _target_game_path.clear();
    release_timer_resolution();
    if (_power_request_active)
    {
        SetThreadExecutionState(ES_CONTINUOUS);
        _power_request_active = false;
    }
    settle_journal(restore_session_state(), "Settings restored");
    _is_optimized = false;
}

// Puts back everything the journal knows about. A value changed since by the
// user or Windows counts as settled. Returns false only on a real failure.
bool Optimizer::restore_session_state()
{
    bool okay = restore_desktop_effects();
    okay = restore_input_tuning() && okay;
    okay = restore_accessibility_hotkeys() && okay;
    restore_processes(ProcessGroup::All);
    okay = restore_services() && okay;
    okay = restore_registry(TWEAK_COUNT) && okay;
    okay = restore_network() && okay;
    if (_session_power_plan_guid.empty())
    {
        okay = restore_ac_power_settings(TWEAK_COUNT) && okay;
    }
    else if (restore_session_power_plan())
    {
        _power_settings.clear(); // They only existed on the deleted copy.
    }
    else
    {
        okay = false;
    }
    return restore_display() && okay;
}

size_t Optimizer::unrestored_count() const
{
    return _registry_state.size() + _background_state.size() +
        _advanced_processes.size() + _power_settings.size() +
        _service_states.size() + (_display_state.device.empty() ? 0 : 1) +
        (_session_power_plan_guid.empty() ? 0 : 1) +
        (_dns_state.touched ? 1 : 0) + (_network_restart_needed ? 1 : 0) +
        (_accessibility_state.filter_touched ? 1 : 0) +
        (_accessibility_state.sticky_touched ? 1 : 0) +
        (_accessibility_state.toggle_touched ? 1 : 0) +
        (_input_tuning_state.filter_touched ? 1 : 0) +
        (_input_tuning_state.delay_touched ? 1 : 0) +
        (_input_tuning_state.speed_touched ? 1 : 0) +
        (_desktop_state.animations_touched ? 1 : 0) +
        (_desktop_state.slideshow_touched ? 1 : 0);
}

bool Optimizer::has_unrestored_state() const
{
    return unrestored_count() != 0;
}

// Deletes the journal when nothing is left, otherwise rewrites it with only the
// entries that still have to be undone.
void Optimizer::settle_journal(bool okay, const char* done)
{
    const bool complete = !has_unrestored_state();
    if (complete)
    {
        okay = NebulaStorage::remove(_journal_path);
        _baseline_game_path.clear();
    }
    else
    {
        save_journal();
    }
    _restoration_succeeded = okay;
    _recovery_failed = !okay;
    _restoration_status = !okay ? "Restore incomplete - recovery log kept" :
        _network_restart_needed ? "Settings restored - network card waits for game exit" :
        done;
}

// Finishes what had to wait for the end of the game. Returns true when there is
// no reason to try again soon.
bool Optimizer::settle_deferred()
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (_is_optimized || _recovery_failed || !has_unrestored_state())
    {
        return true;
    }
    if (!NebulaStorage::exists(_journal_path))
    {
        clear_session_state(); // Another Nebula finished the job.
        return true;
    }
    if (GameProcess::in_use(_baseline_game_path))
    {
        return false;
    }
    const size_t before = unrestored_count();
    restore_processes(ProcessGroup::All);
    const bool okay = restore_network();
    if (!okay || unrestored_count() != before)
    {
        settle_journal(okay, "Settings restored");
    }
    return true;
}

void Optimizer::clear_session_state()
{
    _registry_state.clear();
    _background_state.clear();
    _advanced_processes.clear();
    _power_settings.clear();
    _service_states.clear();
    _display_state = {};
    _accessibility_state = {};
    _input_tuning_state = {};
    _desktop_state = {};
    _dns_state = {};
    _network_restart_needed = false;
    _network_device_instance.clear();
    _session_power_plan_guid.clear();
    _baseline_game_path.clear();
}

void Optimizer::begin_shutdown()
{
    shutting_down = true;
}

bool Optimizer::is_optimized() const { return _is_optimized; }
bool Optimizer::has_game_process() const { return _game_process != nullptr; }
DWORD Optimizer::game_pid() const { return _game_pid; }
bool Optimizer::restoration_succeeded() const { return _restoration_succeeded; }
bool Optimizer::recovery_blocked() const
{
    return _recovery_failed || (_saved_tweaks && _saved_tweaks->blocked());
}
bool Optimizer::retry_recovery()
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    if (_is_optimized)
    {
        return false;
    }
    _recovery_failed = false;
    recover_journal();
    if (_saved_tweaks && !_saved_tweaks->recover())
    {
        _recovery_failed = true;
        _restoration_status = _saved_tweaks->error();
    }
    return !_recovery_failed;
}
bool Optimizer::is_game_active(const std::string& game_path)
{
    settle_deferred();
    return GameProcess::find(GameProcess::target_path(game_path)) != 0;
}

// Attached, or alive by path or by name when no path is configured.
bool Optimizer::is_game_running_now() const
{
    return _game_process ? WaitForSingleObject(_game_process, 0) == WAIT_TIMEOUT :
                           GameProcess::in_use(_baseline_game_path);
}

bool Optimizer::find_target_process()
{
    const DWORD pid = GameProcess::find(_target_game_path);
    HANDLE candidate = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION |
                                         SYNCHRONIZE, FALSE, pid) : nullptr;
    if (!candidate)
    {
        return false;
    }
    if (_game_process)
    {
        CloseHandle(_game_process);
    }
    _game_process = candidate;
    _game_pid = pid;
    _waiting_for_game = false;
    tune_game_process(pid);
    scan_background_processes();
    return true;
}

bool Optimizer::is_game_running()
{
    const std::lock_guard<std::recursive_mutex> lock(_state_mutex);
    const ULONGLONG now = GetTickCount64();
    if (_waiting_for_game)
    {
        if (find_target_process())
        {
            return true;
        }
        // A game update can take many minutes. Keep waiting while the launcher
        // is clearly moving data, but never longer than half an hour.
        if (now - _launch_sampled >= 10000)
        {
            const ULONGLONG bytes = epic_io_bytes();
            if (bytes > _launch_io_bytes + 5 * 1024 * 1024)
            {
                _launch_activity = now;
            }
            _launch_io_bytes = bytes;
            _launch_sampled = now;
        }
        return now - _launch_activity < 120000 && now - _launch_started < 1800000;
    }
    if (!_game_process || WaitForSingleObject(_game_process, 0) != WAIT_TIMEOUT)
    {
        return false;
    }
    // Never compete with the game: helpers that started later are handled when
    // the player is on another window.
    if (now - _last_helper_scan >= 300000)
    {
        DWORD foreground = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
        if (foreground != _game_pid)
        {
            scan_background_processes();
        }
    }
    return true;
}

bool Optimizer::is_waiting_for_game() const { return _waiting_for_game; }

std::string Optimizer::game_status() const
{
    if (_waiting_for_game)
        return "Waiting for Fortnite";
    if (_game_process)
        return "Game active (PID " + std::to_string(_game_pid) + ")";
    return "Windows only";
}

const std::vector<std::string>& Optimizer::applied_tweaks() const { return _applied; }
const std::vector<std::string>& Optimizer::failed_tweaks() const { return _failed; }
const std::string& Optimizer::last_error() const { return _last_error; }
const std::string& Optimizer::restoration_status() const { return _restoration_status; }
