#include "tui_view.hpp"
#include "tui_render.hpp"
#include "tweak_texts.hpp"

#include <iostream>

namespace
{

bool check(bool condition, const char* name)
{
    if (!condition)
    {
        std::cerr << "Failed: " << name << "\n";
    }
    return condition;
}

bool texts_complete()
{
    bool okay = true;
    for (const auto& tweak : TWEAK_CATALOG)
    {
        const TweakText* text = tweak_text(tweak.id);
        okay = check(text && text->label[0] && text->sentence[0], tweak.id) && okay;
        // Longest name that stays whole beside its state at 60 columns.
        okay = check(!text || Render::text_cells(text->label) <= 37, tweak.id) && okay;
    }
    return okay;
}

bool rendering_fits()
{
    using namespace Render;
    bool okay = check(text_cells("Réglé ▂█") == 8, "accents and blocks") &&
        check(text_cells("日本") == 4, "wide characters") &&
        check(fit("Réglages", 8) == "Réglages", "exact fit") &&
        check(fit("Réglages", 5) == "Régl…", "shortened") &&
        check(text_cells(fit("日本語", 4)) <= 4, "wide shortened") &&
        check(fit("a\033[2Jb", 9) == "a?[2Jb", "control bytes") &&
        check(fit("a\xff", 9) == "a?", "invalid UTF-8") &&
        check(spans_cells(gauge(5, 10, 20)) == 20, "gauge width") &&
        check(gauge(0, 0, 4)[0].text.empty(), "empty gauge") &&
        check(sparkline({0.0, 50.0, 100.0}, 4, true) == " ▁▅█", "sparkline") &&
        check(line_cells("\033[38;2;1;2;3mété\033[0m") == 3, "colour codes");

    const std::vector<std::string> first = {"one", "two"};
    okay = check(frame_bytes(first, first, 80, 25).empty(), "nothing to write") && okay;
    okay = check(frame_bytes(first, {"one", "new"}, 80, 25).find("one") ==
                 std::string::npos, "only changed rows") && okay;
    okay = check(frame_bytes({}, {"abc"}, 3, 25).find("\033[K") ==
                 std::string::npos, "last cell kept") && okay;
    okay = check(frame_bytes({}, {"a", "b", "c"}, 80, 2).find("\033[3;1H") ==
                 std::string::npos, "window height") && okay;

    HomeView home;
    home.profile = "Fortnite avec un nom de profil vraiment très long pour la fenêtre";
    home.message = "Un message assez long pour devoir passer sur une deuxième ligne ici.";
    home.items.resize(9, {"Optimiser et jouer", "", Tone::Muted, "Applique vos réglages"});
    SessionView session;
    session.tabs.resize(8, {"Réseau", 12, 19, false});
    session.rows.resize(20, {"Capture en arrière-plan coupée", "10 ms", "Déjà optimisé",
                             ViewState::Already, true, false});
    session.description = "Une explication longue qui doit rester dans la carte sans déborder.";
    session.measure = session.apps = session.message = session.description;
    ListView list;
    list.title = "Une liste";
    list.body = {session.description};
    list.items.resize(30, {"Ligne", "Bon", Tone::Good, session.description});
    for (int columns : {20, 40, 60, 79, 80, 100, 160})
    {
        for (int height : {5, 12, 16, 24, 40})
        {
            size_t scroll = 0;
            for (const auto& frame : {render_home(home, 8, scroll, columns, height, Theme{}),
                                      render_session(session, 19, scroll, columns, height, Theme{}),
                                      render_list(list, 29, scroll, columns, height, Theme{})})
            {
                okay = check(frame.lines.size() <= static_cast<size_t>(height), "height") && okay;
                for (const auto& line : frame.lines)
                {
                    okay = check(line_cells(line) <= columns, "width") && okay;
                }
            }
        }
    }
    return okay;
}

} // namespace

int main()
{
    using Status=Optimizer::TweakStatus;
    auto item=[](Status status) {
        return Optimizer::TweakSetting{"Test","CPU & Power",true,status,{},"",false};
    };
    std::vector<Optimizer::TweakSetting> settings={
        item(Status::Applied),item(Status::AlreadyConfigured),
        item(Status::Skipped),item(Status::Unsupported),
        item(Status::Failed),item(Status::AccessDenied),
        item(Status::RestoreIncomplete),item(Status::On),item(Status::Off),
        item(Status::RestartRequired)
    };
    settings[8].enabled=false;
    const ViewCounts first=view_counts(settings);
    bool okay=first.applied==2 && first.already==1 && first.not_applied==4 && first.failed==3 &&
        view_state(settings[9])==ViewState::Applied &&
        view_state(settings[1])==ViewState::Already &&
        view_state(settings[7])==ViewState::NotApplied &&
        view_state(settings[8])==ViewState::NotApplied;
    settings[0].durable.drift=true;
    const ViewCounts second=view_counts(settings);
    okay=second.applied==1 && second.already==1 && second.not_applied==5 && second.failed==3 &&
         view_state(settings[0])==ViewState::NotApplied && okay;
    okay=changed_frame_rows({"one","two"},{"one","three"})==
         std::vector<size_t>{1} &&
         changed_frame_rows({"one","two"},{"one"})==
         std::vector<size_t>{1} &&
         changed_frame_rows({"one"},{"one"}).empty() && okay;
    settings[8].durable.base=true;
    okay=view_state(settings[8])==ViewState::Already &&
         view_state(settings[8],false)==ViewState::Already && okay;
    okay=texts_complete() && rendering_fits() && okay;
    if (!okay) std::cerr << "TUI view test failed\n";
    return okay ? 0 : 1;
}
