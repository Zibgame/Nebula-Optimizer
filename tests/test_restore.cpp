#include "optimizer.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <windows.h>

// Works only on a throwaway HKCU key, a temporary LOCALAPPDATA and a child
// process started here. optimize() is never called.
struct OptimizerTestAccess
{
    static void begin(Optimizer& optimizer)
    {
        optimizer._is_optimized = true;
    }
    static bool set(Optimizer& optimizer, const char* path, const char* name,
                    DWORD value)
    {
        return optimizer.set_dword(HKEY_CURRENT_USER, path, name, value, 2, "test");
    }
    static size_t pending(const Optimizer& optimizer)
    {
        return optimizer.unrestored_count();
    }
    static void tune(Optimizer& optimizer, DWORD pid)
    {
        optimizer.tune_game_process(pid);
    }
};

namespace
{
constexpr const char* KEY = "Software\\NebulaOptimizerRestoreTest";
int failures = 0;

void check(bool passed, const char* what)
{
    if (!passed)
    {
        std::cerr << "FAILED: " << what << "\n";
        ++failures;
    }
}

void write_value(const char* name, DWORD value)
{
    RegSetKeyValueA(HKEY_CURRENT_USER, KEY, name, REG_DWORD, &value, sizeof(value));
}

bool holds(const char* name, DWORD expected)
{
    DWORD value = 0;
    DWORD size = sizeof(value);
    return RegGetValueA(HKEY_CURRENT_USER, KEY, name, RRF_RT_REG_DWORD, nullptr,
                        &value, &size) == ERROR_SUCCESS && value == expected;
}

bool missing(const char* name)
{
    return RegGetValueA(HKEY_CURRENT_USER, KEY, name, RRF_RT_ANY, nullptr, nullptr,
                        nullptr) == ERROR_FILE_NOT_FOUND;
}

void session_restore(const std::string& journal)
{
    write_value("Changed", 1);
    write_value("Already", 0);
    write_value("External", 1);
    Optimizer optimizer;
    OptimizerTestAccess::begin(optimizer);
    check(OptimizerTestAccess::set(optimizer, KEY, "Changed", 0) &&
          OptimizerTestAccess::set(optimizer, KEY, "Already", 0) &&
          OptimizerTestAccess::set(optimizer, KEY, "External", 0) &&
          OptimizerTestAccess::set(optimizer, KEY, "Missing", 0),
          "values applied");
    check(OptimizerTestAccess::pending(optimizer) == 3,
          "already optimised value is not journaled");
    write_value("External", 7);
    optimizer.restore();
    check(holds("Changed", 1), "changed value restored");
    check(holds("Already", 0), "already optimised value survives");
    check(holds("External", 7), "external change wins");
    check(missing("Missing"), "missing value restored as missing");
    check(optimizer.restoration_succeeded() && !optimizer.recovery_blocked(),
          "external change does not block");
    check(!NebulaStorage::exists(journal), "journal removed");
}

void crash_recovery(const std::string& journal)
{
    // Leave a session behind, then damage the main journal like a power cut.
    write_value("Crash", 1);
    {
        Optimizer crashed;
        OptimizerTestAccess::set(crashed, KEY, "Crash", 0);
        OptimizerTestAccess::set(crashed, KEY, "Later", 5);
    }
    check(holds("Crash", 0) && NebulaStorage::exists(journal), "session left behind");
    {
        std::ofstream file(journal, std::ios::binary | std::ios::trunc);
        file << "{\"registry\":[";
    }
    {
        // A damaged Saved file must not prevent the session recovery either.
        std::ofstream file(std::filesystem::path(journal).parent_path() / "saved.json");
        file << "{broken";
    }
    {
        Optimizer recovered;
        check(holds("Crash", 1), "journal backup used");
        check(recovered.recovery_blocked(), "damaged Saved file still reported");
    }
    check(!NebulaStorage::exists(journal), "recovered journal removed");
    std::filesystem::remove(std::filesystem::path(journal).parent_path() / "saved.json");
}

void game_process()
{
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    char command[] = "ping.exe -n 60 127.0.0.1";
    if (!CreateProcessA(nullptr, command, nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | NORMAL_PRIORITY_CLASS, nullptr, nullptr,
                        &startup, &child))
    {
        check(false, "child started");
        return;
    }
    Optimizer optimizer;
    OptimizerTestAccess::begin(optimizer);
    OptimizerTestAccess::tune(optimizer, child.dwProcessId);
    check(GetPriorityClass(child.hProcess) == ABOVE_NORMAL_PRIORITY_CLASS,
          "game priority raised");
    const size_t pending = OptimizerTestAccess::pending(optimizer);
    OptimizerTestAccess::tune(optimizer, child.dwProcessId);
    check(OptimizerTestAccess::pending(optimizer) == pending,
          "second pass changes nothing");
    optimizer.restore();
    check(GetPriorityClass(child.hProcess) == NORMAL_PRIORITY_CLASS,
          "game priority restored");
    TerminateProcess(child.hProcess, 0);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
}

void helpers()
{
    check(merge_directx_token("", "GpuPreference", "2") == "GpuPreference=2;",
          "token added");
    check(merge_directx_token("SwapEffectUpgradeEnable=1;GpuPreference=1;",
                              "GpuPreference", "2") ==
          "SwapEffectUpgradeEnable=1;GpuPreference=2;", "other token kept");
    check(merge_directx_token("GpuPreference=2;AutoHDREnable=0", "GpuPreference",
                              "2") == "GpuPreference=2;AutoHDREnable=0",
          "matching string untouched");
    check(NetworkDriver::name_matches(L"1. Lowest", L"lowest") &&
          NetworkDriver::name_matches(L"D\u00c9SACTIV\u00c9", L"d\u00e9sactiv\u00e9") &&
          !NetworkDriver::name_matches(L"D\u00e9sactiv\u00e9", L"activ\u00e9") &&
          !NetworkDriver::name_matches(L"2. Medium-low", L"low"), "driver names");
    const std::string accent = "C:\\Jeux\\\xe9t\xe9";
    check(NebulaStorage::from_utf8(NebulaStorage::to_utf8(accent)) == accent,
          "accented path survives JSON");
}
}

int main()
{
    char temporary[MAX_PATH]{};
    char unique[MAX_PATH]{};
    if (!GetTempPathA(sizeof(temporary), temporary) ||
        !GetTempFileNameA(temporary, "neb", 0, unique))
    {
        return 1;
    }
    DeleteFileA(unique);
    if (!CreateDirectoryA(unique, nullptr) ||
        !SetEnvironmentVariableA("LOCALAPPDATA", unique))
    {
        return 2;
    }
    const std::string journal = std::string(unique) +
        "\\NebulaOptimizer\\session-journal.json";
    session_restore(journal);
    crash_recovery(journal);
    game_process();
    helpers();
    Optimizer::begin_shutdown();
    Optimizer closing;
    check(!closing.optimize("", false) && !closing.is_optimized(),
          "no session after shutdown");
    RegDeleteTreeA(HKEY_CURRENT_USER, KEY);
    std::filesystem::remove_all(std::filesystem::path(unique));
    return failures ? 3 : 0;
}
