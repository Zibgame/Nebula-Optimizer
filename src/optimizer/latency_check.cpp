#include <winsock2.h>
#include "latency_check.hpp"

#include <windows.h>
#include <iphlpapi.h>
#include <powrprof.h>
#include <tlhelp32.h>
#include <iterator>
#include <utility>

namespace
{
using LatencyCheck::Item;
using LatencyCheck::Verdict;

constexpr GUID USB_GROUP = {0x2a737441, 0x1930, 0x4402,
                            {0x8d, 0x77, 0xb2, 0xbe, 0xbb, 0xa3, 0x08, 0xa3}};
constexpr GUID USB_SUSPEND = {0x48e6b7a6, 0x50f5, 0x4782,
                              {0xa5, 0xd4, 0x53, 0xbb, 0x8f, 0x07, 0xe2, 0x26}};

void add(std::vector<Item>& items, std::string label, std::string value,
         Verdict verdict, std::string advice)
{
    Item item;
    item.label = std::move(label);
    item.value = std::move(value);
    item.verdict = verdict;
    item.advice = std::move(advice);
    items.push_back(std::move(item));
}

bool read_dword(HKEY root, const char* path, const char* name, DWORD& value)
{
    DWORD size = sizeof(value);
    return RegGetValueA(root, path, name, RRF_RT_REG_DWORD, nullptr,
                        &value, &size) == ERROR_SUCCESS;
}

void check_displays(std::vector<Item>& items)
{
    unsigned number = 0;
    for (DWORD index = 0;; ++index)
    {
        DISPLAY_DEVICEA device{};
        device.cb = sizeof(device);
        if (!EnumDisplayDevicesA(nullptr, index, &device, 0))
        {
            break;
        }
        DEVMODEA current{};
        current.dmSize = sizeof(current);
        if (!(device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) ||
            !EnumDisplaySettingsA(device.DeviceName, ENUM_CURRENT_SETTINGS, &current))
        {
            continue;
        }
        DWORD best = current.dmDisplayFrequency;
        for (DWORD mode = 0;; ++mode)
        {
            DEVMODEA candidate{};
            candidate.dmSize = sizeof(candidate);
            if (!EnumDisplaySettingsA(device.DeviceName, mode, &candidate))
            {
                break;
            }
            if (candidate.dmPelsWidth == current.dmPelsWidth &&
                candidate.dmPelsHeight == current.dmPelsHeight &&
                candidate.dmDisplayFrequency > best)
            {
                best = candidate.dmDisplayFrequency;
            }
        }
        const bool primary = (device.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0;
        // Windows rounds 59.94 or 74.97 Hz differently depending on the mode.
        const bool highest = current.dmDisplayFrequency + 1 >= best;
        ++number;
        add(items, "Écran " + std::to_string(number) + (primary ? " (principal)" : ""),
            std::to_string(current.dmDisplayFrequency) + " Hz sur " +
                std::to_string(best) + " Hz",
            highest ? Verdict::Good : Verdict::Improve,
            highest ? "Fréquence maximale à cette résolution."
                    : "Choisissez la fréquence la plus haute dans Affichage avancé.");
    }
}

void check_input(std::vector<Item>& items)
{
    FILTERKEYS filter{};
    filter.cbSize = sizeof(filter);
    if (SystemParametersInfoW(SPI_GETFILTERKEYS, sizeof(filter), &filter, 0))
    {
        const bool active = (filter.dwFlags & FKF_FILTERKEYSON) != 0;
        add(items, "Touches filtres", active ? "Actives" : "Coupées",
            active ? Verdict::Improve : Verdict::Good,
            active ? "Elles peuvent retarder la prise en compte des touches."
                   : "Aucun délai ajouté aux touches.");
    }
    GUID* scheme = nullptr;
    if (PowerGetActiveScheme(nullptr, &scheme) == ERROR_SUCCESS && scheme)
    {
        DWORD suspend = 0;
        if (PowerReadACValueIndex(nullptr, scheme, &USB_GROUP, &USB_SUSPEND,
                                  &suspend) == ERROR_SUCCESS)
        {
            add(items, "Veille des ports USB", suspend ? "Autorisée" : "Coupée",
                suspend ? Verdict::Manual : Verdict::Good,
                suspend ? "Utile à couper seulement si un périphérique met du temps à se réveiller."
                        : "Les ports USB restent actifs.");
        }
        DWORD length = 0;
        PowerReadFriendlyName(nullptr, scheme, nullptr, nullptr, nullptr, &length);
        std::vector<UCHAR> buffer(length + sizeof(wchar_t), 0);
        if (length && PowerReadFriendlyName(nullptr, scheme, nullptr, nullptr,
                                            buffer.data(), &length) == ERROR_SUCCESS)
        {
            char name[256]{};
            WideCharToMultiByte(CP_UTF8, 0,
                reinterpret_cast<const wchar_t*>(buffer.data()), -1,
                name, sizeof(name) - 1, nullptr, nullptr);
            add(items, "Mode d'alimentation", name, Verdict::Good,
                "Nebula utilise une copie temporaire et rend l'original à l'arrêt.");
        }
        LocalFree(scheme);
    }
    add(items, "Fréquence de la souris", "À mesurer", Verdict::Manual,
        "Lancez Test souris. 1000 Hz ou plus est conseillé.");
}

void check_windows(std::vector<Item>& items)
{
    DWORD value = 1;
    read_dword(HKEY_CURRENT_USER, "Software\\Microsoft\\GameBar",
               "AutoGameModeEnabled", value);
    add(items, "Mode Jeu", value ? "Actif" : "Coupé",
        value ? Verdict::Good : Verdict::Improve,
        value ? "Windows donne la priorité au jeu."
              : "Activez le réglage Mode Jeu dans Nebula.");

    value = 0;
    read_dword(HKEY_CURRENT_USER,
               "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\GameDVR",
               "HistoricalCaptureEnabled", value);
    add(items, "Enregistrement en fond", value ? "Actif" : "Coupé",
        value ? Verdict::Improve : Verdict::Good,
        value ? "Windows enregistre le jeu en continu."
              : "Windows n'enregistre pas le jeu en continu.");

    value = 0;
    if (read_dword(HKEY_LOCAL_MACHINE,
                   "SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers",
                   "HwSchMode", value))
    {
        add(items, "Planification GPU", value == 2 ? "Matérielle" : "Classique",
            Verdict::Manual,
            "Aucun gain de latence prouvé dans un sens ou dans l'autre.");
    }
}

void check_network(std::vector<Item>& items)
{
    DWORD index = 0;
    // 1.1.1.1 in network byte order. This only reads the routing table.
    if (GetBestInterface(0x01010101, &index) != NO_ERROR)
    {
        add(items, "Réseau", "Hors ligne", Verdict::Improve,
            "Aucune connexion active trouvée.");
        return;
    }
    MIB_IFROW row{};
    row.dwIndex = index;
    if (GetIfEntry(&row) != NO_ERROR)
    {
        return;
    }
    const bool wireless = row.dwType == IF_TYPE_IEEE80211;
    const bool wired = row.dwType == IF_TYPE_ETHERNET_CSMACD;
    add(items, "Réseau", std::string(wireless ? "Wi-Fi" : wired ? "Câble" : "Autre") +
            ", " + std::to_string(row.dwSpeed / 1000000) + " Mbit/s",
        wireless ? Verdict::Improve : wired ? Verdict::Good : Verdict::Manual,
        wireless ? "Un câble réseau donne un ping plus régulier."
                 : wired ? "Le câble est le meilleur choix pour un ping régulier."
                         : "Un VPN peut ajouter du ping.");
}

void check_programs(std::vector<Item>& items)
{
    const std::pair<const wchar_t*, const char*> known[] = {
        {L"obs64.exe", "OBS"}, {L"RTSS.exe", "RivaTuner"},
        {L"Overwolf.exe", "Overwolf"}, {L"Medal.exe", "Medal"},
        {L"wallpaper64.exe", "Wallpaper Engine"}, {L"wallpaper32.exe", "Wallpaper Engine"}
    };
    std::string found;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more;
         more = Process32NextW(snapshot, &entry))
    {
        for (const auto& program : known)
        {
            if (_wcsicmp(entry.szExeFile, program.first) == 0 &&
                found.find(program.second) == std::string::npos)
            {
                found += (found.empty() ? "" : ", ") + std::string(program.second);
            }
        }
    }
    CloseHandle(snapshot);
    add(items, "Capture et superpositions", found.empty() ? "Rien trouvé" : found,
        found.empty() ? Verdict::Good : Verdict::Improve,
        found.empty() ? "Aucun des programmes connus n'est ouvert."
                      : "Fermez ce dont vous n'avez pas besoin avant une partie.");
}

void add_game_advice(std::vector<Item>& items)
{
    add(items, "Fortnite : Reflex", "À vérifier en jeu", Verdict::Manual,
        "Mettez NVIDIA Reflex sur Activé + Boost. C'est le réglage le plus utile.");
    add(items, "Fortnite : affichage", "À vérifier en jeu", Verdict::Manual,
        "Plein écran, V-Sync coupée, mode de rendu Performances.");
}
}

std::vector<Item> LatencyCheck::run()
{
    std::vector<Item> items;
    check_displays(items);
    check_input(items);
    check_windows(items);
    check_network(items);
    check_programs(items);
    add_game_advice(items);
    return items;
}
