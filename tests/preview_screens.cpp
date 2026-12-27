#include "tui_render.hpp"
#include "tweak_texts.hpp"

#include <cstring>
#include <iostream>
#include <windows.h>

// Prints the screens with made-up data. Reads and changes no Windows setting
// except the code page of its own console. Pass --plain to leave colours out.
namespace
{

std::string plain(const std::string& line)
{
    std::string result;
    for (size_t index = 0; index < line.size(); ++index)
    {
        if (line[index] == '\033')
        {
            index = line.find('m', index);
            continue;
        }
        result += line[index];
    }
    return result;
}

Render::SessionRow row(const char* id, const char* state, ViewState kind,
                       const char* value = "", bool saved = false)
{
    return {tweak_text(id)->label, value, state, kind, saved, false};
}

} // namespace

int main(int argc, char** argv)
{
    using namespace Render;
    const bool colours = argc < 2 || std::strcmp(argv[1], "--plain") != 0;
    const UINT page = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);

    HomeView home;
    home.profile = "Fortnite";
    home.chosen = 52;
    home.total = TWEAK_COUNT;
    home.already = 18;
    home.items = {{"Optimiser et jouer", "", Tone::Muted, "Applique vos réglages, puis lance le jeu"},
                  {"Optimiser Windows seul", "", Tone::Muted, ""},
                  {"Analyser ce PC", "", Tone::Muted, ""}, {"Bilan latence", "", Tone::Muted, ""},
                  {"Test souris", "", Tone::Muted, ""}, {"Profils", "", Tone::Muted, ""},
                  {"Quitter", "", Tone::Muted, ""}};

    SessionView session;
    session.status = "Jeu en cours";
    session.uptime = "00:42:10";
    session.cpu = 34;
    session.gpu = 81;
    session.ram = 58;
    session.cpu_history = {20, 30, 32, 55, 45, 30, 22, 31, 58, 66, 44, 34};
    session.gpu_history = {70, 81, 83, 71, 84, 95, 82, 70, 85, 84, 73, 81};
    session.own_usage = "Nebula 5 Mo";
    session.active = 52;
    session.total = TWEAK_COUNT;
    session.failed = 1;
    session.tabs = {{"CPU", 14, 19, false}, {"GPU", 4, 7, false}, {"RAM", 5, 8, false}, {"Apps", 9, 16, false},
                    {"Clics", 10, 13, false}, {"Réseau", 7, 11, false}, {"Disque", 3, 4, false}, {"Gardés", 2, 2, true}};
    session.tab = 4;
    session.rows = {row("background_capture", "Actif", ViewState::Applied, "", true),
                    row("game_bar_popup", "Déjà optimisé", ViewState::Already),
                    row("filterkeys_fast_repeat", "Inactif", ViewState::NotApplied, "10 ms"),
                    row("history_hotkey", "Échec", ViewState::Failed)};
    session.description = tweak_text("background_capture")->sentence;

    SessionView kept = session;
    kept.tab = 7;
    kept.saved_tab = true;
    kept.rows = {row("background_capture", "Gardé", ViewState::Applied, "", true),
                 row("game_bar_popup", "Modifié", ViewState::NotApplied, "", true)};

    ListView dialog;
    dialog.title = "Tout activer ?";
    dialog.body = {"Les réglages compatibles seront activés. "
                   "Les 18 déjà optimisés ne seront pas touchés."};
    dialog.items = {{"Annuler", "", Tone::Muted, ""}, {"Tout activer", "", Tone::Muted, ""}};

    ListView review;
    review.title = "Bilan latence";
    review.max_width = 100;
    review.body = {"Rien n'est modifié ici. 1 point à améliorer."};
    review.items = {{"Fréquence de l'écran", "À améliorer", Tone::Warn,
                     "144 Hz sur 240 Hz possibles. Changez-la dans les paramètres d'affichage."},
                    {"Mode Jeu", "Bon", Tone::Good, "Activé."}};

    for (int columns : {100, 60})
    {
        size_t scroll = 0;
        for (const auto& frame : {render_home(home, 0, scroll, columns, 30, Theme{}),
                                  render_session(session, 0, scroll, columns, 30, Theme{}),
                                  render_session(kept, 0, scroll, columns, 30, Theme{}),
                                  render_list(dialog, 0, scroll, columns, 30, Theme{}),
                                  render_list(review, 0, scroll, columns, 30, Theme{})})
        {
            for (const auto& line : frame.lines)
            {
                std::cout << (colours ? line : plain(line)) << "\n";
            }
            std::cout << "\n";
        }
    }
    SetConsoleOutputCP(page);
    return 0;
}
