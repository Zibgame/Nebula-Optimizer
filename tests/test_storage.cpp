#include "saved_tweaks.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <windows.h>

int main()
{
    char folder[MAX_PATH]{};
    char path[MAX_PATH]{};
    if (!GetTempPathA(sizeof(folder), folder) ||
        !GetTempFileNameA(folder, "neb", 0, path))
    {
        return 2;
    }
    // Another program holds the file without sharing it, like an antivirus scan.
    HANDLE held = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::thread release([held]
    {
        Sleep(200);
        CloseHandle(held);
    });
    bool okay = held != INVALID_HANDLE_VALUE &&
                NebulaStorage::write_durable(path, "content", false);
    release.join();
    {
        std::ifstream file(path);
        const std::string text((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
        okay = text == "content" && okay;
    }
    // A real failure is still reported.
    okay = !NebulaStorage::write_durable("Z:\\missing\\nebula\\file.json", "x", false) &&
           okay;
    DeleteFileA(path);
    if (!okay)
    {
        std::cerr << "Storage test failed\n";
    }
    return okay ? 0 : 1;
}
