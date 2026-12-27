#pragma once

#include <string>

// Observes raw input inside its own focused window. It never changes, hooks or
// injects input, and never reads pointer speed or acceleration.
namespace InputTest
{
    struct Result
    {
        bool measured = false;
        unsigned polling_hz = 0;
        double interval_p99_ms = 0.0;
        unsigned clicks = 0;
        unsigned suspicious_double_clicks = 0;
        double shortest_click_ms = 0.0;
        std::string error;
    };

    // Blocks while the test window is open. Escape or closing it ends the test.
    Result run();
}
