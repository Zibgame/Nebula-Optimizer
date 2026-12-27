#pragma once

#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

// Whole-GPU load from Windows counters. Opened on first use and closed while
// the game is in front, so it costs nothing during play.
class GpuMonitor
{
public:
    GpuMonitor() = default;
    GpuMonitor(const GpuMonitor&) = delete;
    GpuMonitor& operator=(const GpuMonitor&) = delete;

    ~GpuMonitor()
    {
        close();
    }

    void close()
    {
        if (_query)
        {
            PdhCloseQuery(_query);
        }
        _query = nullptr;
        _counter = nullptr;
    }

    // Percentage of the busiest engine, or -1 when Windows gives no value yet.
    double sample()
    {
        if (_unavailable || (!_query && !open()))
        {
            return -1.0;
        }
        if (PdhCollectQueryData(_query) != ERROR_SUCCESS)
        {
            return -1.0;
        }
        DWORD bytes = 0;
        DWORD count = 0;
        if (PdhGetFormattedCounterArrayW(_counter, PDH_FMT_DOUBLE, &bytes, &count,
                                         nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA))
        {
            return -1.0;
        }
        _buffer.resize(bytes);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(_buffer.data());
        if (PdhGetFormattedCounterArrayW(_counter, PDH_FMT_DOUBLE, &bytes, &count,
                                         items) != ERROR_SUCCESS)
        {
            return -1.0;
        }
        std::map<std::wstring, double> engines;
        for (DWORD index = 0; index < count; ++index)
        {
            if (items[index].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA &&
                items[index].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA)
            {
                continue;
            }
            const std::wstring name = items[index].szName;
            const size_t adapter = name.find(L"luid_");
            engines[adapter == std::wstring::npos ? name : name.substr(adapter)] +=
                items[index].FmtValue.doubleValue;
        }
        double busiest = 0.0;
        for (const auto& engine : engines)
        {
            busiest = (std::max)(busiest, engine.second);
        }
        return engines.empty() ? -1.0 : (std::min)(100.0, busiest);
    }

private:
    bool open()
    {
        if (PdhOpenQueryW(nullptr, 0, &_query) != ERROR_SUCCESS)
        {
            _query = nullptr;
            _unavailable = true;
            return false;
        }
        if (PdhAddEnglishCounterW(_query,
                L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0,
                &_counter) != ERROR_SUCCESS)
        {
            close();
            _unavailable = true;
            return false;
        }
        return true;
    }

    PDH_HQUERY _query = nullptr;
    PDH_HCOUNTER _counter = nullptr;
    // Reused between samples.
    std::vector<unsigned char> _buffer;
    bool _unavailable = false;
};
