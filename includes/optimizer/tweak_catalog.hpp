#pragma once

#include <array>
#include <cstddef>

enum class EvidenceTier {
    Validated,
    Conditional,
    Experimental,
    Diagnostic
};

struct TweakDefinition {
    const char* id;
    const char* label;
    const char* category;
    bool default_enabled;
    EvidenceTier evidence;
    bool saved_eligible;
    const char* prerequisites;
    const char* conflicts;
    const char* verification;
    const char* restoration;
    bool reconnect_required;
    bool apply_all;

    constexpr TweakDefinition(const char* tweak_id, const char* tweak_label,
                              const char* tweak_category, bool enabled,
                              bool legacy_aggressive, bool durable)
        : id(tweak_id), label(tweak_label), category(tweak_category),
          default_enabled(enabled),
          evidence(legacy_aggressive ? EvidenceTier::Experimental :
                                      EvidenceTier::Validated),
          saved_eligible(durable), prerequisites("Windows 10 19041+"),
          conflicts("None"), verification("Native API readback"),
          restoration("Session journal compare-and-swap"),
          reconnect_required(false), apply_all(!legacy_aggressive) {}

    constexpr TweakDefinition(const char* tweak_id, const char* tweak_label,
                              const char* tweak_category, bool enabled,
                              EvidenceTier tier, bool durable,
                              const char* needs, const char* excludes,
                              const char* verify, const char* restore,
                              bool reconnect, bool automatic)
        : id(tweak_id), label(tweak_label), category(tweak_category),
          default_enabled(enabled), evidence(tier), saved_eligible(durable),
          prerequisites(needs), conflicts(excludes), verification(verify),
          restoration(restore), reconnect_required(reconnect),
          apply_all(automatic) {}
};

inline constexpr std::array<TweakDefinition, 78> TWEAK_CATALOG{{
    {"power_plan", "Temporary session power plan", "CPU & Power", true, false, false},
    {"prevent_sleep", "Prevent sleep while gaming", "CPU & Power", true, false, false},
    {"game_dvr", "Disable Game DVR", "Input & Capture", true, false, true},
    {"background_capture", "Disable background capture", "Input & Capture", true, false, true},
    {"game_bar_popup", "Hide Game Bar startup popup", "Input & Capture", true, false, true},
    {"game_mode", "Enable Windows Game Mode", "CPU & Power", true, false, true},
    {"mmcss_network", "[Exp] Remove MMCSS network throttle", "Background", false, true, true},
    {"mmcss_reserve", "[Exp] MMCSS system reserve", "CPU & Power", false, true, true},
    {"mmcss_priority", "[Exp] MMCSS game priority", "CPU & Power", false, true, true},
    {"mmcss_scheduling", "[Exp] MMCSS game scheduling", "CPU & Power", false, true, true},
    {"foreground_cpu", "[Exp] Favor foreground CPU", "CPU & Power", false, true, true},
    {"background_onedrive", "Reduce cloud sync priority", "Background", true, false, false},
    {"gpu_preference", "Prefer high-performance GPU", "GPU & Display", true, false, true},
    {"game_ecoqos", "Disable game EcoQoS", "CPU & Power", true, false, false},
    {"game_priority", "Game CPU priority: Above Normal", "CPU & Power", true, false, false},
    {"game_bar_controller", "Disable controller Game Bar shortcut", "Input & Capture", false, false, true},
    {"recording_hotkey", "Disable recording hotkey", "Input & Capture", false, false, true},
    {"history_hotkey", "Disable replay hotkey", "Input & Capture", false, false, true},
    {"game_bar_hotkey", "Disable Game Bar hotkey", "Input & Capture", false, false, true},
    {"background_indexer", "Reduce search indexing priority", "Background", true, false, false},
    {"background_widgets", "Reduce Widgets priority", "Background", true, false, false},
    {"background_phone_link", "Reduce Phone Link priority", "Background", true, false, false},
    {"background_adobe", "Reduce Adobe helper priority", "Background", true, false, false},
    {"ac_cpu_epp", "AC CPU performance preference", "CPU & Power", true, false, true},
    {"ac_pcie_aspm", "AC PCIe link power saving off", "GPU & Display", false, true, true},
    {"ac_cpu_boost", "AC CPU boost: Aggressive", "CPU & Power", true, false, true},
    {"game_dynamic_boost", "Game dynamic priority boost", "CPU & Power", true, false, false},
    {"game_memory_normal", "Game memory priority normal", "Memory", true, false, false},
    {"display_max_refresh", "Highest display refresh rate", "GPU & Display", true, false, true},
    {"memory_cloud", "Cloud sync page retention", "Memory", true, false, false},
    {"memory_indexer", "Indexer page retention", "Memory", true, false, false},
    {"memory_widgets", "Widgets page retention", "Memory", true, false, false},
    {"memory_phone_link", "Phone Link page retention", "Memory", true, false, false},
    {"memory_adobe", "Adobe page retention", "Memory", true, false, false},
    {"updater_cpu", "Updater CPU priority", "Background", true, false, false},
    {"updater_ecoqos", "Updater EcoQoS", "Background", true, false, false},
    {"updater_memory", "Updater memory priority", "Memory", true, false, false},
    {"ac_core_parking", "[Exp] Core parking minimum", "CPU & Power", false, true, true},
    {"ac_wifi_performance", "AC Wi-Fi performance", "CPU & Power", true, false, true},
    {"diagnostic_usb_suspend", "[Diag] USB selective suspend off", "Input & Capture", false,
     EvidenceTier::Diagnostic, true, "USB latency troubleshooting only", "USB power policy",
     "Power setting readback", "Temporary power plan", false, false},
    {"accessibility_hotkeys", "Accessibility hotkeys off", "Input & Capture", false, true, true},
    {"filterkeys_fast_repeat", "[Exp] Faster repeat, held keys only", "Input & Capture", false, true, true},
    {"keyboard_repeat_delay", "Shortest keyboard repeat delay", "Input & Capture", false, false, true},
    {"keyboard_repeat_speed", "Fastest keyboard repeat rate", "Input & Capture", false, false, true},
    {"ac_cpu_minimum_100", "[Exp] AC CPU minimum", "CPU & Power", false, true, true},
    {"fastest_dns", "Fastest DNS for active adapter", "Network", false,
     EvidenceTier::Conditional, true, "Active adapter", "No effect on in-game ping",
     "DNS server readback", "DNS compare-and-swap", false, false},
    {"ethernet_rss", "Enable Ethernet RSS", "Network", true, false, true},
    {"nic_interrupt_moderation", "[Agg] Disable interrupt moderation", "Network", false, true, true},
    {"ethernet_rsc", "[Agg] Disable Ethernet RSC", "Network", false, true, true},
    {"energy_efficient_ethernet", "[Agg] Disable Energy Efficient Ethernet", "Network", false, true, true},
    {"nic_flow_control", "[Agg] Disable NIC flow control", "Network", false, true, true},
    {"nic_power_saving", "Disable active NIC power saving", "Network", true, false, true},
    {"wifi_mimo_smps", "Wi-Fi MIMO: No SMPS", "Network", true, false, true},
    {"wifi_transmit_power", "Wi-Fi transmit power: Highest", "Network", true, false, true},
    {"game_performance_cpu_sets", "[Agg] Performance-core CPU Sets", "CPU & Power", false, true, false},
    {"game_io_priority", "[Agg] High game I/O priority", "CPU & Power", false, true, false},
    {"background_io_priority", "Low background I/O priority", "Background", true, false, false},
    {"global_timer_resolution", "Minimum system timer resolution", "CPU & Power", true,
     EvidenceTier::Conditional, false, "NtQueryTimerResolution supported", "Thermal or power limits",
     "NtSetTimerResolution result", "Matched release request", false, true},
    {"pause_search_indexing", "[Agg] Pause Search indexing", "Background", false, true, false},
    {"pause_update_downloads", "[Agg] Pause update downloads", "Background", false, true, false},
    {"adaptive_background_cpu", "Background CPU guard", "Background", true,
     EvidenceTier::Validated, false, "Recognized hidden background process", "Critical, visible or audible process",
     "Priority and QoS readback", "Process compare-and-swap", false, true},
    {"adaptive_background_io", "Background I/O guard", "Background", true,
     EvidenceTier::Validated, false, "Recognized hidden background process", "Critical, visible or audible process",
     "I/O priority readback", "Process compare-and-swap", false, true},
    {"adaptive_memory_pressure", "Background memory guard", "Memory", true,
     EvidenceTier::Conditional, false, "Recognized hidden background process", "Critical, visible or audible process",
     "Memory priority readback", "Process compare-and-swap", false, true},
    {"hybrid_background_cpu_sets", "Background E-core CPU Sets", "CPU & Power", true,
     EvidenceTier::Conditional, false, "Heterogeneous CPU", "Critical, visible or audible process",
     "CPU Set readback", "Process compare-and-swap", false, true},
    {"hidden_browser_qos", "Hidden browser QoS", "Background", true,
     EvidenceTier::Conditional, false, "Hidden browser helper", "Visible or audible browser",
     "Priority and QoS readback", "Process compare-and-swap", false, true},
    {"maintenance_task_guard", "Scheduled maintenance guard", "Background", true,
     EvidenceTier::Conditional, false, "Recognized maintenance worker", "Security maintenance",
     "Process priority readback", "Process compare-and-swap", false, true},
    {"gamebar_process_guard", "Game Bar process guard", "Background", true,
     EvidenceTier::Validated, false, "Capture disabled", "Active recording",
     "Process QoS readback", "Process compare-and-swap", false, true},
    {"conditional_sysmain_pause", "Pause SysMain", "Storage", true,
     EvidenceTier::Conditional, false, "SysMain running", "Service unavailable",
     "Service state readback", "Exact SCM state restore", false, true},
    {"pause_desktop_slideshow", "Pause desktop slideshow", "GPU & Display", true,
     EvidenceTier::Validated, false, "Desktop slideshow active", "None",
     "IDesktopWallpaper readback", "COM state restore", false, true},
    {"session_ui_animations", "Session UI animations off", "GPU & Display", true,
     EvidenceTier::Conditional, false, "Desktop animations enabled", "Accessibility preference",
     "SystemParametersInfo readback", "Exact SPI state restore", false, true},
    {"session_transparency", "Session transparency off", "GPU & Display", true,
     EvidenceTier::Conditional, true, "Windows transparency enabled", "None",
     "Registry readback", "Registry compare-and-swap", false, true},
    {"ac_ahci_link_active", "AC AHCI link power saving off", "Storage", true,
     EvidenceTier::Conditional, true, "AC power and AHCI", "Battery power",
     "Power setting readback", "Temporary power plan", false, true},
    {"ac_nvme_latency", "AC NVMe transition latency: 0 ms", "Storage", true,
     EvidenceTier::Conditional, true, "AC power and StorNVMe", "Battery power",
     "Power setting readback", "Temporary power plan", false, true},
    {"ac_disk_idle", "AC disk idle timeout off", "Storage", true,
     EvidenceTier::Validated, true, "AC power", "Battery power",
     "Power setting readback", "Temporary power plan", false, true},
    {"wifi_low_roaming", "Wi-Fi roaming: Low", "Network", true,
     EvidenceTier::Conditional, true, "Wi-Fi driver roaming property", "Ethernet or VPN route",
     "Driver property readback", "Registry compare-and-swap", true, true},
    {"filterkeys_delay_off", "FilterKeys delay off", "Input & Capture", false,
     EvidenceTier::Conditional, false, "FilterKeys currently on", "FilterKeys fast repeat",
     "SystemParametersInfo readback", "Exact SPI state restore", false, false},
    {"windowed_flip_model", "Windowed games: flip model", "GPU & Display", false,
     EvidenceTier::Conditional, true, "DX10/11 windowed games, Windows 11",
     "None", "Registry readback", "Registry compare-and-swap", false, false},
    {"delivery_sharing_off", "Stop sending updates to other PCs", "Network", true,
     EvidenceTier::Conditional, true, "No Delivery Optimization policy set",
     "Existing policy is kept", "Registry readback", "Registry compare-and-swap",
     false, true}
}};

inline constexpr std::size_t TWEAK_COUNT = TWEAK_CATALOG.size();
