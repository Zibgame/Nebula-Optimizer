#pragma once

#include "optimizer.hpp"

#include <algorithm>
#include <string>
#include <vector>

// Already: the PC had this value before Nebula, which leaves it alone.
enum class ViewState { Applied, Already, NotApplied, Failed };

struct ViewCounts {
    size_t applied = 0;
    size_t already = 0;
    size_t not_applied = 0;
    size_t failed = 0;
};

inline ViewState view_state(const Optimizer::TweakSetting& setting, bool in_session = true)
{
    if (!setting.durable.drift && setting.durable.base &&
        (!in_session || !setting.enabled))
    {
        return ViewState::Already;
    }
    if (setting.durable.drift || !setting.enabled ||
        setting.status == Optimizer::TweakStatus::Off)
        return ViewState::NotApplied;
    switch (setting.status) {
    case Optimizer::TweakStatus::Applied:
    case Optimizer::TweakStatus::Configured:
    case Optimizer::TweakStatus::RestartRequired:
        return ViewState::Applied;
    case Optimizer::TweakStatus::AlreadyConfigured:
        return ViewState::Already;
    case Optimizer::TweakStatus::Skipped:
    case Optimizer::TweakStatus::Unsupported:
    case Optimizer::TweakStatus::Off:
    case Optimizer::TweakStatus::On:
        return ViewState::NotApplied;
    case Optimizer::TweakStatus::AccessDenied:
    case Optimizer::TweakStatus::Failed:
    case Optimizer::TweakStatus::RestoreIncomplete:
        return ViewState::Failed;
    }
    return ViewState::NotApplied;
}

inline ViewCounts view_counts(const std::vector<Optimizer::TweakSetting>& settings,
                              bool in_session = true)
{
    ViewCounts result;
    for (const auto& setting : settings) {
        switch (view_state(setting, in_session)) {
        case ViewState::Applied: ++result.applied; break;
        case ViewState::Already: ++result.already; break;
        case ViewState::NotApplied: ++result.not_applied; break;
        case ViewState::Failed: ++result.failed; break;
        }
    }
    return result;
}

inline std::vector<size_t> changed_frame_rows(
    const std::vector<std::string>& previous,
    const std::vector<std::string>& next)
{
    std::vector<size_t> changed;
    const size_t count=(std::max)(previous.size(),next.size());
    for (size_t i=0;i<count;++i)
        if (i>=previous.size() || i>=next.size() || previous[i]!=next[i])
            changed.push_back(i);
    return changed;
}
