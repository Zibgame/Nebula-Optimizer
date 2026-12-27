#pragma once

#include <string>
#include <vector>

// Read-only latency review. Nothing here writes a Windows setting, and pointer
// settings are never read.
namespace LatencyCheck
{
    enum class Verdict
    {
        Good,
        Improve,
        Manual
    };

    struct Item
    {
        std::string label;
        std::string value;
        std::string advice;
        Verdict verdict = Verdict::Manual;
    };

    std::vector<Item> run();
}
