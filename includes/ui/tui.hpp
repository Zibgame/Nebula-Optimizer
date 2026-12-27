#pragma once

#include "nebula_optimizer.hpp"
#include "optimizer.hpp"
#include "background_apps.hpp"
#include "tui_render.hpp"

#include <string>
#include <memory>
#include <atomic>
#include <functional>
#include <mutex>
#include <vector>
#include <windows.h>

class TrayIcon;

enum Screen
{
    STARTUP,
    PROFILE_SELECT,
    CREATE_PROFILE,
    LAUNCH_GAME,
    OPTIMIZATION_MONITOR,
    EXIT
};

class Tui
{
public:
    Tui();
    ~Tui();

    void run();
    // Safe from any thread: restores Windows settings, then the console.
    void emergency_restore();

private:
    void init();
    void restore_console();
    void shutdown(bool notify);

    // Drawing. present() writes only what changed, in one call.
    void present(const Render::Frame& frame);
    void invalidate();
    void show_notice(const std::string& title, const std::string& text);
    bool size_changed() const;

    // Every engine start goes through these, so none can follow an exit.
    bool start_session(const std::string& path, bool launch_if_missing);
    bool refresh_session(const std::string& path);

    void startup_screen();
    void profiles_screen();
    void create_profile_screen();
    void latency_screen();
    void mouse_test_screen();
    bool background_apps_screen();
    void delete_profile_flow();
    void optimization_monitor_screen();
    void launch_current_mode();
    bool ensure_scan(const std::string& path);
    void set_home_message(const std::string& text, Render::Tone tone);

    std::string read_input(const std::string& title, const std::string& help,
                           const std::string& prompt);
    // Returns the chosen row, or -1 when cancelled, stopped or the game ended.
    int select_list(const Render::ListView& view, size_t initial = 0);
    int select_menu(const std::string& heading,
                    const std::vector<std::string>& options,
                    size_t initial = 0, const std::string& body = "");
    static bool confirm_display_mode();
    void select_default_profile();
    void hide_window();
    void show_window();

    Optimizer _optimizer;
    BackgroundApps _background_apps;
    ClosedAppsSummary _closed_apps_summary;
    bool _is_running;
    Screen _current_screen;
    std::string _selected_profile;
    std::string _selected_profile_path;
    std::string _launch_path;
    std::string _home_message;
    Render::Tone _home_tone = Render::Tone::Warn;
    bool _attach_only = false;
    bool _suppress_auto_attach = false;
    bool _hide_explained = false;
    size_t _home_cursor = 0;
    // Lets a running measurement end on time while a dialog is open.
    std::function<void()> _dialog_tick;

    Render::Theme _theme;
    std::vector<std::string> _previous_lines;
    COORD _drawn_size{0, 0};

    std::unique_ptr<TrayIcon> _tray;
    std::atomic<bool> _restore_notice_sent{false};
    std::atomic<bool> _shutting_down{false};
    std::atomic<bool> _console_restored{true};
    std::mutex _session_mutex;
    // Held for a whole shutdown(), so ~Tui cannot free what it still uses.
    std::mutex _shutdown_mutex;

    UINT _original_output_page = 0;
    UINT _original_input_page = 0;
    DWORD _original_output_mode = 0;
    DWORD _original_input_mode = 0;
    bool _output_mode_known = false;
    bool _input_mode_known = false;
    wchar_t _original_title[256]{};
    CONSOLE_FONT_INFOEX _original_console_font{};
    CONSOLE_FONT_INFOEX _applied_console_font{};
    bool _console_font_changed = false;
};
