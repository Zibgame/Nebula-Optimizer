#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

// Nebula must never read or write a pointer setting. This scans the sources.
int main(int argc, char** argv)
{
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates = {fs::current_path()};
    if (argc > 1)
    {
        candidates.insert(candidates.begin(), argv[1]);
    }
    for (const char* name : {"NEBULA_ROOT", "OLDPWD"})
    {
        if (const char* value = std::getenv(name))
        {
            candidates.push_back(value);
        }
    }
    fs::path root;
    for (const fs::path& candidate : candidates)
    {
        std::error_code ignored;
        if (root.empty() && fs::exists(candidate / "src/optimizer/optimizer.cpp", ignored))
        {
            root = candidate;
        }
    }
    if (root.empty())
    {
        std::cerr << "Run from the repository root or pass its path\n";
        return 2;
    }

    const std::vector<std::string> forbidden = {
        "SPI_SETMOUSE", "SPI_GETMOUSE", "Control Panel\\\\Mouse",
        "Control Panel\\Mouse", "MouseSensitivity", "MouseThreshold",
        "SmoothMouse", "SwapMouseButton", "SetDoubleClickTime"
    };
    size_t files = 0;
    bool okay = true;
    for (const char* folder : {"src", "includes"})
    {
        for (const auto& entry : fs::recursive_directory_iterator(root / folder))
        {
            const std::string extension = entry.path().extension().string();
            if (extension != ".cpp" && extension != ".hpp" && extension != ".h")
            {
                continue;
            }
            std::ifstream file(entry.path(), std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
            ++files;
            for (const std::string& token : forbidden)
            {
                if (text.find(token) != std::string::npos)
                {
                    std::cerr << entry.path().string() << " uses " << token << "\n";
                    okay = false;
                }
            }
        }
    }
    return okay && files > 10 ? 0 : 1;
}
