#include "input_test.hpp"
#include "input_stats.hpp"

#include <windows.h>
#include <cstdio>
#include <iterator>

namespace
{
constexpr wchar_t CLASS_NAME[] = L"NebulaInputTest";
constexpr UINT_PTR REFRESH_TIMER = 1;

struct TestState
{
    InputStats stats;
    LARGE_INTEGER frequency{};
    HFONT title = nullptr;
    HFONT text = nullptr;
    bool closed = false;
};

double now_ms(const TestState& state)
{
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) * 1000.0 /
           static_cast<double>(state.frequency.QuadPart);
}

void read_input(TestState& state, HRAWINPUT handle)
{
    const double now = now_ms(state);
    RAWINPUT input{};
    UINT size = sizeof(input);
    if (GetRawInputData(handle, RID_INPUT, &input, &size,
                        sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1) ||
        input.header.dwType != RIM_TYPEMOUSE)
    {
        return;
    }
    const RAWMOUSE& mouse = input.data.mouse;
    if (mouse.lLastX || mouse.lLastY)
    {
        state.stats.add_motion(now);
    }
    if (mouse.usButtonFlags & RI_MOUSE_LEFT_BUTTON_DOWN)
    {
        state.stats.add_button(true, now);
    }
    if (mouse.usButtonFlags & RI_MOUSE_LEFT_BUTTON_UP)
    {
        state.stats.add_button(false, now);
    }
}

void paint(HWND window, const TestState& state)
{
    PAINTSTRUCT paint_info{};
    HDC target = BeginPaint(window, &paint_info);
    if (!target)
    {
        return;
    }
    RECT area{};
    GetClientRect(window, &area);
    HDC canvas = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, area.right, area.bottom);
    HGDIOBJ old_bitmap = SelectObject(canvas, bitmap);
    HBRUSH background = CreateSolidBrush(RGB(18, 18, 26));
    FillRect(canvas, &area, background);
    DeleteObject(background);
    SetBkMode(canvas, TRANSPARENT);

    wchar_t line[160]{};
    RECT row{28, 24, area.right - 28, 84};
    HGDIOBJ old_font = SelectObject(canvas, state.title);
    SetTextColor(canvas, RGB(163, 148, 243));
    if (state.stats.measured())
    {
        std::swprintf(line, std::size(line), L"%u Hz", state.stats.polling_hz());
    }
    else
    {
        std::swprintf(line, std::size(line), L"Bougez vite la souris");
    }
    DrawTextW(canvas, line, -1, &row, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

    SelectObject(canvas, state.text);
    SetTextColor(canvas, RGB(225, 225, 235));
    row = {28, 96, area.right - 28, 126};
    std::swprintf(line, std::size(line), L"Intervalle p99 : %.2f ms",
                  state.stats.interval_p99());
    DrawTextW(canvas, line, -1, &row, DT_LEFT | DT_SINGLELINE);
    row = {28, 128, area.right - 28, 158};
    std::swprintf(line, std::size(line), L"Clics gauches : %u   Doubles suspects : %u",
                  state.stats.clicks(), state.stats.bounces());
    DrawTextW(canvas, line, -1, &row, DT_LEFT | DT_SINGLELINE);
    SetTextColor(canvas, RGB(140, 150, 170));
    row = {28, 178, area.right - 28, area.bottom - 12};
    DrawTextW(canvas,
              L"Faites de grands cercles, puis cliquez plusieurs fois ici.\n"
              L"Lecture seule : votre souris n'est pas modifi\u00e9e.\n"
              L"\u00c9chap pour terminer.",
              -1, &row, DT_LEFT | DT_WORDBREAK);

    BitBlt(target, 0, 0, area.right, area.bottom, canvas, 0, 0, SRCCOPY);
    SelectObject(canvas, old_font);
    SelectObject(canvas, old_bitmap);
    DeleteObject(bitmap);
    DeleteDC(canvas);
    EndPaint(window, &paint_info);
}

LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wide, LPARAM parameter)
{
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(parameter);
        SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return DefWindowProcW(window, message, wide, parameter);
    }
    auto* state = reinterpret_cast<TestState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!state)
    {
        return DefWindowProcW(window, message, wide, parameter);
    }
    switch (message)
    {
    case WM_INPUT:
        read_input(*state, reinterpret_cast<HRAWINPUT>(parameter));
        return DefWindowProcW(window, message, wide, parameter);
    case WM_TIMER:
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(window, *state);
        return 0;
    case WM_KEYDOWN:
        if (wide == VK_ESCAPE)
        {
            DestroyWindow(window);
        }
        return 0;
    case WM_DESTROY:
        KillTimer(window, REFRESH_TIMER);
        state->closed = true;
        return 0;
    default:
        return DefWindowProcW(window, message, wide, parameter);
    }
}
}

InputTest::Result InputTest::run()
{
    Result result;
    TestState state;
    QueryPerformanceFrequency(&state.frequency);

    WNDCLASSEXW definition{};
    definition.cbSize = sizeof(definition);
    definition.lpfnWndProc = window_procedure;
    definition.hInstance = GetModuleHandleW(nullptr);
    definition.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    definition.lpszClassName = CLASS_NAME;
    if (!RegisterClassExW(&definition) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        result.error = "Fen\xC3\xAAtre de test indisponible";
        return result;
    }
    state.title = CreateFontW(-40, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Segoe UI");
    state.text = CreateFontW(-18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Segoe UI");

    constexpr int WIDTH = 580;
    constexpr int HEIGHT = 330;
    HWND window = CreateWindowExW(WS_EX_TOPMOST, CLASS_NAME, L"Nebula - Test souris",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        (GetSystemMetrics(SM_CXSCREEN) - WIDTH) / 2,
        (GetSystemMetrics(SM_CYSCREEN) - HEIGHT) / 2,
        WIDTH, HEIGHT, nullptr, nullptr, definition.hInstance, &state);
    if (window)
    {
        // Input is received only while this window has the focus.
        RAWINPUTDEVICE device{0x01, 0x02, 0, window};
        if (RegisterRawInputDevices(&device, 1, sizeof(device)))
        {
            SetTimer(window, REFRESH_TIMER, 250, nullptr);
            ShowWindow(window, SW_SHOWNORMAL);
            SetForegroundWindow(window);
            MSG message{};
            while (!state.closed)
            {
                const BOOL received = GetMessageW(&message, nullptr, 0, 0);
                if (received <= 0)
                {
                    if (received == 0)
                    {
                        PostQuitMessage(static_cast<int>(message.wParam));
                    }
                    break;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            device.dwFlags = RIDEV_REMOVE;
            device.hwndTarget = nullptr;
            RegisterRawInputDevices(&device, 1, sizeof(device));
        }
        else
        {
            result.error = "Lecture de la souris indisponible";
        }
        if (!state.closed)
        {
            DestroyWindow(window);
        }
    }
    else
    {
        result.error = "Fen\xC3\xAAtre de test indisponible";
    }
    DeleteObject(state.title);
    DeleteObject(state.text);
    UnregisterClassW(CLASS_NAME, definition.hInstance);

    result.measured = state.stats.measured();
    result.polling_hz = state.stats.polling_hz();
    result.interval_p99_ms = state.stats.interval_p99();
    result.clicks = state.stats.clicks();
    result.suspicious_double_clicks = state.stats.bounces();
    result.shortest_click_ms = state.stats.shortest_click();
    return result;
}
