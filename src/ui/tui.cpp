#include "tui.hpp"
#include "gpu_monitor.hpp"
#include "input_test.hpp"
#include "json.hpp"
#include "latency_check.hpp"
#include "presentmon_metrics.hpp"
#include "tui_render.hpp"
#include "tui_view.hpp"
#include "tweak_navigation.hpp"
#include "tweak_texts.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <mutex>
#include <psapi.h>
#include <shellapi.h>
#include <sstream>
#include <thread>
#include <vector>
#include <windows.h>
#include <evntrace.h>
#include <tdh.h>

namespace {

using Render::ListItem;
using Render::ListView;
using Render::Tone;

constexpr const char* TWEAK_CATEGORIES[] =
{
    "CPU & Power", "GPU & Display", "Memory", "Background",
    "Input & Capture", "Network", "Storage", "Saved"
};
constexpr const char* TWEAK_TABS[] =
{
    "CPU", "GPU", "RAM", "Apps", "Clics", "Réseau", "Disque", "Gardés"
};
constexpr size_t APPS_TAB = 3;
constexpr size_t SAVED_TAB = std::size(TWEAK_TABS) - 1;
constexpr size_t CLOSE_APPS_ROW = static_cast<size_t>(-1);

constexpr GUID NEBULA_SYSTEM_TRACE_GUID = {0x9e814aad, 0x3204, 0x11d2,
    {0x9a,0x82,0x00,0x60,0x08,0xa8,0x69,0x39}};

Tui* current_tui = nullptr;

struct InputEvent
{
    enum class Kind { Key, Click };
    Kind kind = Kind::Key;
    WORD key = 0;
    wchar_t character = 0;
    COORD position{0, 0};
};

// Reads the next key press or left click without blocking. Everything else in
// the queue (mouse moves, key releases, focus changes) is dropped.
bool next_input(InputEvent& result)
{
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD waiting = 0;
    while (GetNumberOfConsoleInputEvents(input, &waiting) && waiting)
    {
        INPUT_RECORD record{};
        DWORD read = 0;
        if (!ReadConsoleInputW(input, &record, 1, &read) || !read)
        {
            return false;
        }
        if (record.EventType == KEY_EVENT && record.Event.KeyEvent.bKeyDown)
        {
            result.kind = InputEvent::Kind::Key;
            result.key = record.Event.KeyEvent.wVirtualKeyCode;
            result.character = static_cast<wchar_t>(
                std::towlower(record.Event.KeyEvent.uChar.UnicodeChar));
            return true;
        }
        if (record.EventType == MOUSE_EVENT && record.Event.MouseEvent.dwEventFlags == 0 &&
            (record.Event.MouseEvent.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED))
        {
            result.kind = InputEvent::Kind::Click;
            result.position = record.Event.MouseEvent.dwMousePosition;
            return true;
        }
    }
    return false;
}

void drop_queued_input()
{
    FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
}

// Sleeps until one of the handles is signalled or the time is over.
void wait_for_any(std::vector<HANDLE> handles, DWORD timeout)
{
    handles.erase(std::remove_if(handles.begin(), handles.end(), [](HANDLE handle)
    {
        return !handle || handle == INVALID_HANDLE_VALUE;
    }), handles.end());
    if (handles.empty() || WaitForMultipleObjects(static_cast<DWORD>(handles.size()),
            handles.data(), FALSE, timeout) == WAIT_FAILED)
    {
        Sleep((std::min)(timeout, DWORD{1000}));
    }
}

COORD console_size()
{
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info))
    {
        return {100, 30};
    }
    return {static_cast<SHORT>(info.srWindow.Right - info.srWindow.Left + 1),
            static_cast<SHORT>(info.srWindow.Bottom - info.srWindow.Top + 1)};
}

void write_console(const std::string& bytes)
{
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    size_t offset = 0;
    while (offset < bytes.size())
    {
        DWORD written = 0;
        if (!WriteFile(output, bytes.data() + offset,
                       static_cast<DWORD>(bytes.size() - offset), &written, nullptr) ||
            !written)
        {
            return;
        }
        offset += written;
    }
}

// Windows Terminal gives console programs a stand-in window whose visibility
// does not follow the real one.
bool stand_in_window(HWND window)
{
    wchar_t name[64]{};
    return window && GetClassNameW(window, name, 64) &&
           std::wcscmp(name, L"PseudoConsoleWindow") == 0;
}

bool window_hidden()
{
    const HWND window = GetConsoleWindow();
    if (!window || stand_in_window(window))
    {
        return false;
    }
    return !IsWindowVisible(window) || IsIconic(window);
}

bool process_in_front(DWORD pid)
{
    DWORD front = 0;
    const HWND window = GetForegroundWindow();
    return pid && window && GetWindowThreadProcessId(window, &front) && front == pid;
}

std::string narrow(const std::wstring& text)
{
    if (text.empty())
    {
        return {};
    }
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>((std::max)(0, bytes)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        result.data(), bytes, nullptr, nullptr);
    return result;
}

std::string unquoted(std::string text)
{
    const auto trim = [&text]()
    {
        while (!text.empty() && text.back() == ' ')
        {
            text.pop_back();
        }
        while (!text.empty() && text.front() == ' ')
        {
            text.erase(text.begin());
        }
    };
    trim();
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"')
    {
        text = text.substr(1, text.size() - 2);
    }
    trim();
    return text;
}

// The engine reports in English; unknown messages are shown as they are.
std::string french(const std::string& text)
{
    static const std::pair<const char*, const char*> messages[] =
    {
        {"Settings restored - network card waits",
         "Réglages remis. La carte réseau le sera à la fermeture du jeu"},
        {"Nebula is closing", "Nebula se ferme"},
        {"Game could not be monitored", "Impossible de suivre le jeu"},
        {"Settings restored", "Vos réglages d'origine sont remis"},
        {"Previous session restored", "La session précédente a été restaurée"},
        {"Restore incomplete - recovery log kept",
         "Restauration incomplète : la sauvegarde est gardée, réessayez"},
        {"Restore incomplete", "Restauration incomplète : fermez le jeu, puis réessayez"},
        {"Session log unreadable", "Sauvegarde de session illisible : restauration manuelle nécessaire"},
        {"A session is already active", "Une session est déjà en cours"},
        {"Could not create recovery log", "Impossible de créer la sauvegarde de sécurité"},
        {"Could not start recovery watchdog", "Impossible de démarrer la restauration de secours"},
        {"Create a Fortnite desktop shortcut in Epic Games",
         "Créez un raccourci Fortnite sur le bureau depuis Epic Games"},
        {"Desktop folder not found", "Dossier du bureau introuvable"},
        {"Epic Games could not launch Fortnite", "Epic Games n'a pas pu lancer Fortnite"},
        {"Fortnite game executable not found", "Le programme de Fortnite est introuvable"},
        {"Game closed before attachment", "Le jeu s'est fermé trop tôt"},
        {"Game executable not found", "Programme du jeu introuvable"},
        {"Game launch failed", "Le jeu n'a pas pu démarrer"},
        {"Cannot read current setting", "Impossible de lire le réglage actuel"},
        {"Could not apply and verify saved setting", "Le réglage n'a pas pu être gardé"},
        {"Could not save baseline scan", "L'analyse n'a pas pu être enregistrée"},
        {"Could not save detected base settings", "L'analyse n'a pas pu être enregistrée"},
        {"Confirmation required", "Confirmation nécessaire"},
        {"Target unavailable", "Ce réglage n'existe pas sur ce PC"},
        {"CPU boost has a custom mode", "Le turbo du processeur a déjà un réglage personnel"},
        {"FilterKeys is already in use", "Les touches filtres sont déjà utilisées"},
        {"Saved operation conflicts", "Ce réglage a été modifié ailleurs"}
    };
    if (text.empty())
    {
        return "raison inconnue";
    }
    for (const auto& message : messages)
    {
        if (text.rfind(message.first, 0) == 0)
        {
            return message.second;
        }
    }
    return text;
}

std::string tweak_label(size_t index)
{
    const TweakText* text = index < TWEAK_COUNT ? tweak_text(TWEAK_CATALOG[index].id) : nullptr;
    return text ? text->label : index < TWEAK_COUNT ? TWEAK_CATALOG[index].label : "";
}

std::string state_text(const Optimizer::TweakSetting& setting)
{
    using Status = Optimizer::TweakStatus;
    switch (view_state(setting))
    {
    case ViewState::Applied:
        return setting.status == Status::RestartRequired ? "Au redémarrage" : "Actif";
    case ViewState::Already:
        return "Déjà optimisé";
    case ViewState::Failed:
        return setting.status == Status::AccessDenied ? "Accès refusé" : "Échec";
    case ViewState::NotApplied:
        break;
    }
    if (setting.durable.drift)
    {
        return "Modifié";
    }
    if (!setting.enabled)
    {
        return "Inactif";
    }
    return setting.status == Status::Unsupported ? "Non compatible" :
           setting.status == Status::Skipped ? "Non appliqué" : "En attente";
}

std::string describe(const Optimizer::TweakSetting& setting, size_t index)
{
    if (setting.durable.drift)
    {
        return "Ce réglage gardé a été modifié depuis. R le remet, S arrête de le garder.";
    }
    if (view_state(setting) == ViewState::Already)
    {
        return "Déjà réglé sur ce PC : Nebula n'y touchera pas.";
    }
    const TweakText* text = index < TWEAK_COUNT ? tweak_text(TWEAK_CATALOG[index].id) : nullptr;
    std::string result = text ? text->sentence : "";
    if (setting.durable.saved)
    {
        result += " Gardé après l'arrêt.";
    }
    else if (setting.needs_validation)
    {
        result += " Expérimental : à vérifier avec le test A/B.";
    }
    return result;
}

bool needs_save_confirmation(size_t index)
{
    static const char* const ids[] =
    {
        "display_max_refresh", "ac_core_parking", "diagnostic_usb_suspend",
        "accessibility_hotkeys", "filterkeys_fast_repeat", "ac_cpu_minimum_100",
        "nic_interrupt_moderation", "ethernet_rsc", "energy_efficient_ethernet",
        "nic_flow_control", "game_performance_cpu_sets", "game_io_priority",
        "global_timer_resolution", "pause_search_indexing", "pause_update_downloads"
    };
    return index < TWEAK_COUNT &&
        std::any_of(std::begin(ids), std::end(ids), [index](const char* id)
        {
            return std::strcmp(id, TWEAK_CATALOG[index].id) == 0;
        });
}

bool changes_display(size_t index)
{
    return index < TWEAK_COUNT &&
           std::strcmp(TWEAK_CATALOG[index].id, "display_max_refresh") == 0;
}

std::string capture_text(const PresentMonMetrics& metrics)
{
    if (metrics.state != PresentMonDataState::Valid)
    {
        return "Aucune image mesurée : gardez le jeu ouvert et affiché, puis réessayez";
    }
    std::ostringstream out;
    out << std::fixed << std::setprecision(0) << metrics.average_fps << " images/s  ·  "
        << std::setprecision(1) << "99 % des images en moins de " << metrics.frame.p99
        << " ms  ·  " << metrics.stutters << " saccades";
    if (metrics.events_lost)
    {
        out << "  ·  mesure incomplète";
    }
    return out.str();
}

std::string benchmark_comparison(const std::vector<PresentMonMetrics>& before,
                                 const std::vector<PresentMonMetrics>& after)
{
    const auto mean = [](const std::vector<PresentMonMetrics>& runs)
    {
        double total = 0.0;
        for (const auto& run : runs)
        {
            total += run.frame.p95;
        }
        return runs.empty() ? 0.0 : total / static_cast<double>(runs.size());
    };
    const auto spread = [&mean](const std::vector<PresentMonMetrics>& runs)
    {
        const double center = mean(runs);
        double total = 0.0;
        for (const auto& run : runs)
        {
            total += std::abs(run.frame.p95 - center);
        }
        return runs.empty() ? 0.0 : total / static_cast<double>(runs.size());
    };
    const double change = mean(after) - mean(before);
    const double noise = (std::max)(spread(before), spread(after));
    std::ostringstream out;
    out << std::fixed << std::setprecision(2) << "Test A/B : images lentes "
        << (change > 0.0 ? "+" : "") << change << " ms, "
        << (change < -noise ? "mieux" : change > noise ? "moins bien" : "pas de différence nette");
    return out.str();
}

bool benchmark_passed(const std::vector<PresentMonMetrics>& before,
                      const std::vector<PresentMonMetrics>& after)
{
    if (before.size() < 5 || after.size() < 5) return false;
    double before_p95 = 0.0, after_p95 = 0.0;
    double before_p99 = 0.0, after_p99 = 0.0;
    size_t before_stutters = 0, after_stutters = 0;
    for (const auto& run : before) {
        if (!run.frame.samples || run.events_lost) return false;
        before_p95 += run.frame.p95;
        before_p99 += run.frame.p99;
        before_stutters += run.stutters;
    }
    for (const auto& run : after) {
        if (!run.frame.samples || run.events_lost) return false;
        after_p95 += run.frame.p95;
        after_p99 += run.frame.p99;
        after_stutters += run.stutters;
    }
    return after_p95 <= before_p95 * 1.01 &&
           after_p99 <= before_p99 * 1.02 &&
           after_stutters <= before_stutters;
}

void save_benchmark_report(const std::vector<PresentMonMetrics>& before,
                           const std::vector<PresentMonMetrics>& after,
                           const std::vector<Optimizer::TweakSetting>& settings,
                           const std::vector<std::string>& errors)
{
    char local[MAX_PATH]{};
    if (!GetEnvironmentVariableA("LOCALAPPDATA", local, sizeof(local))) return;
    try {
        const std::filesystem::path directory =
            std::filesystem::path(local) / "NebulaOptimizer";
        std::filesystem::create_directories(directory);
        nlohmann::json report;
        SYSTEM_INFO system{}; GetNativeSystemInfo(&system);
        MEMORYSTATUSEX memory{}; memory.dwLength = sizeof(memory);
        GlobalMemoryStatusEx(&memory);
        report["hardware"] = {{"logical_processors", system.dwNumberOfProcessors},
            {"architecture", system.wProcessorArchitecture},
            {"physical_memory_mb", memory.ullTotalPhys / (1024 * 1024)}};
        SYSTEM_POWER_STATUS power{};
        if (GetSystemPowerStatus(&power)) {
            report["hardware"]["ac_connected"] = power.ACLineStatus == 1;
            report["hardware"]["battery_present"] = power.BatteryFlag != 128;
        }
        DWORD topology_size = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr,
                                         &topology_size);
        std::vector<unsigned char> topology(topology_size);
        bool hybrid = false;
        BYTE first_efficiency = 0;
        bool have_efficiency = false;
        if (topology_size && GetLogicalProcessorInformationEx(RelationProcessorCore,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(topology.data()),
            &topology_size)) {
            size_t offset = 0;
            while (offset < topology_size) {
                const auto* item = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
                    topology.data() + offset);
                const BYTE efficiency = item->Processor.EfficiencyClass;
                if (have_efficiency && efficiency != first_efficiency) hybrid = true;
                first_efficiency = efficiency; have_efficiency = true;
                if (!item->Size) break;
                offset += item->Size;
            }
        }
        report["hardware"]["hybrid_cpu"] = hybrid;
        report["hardware"]["display_adapters"] = nlohmann::json::array();
        for (DWORD index = 0; ; ++index) {
            DISPLAY_DEVICEA adapter{}; adapter.cb = sizeof(adapter);
            if (!EnumDisplayDevicesA(nullptr, index, &adapter, 0)) break;
            if (adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)
                report["hardware"]["display_adapters"].push_back(adapter.DeviceString);
        }
        const auto encode = [](const PresentMonMetrics& run) {
            return nlohmann::json{{"rows", run.rows}, {"valid_frames", run.valid_frames},
                {"coverage_seconds", run.coverage_seconds},
                {"input_median_ms", run.input.median}, {"input_p95_ms", run.input.p95},
                {"input_p99_ms", run.input.p99}, {"click_median_ms", run.click.median},
                {"frame_median_ms", run.frame.median}, {"frame_p95_ms", run.frame.p95},
                {"frame_p99_ms", run.frame.p99}, {"average_fps", run.average_fps},
                {"one_percent_low_fps", run.one_percent_low_fps},
                {"frame_cv_percent", run.frame_cv_percent}, {"stutters", run.stutters},
                {"cpu_mean_ms", run.cpu.mean}, {"gpu_mean_ms", run.gpu.mean},
                {"dpc_events", run.dpc_events}, {"isr_events", run.isr_events},
                {"context_switches", run.context_switches},
                {"hard_faults", run.hard_faults}, {"disk_events", run.disk_events},
                {"events_lost", run.events_lost}};
        };
        report["before"] = nlohmann::json::array();
        report["after"] = nlohmann::json::array();
        for (const auto& run : before) report["before"].push_back(encode(run));
        for (const auto& run : after) report["after"].push_back(encode(run));
        report["session_changes"] = nlohmann::json::array();
        for (const auto& setting : settings)
            if (setting.status == Optimizer::TweakStatus::Applied)
                report["session_changes"].push_back(setting.label);
        report["errors"] = errors;
        const auto final_path = directory / "benchmark-last.json";
        const auto temporary = directory / "benchmark-last.json.tmp";
        { std::ofstream out(temporary, std::ios::trunc); out << report.dump(2); }
        MoveFileExA(temporary.string().c_str(), final_path.string().c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } catch (...) {}
}

ULONGLONG ticks(const FILETIME& time)
{
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) |
           time.dwLowDateTime;
}

class NativeLatencyCapture {
public:
    ~NativeLatencyCapture() { stop(); }

    bool start(DWORD pid)
    {
        if (!pid || running()) return false;
        _pid = pid;
        _timestamps.clear();
        _dpc_events = 0;
        _isr_events = 0;
        _context_switches = 0;
        _hard_faults = 0;
        _disk_events = 0;
        _events_lost = 0;
        _result_ready = false;
        _started_at = GetTickCount64();
        _session_name = "NebulaEtw-" + std::to_string(GetCurrentProcessId()) +
                        "-" + std::to_string(_started_at);
        _properties.assign(sizeof(EVENT_TRACE_PROPERTIES) +
                            _session_name.size() + 1, 0);
        auto* properties = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(
            _properties.data());
        properties->Wnode.BufferSize = static_cast<ULONG>(_properties.size());
        properties->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        properties->Wnode.ClientContext = 1;
        properties->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
        properties->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        ULONG result = StartTraceA(&_session, _session_name.c_str(), properties);
        if (result != ERROR_SUCCESS) {
            _session = 0;
            _status = "Mesure impossible à démarrer";
            return false;
        }
        static const GUID dxgi = {0xca11c036, 0x0102, 0x4a2d,
            {0xa6,0xad,0xf0,0x3c,0xfe,0xd5,0xd3,0xc9}};
        result = EnableTraceEx2(_session, &dxgi, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
            TRACE_LEVEL_VERBOSE, ~0ULL, 0, 0, nullptr);
        if (result != ERROR_SUCCESS) {
            stop();
            _status = "Mesure des images indisponible";
            return false;
        }
        const ULONGLONG system_keywords = EVENT_TRACE_FLAG_DPC |
            EVENT_TRACE_FLAG_INTERRUPT | EVENT_TRACE_FLAG_CSWITCH |
            EVENT_TRACE_FLAG_MEMORY_HARD_FAULTS | EVENT_TRACE_FLAG_DISK_IO;
        EnableTraceEx2(_session, &NEBULA_SYSTEM_TRACE_GUID,
            EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION,
            system_keywords, 0, 0, nullptr);
        EVENT_TRACE_LOGFILEA logfile{};
        logfile.LoggerName = const_cast<char*>(_session_name.c_str());
        logfile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME |
                                   PROCESS_TRACE_MODE_EVENT_RECORD |
                                   PROCESS_TRACE_MODE_RAW_TIMESTAMP;
        logfile.EventRecordCallback = &NativeLatencyCapture::on_event;
        logfile.Context = this;
        _trace = OpenTraceA(&logfile);
        if (_trace == INVALID_PROCESSTRACE_HANDLE) {
            _trace = 0;
            stop();
            _status = "Mesure des images indisponible";
            return false;
        }
        QueryPerformanceFrequency(&_frequency);
        _active.store(true);
        _capture_pending = true;
        _worker = std::thread([this] {
            TRACEHANDLE trace = _trace;
            ProcessTrace(&trace, 1, nullptr, nullptr);
            _active.store(false);
        });
        _status = "Mesure des images en cours (10 s)";
        return true;
    }

    void poll()
    {
        if (_capture_pending &&
            (!(_active.load()) || GetTickCount64() - _started_at >= 10000)) {
            stop_trace();
            if (_worker.joinable()) _worker.join();
            close_consumer();
            build_result();
            _capture_pending = false;
        }
    }

    bool running() const { return _capture_pending; }
    const std::string& status() const { return _status; }
    bool take_result(PresentMonMetrics& result)
    {
        if (!_result_ready) return false;
        result = _last_result;
        _result_ready = false;
        return true;
    }

private:
    static VOID WINAPI on_event(PEVENT_RECORD record)
    {
        auto* self = static_cast<NativeLatencyCapture*>(record->UserContext);
        if (!self) return;
        if (IsEqualGUID(record->EventHeader.ProviderId, NEBULA_SYSTEM_TRACE_GUID)) {
            switch (record->EventHeader.EventDescriptor.Opcode) {
            case 0x42: ++self->_dpc_events; break;
            case 0x43: ++self->_isr_events; break;
            case 0x24: ++self->_context_switches; break;
            case EVENT_TRACE_TYPE_MM_HPF: ++self->_hard_faults; break;
            case EVENT_TRACE_TYPE_IO_READ:
            case EVENT_TRACE_TYPE_IO_WRITE: ++self->_disk_events; break;
            default: break;
            }
            return;
        }
        if (record->EventHeader.ProcessId != self->_pid) return;
        ULONG bytes = 0;
        if (TdhGetEventInformation(record, 0, nullptr, nullptr, &bytes) !=
            ERROR_INSUFFICIENT_BUFFER || !bytes) return;
        std::vector<unsigned char> storage(bytes);
        auto* info = reinterpret_cast<PTRACE_EVENT_INFO>(storage.data());
        if (TdhGetEventInformation(record, 0, nullptr, info, &bytes) !=
            ERROR_SUCCESS) return;
        std::wstring event_name;
        for (ULONG offset : {info->TaskNameOffset, info->OpcodeNameOffset}) {
            if (!offset || offset >= bytes) continue;
            const wchar_t* name = reinterpret_cast<const wchar_t*>(
                storage.data() + offset);
            if (!event_name.empty()) event_name += L'_';
            event_name += name;
        }
        if (event_name.find(L"Present_Start") == std::wstring::npos &&
            event_name.find(L"PresentStart") == std::wstring::npos)
            return;
        std::lock_guard<std::mutex> lock(self->_mutex);
        self->_timestamps.push_back(record->EventHeader.TimeStamp.QuadPart);
    }

    void stop_trace()
    {
        if (_session) {
            auto* properties = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(
                _properties.data());
            ControlTraceA(_session, _session_name.c_str(), properties,
                          EVENT_TRACE_CONTROL_STOP);
            _events_lost = properties->EventsLost;
            _session = 0;
        }
    }

    void close_consumer()
    {
        if (_trace) {
            CloseTrace(_trace);
            _trace = 0;
        }
    }

    void stop()
    {
        stop_trace();
        if (_worker.joinable()) _worker.join();
        close_consumer();
        _active.store(false);
        _capture_pending = false;
    }

    void build_result()
    {
        std::vector<LONGLONG> timestamps;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            timestamps = _timestamps;
        }
        std::vector<double> intervals;
        if (_frequency.QuadPart > 0) {
            for (size_t index = 1; index < timestamps.size(); ++index) {
                const double milliseconds = 1000.0 *
                    static_cast<double>(timestamps[index] - timestamps[index - 1]) /
                    static_cast<double>(_frequency.QuadPart);
                if (milliseconds >= 0.5 && milliseconds <= 1000.0)
                    intervals.push_back(milliseconds);
            }
        }
        _last_result = metrics_from_frame_intervals(intervals,
            static_cast<double>(GetTickCount64() - _started_at) / 1000.0);
        _last_result.dpc_events = _dpc_events.load();
        _last_result.isr_events = _isr_events.load();
        _last_result.context_switches = _context_switches.load();
        _last_result.hard_faults = _hard_faults.load();
        _last_result.disk_events = _disk_events.load();
        _last_result.events_lost = _events_lost;
        _result_ready = true;
        _status = capture_text(_last_result);
    }

    DWORD _pid = 0;
    ULONGLONG _started_at = 0;
    TRACEHANDLE _session = 0;
    TRACEHANDLE _trace = 0;
    std::string _session_name;
    std::vector<unsigned char> _properties;
    std::thread _worker;
    std::atomic<bool> _active{false};
    LARGE_INTEGER _frequency{};
    std::mutex _mutex;
    std::vector<LONGLONG> _timestamps;
    PresentMonMetrics _last_result{};
    bool _result_ready = false;
    bool _capture_pending = false;
    std::string _status = "";
    std::atomic<size_t> _dpc_events{0};
    std::atomic<size_t> _isr_events{0};
    std::atomic<size_t> _context_switches{0};
    std::atomic<size_t> _hard_faults{0};
    std::atomic<size_t> _disk_events{0};
    ULONG _events_lost = 0;
};

class SelfCompetitionQos {
public:
    SelfCompetitionQos()
    {
        _priority = GetPriorityClass(GetCurrentProcess());
        _throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        _throttling_known = GetProcessInformation(GetCurrentProcess(),
            ProcessPowerThrottling, &_throttling, sizeof(_throttling)) != FALSE;
    }
    ~SelfCompetitionQos() { set_background(false); }

    void set_background(bool background)
    {
        if (background == _background) return;
        if (background) {
            SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
            if (_throttling_known) {
                PROCESS_POWER_THROTTLING_STATE eco = _throttling;
                eco.ControlMask |= PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
                eco.StateMask |= PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
                SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling,
                                      &eco, sizeof(eco));
            }
        } else {
            if (_priority) SetPriorityClass(GetCurrentProcess(), _priority);
            if (_throttling_known)
                SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling,
                                      &_throttling, sizeof(_throttling));
        }
        _background = background;
    }

private:
    DWORD _priority = 0;
    PROCESS_POWER_THROTTLING_STATE _throttling{};
    bool _throttling_known = false;
    bool _background = false;
};

} // namespace

class TrayIcon
{
public:
    explicit TrayIcon(std::function<void()> on_windows_exit)
        : _on_windows_exit(std::move(on_windows_exit)),
          _wake(CreateEventW(nullptr, FALSE, FALSE, nullptr))
    {
        wake_event.store(_wake);
        _thread = std::thread([this]
        {
            message_loop();
        });
        while (!_ready.load())
        {
            Sleep(1);
        }
    }

    ~TrayIcon()
    {
        if (_window)
        {
            PostMessageW(_window, WM_CLOSE, 0, 0);
        }
        if (_thread.joinable())
        {
            _thread.join();
        }
        wake_event.store(nullptr);
        if (_wake)
        {
            CloseHandle(_wake);
        }
    }

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // Signalled by a tray command and whenever another window comes to front.
    HANDLE wake() const { return _wake; }
    bool show_requested() { return _show.exchange(false); }
    // Dialogs only look at the request; the screen that acts on it takes it.
    bool stop_pending() const { return _stop.load() || _quit.load(); }
    bool take_stop() { return _stop.exchange(false); }
    bool quit_requested() const { return _quit.load(); }

    void set_active(bool active)
    {
        _active.store(active);
        if (!_window)
        {
            return;
        }
        NOTIFYICONDATAW icon = icon_data();
        icon.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &icon);
    }

    void notify(const wchar_t* text) const
    {
        if (!_window)
        {
            return;
        }
        NOTIFYICONDATAW icon = icon_data();
        icon.uFlags = NIF_INFO;
        icon.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
        wcscpy_s(icon.szInfoTitle, L"Nebula");
        wcsncpy_s(icon.szInfo, text, _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &icon);
    }

    void remove() const
    {
        if (_window)
        {
            NOTIFYICONDATAW icon = icon_data();
            Shell_NotifyIconW(NIM_DELETE, &icon);
        }
    }

private:
    static constexpr UINT CALLBACK_MESSAGE = WM_APP + 7;
    static constexpr UINT SHOW_COMMAND = 101;
    static constexpr UINT STOP_COMMAND = 102;
    static constexpr UINT QUIT_COMMAND = 103;
    static inline std::atomic<HANDLE> wake_event{nullptr};

    static void CALLBACK on_front_window(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
    {
        const HANDLE event = wake_event.load();
        if (event)
        {
            SetEvent(event);
        }
    }

    NOTIFYICONDATAW icon_data() const
    {
        NOTIFYICONDATAW icon{};
        icon.cbSize = sizeof(icon);
        icon.hWnd = _window;
        icon.uID = 1;
        wcscpy_s(icon.szTip, _active.load() ? L"Nebula - session en cours" : L"Nebula - prêt");
        return icon;
    }

    void add_icon() const
    {
        NOTIFYICONDATAW icon = icon_data();
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        icon.uCallbackMessage = CALLBACK_MESSAGE;
        icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
        if (!icon.hIcon)
        {
            icon.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
        }
        Shell_NotifyIconW(NIM_ADD, &icon);
    }

    void show_menu()
    {
        const HMENU menu = CreatePopupMenu();
        if (!menu)
        {
            return;
        }
        AppendMenuW(menu, MF_STRING, SHOW_COMMAND, L"Ouvrir Nebula");
        if (_active.load())
        {
            AppendMenuW(menu, MF_STRING, STOP_COMMAND, L"Arrêter et restaurer");
        }
        AppendMenuW(menu, MF_STRING, QUIT_COMMAND, L"Quitter");
        POINT cursor{};
        GetCursorPos(&cursor);
        SetForegroundWindow(_window);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, cursor.x, cursor.y, 0, _window, nullptr);
        PostMessageW(_window, WM_NULL, 0, 0);
        DestroyMenu(menu);
    }

    void request(std::atomic<bool>& flag)
    {
        flag.store(true);
        SetEvent(_wake);
    }

    LRESULT handle(UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (message == _taskbar_created && message)
        {
            // Explorer restarted and forgot every icon.
            add_icon();
            return 0;
        }
        switch (message)
        {
        case CALLBACK_MESSAGE:
            if (lparam == WM_LBUTTONUP)
            {
                request(_show);
            }
            else if (lparam == WM_RBUTTONUP)
            {
                show_menu();
            }
            return 0;
        case WM_COMMAND:
            if (LOWORD(wparam) == SHOW_COMMAND)
            {
                request(_show);
            }
            else if (LOWORD(wparam) == STOP_COMMAND)
            {
                request(_stop);
            }
            else if (LOWORD(wparam) == QUIT_COMMAND)
            {
                request(_quit);
            }
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            // Only once Windows is really closing: another app may still cancel.
            if (wparam && _on_windows_exit)
            {
                _on_windows_exit();
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(_window);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(_window, message, wparam, lparam);
        }
    }

    static LRESULT CALLBACK window_proc(HWND window, UINT message,
                                        WPARAM wparam, LPARAM lparam)
    {
        if (message == WM_NCCREATE)
        {
            const auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
            SetWindowLongPtrW(window, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            return TRUE;
        }
        auto* tray = reinterpret_cast<TrayIcon*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!tray || !tray->_window)
        {
            return DefWindowProcW(window, message, wparam, lparam);
        }
        return tray->handle(message, wparam, lparam);
    }

    void message_loop()
    {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSW klass{};
        klass.lpfnWndProc = window_proc;
        klass.hInstance = instance;
        klass.lpszClassName = L"NebulaOptimizerTray";
        RegisterClassW(&klass);
        _taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
        const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, klass.lpszClassName,
            L"Nebula", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
        _window = window;
        if (!window)
        {
            _ready.store(true);
            UnregisterClassW(klass.lpszClassName, instance);
            return;
        }
        // Nebula runs as administrator, which blocks this message by default.
        ChangeWindowMessageFilterEx(window, _taskbar_created, MSGFLT_ALLOW, nullptr);
        add_icon();
        const HWINEVENTHOOK hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND,
            EVENT_SYSTEM_FOREGROUND, nullptr, on_front_window, 0, 0, WINEVENT_OUTOFCONTEXT);
        _ready.store(true);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (hook)
        {
            UnhookWinEvent(hook);
        }
        remove();
        UnregisterClassW(klass.lpszClassName, instance);
    }

    std::function<void()> _on_windows_exit;
    HANDLE _wake;
    std::atomic<HWND> _window{nullptr};
    UINT _taskbar_created = 0;
    std::atomic<bool> _show{false};
    std::atomic<bool> _stop{false};
    std::atomic<bool> _quit{false};
    std::atomic<bool> _active{false};
    std::atomic<bool> _ready{false};
    std::thread _thread;
};

Tui::Tui()
    : _is_running(true), _current_screen(STARTUP)
{
    current_tui = this;
    init();
    show_notice("NEBULA", "Analyse de vos réglages…");
    _tray = std::make_unique<TrayIcon>([this]
    {
        shutdown(false);
    });
    select_default_profile();
    if (!_selected_profile_path.empty())
    {
        _optimizer.scan_saved(_selected_profile_path);
    }
    if (!_optimizer.restoration_status().empty())
    {
        set_home_message(french(_optimizer.restoration_status()),
                         _optimizer.recovery_blocked() ? Tone::Bad : Tone::Good);
    }
}

Tui::~Tui()
{
    {
        const std::lock_guard<std::mutex> lock(_session_mutex);
        _shutting_down.store(true);
        _optimizer.restore();
    }
    restore_console();
    {
        const std::lock_guard<std::mutex> finished(_shutdown_mutex);
    }
    // Not under the lock: the tray thread may still need it to finish.
    _tray.reset();
    current_tui = nullptr;
}

void Tui::emergency_restore()
{
    shutdown(true);
}

void Tui::shutdown(bool notify)
{
    const std::lock_guard<std::mutex> whole(_shutdown_mutex);
    _shutting_down.store(true);
    Optimizer::begin_shutdown();
    bool restored = false;
    {
        const std::lock_guard<std::mutex> lock(_session_mutex);
        const bool was_active = _optimizer.is_optimized();
        _optimizer.restore();
        restored = was_active && _optimizer.restoration_succeeded();
    }
    restore_console();
    if (!notify || !_tray)
    {
        return;
    }
    if (restored && !_restore_notice_sent.exchange(true))
    {
        _tray->notify(L"Vos réglages d'origine sont remis.");
        Sleep(1000);
    }
    _tray->remove();
}

void Tui::init()
{
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    _original_output_page = GetConsoleOutputCP();
    _original_input_page = GetConsoleCP();
    GetConsoleTitleW(_original_title, 256);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    SetConsoleTitleW(L"Nebula Optimizer");

    const HWND window = GetConsoleWindow();
    const bool classic = window && !stand_in_window(window) && IsWindowVisible(window);
    _theme.fine_glyphs = !classic;
    _output_mode_known = output != INVALID_HANDLE_VALUE &&
                         GetConsoleMode(output, &_original_output_mode);
    if (_output_mode_known)
    {
        // Only the classic console owns its font. Windows Terminal keeps the
        // font chosen by the user.
        if (classic)
        {
            CONSOLE_FONT_INFOEX original{};
            original.cbSize = sizeof(original);
            if (GetCurrentConsoleFontEx(output, FALSE, &original) &&
                ((original.FontFamily & TMPF_TRUETYPE) == 0 ||
                 original.FaceName[0] == L'\0' ||
                 _wcsicmp(original.FaceName, L"Terminal") == 0 ||
                 _wcsicmp(original.FaceName, L"__DefaultTTFont__") == 0 ||
                 ((_wcsicmp(original.FaceName, L"Consolas") == 0 ||
                   _wcsicmp(original.FaceName, L"Lucida Console") == 0) &&
                  original.dwFontSize.Y < 18)))
            {
                CONSOLE_FONT_INFOEX desired = original;
                desired.dwFontSize = {0, 18};
                desired.FontFamily = FF_MODERN | TMPF_VECTOR | TMPF_TRUETYPE;
                desired.FontWeight = FW_NORMAL;
                wcscpy_s(desired.FaceName, L"Consolas");
                if (SetCurrentConsoleFontEx(output, FALSE, &desired))
                {
                    CONSOLE_FONT_INFOEX verified{};
                    verified.cbSize = sizeof(verified);
                    if (GetCurrentConsoleFontEx(output, FALSE, &verified) &&
                        _wcsicmp(verified.FaceName, L"Consolas") == 0)
                    {
                        _original_console_font = original;
                        _applied_console_font = verified;
                        _console_font_changed = true;
                    }
                    else
                    {
                        SetCurrentConsoleFontEx(output, FALSE, &original);
                    }
                }
            }
        }
        SetConsoleMode(output, _original_output_mode | ENABLE_PROCESSED_OUTPUT |
                               ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    _input_mode_known = input != INVALID_HANDLE_VALUE &&
                        GetConsoleMode(input, &_original_input_mode);
    if (_input_mode_known)
    {
        // Text selection by click would freeze the app until a key is pressed.
        SetConsoleMode(input, (_original_input_mode | ENABLE_EXTENDED_FLAGS |
                               ENABLE_WINDOW_INPUT | ENABLE_PROCESSED_INPUT) &
                              ~(ENABLE_QUICK_EDIT_MODE | ENABLE_MOUSE_INPUT));
    }
    // 24-bit colour exists since Windows 10 1703. NEBULA_16_COLORS forces the
    // plain palette for a terminal that shows wrong colours.
    _theme.truecolor = GetEnvironmentVariableW(L"NEBULA_16_COLORS", nullptr, 0) == 0;
    _console_restored.store(false);
    // Separate screen: the shell text the user had comes back on exit.
    write_console("\033[?1049h\033[?25l\033[2J");
}

void Tui::restore_console()
{
    if (_console_restored.exchange(true))
    {
        return;
    }
    write_console("\033[?2026l\033[0m\033[?25h\033[?1049l");
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (_console_font_changed)
    {
        // A font the user picked in the meantime stays.
        CONSOLE_FONT_INFOEX current{};
        current.cbSize = sizeof(current);
        if (GetCurrentConsoleFontEx(output, FALSE, &current) &&
            _wcsicmp(current.FaceName, _applied_console_font.FaceName) == 0 &&
            current.dwFontSize.Y == _applied_console_font.dwFontSize.Y)
        {
            SetCurrentConsoleFontEx(output, FALSE, &_original_console_font);
        }
    }
    if (_output_mode_known)
    {
        SetConsoleMode(output, _original_output_mode);
    }
    if (_input_mode_known)
    {
        SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),
                       _original_input_mode | ENABLE_EXTENDED_FLAGS);
    }
    if (_original_output_page)
    {
        SetConsoleOutputCP(_original_output_page);
    }
    if (_original_input_page)
    {
        SetConsoleCP(_original_input_page);
    }
    SetConsoleTitleW(_original_title);
}

void Tui::present(const Render::Frame& frame)
{
    if (_shutting_down.load())
    {
        return;
    }
    const COORD size = console_size();
    if (size.X != _drawn_size.X || size.Y != _drawn_size.Y)
    {
        _previous_lines.clear();
        _drawn_size = size;
    }
    const std::string bytes = Render::frame_bytes(_previous_lines, frame.lines, size.X, size.Y);
    if (!bytes.empty())
    {
        write_console(bytes);
    }
    _previous_lines = frame.lines;
}

void Tui::invalidate()
{
    _previous_lines.clear();
}

bool Tui::size_changed() const
{
    const COORD size = console_size();
    return size.X != _drawn_size.X || size.Y != _drawn_size.Y;
}

void Tui::show_notice(const std::string& title, const std::string& text)
{
    ListView view;
    view.title = title;
    view.body = {text};
    view.hints.clear();
    size_t scroll = 0;
    const COORD size = console_size();
    present(Render::render_list(view, 0, scroll, size.X, size.Y, _theme));
}

bool Tui::start_session(const std::string& path, bool launch_if_missing)
{
    const std::lock_guard<std::mutex> lock(_session_mutex);
    return !_shutting_down.load() && _optimizer.optimize(path, launch_if_missing);
}

bool Tui::refresh_session(const std::string& path)
{
    const std::lock_guard<std::mutex> lock(_session_mutex);
    return !_shutting_down.load() && _optimizer.refresh_session(path);
}

void Tui::set_home_message(const std::string& text, Tone tone)
{
    _home_message = text;
    _home_tone = tone;
}

void Tui::hide_window()
{
    const HWND window = GetConsoleWindow();
    if (!window)
    {
        return;
    }
    if (!_hide_explained)
    {
        _hide_explained = true;
        _tray->notify(L"Nebula reste ouvert ici. Cliquez sur l'icône pour le rouvrir.");
    }
    ShowWindow(window, stand_in_window(window) ? SW_MINIMIZE : SW_HIDE);
}

void Tui::show_window()
{
    const HWND window = GetConsoleWindow();
    if (!window)
    {
        return;
    }
    if (!stand_in_window(window))
    {
        ShowWindow(window, SW_SHOW);
    }
    ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
}

std::string Tui::read_input(const std::string& title, const std::string& help,
                            const std::string& prompt)
{
    invalidate();
    show_notice(title, help);
    // The prompt replaces the footer line, right under the card.
    write_console("\033[" + std::to_string(_previous_lines.size()) + ";3H\033[K" +
                  _theme.color(Tone::Accent) + prompt + Render::RESET_STYLE + " \033[?25h");
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    const bool mode_known = GetConsoleMode(input, &mode) != FALSE;
    if (mode_known)
    {
        SetConsoleMode(input, ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT |
                              ENABLE_PROCESSED_INPUT | ENABLE_EXTENDED_FLAGS);
    }
    drop_queued_input();
    std::vector<wchar_t> text(4096);
    DWORD read = 0;
    if (!ReadConsoleW(input, text.data(), static_cast<DWORD>(text.size()), &read, nullptr))
    {
        read = 0;
    }
    if (mode_known && !_console_restored.load())
    {
        SetConsoleMode(input, mode);
    }
    if (!_console_restored.load())
    {
        write_console("\033[?25l");
    }
    invalidate();
    std::wstring value(text.data(), read);
    while (!value.empty() && (value.back() == L'\r' || value.back() == L'\n'))
    {
        value.pop_back();
    }
    return unquoted(narrow(value));
}

int Tui::select_list(const ListView& view, size_t initial)
{
    size_t cursor = view.items.empty() ? 0 : (std::min)(initial, view.items.size() - 1);
    size_t scroll = 0;
    bool redraw = true;
    ULONGLONG next_game_check = 0;
    while (true)
    {
        if (_shutting_down.load() || _tray->stop_pending())
        {
            return -1;
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= next_game_check)
        {
            next_game_check = now + 1000;
            if ((_optimizer.has_game_process() || _optimizer.is_waiting_for_game()) &&
                !_optimizer.is_game_running())
            {
                return -1;
            }
        }
        if (_dialog_tick)
        {
            _dialog_tick();
        }
        if (_tray->show_requested())
        {
            show_window();
        }
        const bool hidden = window_hidden();
        if (!hidden && (redraw || size_changed()))
        {
            const COORD size = console_size();
            present(Render::render_list(view, cursor, scroll, size.X, size.Y, _theme));
            redraw = false;
        }
        wait_for_any({GetStdHandle(STD_INPUT_HANDLE), _tray->wake()}, hidden ? 1000 : 250);
        InputEvent event;
        while (next_input(event))
        {
            if (event.kind != InputEvent::Kind::Key)
            {
                continue;
            }
            const wchar_t letter = event.character;
            if (event.key == VK_UP || letter == L'k')
            {
                cursor = move_tweak_cursor(cursor, -1, view.items.size());
                redraw = true;
            }
            else if (event.key == VK_DOWN || letter == L'j')
            {
                cursor = move_tweak_cursor(cursor, 1, view.items.size());
                redraw = true;
            }
            else if (event.key == VK_RETURN || event.key == VK_RIGHT || letter == L'l')
            {
                return view.items.empty() ? -1 : static_cast<int>(cursor);
            }
            else if (event.key == VK_ESCAPE || event.key == VK_BACK ||
                     event.key == VK_LEFT || letter == L'h')
            {
                return -1;
            }
        }
    }
}

int Tui::select_menu(const std::string& heading, const std::vector<std::string>& options,
                     size_t initial, const std::string& body)
{
    ListView view;
    view.title = heading;
    if (!body.empty())
    {
        view.body = {body};
    }
    for (const auto& option : options)
    {
        view.items.push_back({option, "", Tone::Muted, ""});
    }
    return select_list(view, initial);
}

bool Tui::confirm_display_mode()
{
    Tui* const tui = current_tui;
    if (!tui)
    {
        return false;
    }
    bool keep = false;
    size_t scroll = 0;
    const ULONGLONG deadline = GetTickCount64() + 15000;
    drop_queued_input();
    while (GetTickCount64() < deadline && !tui->_shutting_down.load())
    {
        ListView view;
        view.title = "Garder cet affichage ?";
        view.body = {"Sans réponse, l'écran revient comme avant dans " +
                     std::to_string((deadline - GetTickCount64() + 999) / 1000) + " s."};
        view.items = {{"Revenir comme avant", "", Tone::Muted, ""},
                      {"Garder", "", Tone::Muted, ""}};
        const COORD size = console_size();
        tui->present(Render::render_list(view, keep ? 1 : 0, scroll, size.X, size.Y,
                                         tui->_theme));
        wait_for_any({GetStdHandle(STD_INPUT_HANDLE)}, 250);
        InputEvent event;
        while (next_input(event))
        {
            if (event.kind != InputEvent::Kind::Key)
            {
                continue;
            }
            if (event.key == VK_DOWN || event.character == L'j')
            {
                keep = true;
            }
            else if (event.key == VK_UP || event.character == L'k')
            {
                keep = false;
            }
            else if (event.key == VK_RETURN)
            {
                return keep;
            }
            else if (event.key == VK_ESCAPE)
            {
                return false;
            }
        }
    }
    return false;
}

void Tui::select_default_profile()
{
    const std::vector<std::string> profiles = get_profiles_list();
    if (profiles.empty())
    {
        _selected_profile.clear();
        _selected_profile_path.clear();
        return;
    }
    if (_selected_profile.empty() ||
        std::find(profiles.begin(), profiles.end(), _selected_profile) == profiles.end())
    {
        _selected_profile = profiles.front();
    }
    _selected_profile_path = load_profile_game_path(_selected_profile);
}

bool Tui::ensure_scan(const std::string& path)
{
    if (_optimizer.has_baseline_scan(path))
    {
        return true;
    }
    const int choice = select_menu("Analyser ce PC d'abord ?",
        {"Analyser maintenant", "Continuer sans analyse", "Annuler"}, 0,
        "Nebula repère ce qui est déjà optimisé, pour ne pas y toucher.");
    if (choice < 0 || choice == 2)
    {
        return false;
    }
    if (choice == 0)
    {
        show_notice("Analyse", "Analyse en cours…");
        if (!_optimizer.scan_saved(path))
        {
            set_home_message("Analyse impossible : " + french(_optimizer.saved_error()),
                             Tone::Bad);
            return false;
        }
    }
    return true;
}

void Tui::startup_screen()
{
    enum class Action { Retry, Play, Windows, Scan, Latency, Mouse, Profiles, Exit };
    std::vector<Action> actions;
    Render::HomeView view;
    const auto load = [&]()
    {
        const auto settings = _optimizer.tweak_settings();
        const bool blocked = _optimizer.recovery_blocked();
        const bool no_profile = _selected_profile.empty();
        view.profile = no_profile ? "Aucun profil" : _selected_profile;
        view.state = blocked ? "À restaurer" : no_profile ? "Profil à créer" : "Prêt";
        view.state_tone = blocked ? Tone::Bad : no_profile ? Tone::Warn : Tone::Good;
        view.total = settings.size();
        view.already = view_counts(settings, false).already;
        view.chosen = static_cast<size_t>(std::count_if(settings.begin(), settings.end(),
            [](const Optimizer::TweakSetting& setting)
            {
                return setting.enabled;
            }));
        view.items.clear();
        actions.clear();
        const auto add = [&](Action action, const char* label, const char* detail)
        {
            actions.push_back(action);
            view.items.push_back({label, "", Tone::Muted, detail});
        };
        if (blocked)
        {
            add(Action::Retry, "Réessayer la restauration", "Remet vos réglages d'origine");
        }
        add(Action::Play, no_profile ? "Créer un profil" : "Optimiser et jouer",
            no_profile ? "Choisissez votre jeu" : "Applique vos réglages, puis lance le jeu");
        add(Action::Windows, "Optimiser Windows seul", "Sans lancer de jeu");
        add(Action::Scan, "Analyser ce PC", "Repère ce qui est déjà optimisé");
        add(Action::Latency, "Bilan latence", "Vérifie sans rien changer");
        add(Action::Mouse, "Test souris", "Mesure la régularité et les clics");
        add(Action::Profiles, "Profils", "Changer de jeu");
        add(Action::Exit, "Quitter", "");
        _home_cursor = (std::min)(_home_cursor, actions.size() - 1);
    };
    const auto run = [&](Action action)
    {
        const bool blocked = _optimizer.recovery_blocked();
        const bool needs_recovery = blocked && (action == Action::Windows ||
            action == Action::Scan || (action == Action::Play && !_selected_profile.empty()));
        if (needs_recovery)
        {
            set_home_message("Remettez d'abord vos réglages : Réessayer la restauration.",
                             Tone::Bad);
            return false;
        }
        _home_message.clear();
        switch (action)
        {
        case Action::Retry:
            show_notice("Restauration", "Restauration en cours…");
            _optimizer.retry_recovery();
            set_home_message(_optimizer.recovery_blocked() ?
                "Restauration impossible : " + french(_optimizer.restoration_status()) :
                "Restauration terminée",
                _optimizer.recovery_blocked() ? Tone::Bad : Tone::Good);
            return false;
        case Action::Play:
            if (_selected_profile.empty())
            {
                _current_screen = CREATE_PROFILE;
                return true;
            }
            if (!ensure_scan(_selected_profile_path))
            {
                return false;
            }
            _launch_path = _selected_profile_path;
            _attach_only = false;
            _current_screen = LAUNCH_GAME;
            return true;
        case Action::Windows:
            if (!ensure_scan(""))
            {
                return false;
            }
            _launch_path.clear();
            _attach_only = false;
            _current_screen = LAUNCH_GAME;
            return true;
        case Action::Scan:
            show_notice("Analyse", "Analyse en cours…");
            if (_optimizer.scan_saved(_selected_profile_path))
            {
                const size_t already = view_counts(_optimizer.tweak_settings(), false).already;
                set_home_message("Analyse terminée : " + std::to_string(already) +
                    " réglages déjà optimisés, Nebula n'y touchera pas.", Tone::Good);
            }
            else
            {
                set_home_message("Analyse impossible : " + french(_optimizer.saved_error()),
                                 Tone::Bad);
            }
            return false;
        case Action::Latency:
            latency_screen();
            return false;
        case Action::Mouse:
            mouse_test_screen();
            return false;
        case Action::Profiles:
            _current_screen = PROFILE_SELECT;
            return true;
        case Action::Exit:
            _current_screen = EXIT;
            return true;
        }
        return false;
    };

    load();
    size_t scroll = 0;
    bool redraw = true;
    ULONGLONG next_scan = 0;
    bool deferred = false;
    while (_is_running)
    {
        if (_shutting_down.load() || _tray->quit_requested())
        {
            _current_screen = EXIT;
            return;
        }
        _tray->take_stop();
        if (_tray->show_requested())
        {
            show_window();
        }
        const bool hidden = window_hidden();
        if (!hidden && (redraw || size_changed()))
        {
            view.message = _home_message;
            view.message_tone = _home_tone;
            const COORD size = console_size();
            present(Render::render_home(view, _home_cursor, scroll, size.X, size.Y, _theme));
            redraw = false;
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= next_scan)
        {
            // Some values can only go back once the game is closed.
            const bool waiting = !_optimizer.settle_deferred();
            if (deferred && !waiting)
            {
                set_home_message(french(_optimizer.restoration_status()),
                                 _optimizer.recovery_blocked() ? Tone::Bad : Tone::Good);
                load();
                redraw = true;
            }
            deferred = waiting;
        }
        if (!_optimizer.recovery_blocked() && !_selected_profile_path.empty() &&
            now >= next_scan)
        {
            if (!_optimizer.is_game_active(_selected_profile_path))
            {
                _suppress_auto_attach = false;
            }
            else if (!_suppress_auto_attach)
            {
                if (_optimizer.has_baseline_scan(_selected_profile_path))
                {
                    _home_message.clear();
                    _launch_path = _selected_profile_path;
                    _attach_only = true;
                    _current_screen = LAUNCH_GAME;
                    return;
                }
                const std::string text = "Jeu détecté : lancez Analyser ce PC une première fois.";
                redraw = redraw || _home_message != text;
                set_home_message(text, Tone::Warn);
            }
        }
        if (now >= next_scan)
        {
            next_scan = now + 2500;
        }
        if (redraw && !hidden)
        {
            continue;
        }
        wait_for_any({GetStdHandle(STD_INPUT_HANDLE), _tray->wake()}, hidden ? 2500 : 250);
        InputEvent event;
        while (next_input(event))
        {
            if (event.kind != InputEvent::Kind::Key)
            {
                continue;
            }
            const wchar_t letter = event.character;
            if (event.key == VK_UP || letter == L'k')
            {
                _home_cursor = move_tweak_cursor(_home_cursor, -1, actions.size());
                redraw = true;
            }
            else if (event.key == VK_DOWN || letter == L'j')
            {
                _home_cursor = move_tweak_cursor(_home_cursor, 1, actions.size());
                redraw = true;
            }
            else if (letter == L'm')
            {
                hide_window();
            }
            else if (event.key == VK_RETURN || event.key == VK_RIGHT || letter == L'l')
            {
                if (run(actions[_home_cursor]))
                {
                    return;
                }
                drop_queued_input();
                load();
                redraw = true;
            }
        }
    }
}

void Tui::latency_screen()
{
    show_notice("Bilan latence", "Analyse en cours…");
    const std::vector<LatencyCheck::Item> items = LatencyCheck::run();
    drop_queued_input();
    ListView view;
    view.title = "Bilan latence";
    view.max_width = 100;
    view.hints = {{"↑↓", "Choisir"}, {"Échap", "Retour"}};
    size_t improve = 0;
    for (const auto& item : items)
    {
        const bool good = item.verdict == LatencyCheck::Verdict::Good;
        const bool better = item.verdict == LatencyCheck::Verdict::Improve;
        improve += better ? 1 : 0;
        const std::string verdict = good ? "Bon" : better ? "À améliorer" : "À vérifier";
        view.items.push_back({item.label, verdict,
            good ? Tone::Good : better ? Tone::Warn : Tone::Muted,
            (item.value.empty() ? "" : item.value + ". ") + item.advice});
    }
    view.body = {items.empty() ? "Aucune information disponible sur ce PC." :
        "Rien n'est modifié ici. " + (improve ? std::to_string(improve) +
        (improve > 1 ? " points à améliorer." : " point à améliorer.") :
        std::string("Aucun point à améliorer trouvé."))};
    select_list(view);
}

void Tui::mouse_test_screen()
{
    while (!_shutting_down.load())
    {
        show_notice("Test souris",
            "Bougez la souris et cliquez dans la fenêtre de test. Échap pour finir.");
        const InputTest::Result result = InputTest::run();
        drop_queued_input();
        ListView view;
        view.title = "Test souris";
        if (!result.error.empty())
        {
            view.body = {"Test impossible : " + result.error};
        }
        else if (!result.measured && !result.clicks)
        {
            view.body = {"Pas assez de mouvement pour mesurer la souris."};
        }
        else
        {
            if (result.measured)
            {
                std::ostringstream interval;
                interval << std::fixed << std::setprecision(2) << result.interval_p99_ms;
                view.body.push_back("Fréquence de la souris : " +
                                    std::to_string(result.polling_hz) + " Hz");
                view.body.push_back("99 % des signaux espacés de moins de " +
                                    interval.str() + " ms");
            }
            view.body.push_back("Clics : " + std::to_string(result.clicks));
            view.body.push_back("Doubles clics suspects : " +
                                std::to_string(result.suspicious_double_clicks));
            if (result.suspicious_double_clicks)
            {
                view.body.push_back("Un bouton usé peut envoyer deux clics pour un seul appui.");
            }
        }
        view.body.push_back("Ce test mesure l'écart entre les signaux reçus par Windows, "
                            "pas le délai réel d'un clic.");
        view.items = {{"Retour", "", Tone::Muted, ""}, {"Refaire le test", "", Tone::Muted, ""}};
        if (select_list(view) != 1)
        {
            return;
        }
    }
}

bool Tui::background_apps_screen()
{
    bool added = false;
    while (true)
    {
        if (_tray->stop_pending() || _shutting_down.load() ||
            ((_optimizer.has_game_process() || _optimizer.is_waiting_for_game()) &&
             !_optimizer.is_game_running()))
        {
            return added;
        }
        const auto& selected = _background_apps.selected();
        ListView view;
        view.title = "Applis à fermer au lancement";
        view.body = {"Nebula leur demande de se fermer normalement. "
                     "Elles ne sont pas relancées ensuite."};
        for (const auto& path : selected)
        {
            const auto offset = path.find_last_of("\\/");
            view.items.push_back({path.substr(offset == std::string::npos ? 0 : offset + 1),
                                  "Choisie", Tone::Good, ""});
        }
        view.items.push_back({"Ajouter une appli ouverte", "", Tone::Muted, ""});
        view.items.push_back({"Ajouter un fichier .exe", "", Tone::Muted, ""});
        view.items.push_back({"Retour", "", Tone::Muted, ""});
        const int choice = select_list(view, selected.size());
        if (choice < 0 || static_cast<size_t>(choice) == view.items.size() - 1)
        {
            return added;
        }
        const size_t picked = static_cast<size_t>(choice);
        if (picked < selected.size())
        {
            if (select_menu("Retirer " + view.items[picked].label + " ?",
                            {"Garder", "Retirer"}) == 1)
            {
                _background_apps.remove(picked);
            }
            continue;
        }
        bool okay = true;
        if (picked == selected.size())
        {
            show_notice(view.title, "Recherche des applis ouvertes…");
            const auto running = _background_apps.running();
            ListView open;
            open.title = "Applis ouvertes";
            for (const auto& app : running)
            {
                open.items.push_back({app.name, std::to_string(
                    app.working_set_bytes / (1024 * 1024)) + " Mo", Tone::Muted, ""});
            }
            open.items.push_back({"Retour", "", Tone::Muted, ""});
            const int app = select_list(open);
            if (app < 0 || static_cast<size_t>(app) >= running.size())
            {
                continue;
            }
            okay = _background_apps.add(running[static_cast<size_t>(app)].path);
        }
        else
        {
            const std::string path = read_input("Ajouter un fichier .exe",
                "Glissez le fichier dans cette fenêtre, puis Entrée. Laissez vide pour annuler.",
                "Fichier :");
            if (path.empty())
            {
                continue;
            }
            okay = _background_apps.add(path);
        }
        added = added || okay;
        if (!okay)
        {
            select_menu("Appli non ajoutée", {"Retour"}, 0,
                "Elle est introuvable, déjà choisie, ou protégée par Windows ou l'anti-triche.");
        }
    }
}

void Tui::profiles_screen()
{
    const std::vector<std::string> profiles = get_profiles_list();
    ListView view;
    view.title = "Profils";
    size_t initial = 0;
    for (size_t index = 0; index < profiles.size(); ++index)
    {
        const bool active = profiles[index] == _selected_profile;
        initial = active ? index : initial;
        view.items.push_back({profiles[index], active ? "Actif" : "", Tone::Good, ""});
    }
    view.items.push_back({"Nouveau profil", "", Tone::Muted, ""});
    if (!profiles.empty())
    {
        view.items.push_back({"Supprimer un profil", "", Tone::Muted, ""});
    }
    view.items.push_back({"Retour", "", Tone::Muted, ""});
    const int choice = select_list(view, initial);
    if (choice < 0 || static_cast<size_t>(choice) == view.items.size() - 1)
    {
        _current_screen = STARTUP;
    }
    else if (static_cast<size_t>(choice) == profiles.size())
    {
        _current_screen = CREATE_PROFILE;
    }
    else if (static_cast<size_t>(choice) > profiles.size())
    {
        delete_profile_flow();
    }
    else
    {
        _selected_profile = profiles[static_cast<size_t>(choice)];
        _selected_profile_path = load_profile_game_path(_selected_profile);
        _suppress_auto_attach = false;
        _current_screen = STARTUP;
    }
}

void Tui::create_profile_screen()
{
    _current_screen = STARTUP;
    const std::string name = read_input("Nouveau profil",
        "Donnez un nom au profil. Laissez vide pour annuler.", "Nom :");
    if (name.empty() || _shutting_down.load())
    {
        return;
    }
    const std::string path = read_input("Nouveau profil",
        "Glissez le fichier .exe du jeu dans cette fenêtre, puis Entrée. "
        "Laissez vide pour annuler.", "Jeu :");
    if (path.empty() || _shutting_down.load())
    {
        return;
    }
    bool valid = false;
    try
    {
        std::error_code error;
        const std::filesystem::path file(path);
        valid = std::filesystem::is_regular_file(file, error) && !error &&
                _wcsicmp(file.extension().wstring().c_str(), L".exe") == 0;
    }
    catch (const std::exception&)
    {
        valid = false;
    }
    if (!valid)
    {
        if (select_menu("Fichier non valide", {"Réessayer", "Annuler"}, 0,
                "Choisissez le fichier .exe du jeu, pas un raccourci.") == 0)
        {
            _current_screen = CREATE_PROFILE;
        }
        return;
    }
    if (!create_profile(name, path))
    {
        set_home_message("Profil non créé : ce nom existe peut-être déjà.", Tone::Bad);
        return;
    }
    _selected_profile = name;
    _selected_profile_path = path;
    set_home_message("Profil créé.", Tone::Good);
}

void Tui::delete_profile_flow()
{
    _current_screen = PROFILE_SELECT;
    const std::vector<std::string> profiles = get_profiles_list();
    std::vector<std::string> options(profiles.begin(), profiles.end());
    options.push_back("Retour");
    const int choice = select_menu("Supprimer un profil", options);
    if (choice < 0 || static_cast<size_t>(choice) >= profiles.size())
    {
        return;
    }
    const auto& name = profiles[static_cast<size_t>(choice)];
    if (select_menu("Supprimer " + name + " ?", {"Garder", "Supprimer"}, 0,
                    "Le jeu n'est pas supprimé.") == 1 && delete_profile(name))
    {
        if (_selected_profile == name)
        {
            _selected_profile.clear();
        }
        select_default_profile();
    }
}

void Tui::launch_current_mode()
{
    show_notice(_launch_path.empty() ? "Optimisation de Windows" : "Optimisation et lancement",
                "Application de vos réglages…");
    if (start_session(_launch_path, !_attach_only))
    {
        _closed_apps_summary = {};
        if (!_background_apps.selected().empty())
        {
            show_notice("Optimisation", "Fermeture des applis choisies…");
            _closed_apps_summary = _background_apps.close_selected(_launch_path);
        }
        _restore_notice_sent.store(false);
        drop_queued_input();
        _current_screen = OPTIMIZATION_MONITOR;
        return;
    }
    set_home_message("Session non démarrée : " + french(_optimizer.last_error()), Tone::Bad);
    // Without this, a game that cannot be attached would be retried forever.
    _suppress_auto_attach = _attach_only;
    _current_screen = STARTUP;
}

void Tui::optimization_monitor_screen()
{
    const int original_thread_priority = GetThreadPriority(GetCurrentThread());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD input_mode = 0;
    const bool mouse_enabled = GetConsoleMode(input, &input_mode) &&
        SetConsoleMode(input, input_mode | ENABLE_MOUSE_INPUT | ENABLE_EXTENDED_FLAGS);
    TrayIcon& tray = *_tray;
    tray.set_active(true);
    NativeLatencyCapture latency;
    SelfCompetitionQos self_qos;
    GpuMonitor gpu;
    _dialog_tick = [&latency]()
    {
        latency.poll();
    };

    enum class BenchmarkStage
    {
        Idle, BaselineWarmup, BaselineCapture, OptimizedWarmup, OptimizedCapture
    };
    constexpr size_t BENCHMARK_RUNS = 5;
    BenchmarkStage benchmark_stage = BenchmarkStage::Idle;
    ULONGLONG benchmark_deadline = 0;
    DWORD benchmark_pid = 0;
    size_t benchmark_run = 0;
    std::vector<PresentMonMetrics> benchmark_before, benchmark_after;
    std::string benchmark_status;

    const ULONGLONG started = GetTickCount64();
    bool active = true;
    bool game_ended = false;
    std::string session_error;
    size_t category = 0;
    size_t cursor = 0;
    size_t scroll = 0;
    std::string message;
    Tone message_tone = Tone::Warn;
    ULONGLONG message_until = 0;
    ULONGLONG value_deadline = 0;
    Render::Frame frame;
    Render::SessionView view;

    ULONGLONG previous_idle = 0;
    ULONGLONG previous_total = 0;
    ULONGLONG last_sample = 0;
    ULONGLONG last_gpu_sample = 0;

    std::vector<Optimizer::TweakSetting> settings = _optimizer.tweak_settings();
    bool waiting = false;
    DWORD game_pid = 0;
    HANDLE game = nullptr;
    DWORD game_handle_pid = 0;

    const auto say = [&](const std::string& text, Tone tone = Tone::Warn)
    {
        message = text;
        message_tone = tone;
        message_until = GetTickCount64() + 5000;
    };
    const auto busy = [&]()
    {
        return benchmark_stage != BenchmarkStage::Idle;
    };
    const auto current_rows = [&]()
    {
        std::vector<size_t> rows;
        if (category == SAVED_TAB)
        {
            for (size_t index = 0; index < settings.size(); ++index)
            {
                if (settings[index].durable.saved)
                {
                    rows.push_back(index);
                }
            }
            return rows;
        }
        rows = tweaks_in_category(settings, TWEAK_CATEGORIES[category]);
        if (category == APPS_TAB)
        {
            rows.insert(rows.begin(), CLOSE_APPS_ROW);
        }
        return rows;
    };
    const auto select_category = [&](size_t next)
    {
        category = next;
        cursor = 0;
        scroll = 0;
    };

    const auto draw = [&](bool paused)
    {
        const std::vector<size_t> rows = current_rows();
        cursor = move_tweak_cursor(cursor, 0, rows.size());
        const ViewCounts counts = view_counts(settings);
        const ULONGLONG seconds = (GetTickCount64() - started) / 1000;
        std::ostringstream uptime;
        uptime << std::setfill('0') << std::setw(2) << seconds / 3600 << ":"
               << std::setw(2) << (seconds / 60) % 60 << ":" << std::setw(2) << seconds % 60;
        view.uptime = paused ? "Affichage en pause pendant le jeu" : uptime.str();
        view.status = waiting ? "En attente du jeu" : game_pid || busy() ? "Jeu en cours" :
                      "Windows optimisé";
        view.status_tone = waiting ? Tone::Warn : Tone::Good;
        view.active = counts.applied + counts.already;
        view.failed = counts.failed;
        view.total = settings.size();
        view.tab = category;
        view.saved_tab = category == SAVED_TAB;
        view.tabs.clear();
        for (size_t index = 0; index < std::size(TWEAK_TABS); ++index)
        {
            Render::SessionTab tab{TWEAK_TABS[index], 0, 0, index == SAVED_TAB};
            for (const auto& setting : settings)
            {
                const bool inside = index == SAVED_TAB ? setting.durable.saved :
                                    setting.category == TWEAK_CATEGORIES[index];
                const ViewState state = view_state(setting);
                tab.total += inside ? 1 : 0;
                tab.active += inside && (tab.count_only || state == ViewState::Applied ||
                                         state == ViewState::Already) ? 1 : 0;
            }
            view.tabs.push_back(tab);
        }
        view.rows.clear();
        for (size_t index : rows)
        {
            Render::SessionRow row;
            if (index == CLOSE_APPS_ROW)
            {
                const size_t count = _background_apps.selected().size();
                row.label = "Applis à fermer au lancement";
                row.state = count ? std::to_string(count) + (count > 1 ? " choisies" : " choisie") :
                                    "Aucune";
                row.action = true;
            }
            else
            {
                const auto& setting = settings[index];
                row.label = tweak_label(index);
                row.value = setting.adjustable ? setting.value : "";
                row.kind = view_state(setting);
                row.state = view.saved_tab && !setting.durable.drift ? "Gardé" :
                            state_text(setting);
                row.saved = setting.durable.saved;
            }
            view.rows.push_back(row);
        }
        view.empty_text = view.saved_tab ?
            "Rien de gardé. Appuyez sur S sur un réglage actif." : "";
        view.description = rows.empty() ? "" : rows[cursor] == CLOSE_APPS_ROW ?
            "Entrée pour choisir les applis que Nebula ferme avant de jouer." :
            describe(settings[rows[cursor]], rows[cursor]);
        view.measure = !benchmark_status.empty() ? benchmark_status : latency.status();
        const auto& apps = _closed_apps_summary;
        view.apps = !apps.closed && !apps.skipped && !apps.failed ? "" :
            "Applis fermées : " + std::to_string(apps.closed) +
            (apps.skipped + apps.failed ? "  ·  restées ouvertes : " +
             std::to_string(apps.skipped + apps.failed) : "");
        view.message = message;
        view.message_tone = message_tone;
        const COORD size = console_size();
        frame = Render::render_session(view, cursor, scroll, size.X, size.Y, _theme);
        present(frame);
    };

    // One figure per second at most: sampling on each key made it jump.
    const auto sample = [&]()
    {
        const ULONGLONG now = GetTickCount64();
        if (last_sample && now - last_sample < 1000)
        {
            return;
        }
        last_sample = now;
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        if (GlobalMemoryStatusEx(&memory))
        {
            view.ram = static_cast<double>(memory.dwMemoryLoad);
        }
        const auto remember = [](std::vector<double>& history, double value)
        {
            history.push_back(value);
            if (history.size() > 12)
            {
                history.erase(history.begin());
            }
        };
        FILETIME idle{}, kernel{}, user{};
        if (GetSystemTimes(&idle, &kernel, &user))
        {
            const ULONGLONG idle_now = ticks(idle);
            const ULONGLONG total_now = ticks(kernel) + ticks(user);
            if (previous_total && total_now > previous_total)
            {
                view.cpu = (std::max)(0.0, (std::min)(100.0, 100.0 * (1.0 -
                    static_cast<double>(idle_now - previous_idle) /
                    static_cast<double>(total_now - previous_total))));
                remember(view.cpu_history, view.cpu);
            }
            previous_idle = idle_now;
            previous_total = total_now;
        }
        if (now - last_gpu_sample >= 2000)
        {
            last_gpu_sample = now;
            view.gpu = gpu.sample();
            if (view.gpu >= 0.0)
            {
                remember(view.gpu_history, view.gpu);
            }
        }
        PROCESS_MEMORY_COUNTERS own{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), &own, sizeof(own)))
        {
            view.own_usage = "Nebula " + std::to_string(
                own.WorkingSetSize / (1024 * 1024)) + " Mo";
        }
    };

    const auto fail = [&](const std::string& reason)
    {
        session_error = reason;
        active = false;
    };
    // `changed` is the tweak just switched, or CLOSE_APPS_ROW for several.
    const auto apply_live = [&](size_t changed)
    {
        value_deadline = 0;
        say("Application en cours…", Tone::Accent);
        draw(false);
        const bool complete = refresh_session(_launch_path);
        settings = _optimizer.tweak_settings();
        if (!_optimizer.is_optimized())
        {
            fail(french(_optimizer.last_error()));
        }
        else if (!complete)
        {
            say("Un réglage n'a pas pu être changé", Tone::Bad);
        }
        else if (changed < settings.size() && settings[changed].enabled &&
                 view_state(settings[changed]) == ViewState::NotApplied)
        {
            say("Enregistré : attend la prochaine session, ou ne concerne pas ce PC");
        }
        else
        {
            say("Changement pris en compte", Tone::Good);
        }
        // Keys pressed during the wait would otherwise replay all at once.
        drop_queued_input();
    };

    const auto advance_benchmark = [&]()
    {
        const auto step = [&](const char* text)
        {
            benchmark_status = "Test A/B " + std::to_string(benchmark_run + 1) + "/" +
                               std::to_string(BENCHMARK_RUNS) + " : " + text +
                               ". Revenez dans le jeu.";
        };
        PresentMonMetrics completed{};
        if (busy() && latency.take_result(completed))
        {
            if (completed.state != PresentMonDataState::Valid)
            {
                benchmark_status = "Test A/B arrêté : aucune image mesurée";
                benchmark_stage = BenchmarkStage::Idle;
                if (!_optimizer.is_optimized() && !start_session(_launch_path, false))
                {
                    fail(french(_optimizer.last_error()));
                }
            }
            else if (benchmark_stage == BenchmarkStage::BaselineCapture)
            {
                benchmark_before.push_back(completed);
                if (!start_session(_launch_path, false))
                {
                    benchmark_stage = BenchmarkStage::Idle;
                    fail(french(_optimizer.last_error()));
                }
                else
                {
                    benchmark_stage = BenchmarkStage::OptimizedWarmup;
                    benchmark_deadline = GetTickCount64() + 5000;
                    step("avec les réglages");
                }
            }
            else if (benchmark_stage == BenchmarkStage::OptimizedCapture)
            {
                benchmark_after.push_back(completed);
                ++benchmark_run;
                if (benchmark_run >= BENCHMARK_RUNS)
                {
                    benchmark_status = benchmark_comparison(benchmark_before, benchmark_after);
                    save_benchmark_report(benchmark_before, benchmark_after,
                        _optimizer.tweak_settings(), _optimizer.failed_tweaks());
                    _optimizer.record_local_validation(
                        benchmark_passed(benchmark_before, benchmark_after));
                    benchmark_stage = BenchmarkStage::Idle;
                }
                else
                {
                    _optimizer.restore();
                    benchmark_stage = BenchmarkStage::BaselineWarmup;
                    benchmark_deadline = GetTickCount64() + 5000;
                    step("sans les réglages");
                }
            }
        }
        if (GetTickCount64() < benchmark_deadline)
        {
            return;
        }
        if (benchmark_stage == BenchmarkStage::BaselineWarmup && latency.start(benchmark_pid))
        {
            benchmark_stage = BenchmarkStage::BaselineCapture;
        }
        else if (benchmark_stage == BenchmarkStage::OptimizedWarmup &&
                 latency.start(benchmark_pid))
        {
            benchmark_stage = BenchmarkStage::OptimizedCapture;
        }
    };

    const auto manage_apps = [&]()
    {
        const bool added = background_apps_screen();
        if (!added || (!waiting && game_pid && !_optimizer.is_game_running()))
        {
            return;
        }
        show_notice("Applis à fermer", "Fermeture des applis choisies…");
        const auto result = _background_apps.close_selected(_launch_path);
        _closed_apps_summary.closed += result.closed;
        _closed_apps_summary.skipped += result.skipped;
        _closed_apps_summary.failed += result.failed;
        drop_queued_input();
    };
    const auto toggle = [&]()
    {
        const std::vector<size_t> rows = current_rows();
        if (cursor >= rows.size())
        {
            return;
        }
        if (rows[cursor] == CLOSE_APPS_ROW)
        {
            manage_apps();
        }
        else if (busy())
        {
            say("Attendez la fin du test A/B");
        }
        else if (!_optimizer.toggle_tweak(rows[cursor]))
        {
            say("Choix non enregistré", Tone::Bad);
        }
        else if (waiting)
        {
            settings = _optimizer.tweak_settings();
            say("Choix enregistré pour la prochaine session", Tone::Good);
        }
        else
        {
            apply_live(rows[cursor]);
        }
    };
    const auto adjust = [&](int direction)
    {
        const std::vector<size_t> rows = current_rows();
        if (cursor >= rows.size() || rows[cursor] == CLOSE_APPS_ROW ||
            !settings[rows[cursor]].adjustable)
        {
            say("Ce réglage n'a pas de valeur à changer");
        }
        else if (busy())
        {
            say("Attendez la fin du test A/B");
        }
        else if (!_optimizer.adjust_tweak_value(rows[cursor], direction))
        {
            say("Valeur non enregistrée", Tone::Bad);
        }
        else
        {
            settings = _optimizer.tweak_settings();
            if (waiting)
            {
                say("Valeur enregistrée pour la prochaine session", Tone::Good);
            }
            else if (settings[rows[cursor]].enabled)
            {
                // Applied once the user stops changing it.
                value_deadline = GetTickCount64() + 400;
            }
        }
    };
    const auto enable_all = [&]()
    {
        if (busy())
        {
            say("Attendez la fin du test A/B");
            return;
        }
        const size_t already = view_counts(settings).already;
        if (select_menu("Tout activer ?", {"Annuler", "Tout activer"}, 0,
                "Les réglages compatibles seront activés. Les " + std::to_string(already) +
                " déjà optimisés ne seront pas touchés.") != 1)
        {
            return;
        }
        if (!_optimizer.enable_all_tweaks())
        {
            say("Choix non enregistrés", Tone::Bad);
            return;
        }
        settings = _optimizer.tweak_settings();
        if (waiting)
        {
            say("Tout est activé pour la prochaine session", Tone::Good);
            return;
        }
        apply_live(CLOSE_APPS_ROW);
    };
    const auto keep = [&](bool reapply)
    {
        const std::vector<size_t> rows = current_rows();
        if (cursor >= rows.size() || rows[cursor] == CLOSE_APPS_ROW)
        {
            say("Choisissez d'abord un réglage");
            return;
        }
        const size_t index = rows[cursor];
        const Optimizer::TweakSetting item = settings[index];
        if (busy() || waiting)
        {
            say(waiting ? "Attendez que le jeu soit lancé" : "Attendez la fin du test A/B");
            return;
        }
        if (!item.durable.eligible)
        {
            say("Ce réglage ne peut pas être gardé");
            return;
        }
        if (reapply && (!item.durable.saved || !item.durable.drift))
        {
            say("Rien à réappliquer sur ce réglage");
            return;
        }
        if (!reapply && item.durable.saved)
        {
            const int choice = select_menu("Ne plus garder ce réglage ?",
                {"Annuler", "Remettre la valeur d'avant", "Laisser la valeur actuelle"}, 0,
                tweak_label(index));
            if (choice < 1)
            {
                return;
            }
            if (choice == 1 ? !_optimizer.unsave_and_restore(index) :
                              !_optimizer.unsave_tweak(index))
            {
                say("Impossible de ne plus garder ce réglage", Tone::Bad);
            }
            else if (choice == 1)
            {
                apply_live(CLOSE_APPS_ROW);
            }
            else
            {
                say("Plus gardé. La valeur de Windows ne change pas.", Tone::Good);
            }
            return;
        }
        if (!reapply && !item.enabled)
        {
            say("Activez d'abord ce réglage");
            return;
        }
        if (needs_save_confirmation(index) &&
            select_menu("Garder ce réglage ?", {"Annuler", "Garder"}, 0,
                tweak_label(index) + " restera actif même après l'arrêt de Nebula.") != 1)
        {
            return;
        }
        say("Enregistrement…", Tone::Accent);
        draw(false);
        value_deadline = 0;
        bool saved = false;
        {
            const std::lock_guard<std::mutex> lock(_session_mutex);
            if (_shutting_down.load())
            {
                return;
            }
            _optimizer.restore();
            if (!_optimizer.restoration_succeeded())
            {
                fail(french(_optimizer.restoration_status()));
                return;
            }
            auto* const confirm = changes_display(index) ? &Tui::confirm_display_mode : nullptr;
            saved = reapply ?
                _optimizer.reapply_saved_tweak(index, _launch_path, true, confirm) :
                _optimizer.save_tweak(index, _launch_path, true, confirm);
        }
        if (saved)
        {
            say("Réglage gardé après l'arrêt", Tone::Good);
        }
        else
        {
            say("Non gardé : " + french(_optimizer.saved_error()), Tone::Bad);
        }
        if (!start_session(_launch_path, false))
        {
            fail(french(_optimizer.last_error()));
        }
        settings = _optimizer.tweak_settings();
        drop_queued_input();
    };
    const auto capture = [&]()
    {
        if (busy() || latency.running())
        {
            say("Une mesure est déjà en cours");
        }
        else if (!game_pid)
        {
            say("Lancez d'abord un jeu");
        }
        else
        {
            benchmark_status.clear();
            latency.start(game_pid);
        }
    };
    const auto benchmark = [&]()
    {
        if (busy() || latency.running())
        {
            say("Une mesure est déjà en cours");
            return;
        }
        if (_launch_path.empty() || !game_pid)
        {
            say("Lancez d'abord un jeu depuis un profil");
            return;
        }
        PresentMonMetrics stale{};
        latency.take_result(stale);
        benchmark_pid = game_pid;
        benchmark_run = 0;
        benchmark_before.clear();
        benchmark_after.clear();
        value_deadline = 0;
        _optimizer.restore();
        benchmark_stage = BenchmarkStage::BaselineWarmup;
        benchmark_deadline = GetTickCount64() + 5000;
        benchmark_status = "Test A/B : revenez dans le jeu. Durée : environ 3 minutes.";
    };

    std::function<void(wchar_t)> shortcut;
    const auto action_menu = [&]()
    {
        const std::vector<size_t> rows = current_rows();
        std::vector<wchar_t> keys;
        ListView menu;
        menu.title = "Actions";
        const auto add = [&](wchar_t key, const std::string& label, const char* hint)
        {
            keys.push_back(key);
            menu.items.push_back({label, hint, Tone::Muted, ""});
        };
        add(L'a', "Tout activer", "A");
        if (cursor < rows.size() && rows[cursor] != CLOSE_APPS_ROW)
        {
            const auto& item = settings[rows[cursor]];
            if (item.durable.saved)
            {
                add(L's', "Ne plus garder ce réglage", "S");
            }
            else if (item.durable.eligible && item.enabled)
            {
                add(L's', "Garder ce réglage après l'arrêt", "S");
            }
            if (item.durable.saved && item.durable.drift)
            {
                add(L'r', "Réappliquer ce réglage", "R");
            }
        }
        if (game_pid)
        {
            add(L'p', "Mesurer les images (10 s)", "P");
            add(L'b', "Test A/B : avec et sans réglages", "B");
        }
        add(L'm', "Réduire Nebula", "M");
        add(L'q', "Arrêter et restaurer", "Q");
        const int choice = select_list(menu);
        if (choice >= 0)
        {
            shortcut(keys[static_cast<size_t>(choice)]);
        }
    };
    shortcut = [&](wchar_t letter)
    {
        switch (letter)
        {
        case L'q': case L'0': active = false; break;
        case L'a': enable_all(); break;
        case L's': keep(false); break;
        case L'r': keep(true); break;
        case L'p': capture(); break;
        case L'b': benchmark(); break;
        case L'm': hide_window(); break;
        // '=' is the unshifted '+' key on French and US keyboards.
        case L'+': case L'=': adjust(1); break;
        case L'-': adjust(-1); break;
        case L' ': toggle(); break;
        default: break;
        }
    };
    const auto handle = [&](const InputEvent& event)
    {
        if (event.kind == InputEvent::Kind::Click)
        {
            if (event.position.Y == frame.tabs_line)
            {
                for (size_t tab = 0; tab < frame.tabs.size(); ++tab)
                {
                    if (event.position.X >= frame.tabs[tab].first &&
                        event.position.X < frame.tabs[tab].second)
                    {
                        select_category(tab);
                    }
                }
            }
            return;
        }
        const wchar_t letter = event.character;
        if (event.key == VK_UP || letter == L'k')
        {
            cursor = move_tweak_cursor(cursor, -1, current_rows().size());
        }
        else if (event.key == VK_DOWN || letter == L'j')
        {
            cursor = move_tweak_cursor(cursor, 1, current_rows().size());
        }
        else if (event.key == VK_LEFT || letter == L'h')
        {
            select_category(move_carousel(category, -1, std::size(TWEAK_TABS)));
        }
        else if (event.key == VK_RIGHT || letter == L'l')
        {
            select_category(move_carousel(category, 1, std::size(TWEAK_TABS)));
        }
        else if (event.key == VK_RETURN)
        {
            toggle();
        }
        else if (event.key == VK_TAB || event.key == VK_ESCAPE)
        {
            action_menu();
        }
        else
        {
            shortcut(letter);
        }
    };

    bool background = false;
    while (active)
    {
        if (_shutting_down.load() || tray.quit_requested() || tray.take_stop())
        {
            break;
        }
        if (tray.show_requested())
        {
            show_window();
        }
        const bool running = _optimizer.is_game_running();
        const bool has_game = _optimizer.has_game_process();
        waiting = _optimizer.is_waiting_for_game();
        game_pid = _optimizer.game_pid();
        if ((has_game || waiting) && !running)
        {
            game_ended = true;
            break;
        }
        // During an A/B baseline the engine has let go of the game.
        const DWORD watched_pid = game_pid ? game_pid : busy() ? benchmark_pid : 0;
        if (watched_pid != game_handle_pid)
        {
            if (game)
            {
                CloseHandle(game);
            }
            game = watched_pid ? OpenProcess(SYNCHRONIZE, FALSE, watched_pid) : nullptr;
            game_handle_pid = watched_pid;
        }
        if (game && WaitForSingleObject(game, 0) == WAIT_OBJECT_0)
        {
            game_ended = true;
            break;
        }
        latency.poll();
        advance_benchmark();
        if (value_deadline && GetTickCount64() >= value_deadline)
        {
            apply_live(CLOSE_APPS_ROW);
        }
        if (!active)
        {
            break;
        }
        if (message_until && GetTickCount64() >= message_until)
        {
            message.clear();
            message_until = 0;
        }

        const bool hidden = window_hidden();
        if (hidden || process_in_front(watched_pid))
        {
            if (!background)
            {
                background = true;
                gpu.close();
                if (!hidden)
                {
                    settings = _optimizer.tweak_settings();
                    draw(true);
                }
                self_qos.set_background(true);
                // Hands unused memory back once, not on a timer.
                K32EmptyWorkingSet(GetCurrentProcess());
            }
            // The game closing, a tray command or another window coming to front
            // all wake this. The 30 s limit only serves the engine's own guards.
            const bool measuring = busy() || latency.running() || value_deadline;
            wait_for_any({game, tray.wake()}, measuring ? 250 : game ? 30000 : 2000);
            continue;
        }
        if (background)
        {
            background = false;
            self_qos.set_background(false);
            previous_total = 0;
            last_sample = 0;
        }

        settings = _optimizer.tweak_settings();
        sample();
        draw(false);
        const ULONGLONG refresh_at = GetTickCount64() + 1000;
        while (true)
        {
            const ULONGLONG now = GetTickCount64();
            const ULONGLONG until = value_deadline ? (std::min)(refresh_at, value_deadline) :
                                                     refresh_at;
            if (now >= until || size_changed())
            {
                break;
            }
            wait_for_any({input, tray.wake(), game},
                         static_cast<DWORD>((std::min)(until - now, ULONGLONG{250})));
            bool handled = false;
            InputEvent event;
            while (active && next_input(event))
            {
                handle(event);
                handled = true;
            }
            if (handled || tray.stop_pending() || !active || process_in_front(watched_pid) ||
                (game && WaitForSingleObject(game, 0) == WAIT_OBJECT_0))
            {
                break;
            }
        }
    }

    if (game)
    {
        CloseHandle(game);
    }
    _dialog_tick = nullptr;
    if (!_shutting_down.load())
    {
        show_notice("Arrêt", "Restauration de vos réglages…");
        const std::lock_guard<std::mutex> lock(_session_mutex);
        _optimizer.restore();
        const bool restored = _optimizer.restoration_succeeded();
        if (restored && !_restore_notice_sent.exchange(true))
        {
            tray.notify(L"Vos réglages d'origine sont remis.");
        }
        const std::string status = french(_optimizer.restoration_status());
        set_home_message(session_error.empty() ? status :
                             "Session arrêtée : " + session_error + ". " + status,
                         restored && session_error.empty() ? Tone::Good : Tone::Bad);
        if (mouse_enabled)
        {
            SetConsoleMode(input, input_mode);
        }
    }
    tray.set_active(false);
    _suppress_auto_attach = !game_ended && !_launch_path.empty();
    if (original_thread_priority != THREAD_PRIORITY_ERROR_RETURN)
    {
        SetThreadPriority(GetCurrentThread(), original_thread_priority);
    }
    _current_screen = STARTUP;
}

void Tui::run()
{
    while (_is_running)
    {
        switch (_current_screen)
        {
        case STARTUP: startup_screen(); break;
        case PROFILE_SELECT: profiles_screen(); break;
        case CREATE_PROFILE: create_profile_screen(); break;
        case LAUNCH_GAME: launch_current_mode(); break;
        case OPTIMIZATION_MONITOR: optimization_monitor_screen(); break;
        case EXIT:
            show_notice("NEBULA", "Fermeture…");
            _is_running = false;
            break;
        }
    }
}
