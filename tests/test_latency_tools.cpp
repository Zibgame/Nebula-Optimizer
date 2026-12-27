#include "input_stats.hpp"
#include "latency_check.hpp"

#include <iostream>

int main()
{
    bool okay = true;
    for (const unsigned rate : {125u, 1000u, 8000u})
    {
        InputStats stats;
        const double step = 1000.0 / rate;
        double now = 5.0;
        for (unsigned event = 0; event < rate * 2; ++event, now += step)
        {
            stats.add_motion(now);
        }
        // A pause must not lower the measured rate.
        now += 3000.0;
        for (unsigned event = 0; event < rate; ++event, now += step)
        {
            stats.add_motion(now);
        }
        const unsigned measured = stats.polling_hz();
        okay = stats.measured() && measured + rate / 50 >= rate &&
               measured <= rate + rate / 50 && okay;
    }
    InputStats clicks;
    okay = !clicks.measured() && clicks.polling_hz() == 0 && okay;
    clicks.add_button(true, 100.0);
    clicks.add_button(false, 160.0);
    clicks.add_button(true, 165.0);
    clicks.add_button(false, 210.0);
    clicks.add_button(true, 400.0);
    clicks.add_button(false, 480.0);
    okay = clicks.clicks() == 3 && clicks.bounces() == 1 &&
           clicks.shortest_click() == 45.0 && okay;

    const auto items = LatencyCheck::run();
    okay = !items.empty() && okay;
    for (const auto& item : items)
    {
        okay = !item.label.empty() && !item.value.empty() && !item.advice.empty() && okay;
        std::cout << item.label << " | " << item.value << " | "
                  << static_cast<int>(item.verdict) << " | " << item.advice << '\n';
    }
    if (!okay)
    {
        std::cerr << "Latency tools test failed\n";
    }
    return okay ? 0 : 1;
}
