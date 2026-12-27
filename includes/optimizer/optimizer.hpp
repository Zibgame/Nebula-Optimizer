#pragma once

#include <string>
#include <array>
#include <vector>
#include <mutex>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <windows.h>
#include "saved_tweaks.hpp"
#include "tweak_catalog.hpp"

class Optimizer {
public:
    enum class TweakStatus {
        Off, On, Applied, Configured, RestartRequired, Skipped, AlreadyConfigured,
        Unsupported, AccessDenied, Failed, RestoreIncomplete
    };
    struct TweakSetting {
        std::string label;
        std::string category;
        bool enabled;
        TweakStatus status;
        SavedTweaks::Info durable;
        std::string value;
        bool adjustable = false;
        bool needs_validation = false;
    };
    Optimizer();
    ~Optimizer();

    // An empty path applies system/session optimizations without launching a game.
    bool optimize(const std::string& game_path, bool launch_if_missing = true);
    void restore();
    // Applies or undoes only the tweaks that changed since the session started.
    // Never touches the network adapter, services, display or the game process
    // launch: those changes wait for the next session.
    bool refresh_session(const std::string& game_path);
    bool is_game_active(const std::string& game_path);
    // Call before leaving: no session can start afterwards.
    static void begin_shutdown();
    // Finishes a restore that waits for the end of the game (network card,
    // protected processes). Returns false while it is worth trying again.
    bool settle_deferred();
    bool restoration_succeeded() const;
    bool recovery_blocked() const;
    bool retry_recovery();

    bool is_optimized() const;
    bool has_game_process() const;
    DWORD game_pid() const;
    bool is_game_running();
    bool is_waiting_for_game() const;
    std::string game_status() const;
    const std::vector<std::string>& applied_tweaks() const;
    const std::vector<std::string>& failed_tweaks() const;
    const std::string& last_error() const;
    const std::string& restoration_status() const;
    std::vector<TweakSetting> tweak_settings() const;
    bool toggle_tweak(size_t index);
    bool enable_all_tweaks();
    bool adjust_tweak_value(size_t index, int direction);
    bool record_local_validation(bool passed);
    bool scan_saved(const std::string& game_path);
    bool has_baseline_scan(const std::string& game_path = {}) const;
    bool save_tweak(size_t index, const std::string& game_path,
                    bool confirmed, bool (*confirm_display)() = nullptr);
    bool unsave_tweak(size_t index);
    // Also puts back the value from before Save, unless it changed since.
    bool unsave_and_restore(size_t index);
    bool reapply_saved_tweak(size_t index, const std::string& game_path,
                             bool confirmed, bool (*confirm_display)() = nullptr);
    const std::string& saved_error() const;

private:
    friend struct OptimizerTestAccess;
    struct ActiveAdapter;
    enum class ProcessGroup
    {
        All,
        Game,
        Background
    };

    struct RegistryState {
        HKEY root;
        std::string path;
        std::string name;
        DWORD type;
        std::vector<unsigned char> data;
        bool existed;
        DWORD applied_type;
        std::vector<unsigned char> applied_data;
        bool compare_and_swap;
        size_t tweak;
    };

    struct BackgroundState {
        DWORD pid;
        ULONGLONG created_at;
        DWORD priority_class;
        PROCESS_POWER_THROTTLING_STATE throttling;
        bool throttling_known;
        DWORD memory_priority;
        bool memory_known;
        bool priority_boost_disabled;
        bool boost_known;
        bool priority_touched;
        bool throttling_touched;
        bool memory_touched;
        bool boost_touched;
        DWORD applied_priority_class;
        DWORD applied_throttling_state;
        DWORD applied_throttling_control;
        DWORD applied_memory_priority;
        bool applied_boost_disabled;
        bool adaptive = false;
        bool game = false;
    };

    struct PowerSettingState {
        GUID scheme;
        unsigned int kind;
        DWORD original;
        DWORD applied;
        bool compare_and_swap;
    };

    struct DisplayState {
        std::string device;
        DWORD frequency;
        DWORD width;
        DWORD height;
        DWORD bits_per_pel;
        DWORD orientation;
        DWORD fixed_output;
        LONG position_x;
        LONG position_y;
        DWORD applied_frequency;
    };

    struct AccessibilityState {
        FILTERKEYS filter{};
        STICKYKEYS sticky{};
        TOGGLEKEYS toggle{};
        DWORD filter_applied_flags = 0;
        DWORD sticky_applied_flags = 0;
        DWORD toggle_applied_flags = 0;
        bool filter_touched = false;
        bool sticky_touched = false;
        bool toggle_touched = false;
    };

    struct InputTuningState {
        FILTERKEYS filter{};
        FILTERKEYS filter_applied{};
        bool filter_touched = false;
        UINT delay = 0;
        UINT delay_applied = 0;
        bool delay_touched = false;
        UINT speed = 0;
        UINT speed_applied = 0;
        bool speed_touched = false;
    };

    struct AdvancedProcessState {
        DWORD pid = 0;
        ULONGLONG created_at = 0;
        std::vector<ULONG> cpu_sets;
        std::vector<ULONG> applied_cpu_sets;
        ULONG io_priority = 0;
        ULONG applied_io_priority = 0;
        bool cpu_sets_touched = false;
        bool io_touched = false;
        bool adaptive = false;
        bool game = false;
    };

    struct ServiceState {
        std::string name;
        DWORD original_state = SERVICE_STOPPED;
        DWORD applied_state = SERVICE_STOPPED;
        bool touched = false;
    };

    struct DnsState {
        GUID interface_id{};
        std::wstring original;
        std::wstring applied;
        bool touched = false;
    };

    struct DesktopState {
        bool animations_touched = false;
        bool animations_original = false;
        bool animations_applied = false;
        bool slideshow_touched = false;
        bool slideshow_original = false;
        bool slideshow_applied = false;
    };

    bool snapshot_registry(HKEY root, const char* path, const char* name,
                           DWORD applied_type, const void* applied_data,
                           DWORD applied_size, size_t tweak,
                           bool& already_configured);
    bool set_registry(HKEY root, const char* path, const char* name, DWORD type,
                      const void* data, DWORD size, size_t tweak,
                      const char* label);
    bool set_dword(HKEY root, const char* path, const char* name, DWORD value,
                   size_t tweak, const char* label);
    bool set_string(HKEY root, const char* path, const char* name,
                    const std::string& value, size_t tweak, const char* label);
    bool set_directx_token(const std::string& name, const char* token,
                           const char* value, size_t tweak, const char* label);
    bool restore_registry_entry(const RegistryState& entry);
    bool restore_registry(size_t tweak);
    void apply_registry_tweak(size_t tweak);
    void apply_gpu_preference();

    bool save_journal() const;
    void recover_journal();
    bool restore_session_state();
    void settle_journal(bool okay, const char* done);
    size_t unrestored_count() const;
    bool has_unrestored_state() const;
    void clear_session_state();
    void remember_session();
    DWORD tweak_value(size_t index) const;

    bool launch_game(const std::string& game_path, bool launch_if_missing);
    bool find_target_process();
    bool is_game_running_now() const;
    void tune_game_process(DWORD pid);
    void scan_background_processes();
    void prune_background(const std::unordered_set<DWORD>* busy);
    static bool read_process(HANDLE process, DWORD pid, BackgroundState& entry);
    static void apply_process(HANDLE process, BackgroundState& entry);
    static void apply_process(HANDLE process, AdvancedProcessState& entry);
    static bool restore_process(BackgroundState& entry);
    static bool restore_process(AdvancedProcessState& entry);
    void restore_processes(ProcessGroup group);

    bool set_ac_power_setting(unsigned int kind, DWORD value, size_t tweak,
                              const char* label);
    void apply_power_tweak(size_t tweak);
    bool refresh_power(const std::array<bool, TWEAK_COUNT>& changed);
    bool restore_power_setting(const PowerSettingState& entry);
    bool restore_ac_power_settings(size_t tweak);
    bool begin_session_power_plan();
    bool restore_session_power_plan();
    void apply_sleep_request();

    void optimize_display_refresh();
    bool restore_display();
    void optimize_desktop_effects();
    bool restore_desktop_effects();
    void apply_input_tweaks();
    void optimize_accessibility_hotkeys();
    bool restore_accessibility_hotkeys();
    void optimize_input_tuning();
    void optimize_filterkeys_delay();
    bool restore_input_tuning();

    bool pause_service(const char* name, size_t tweak);
    bool restore_service(const ServiceState& entry);
    bool restore_services();
    bool launch_tweak_active(size_t index) const;
    void request_timer_resolution();
    void release_timer_resolution();
    bool start_recovery_watchdog();

    static bool active_adapter(ActiveAdapter& out);
    bool optimize_network(bool may_restart);
    void optimize_dns(const ActiveAdapter& adapter);
    bool restore_dns();
    bool restore_network();

    void set_status(size_t index, TweakStatus status);
    void reset_status(size_t index);
    void record(bool success, size_t tweak, const char* label);
    bool save_preferences() const;
    void load_preferences();
    void load_validation();
    bool save_validation() const;
    bool locally_validated(size_t index) const;
    std::string hardware_fingerprint() const;
    bool enabled(size_t index) const;
    bool any_enabled(const std::vector<size_t>& group) const;

    bool _is_optimized;
    bool _power_request_active;
    HANDLE _game_process;
    DWORD _game_pid;
    std::string _target_game_path;
    std::string _baseline_game_path;
    bool _waiting_for_game;
    ULONGLONG _launch_started;
    ULONGLONG _launch_activity = 0;
    ULONGLONG _launch_sampled = 0;
    ULONGLONG _launch_io_bytes = 0;
    ULONGLONG _last_helper_scan;
    char _saved_power_plan_guid[64];
    std::string _session_power_plan_guid;
    std::vector<RegistryState> _registry_state;
    std::vector<BackgroundState> _background_state;
    std::vector<PowerSettingState> _power_settings;
    DisplayState _display_state{};
    AccessibilityState _accessibility_state{};
    InputTuningState _input_tuning_state{};
    std::vector<AdvancedProcessState> _advanced_processes;
    std::vector<ServiceState> _service_states;
    DnsState _dns_state{};
    DesktopState _desktop_state{};
    std::string _network_device_instance;
    bool _network_restart_needed = false;
    ULONGLONG _network_restarted_at = 0;
    bool _timer_resolution_active = false;
    ULONG _timer_resolution_requested_100ns = 0;
    ULONG _timer_resolution_actual_100ns = 0;
    bool _watchdog_started = false;
    DWORD _filter_repeat_ms = 10;
    DWORD _mmcss_reserve_percent = 10;
    DWORD _cpu_epp_percent = 0;
    DWORD _core_parking_percent = 100;
    DWORD _cpu_minimum_percent = 100;
    std::vector<std::string> _applied;
    std::vector<std::string> _failed;
    std::string _last_error;
    std::string _restoration_status;
    std::string _journal_path;
    std::string _preferences_path;
    std::string _validation_path;
    std::string _validation_fingerprint;
    std::array<bool, TWEAK_COUNT> _locally_validated{};
    std::unique_ptr<SavedTweaks> _saved_tweaks;
    std::array<bool, TWEAK_COUNT> _tweaks_enabled;
    std::array<TweakStatus, TWEAK_COUNT> _tweak_status;
    std::array<bool, TWEAK_COUNT> _session_enabled{};
    std::array<DWORD, TWEAK_COUNT> _session_values{};
    bool _recovery_failed;
    bool _restoration_succeeded;
    mutable std::recursive_mutex _state_mutex;
};
