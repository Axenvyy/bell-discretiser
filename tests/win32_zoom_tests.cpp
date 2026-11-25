#include "../src/win32_app.cpp"

#include <cstdlib>
#include <iostream>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

bool close_enough(double a, double b) {
    return std::abs(a - b) < 1e-8;
}

void test_zoom(HWND window) {
    const double original_half_range = g_plot_half_range;
    require(original_half_range > 0.0, "Default histogram should have a positive range.");

    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kZoomInButton, BN_CLICKED), 0);
    require(g_zoom_active && close_enough(g_zoom_target, kZoomStep),
            "Zoom-in button should set the shared zoom target.");
    Sleep(30);
    SendMessageW(window, WM_TIMER, kZoomTimer, 0);
    require(g_zoom > 1.0 && g_zoom < g_zoom_target,
            "Zoom should animate rather than jump to its target.");

    g_zoom_last_tick = GetTickCount64() - 1000;
    SendMessageW(window, WM_TIMER, kZoomTimer, 0);
    const double zoom = g_zoom;
    const double base_range = g_zoom_base_half_range;
    SendMessageW(g_tracks[0], TBM_SETPOS, TRUE, 750);
    SendMessageW(window, WM_HSCROLL, TB_THUMBTRACK,
                 reinterpret_cast<LPARAM>(g_tracks[0]));
    const auto bounds = plot_x_bounds();
    require(close_enough(g_parameters.mean, 2.5) &&
                close_enough((bounds.first + bounds.second) / 2.0, g_parameters.mean) &&
                close_enough((bounds.second - bounds.first) / 2.0, base_range / zoom) &&
                close_enough(plot_y_max(4.2), 4.2 / zoom) &&
                close_enough(map_y(0.0, plot_y_max(4.2), {0, 0, 500, 500}), 500),
            "Changing the mean should preserve zoom and keep the view centered on it.");

    POINT point = {200, 300};
    ClientToScreen(window, &point);
    const LPARAM position = MAKELPARAM(static_cast<short>(point.x), static_cast<short>(point.y));
    SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA / 2), position);
    require(close_enough(g_zoom_target, kZoomStep * std::sqrt(kZoomStep)),
            "Partial wheel deltas should make proportional zoom changes.");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kZoomOutButton, BN_CLICKED), 0);
    require(close_enough(g_zoom_target, std::sqrt(kZoomStep)),
            "Zoom-out button should reduce the zoom target.");

    change_zoom(1000.0);
    require(close_enough(g_zoom_target, kMaxZoom), "Zoom should be capped at the maximum.");
    change_zoom(-1000.0);
    require(close_enough(g_zoom_target, kMinZoom), "Zoom should be capped at the minimum.");

    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kResetScaleButton, BN_CLICKED), 0);
    const auto reset_bounds = plot_x_bounds();
    require(!g_zoom_active && close_enough(g_zoom, 1.0) &&
                close_enough(g_zoom_target, 1.0) &&
                close_enough(reset_bounds.first, -reset_bounds.second),
            "Reset should restore the unzoomed, zero-centered view.");
}

void test_clipping() {
    g_parameters = {};
    g_parameters.sigma = 0.1;
    g_parameters.grain_size = 0.001;
    g_histogram = bell::discretise(g_parameters);
    g_zoom_active = true;
    g_center_blend = 1.0;
    g_zoom = kMaxZoom;
    g_zoom_base_half_range = 2.0;

    HDC screen = GetDC(nullptr);
    require(screen != nullptr, "Could not obtain test drawing context.");
    HDC buffer = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 500, 500);
    ReleaseDC(nullptr, screen);
    require(buffer != nullptr && bitmap != nullptr, "Could not create test drawing buffer.");
    HGDIOBJ previous = SelectObject(buffer, bitmap);
    draw_histogram_panel(buffer, {0, 0, 500, 500});

    bool bar_inside_plot = false;
    bool bar_above_plot = false;
    for (int x = 87; x < 472; ++x) {
        bar_inside_plot = bar_inside_plot || GetPixel(buffer, x, 71) == RGB(119, 124, 255);
        bar_above_plot = bar_above_plot || GetPixel(buffer, x, 69) == RGB(119, 124, 255);
    }

    g_zoom = 3.0;
    draw_density_panel(buffer, {0, 0, 500, 500});
    bool curve_inside_plot = false;
    bool curve_above_plot = false;
    for (int x = 87; x < 472; ++x) {
        curve_above_plot = curve_above_plot || GetPixel(buffer, x, 69) == RGB(80, 190, 255);
        for (int y = 110; y < 458; ++y) {
            curve_inside_plot = curve_inside_plot || GetPixel(buffer, x, y) == RGB(80, 190, 255);
        }
    }
    SelectObject(buffer, previous);
    DeleteObject(bitmap);
    DeleteDC(buffer);
    require(bar_inside_plot && !bar_above_plot,
            "Zoomed histogram bars should be drawn and clipped to the plot.");
    require(curve_inside_plot && !curve_above_plot,
            "The zoomed density curve should be drawn and clipped to the plot.");
}

}  // namespace

int main() {
    HWND window = nullptr;
    try {
        INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_BAR_CLASSES};
        InitCommonControlsEx(&controls);
        WNDCLASSW window_class = {};
        window_class.lpfnWndProc = window_proc;
        window_class.hInstance = GetModuleHandleW(nullptr);
        window_class.lpszClassName = L"BellZoomTestWindow";
        require(RegisterClassW(&window_class) != 0, "Could not register test window.");
        window = CreateWindowExW(0, window_class.lpszClassName, L"Zoom test",
                                 WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, 0, 1280, 820,
                                 nullptr, nullptr, window_class.hInstance, nullptr);
        require(window != nullptr, "Could not create test window.");
        test_zoom(window);
        test_clipping();
        DestroyWindow(window);
        std::cout << "Windows zoom tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        if (window != nullptr) {
            DestroyWindow(window);
        }
        std::cerr << "Zoom test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
