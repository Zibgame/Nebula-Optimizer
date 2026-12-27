#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "json.hpp"
#include "tweak_catalog.hpp"

// Helpers shared by the session engine and the Saved settings.
namespace NebulaStorage
{
    // Writes a temporary file, flushes it to the disk, then swaps it in. With
    // keep_backup the previous version stays available as "<path>.bak".
    bool write_durable(const std::string& path, const std::string& text,
                       bool keep_backup);
    // Reads path, or path.bak when the main file is missing or unreadable.
    bool load_with_backup(const std::string& path, nlohmann::json& data);
    bool exists(const std::string& path);
    bool remove(const std::string& path);
    // JSON is UTF-8, the ANSI Windows API is not (accents in a game path).
    std::string to_utf8(const std::string& ansi);
    std::string from_utf8(const std::string& utf8);
}

namespace GameProcess
{
    std::string target_path(const std::string& configured_path);
    unsigned long find(const std::string& exact_path);
    // True while the configured game, or Fortnite by name, is still alive.
    bool in_use(const std::string& configured_path);
}

namespace NetworkDriver
{
    struct Choice
    {
        const char* keyword;
        // Value of a standardized NDIS keyword; null when only names are known.
        const char* number;
        std::vector<std::wstring> names;
    };
    struct Setting
    {
        std::string keyword;
        unsigned long type = 0;
        std::string value;
    };

    std::vector<Choice> choices(size_t tweak);
    // Every matching keyword for the tweaks that need several of them.
    std::vector<Setting> resolve(const std::string& registry_path, size_t tweak);
    bool name_matches(const std::wstring& display, const std::wstring& wanted);
    bool present(const std::string& instance);
    bool restart(const std::string& instance);
}

// Replaces one "Token=Value;" of a DirectX preference string and keeps the
// others. An already matching string is returned unchanged.
std::string merge_directx_token(const std::string& current,
                                const std::string& token,
                                const std::string& value);

// Durable settings are deliberately separate from the session recovery journal.
// A saved setting is never silently re-applied after an external change.
class SavedTweaks {
public:
    struct Info {
        bool eligible = false;
        bool saved = false;
        bool base = false;
        bool unknown = true;
        bool drift = false;
    };

    explicit SavedTweaks(const std::string& directory);
    bool recover();
    bool scan(const std::string& game_path);
    bool has_baseline() const;
    bool has_baseline_for(const std::string& game_path) const;
    void set_filter_repeat_ms(std::uint32_t value) { _filter_repeat_ms = value; }
    void set_tunable_values(std::uint32_t mmcss, std::uint32_t epp,
                            std::uint32_t parking, std::uint32_t minimum) {
        _mmcss_reserve = mmcss; _cpu_epp = epp;
        _core_parking = parking; _cpu_minimum = minimum;
    }
    bool apply(size_t index, const std::string& game_path,
               bool confirmed, bool (*confirm_display)() = nullptr);
    bool remove(size_t index);
    // Writes the value recorded before Save, unless Windows no longer holds
    // the value Nebula saved.
    bool remove_and_restore(size_t index);
    bool reapply(size_t index, const std::string& game_path,
                 bool confirmed, bool (*confirm_display)() = nullptr);
    Info info(size_t index) const;
    bool blocked() const { return _blocked; }
    const std::string& error() const { return _error; }

private:
    using json = nlohmann::json;
    bool load();
    bool write(const std::string& path, const json& data,
               bool keep_backup = false) const;
    bool targets(size_t index, const std::string& game_path, json& out) const;
    bool read_target(const json& target, json& value) const;
    bool write_target(const json& target, const json& value,
                      bool (*confirm_display)()) const;
    bool perform(size_t index, const std::string& game_path, bool confirmed,
                 bool (*confirm_display)());
    bool rollback(const json& operation);
    bool commit(size_t index, const json& entries, const json& saved_entries,
                const std::string& game_path, bool (*confirm_display)());
    bool import_base_settings(const std::array<json, TWEAK_COUNT>& targets,
                              const std::array<json, TWEAK_COUNT>& values,
                              const std::array<bool, TWEAK_COUNT>& known);
    void refresh_saved(const std::string& game_path);

    std::string _scan_path, _saved_path, _dismissed_path, _operation_path;
    json _scan = json::object();
    json _saved = json::object();
    json _dismissed = json::object();
    std::array<Info, TWEAK_COUNT> _info{};
    bool _blocked = false;
    std::string _error;
    std::uint32_t _filter_repeat_ms = 10;
    std::uint32_t _mmcss_reserve = 10;
    std::uint32_t _cpu_epp = 0;
    std::uint32_t _core_parking = 100;
    std::uint32_t _cpu_minimum = 100;
};
