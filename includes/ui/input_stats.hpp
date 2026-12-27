#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

// Turns raw input timestamps (milliseconds) into a polling rate and click
// statistics. Pure code, so it can be tested without a mouse.
class InputStats
{
public:
    // A longer gap means the hand stopped, not that the mouse polled slowly.
    static constexpr double PAUSE_MS = 20.0;
    static constexpr double WINDOW_MS = 100.0;
    static constexpr double BOUNCE_MS = 25.0;
    static constexpr std::size_t MAX_SAMPLES = 80000;

    void add_motion(double now)
    {
        if (!_has_motion || now - _last_motion > PAUSE_MS)
        {
            _has_motion = true;
            _last_motion = now;
            _window_start = now;
            _window_events = 0;
            return;
        }
        if (_intervals.size() < MAX_SAMPLES)
        {
            _intervals.push_back(now - _last_motion);
        }
        _last_motion = now;
        ++_window_events;
        const double elapsed = now - _window_start;
        if (elapsed >= WINDOW_MS)
        {
            if (_rates.size() < MAX_SAMPLES)
            {
                _rates.push_back(_window_events * 1000.0 / elapsed);
            }
            _window_start = now;
            _window_events = 0;
        }
    }

    void add_button(bool down, double now)
    {
        if (down)
        {
            if (_has_release && now - _last_release < BOUNCE_MS)
            {
                ++_bounces;
            }
            _pressed = true;
            _last_press = now;
            ++_clicks;
            return;
        }
        if (_pressed)
        {
            const double held = now - _last_press;
            _shortest_click = _shortest_click == 0.0
                ? held : (std::min)(_shortest_click, held);
        }
        _pressed = false;
        _has_release = true;
        _last_release = now;
    }

    // Slow movement sends fewer reports, so the fast windows show the real rate.
    unsigned polling_hz() const
    {
        return static_cast<unsigned>(percentile(_rates, 0.90) + 0.5);
    }

    double interval_p99() const
    {
        return percentile(_intervals, 0.99);
    }

    bool measured() const
    {
        return _rates.size() >= 5;
    }

    unsigned clicks() const
    {
        return _clicks;
    }

    unsigned bounces() const
    {
        return _bounces;
    }

    double shortest_click() const
    {
        return _shortest_click;
    }

private:
    static double percentile(std::vector<double> values, double rank)
    {
        if (values.empty())
        {
            return 0.0;
        }
        const std::size_t index = static_cast<std::size_t>(
            rank * static_cast<double>(values.size() - 1));
        std::nth_element(values.begin(), values.begin() + index, values.end());
        return values[index];
    }

    std::vector<double> _intervals;
    std::vector<double> _rates;
    double _last_motion = 0.0;
    double _window_start = 0.0;
    double _last_press = 0.0;
    double _last_release = 0.0;
    double _shortest_click = 0.0;
    unsigned _window_events = 0;
    unsigned _clicks = 0;
    unsigned _bounces = 0;
    bool _has_motion = false;
    bool _has_release = false;
    bool _pressed = false;
};
