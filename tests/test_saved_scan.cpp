#include "saved_tweaks.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <windows.h>

int main()
{
    char temporary[MAX_PATH]{};
    char unique[MAX_PATH]{};
    if (!GetTempPathA(sizeof(temporary), temporary) ||
        !GetTempFileNameA(temporary, "neb", 0, unique)) return 1;
    DeleteFileA(unique);
    if (!CreateDirectoryA(unique, nullptr)) return 2;
    bool okay = true;
    {
        SavedTweaks saved(unique);
        okay = saved.recover() && !saved.has_baseline() &&
               saved.scan("") && saved.has_baseline() && okay;
        okay = !saved.has_baseline_for("C:\\Games\\Fortnite.exe") && okay;
        okay = !saved.info(1).eligible && saved.info(2).eligible &&
               saved.info(12).unknown && saved.info(40).eligible &&
               saved.info(41).eligible && saved.info(44).eligible &&
               saved.info(45).eligible && okay;
        nlohmann::json first;
        { std::ifstream file(std::string(unique)+"\\baseline.json"); file >> first; }
        okay = first.at("gpu_preference").at("first").is_null() && okay;
        okay = first.at("game_dvr").contains("baseline") &&
               first.at("game_dvr").contains("baseline_targets") && okay;
        okay = saved.scan("") && okay;
        nlohmann::json second;
        { std::ifstream file(std::string(unique)+"\\baseline.json"); file >> second; }
        okay = first.at("game_dvr").at("first") ==
               second.at("game_dvr").at("first") && okay;
        size_t candidate=60;
        for (size_t i=0;i<60;++i) {
            const auto item=saved.info(i);
            if (item.saved) okay=item.base && item.eligible && okay;
            if (candidate==60 && item.saved && i!=40) candidate=i;
        }
        if (candidate<60) {
            okay=saved.remove(candidate) && !saved.info(candidate).saved && okay;
            okay=saved.scan("") && !saved.info(candidate).saved && okay;
            SavedTweaks reopened(unique);
            okay=reopened.recover() && reopened.scan("") &&
                 !reopened.info(candidate).saved && okay;
        }
    }
    const std::string key_path="Software\\NebulaOptimizerSavedTest";
    const auto write_value=[&](DWORD value)
    {
        RegSetKeyValueA(HKEY_CURRENT_USER,key_path.c_str(),"Value",REG_DWORD,
                        &value,sizeof(value));
    };
    const auto read_value=[&]()
    {
        DWORD value=0xffffffff,size=sizeof(value);
        RegGetValueA(HKEY_CURRENT_USER,key_path.c_str(),"Value",RRF_RT_REG_DWORD,
                     nullptr,&value,&size);
        return value;
    };
    const auto bytes=[](DWORD value)
    {
        const auto* first=reinterpret_cast<const unsigned char*>(&value);
        return std::vector<unsigned char>(first,first+sizeof(value));
    };
    // Unsave restores the first recorded value, only over Nebula's own value.
    const auto scenario=[&](const char* name,DWORD current,DWORD expected,bool reapply)
    {
        const std::string directory=std::string(unique)+"\\"+name;
        std::filesystem::create_directories(directory);
        const nlohmann::json item={{"kind","registry"},{"root","HKCU"},
            {"path",key_path},{"name","Value"},
            {"before",{{"exists",true},{"type",REG_DWORD},{"data",bytes(11)}}},
            {"desired",{{"exists",true},{"type",REG_DWORD},{"data",bytes(22)}}}};
        {
            std::ofstream out(directory+"\\saved.json");
            out << nlohmann::json{{"game_dvr",{{"targets",nlohmann::json::array({item})}}}}.dump();
        }
        {
            // A damaged scan is only informative and must not block anything.
            std::ofstream out(directory+"\\baseline.json");
            out << "{broken";
        }
        write_value(current);
        SavedTweaks saved(directory);
        bool passed=saved.recover() && !saved.blocked();
        if (reapply)
        {
            passed=saved.reapply(2,"",true) && read_value()==22 && passed;
        }
        passed=saved.remove_and_restore(2) && passed;
        return passed && read_value()==expected && !saved.info(2).saved;
    };
    okay=scenario("own",22,11,false) && okay;
    okay=scenario("external",33,33,false) && okay;
    okay=scenario("drift",33,11,true) && okay;
    RegDeleteTreeA(HKEY_CURRENT_USER,key_path.c_str());
    std::filesystem::remove_all(std::filesystem::path(unique));
    if (!okay) std::cerr << "Saved scan test failed\n";
    return okay ? 0 : 3;
}
