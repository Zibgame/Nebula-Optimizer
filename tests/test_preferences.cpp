#include "optimizer.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <windows.h>

int main()
{
    char temporary[MAX_PATH]{};
    char unique[MAX_PATH]{};
    if (!GetTempPathA(sizeof(temporary), temporary) ||
        !GetTempFileNameA(temporary, "neb", 0, unique))
        return 1;
    DeleteFileA(unique);
    if (!CreateDirectoryA(unique, nullptr) ||
        !SetEnvironmentVariableA("LOCALAPPDATA", unique))
        return 2;

    bool okay = true;
    {
        Optimizer optimizer;
        const auto settings = optimizer.tweak_settings();
        okay = settings.size() == 78 && settings.front().enabled &&
               !settings[15].enabled && settings[23].enabled &&
               !settings[24].enabled && settings[36].enabled &&
               !settings[37].enabled && settings[38].enabled &&
               !settings[39].enabled && !settings[40].enabled &&
               !settings[41].enabled && !settings[42].enabled &&
               !settings[43].enabled && !settings[44].enabled &&
               !settings[45].enabled && settings[46].enabled &&
               !settings[47].enabled && !settings[48].enabled &&
               !settings[49].enabled && !settings[50].enabled &&
               settings[51].enabled && settings[52].enabled &&
               settings[53].enabled && !settings[54].enabled &&
               !settings[55].enabled && settings[56].enabled &&
               settings[57].enabled && !settings[58].enabled &&
               !settings[59].enabled && !settings[75].enabled &&
               !settings[76].enabled && settings[77].enabled &&
               settings[36].category == "Memory";
        okay = optimizer.toggle_tweak(0) && okay;
        okay = optimizer.toggle_tweak(36) && okay;
        okay = !optimizer.adjust_tweak_value(0, 1) && okay;
        okay = optimizer.enable_all_tweaks() && okay;
        const auto aggressive = optimizer.tweak_settings();
        okay = aggressive[41].value == "10 ms" &&
               aggressive[23].value == "0%" &&
               aggressive[37].value == "100%" &&
               aggressive[44].value == "100%" && okay;
        okay = optimizer.adjust_tweak_value(41, 1) && okay;
        okay = optimizer.adjust_tweak_value(44, -1) && okay;
    }
    {
        Optimizer optimizer;
        const auto settings = optimizer.tweak_settings();
        bool safe_enabled = true;
        for (size_t index = 0; index < settings.size(); ++index) {
            if (TWEAK_CATALOG[index].apply_all &&
                TWEAK_CATALOG[index].evidence != EvidenceTier::Diagnostic)
                safe_enabled = safe_enabled && settings[index].enabled;
        }
        okay = safe_enabled && settings[57].enabled &&
               settings[60].enabled && settings[74].enabled &&
               settings[41].value == "15 ms" &&
               settings[44].value == "95%" && okay;
    }
    // Upgrading from version 5 turns DNS off once; a later choice is kept.
    const std::string preferences = std::string(unique) + "\\NebulaOptimizer\\tweaks.json";
    {
        std::ofstream file(preferences);
        file << "{\"_catalog_version\":5,\"fastest_dns\":true,\"game_dvr\":false}";
    }
    {
        Optimizer optimizer;
        const auto settings = optimizer.tweak_settings();
        okay = !settings[45].enabled && !settings[2].enabled && okay;
        okay = optimizer.toggle_tweak(45) && okay;
    }
    {
        Optimizer optimizer;
        okay = optimizer.tweak_settings()[45].enabled && okay;
    }
    std::filesystem::remove_all(std::filesystem::path(unique));
    if (!okay)
        std::cerr << "Preference test failed\n";
    return okay ? 0 : 3;
}
