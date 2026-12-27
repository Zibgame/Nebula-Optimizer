#pragma once

#include "tui_view.hpp"
#include "tweak_navigation.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Pure rendering: view data in, UTF-8 lines out. No console or Windows call, so
// the tests and tests/preview_screens.cpp draw exactly what the app draws.
namespace Render
{

constexpr const char* RESET_STYLE = "\033[0m";

enum class Tone
{
    Text, Strong, Muted, Accent, Good, Warn, Bad, Selected
};

struct Theme
{
    bool truecolor = true;
    // False on the classic console, whose Consolas font lacks these glyphs.
    bool fine_glyphs = true;

    const char* color(Tone tone) const
    {
        switch (tone)
        {
        case Tone::Text: return "";
        case Tone::Strong: return "\033[1m";
        case Tone::Muted: return truecolor ? "\033[38;2;125;140;162m" : "\033[90m";
        case Tone::Accent: return truecolor ? "\033[38;2;163;148;243m" : "\033[95m";
        case Tone::Good: return truecolor ? "\033[38;2;108;214;174m" : "\033[92m";
        case Tone::Warn: return truecolor ? "\033[38;2;230;194;120m" : "\033[93m";
        case Tone::Bad: return truecolor ? "\033[38;2;244;117;130m" : "\033[91m";
        case Tone::Selected:
            return truecolor ? "\033[1;38;2;245;243;255;48;2;84;70;160m"
                             : "\033[1;97;45m";
        }
        return "";
    }
};

struct Span
{
    std::string text;
    Tone tone = Tone::Text;
};
using Spans = std::vector<Span>;

inline int code_point_cells(std::uint32_t value)
{
    if ((value >= 0x300 && value <= 0x36F) || (value >= 0x200B && value <= 0x200F) ||
        (value >= 0xFE00 && value <= 0xFE0F))
    {
        return 0;
    }
    if ((value >= 0x1100 && value <= 0x115F) || (value >= 0x2E80 && value <= 0xA4CF) ||
        (value >= 0xAC00 && value <= 0xD7A3) || (value >= 0xF900 && value <= 0xFAFF) ||
        (value >= 0xFE30 && value <= 0xFE6F) || (value >= 0xFF00 && value <= 0xFF60) ||
        (value >= 0xFFE0 && value <= 0xFFE6) || (value >= 0x1F300 && value <= 0x1FAFF) ||
        (value >= 0x20000 && value <= 0x3FFFD))
    {
        return 2;
    }
    return 1;
}

// Reads one UTF-8 character. Invalid bytes and control characters become '?',
// so text from files or process names cannot move the cursor.
inline std::string next_character(const std::string& text, size_t& offset, int& cells)
{
    const unsigned char first = static_cast<unsigned char>(text[offset]);
    size_t length = first < 0x80 ? 1 : (first >> 5) == 6 ? 2 :
                    (first >> 4) == 14 ? 3 : (first >> 3) == 30 ? 4 : 0;
    std::uint32_t value = length == 1 ? first : length ? first & (0xFFu >> (length + 1)) : 0;
    for (size_t index = 1; index < length; ++index)
    {
        if (offset + index >= text.size() ||
            (static_cast<unsigned char>(text[offset + index]) & 0xC0) != 0x80)
        {
            length = 0;
            break;
        }
        value = (value << 6) | (static_cast<unsigned char>(text[offset + index]) & 0x3Fu);
    }
    if (!length || value < 32 || (value >= 0x7F && value < 0xA0))
    {
        ++offset;
        cells = 1;
        return "?";
    }
    const std::string result = text.substr(offset, length);
    offset += length;
    cells = code_point_cells(value);
    return result;
}

inline int text_cells(const std::string& text)
{
    int total = 0;
    for (size_t offset = 0; offset < text.size();)
    {
        int cells = 0;
        next_character(text, offset, cells);
        total += cells;
    }
    return total;
}

// Same as text_cells, ignoring the colour sequences of a finished line.
inline int line_cells(const std::string& line)
{
    std::string plain;
    for (size_t index = 0; index < line.size(); ++index)
    {
        if (line[index] == '\033')
        {
            while (index < line.size() && !(line[index] >= 'A' && line[index] <= 'z' &&
                                            line[index] != '['))
            {
                ++index;
            }
            continue;
        }
        plain += line[index];
    }
    return text_cells(plain);
}

inline std::string fit(const std::string& text, int limit)
{
    if (limit <= 0)
    {
        return {};
    }
    std::string result;
    std::string shortened;
    int used = 0;
    for (size_t offset = 0; offset < text.size();)
    {
        int cells = 0;
        const std::string character = next_character(text, offset, cells);
        if (used + cells > limit)
        {
            return shortened + "…";
        }
        result += character;
        used += cells;
        if (used <= limit - 1)
        {
            shortened = result;
        }
    }
    return result;
}

inline std::string repeat(const std::string& glyph, int count)
{
    std::string result;
    for (int index = 0; index < count; ++index)
    {
        result += glyph;
    }
    return result;
}

inline int spans_cells(const Spans& spans)
{
    int total = 0;
    for (const auto& span : spans)
    {
        total += text_cells(span.text);
    }
    return total;
}

inline std::string paint(const Spans& spans, int limit, const Theme& theme, int& used)
{
    std::string result;
    used = 0;
    for (const auto& span : spans)
    {
        const std::string text = fit(span.text, limit - used);
        if (text.empty())
        {
            continue;
        }
        const char* color = theme.color(span.tone);
        result += color;
        result += text;
        if (*color)
        {
            result += RESET_STYLE;
        }
        used += text_cells(text);
    }
    return result;
}

inline Spans gauge(size_t value, size_t total, int width, Tone tone = Tone::Good)
{
    const double ratio = total ? (std::min)(1.0, static_cast<double>(value) /
                                                 static_cast<double>(total)) : 0.0;
    const int filled = static_cast<int>(ratio * width + 0.5);
    return {{repeat("█", filled), tone}, {repeat("░", width - filled), Tone::Muted}};
}

// Values are percentages; a missing value is negative and drawn as a blank.
inline std::string sparkline(const std::vector<double>& values, int width, bool fine)
{
    static const char* const fine_levels[] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    static const char* const coarse_levels[] = {".", "▄", "█"};
    const int count = fine ? 8 : 3;
    std::string result;
    const int start = static_cast<int>(values.size()) - width;
    for (int index = start; index < static_cast<int>(values.size()); ++index)
    {
        if (index < 0 || values[static_cast<size_t>(index)] < 0.0)
        {
            result += " ";
            continue;
        }
        const double ratio = (std::min)(1.0, values[static_cast<size_t>(index)] / 100.0);
        const int level = (std::min)(count - 1, static_cast<int>(ratio * count));
        result += fine ? fine_levels[level] : coarse_levels[level];
    }
    return result;
}

inline std::vector<std::string> wrap(const std::string& text, int width, size_t max_lines)
{
    std::vector<std::string> lines;
    std::string line;
    for (size_t start = 0; start < text.size();)
    {
        size_t end = text.find(' ', start);
        end = end == std::string::npos ? text.size() : end;
        const std::string word = text.substr(start, end - start);
        if (!line.empty() && text_cells(line) + 1 + text_cells(word) > width)
        {
            if (lines.size() + 1 == max_lines)
            {
                lines.push_back(fit(line + " " + text.substr(start), width));
                return lines;
            }
            lines.push_back(line);
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
        start = end + 1;
    }
    if (!line.empty() && lines.size() < max_lines)
    {
        lines.push_back(fit(line, width));
    }
    return lines;
}

struct Frame
{
    std::vector<std::string> lines;
    int tabs_line = -1;
    // First and one-past-last screen column of each category tab.
    std::vector<std::pair<int, int>> tabs;
};

class Card
{
public:
    Card(int width, const Theme& theme) : _width((std::max)(12, width)), _theme(theme) {}

    int inner() const { return _width - 4; }
    size_t line_count() const { return _lines.size(); }

    void top(const std::string& title)
    {
        const std::string text = fit(title, _width - 6);
        _lines.push_back(muted("╭─ ") + _theme.color(Tone::Strong) + text + RESET_STYLE +
                         muted(" " + repeat("─", _width - 5 - text_cells(text)) + "╮"));
    }

    void row(const Spans& left = {}, const Spans& right = {})
    {
        int right_used = 0;
        const std::string right_text = paint(right, inner(), _theme, right_used);
        int left_used = 0;
        const int left_limit = inner() - right_used - (right_used ? 1 : 0);
        const std::string left_text = paint(left, left_limit, _theme, left_used);
        _lines.push_back(muted("│ ") + left_text +
                         std::string(static_cast<size_t>(inner() - left_used - right_used), ' ') +
                         right_text + muted(" │"));
    }

    void divider()
    {
        _lines.push_back(muted("├" + repeat("─", _width - 2) + "┤"));
    }

    void bottom(const std::string& note = "")
    {
        const std::string label = note.empty() ? "" : " " + note + " ";
        _lines.push_back(muted("╰" + repeat("─", (std::max)(0,
            _width - 3 - text_cells(label))) + label + "─╯"));
    }

    // Each hint is {key, meaning}. Hints that do not fit are left out whole.
    void footer(const std::vector<std::pair<std::string, std::string>>& hints)
    {
        std::string line = "  ";
        int used = 2;
        for (const auto& hint : hints)
        {
            const int cells = text_cells(hint.first) + 1 + text_cells(hint.second);
            if (used + cells > _width)
            {
                continue;
            }
            line += _theme.color(Tone::Accent) + hint.first + RESET_STYLE + " " +
                    muted(hint.second);
            used += cells;
            const int gap = (std::min)(2, _width - used);
            line += std::string(static_cast<size_t>(gap), ' ');
            used += gap;
        }
        _lines.push_back(line);
    }

    std::vector<std::string> take(int height)
    {
        if (height > 0 && _lines.size() > static_cast<size_t>(height))
        {
            _lines.resize(static_cast<size_t>(height));
        }
        return std::move(_lines);
    }

private:
    std::string muted(const std::string& text) const
    {
        return _theme.color(Tone::Muted) + text + RESET_STYLE;
    }

    int _width;
    Theme _theme;
    std::vector<std::string> _lines;
};

inline int card_width(int columns)
{
    return (std::max)(12, (std::min)(100, columns));
}

inline bool compact(int columns)
{
    return columns < 80;
}

struct ListItem
{
    std::string label;
    std::string right;
    Tone tone = Tone::Muted;
    std::string detail;
};

struct ListView
{
    std::string title;
    std::vector<std::string> body;
    std::vector<ListItem> items;
    std::vector<std::pair<std::string, std::string>> hints =
        {{"↑↓", "Choisir"}, {"Entrée", "Valider"}, {"Échap", "Retour"}};
    int max_width = 60;
};

// Dialogs, profiles, background apps and the latency review share this card.
inline Frame render_list(const ListView& view, size_t cursor, size_t& scroll,
                         int columns, int height, const Theme& theme)
{
    Card card((std::min)(view.max_width, card_width(columns)), theme);
    std::vector<std::string> body;
    for (const auto& text : view.body)
    {
        for (const auto& line : wrap(text, card.inner(), 4))
        {
            body.push_back(line);
        }
    }
    const bool details = std::any_of(view.items.begin(), view.items.end(),
        [](const ListItem& item)
        {
            return !item.detail.empty();
        });
    const int fixed = 3 + static_cast<int>(body.size()) +
                      (body.empty() || view.items.empty() ? 0 : 1) + (details ? 4 : 0);
    const size_t visible = static_cast<size_t>((std::max)(1,
        (std::min)(14, height - fixed)));
    scroll = scroll_to_cursor(scroll, cursor, visible);
    if (view.items.size() <= visible)
    {
        scroll = 0;
    }
    card.top(view.title);
    for (const auto& line : body)
    {
        card.row({{line, Tone::Text}});
    }
    if (!body.empty() && !view.items.empty())
    {
        card.row();
    }
    const size_t end = (std::min)(view.items.size(), scroll + visible);
    for (size_t index = scroll; index < end; ++index)
    {
        const bool selected = index == cursor;
        card.row({{selected ? "▌ " : "  ", Tone::Accent},
                  {view.items[index].label, selected ? Tone::Accent : Tone::Text}},
                 {{view.items[index].right, view.items[index].tone}});
    }
    if (details)
    {
        card.divider();
        auto lines = wrap(cursor < view.items.size() ? view.items[cursor].detail : "",
                          card.inner(), 3);
        lines.resize(3);
        for (const auto& line : lines)
        {
            card.row({{line, Tone::Text}});
        }
    }
    card.bottom(view.items.size() > visible ?
        std::to_string(scroll + 1) + "-" + std::to_string(end) + "/" +
        std::to_string(view.items.size()) : "");
    card.footer(view.hints);
    Frame frame;
    frame.lines = card.take(height);
    return frame;
}

struct HomeView
{
    std::string profile;
    std::string state = "Prêt";
    Tone state_tone = Tone::Good;
    size_t chosen = 0;
    size_t total = 0;
    size_t already = 0;
    std::vector<ListItem> items;
    std::string message;
    Tone message_tone = Tone::Warn;
};

inline Frame render_home(const HomeView& view, size_t cursor, size_t& scroll,
                         int columns, int height, const Theme& theme)
{
    const bool small = compact(columns);
    Card card(card_width(columns), theme);
    card.top("NEBULA");
    card.row({{view.profile, Tone::Strong}},
             {{"● ", view.state_tone}, {view.state, view.state_tone}});
    Spans choice;
    if (!small)
    {
        choice.push_back({"Réglages choisis  ", Tone::Muted});
    }
    for (const auto& span : gauge(view.chosen, view.total, small ? 12 : 20, Tone::Accent))
    {
        choice.push_back(span);
    }
    choice.push_back({"  " + std::to_string(view.chosen) + "/" +
                      std::to_string(view.total), Tone::Text});
    card.row(choice, {{std::to_string(view.already) + " déjà optimisés", Tone::Good}});
    card.divider();
    std::vector<std::string> message = wrap(view.message, card.inner(), 2);
    const int fixed = 6 + (message.empty() ? 0 : 1 + static_cast<int>(message.size()));
    const size_t visible = static_cast<size_t>((std::max)(1, height - fixed));
    scroll = view.items.size() <= visible ? 0 : scroll_to_cursor(scroll, cursor, visible);
    for (size_t index = scroll; index < view.items.size() && index < scroll + visible; ++index)
    {
        const bool selected = index == cursor;
        card.row({{selected ? "▌ " : "  ", Tone::Accent},
                  {view.items[index].label, selected ? Tone::Accent : Tone::Text}},
                 {{selected && !small ? view.items[index].detail : "", Tone::Muted}});
    }
    if (!message.empty())
    {
        card.divider();
        for (const auto& line : message)
        {
            card.row({{line, view.message_tone}});
        }
    }
    card.bottom();
    card.footer({{"↑↓", "Choisir"}, {"Entrée", "Valider"}, {"M", "Réduire"}});
    Frame frame;
    frame.lines = card.take(height);
    return frame;
}

struct SessionTab
{
    std::string label;
    size_t active = 0;
    size_t total = 0;
    bool count_only = false;
};

struct SessionRow
{
    std::string label;
    std::string value;
    std::string state;
    ViewState kind = ViewState::NotApplied;
    bool saved = false;
    bool action = false;
};

struct SessionView
{
    std::string status;
    Tone status_tone = Tone::Good;
    std::string uptime;
    double cpu = -1.0;
    double gpu = -1.0;
    double ram = -1.0;
    std::vector<double> cpu_history;
    std::vector<double> gpu_history;
    std::string own_usage;
    size_t active = 0;
    size_t total = 0;
    size_t failed = 0;
    std::vector<SessionTab> tabs;
    size_t tab = 0;
    bool saved_tab = false;
    std::vector<SessionRow> rows;
    std::string empty_text;
    std::string description;
    std::string measure;
    std::string apps;
    std::string message;
    Tone message_tone = Tone::Warn;
};

inline std::string percent_text(double value)
{
    if (value < 0.0)
    {
        return "  –";
    }
    const std::string text = std::to_string(static_cast<int>(value + 0.5));
    return std::string(text.size() < 3 ? 3 - text.size() : 0, ' ') + text + " %";
}

inline std::string tab_text(const SessionTab& tab, bool counts)
{
    if (!counts || !tab.total)
    {
        return tab.label;
    }
    return tab.label + " " + std::to_string(tab.active) +
           (tab.count_only ? "" : "/" + std::to_string(tab.total));
}

inline Spans state_mark(ViewState state, const Theme& theme)
{
    switch (state)
    {
    case ViewState::Applied: return {{"● ", Tone::Good}};
    case ViewState::Already: return {{theme.fine_glyphs ? "◆ " : "◊ ", Tone::Good}};
    case ViewState::NotApplied: return {{"○ ", Tone::Muted}};
    case ViewState::Failed: return {{"! ", Tone::Bad}};
    }
    return {{"○ ", Tone::Muted}};
}

inline Tone state_tone(ViewState state)
{
    return state == ViewState::Failed ? Tone::Bad :
           state == ViewState::NotApplied ? Tone::Muted : Tone::Good;
}

inline Frame render_session(const SessionView& view, size_t cursor, size_t& scroll,
                            int columns, int height, const Theme& theme)
{
    const bool small = compact(columns);
    Card card(card_width(columns), theme);

    // Short windows lose the least useful lines first, never the list.
    bool show_apps = !view.apps.empty();
    bool show_metrics = true;
    size_t description_lines = 2;
    const auto fixed = [&]()
    {
        return 9 + static_cast<int>(description_lines) + (description_lines ? 1 : 0) +
               (show_apps ? 1 : 0) + (show_metrics ? 1 : 0) +
               (view.measure.empty() ? 0 : 1) + (view.message.empty() ? 0 : 1);
    };
    const int wanted = 3;
    if (fixed() + wanted > height)
    {
        show_apps = false;
    }
    if (fixed() + wanted > height)
    {
        description_lines = 1;
    }
    if (fixed() + wanted > height)
    {
        show_metrics = false;
    }
    if (fixed() + wanted > height)
    {
        description_lines = 0;
    }
    const size_t visible = static_cast<size_t>((std::max)(1, (std::min)(8, height - fixed())));
    scroll = view.rows.size() <= visible ? 0 : scroll_to_cursor(scroll, cursor, visible);

    card.top(view.saved_tab ? "NEBULA · Gardés" : "NEBULA · Session");
    card.row({{"● ", view.status_tone}, {view.status, Tone::Strong}},
             {{view.uptime, Tone::Muted}});
    if (show_metrics)
    {
        const int spark = small ? 6 : 12;
        const std::string gap = small ? "  " : "    ";
        Spans left = {{"CPU ", Tone::Muted}, {percent_text(view.cpu) + " ", Tone::Text},
                      {sparkline(view.cpu_history, spark, theme.fine_glyphs), Tone::Accent},
                      {gap + "GPU ", Tone::Muted}, {percent_text(view.gpu) + " ", Tone::Text},
                      {sparkline(view.gpu_history, spark, theme.fine_glyphs), Tone::Accent},
                      {gap + "RAM ", Tone::Muted}};
        if (!small)
        {
            for (const auto& span : gauge(static_cast<size_t>((std::max)(0.0, view.ram)),
                                          100, 8, Tone::Accent))
            {
                left.push_back(span);
            }
        }
        left.push_back({percent_text(view.ram), Tone::Text});
        card.row(left, {{small ? "" : view.own_usage, Tone::Muted}});
    }
    Spans progress;
    if (!small)
    {
        progress.push_back({"Réglages  ", Tone::Muted});
    }
    for (const auto& span : gauge(view.active, view.total, small ? 14 : 20))
    {
        progress.push_back(span);
    }
    progress.push_back({"  " + std::to_string(view.active) + "/" +
                        std::to_string(view.total) + " actifs", Tone::Text});
    card.row(progress, {{view.failed ? std::to_string(view.failed) +
        (view.failed > 1 ? " échecs" : " échec") : "", Tone::Bad}});
    if (!view.measure.empty())
    {
        card.row({{view.measure, Tone::Accent}});
    }
    if (show_apps)
    {
        card.row({{view.apps, Tone::Muted}});
    }
    card.divider();

    Frame frame;
    const auto tabs_cells = [&](bool counts)
    {
        int cells = 0;
        for (const auto& tab : view.tabs)
        {
            cells += text_cells(tab_text(tab, counts)) + 2;
        }
        return cells;
    };
    const std::string position = view.rows.empty() ? "" :
        std::to_string(cursor + 1) + "/" + std::to_string(view.rows.size());
    if (!small && tabs_cells(false) <= card.inner())
    {
        const bool counts = tabs_cells(true) <= card.inner();
        Spans tabs;
        int column = 2;
        frame.tabs_line = static_cast<int>(card.line_count());
        for (size_t index = 0; index < view.tabs.size(); ++index)
        {
            const bool selected = index == view.tab;
            const std::string text = tab_text(view.tabs[index], counts);
            tabs.push_back({(selected ? "[" : " ") + text + (selected ? "]" : " "),
                            selected ? Tone::Selected : Tone::Text});
            const int cells = text_cells(text) + 2;
            frame.tabs.emplace_back(column, column + cells);
            column += cells;
        }
        card.row(tabs);
    }
    else if (view.tab < view.tabs.size())
    {
        card.row({{"‹ ", Tone::Accent}, {tab_text(view.tabs[view.tab], true), Tone::Strong},
                  {" ›", Tone::Accent}}, {{position, Tone::Muted}});
    }
    card.divider();
    for (size_t line = 0; line < visible; ++line)
    {
        const size_t index = scroll + line;
        if (index >= view.rows.size())
        {
            Spans empty;
            empty.push_back({line == 0 ? view.empty_text : "", Tone::Muted});
            card.row(empty);
            continue;
        }
        const SessionRow& item = view.rows[index];
        const bool selected = index == cursor;
        Spans left = {{selected ? "▌ " : "  ", Tone::Accent}};
        if (item.action)
        {
            left.push_back({"+ ", Tone::Accent});
        }
        else
        {
            for (const auto& span : state_mark(item.kind, theme))
            {
                left.push_back(span);
            }
        }
        left.push_back({item.label, selected ? Tone::Accent : Tone::Text});
        Spans right;
        if (!item.value.empty())
        {
            right.push_back({"‹ " + item.value + " ›  ", Tone::Accent});
        }
        if (item.saved && !view.saved_tab && !small)
        {
            right.push_back({"Gardé  ", Tone::Accent});
        }
        right.push_back({item.state, item.action ? Tone::Muted : state_tone(item.kind)});
        card.row(left, right);
    }
    if (description_lines)
    {
        card.divider();
        auto lines = wrap(view.description, card.inner(), description_lines);
        lines.resize(description_lines);
        for (const auto& line : lines)
        {
            card.row({{line, Tone::Text}});
        }
    }
    if (!view.message.empty())
    {
        card.row({{view.message, view.message_tone}});
    }
    card.bottom(!small && view.rows.size() > visible ? position : "");
    if (view.saved_tab)
    {
        card.footer({{"↑↓", "Réglage"}, {"R", "Réappliquer"}, {"S", "Ne plus garder"},
                     {"←→", "Catégorie"}, {"Tab", "Actions"}, {"Q", "Arrêter"}});
    }
    else if (small)
    {
        card.footer({{"↑↓", "Réglage"}, {"←→", "Catégorie"}, {"Entrée", "Activer"},
                     {"Tab", "Actions"}});
    }
    else
    {
        card.footer({{"↑↓", "Réglage"}, {"←→", "Catégorie"}, {"Entrée", "Activer"},
                     {"+/-", "Valeur"}, {"A", "Tout activer"}, {"Tab", "Actions"},
                     {"Q", "Arrêter"}});
    }
    frame.lines = card.take(height);
    if (frame.tabs_line >= static_cast<int>(frame.lines.size()))
    {
        frame.tabs_line = -1;
    }
    return frame;
}

// Bytes for one write: only changed rows, inside a synchronized update.
inline std::string frame_bytes(const std::vector<std::string>& previous,
                               const std::vector<std::string>& next,
                               int columns, int height)
{
    std::string rows;
    for (size_t index : changed_frame_rows(previous, next))
    {
        if (index >= next.size() || index >= static_cast<size_t>(height))
        {
            continue;
        }
        rows += "\033[" + std::to_string(index + 1) + ";1H" + RESET_STYLE + next[index];
        // At full width the cursor still sits on the last cell: erasing would eat it.
        if (line_cells(next[index]) < columns)
        {
            rows += "\033[K";
        }
    }
    if ((previous.empty() || previous.size() > next.size()) &&
        next.size() < static_cast<size_t>(height))
    {
        rows += "\033[" + std::to_string(next.size() + 1) + ";1H\033[J";
    }
    return rows.empty() ? rows : "\033[?2026h\033[?25l" + rows + "\033[?2026l";
}

} // namespace Render
