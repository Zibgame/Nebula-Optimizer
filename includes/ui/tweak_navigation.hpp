#pragma once

#include "optimizer.hpp"

#include <string>
#include <vector>

inline size_t move_carousel(size_t current, int direction, size_t count)
{
    if (!count)
        return 0;
    if (direction > 0)
        return (current + 1) % count;
    if (direction < 0)
        return (current + count - 1) % count;
    return current;
}

inline std::vector<size_t> tweaks_in_category(
    const std::vector<Optimizer::TweakSetting>& settings,
    const std::string& category)
{
    std::vector<size_t> indices;
    for (size_t index = 0; index < settings.size(); ++index)
        if (settings[index].category == category)
            indices.push_back(index);
    return indices;
}

inline size_t move_tweak_cursor(size_t current, int direction, size_t count)
{
    if (count == 0)
        return 0;
    if (direction > 0 && current + 1 < count)
        return current + 1;
    if (direction < 0 && current > 0)
        return current - 1;
    return current < count ? current : count - 1;
}

inline size_t scroll_to_cursor(size_t scroll, size_t cursor, size_t visible)
{
    if (visible == 0)
        visible = 1;
    if (cursor < scroll)
        return cursor;
    if (cursor >= scroll + visible)
        return cursor - visible + 1;
    return scroll;
}
