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

void test_automatic_history(HWND window) {
    MSG message = {};
    require(PeekMessageW(&message, window, kInitialCalculation, kInitialCalculation, PM_REMOVE),
            "Startup should queue an automatic calculation.");
    DispatchMessageW(&message);
    require(GetParent(g_iteration_track) == window &&
                g_history.has_value() && g_history->iterations.size() == 11 &&
                IsWindowEnabled(g_iteration_track),
            "Startup should calculate history and enable the iteration slider.");
    SetWindowTextW(GetDlgItem(window, kIterationEdit), L"2");
    require(!g_history.has_value() && !IsWindowEnabled(g_iteration_track),
            "Changing the iteration count should invalidate stale history.");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRunEngineButton, BN_CLICKED), 0);
    require(g_history.has_value() && g_history->iterations.size() == 3 &&
                IsWindowEnabled(g_iteration_track),
            "Recalculation should restore the slider for the new history.");
    SendMessageW(g_iteration_track, TBM_SETPOS, TRUE, 1);
    SendMessageW(window, WM_HSCROLL, TB_THUMBTRACK, reinterpret_cast<LPARAM>(g_iteration_track));
    require(g_view_iteration == 1 && viewed_iteration()->number == 1,
            "Moving the slider should show the selected iteration.");
    SetWindowTextW(g_edits[0], L"0.25");
    require(!g_history.has_value() && !IsWindowEnabled(g_iteration_track),
            "Editing a model parameter should invalidate the old history immediately.");
    sync_control(0);
}

void test_layout(HWND window) {
    const int ids[] = {kMeanEdit, kSigmaEdit, kWidthEdit, kGrainEdit,
                       kMeanTrack, kSigmaTrack, kWidthTrack, kGrainTrack,
                       kRoundingModeButton, kEstimateButton, kExportButton,
                       kZoomOutButton, kZoomInButton, kResetScaleButton,
                       kIterationEdit, kEngineSelect, kRunEngineButton, kViewHistoryButton,
                       kExportHistoryButton, kIterationTrack, kKernelEdit};
    for (int width : {1040, 1280}) {
        SetWindowPos(window, nullptr, 0, 0, width, 680, SWP_NOMOVE | SWP_NOZORDER);
        RECT client = {};
        GetClientRect(window, &client);
        RECT controls[sizeof(ids) / sizeof(ids[0])] = {};
        for (std::size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) {
            HWND control = GetDlgItem(window, ids[i]);
            require(control != nullptr, "Every layout control should exist.");
            GetWindowRect(control, &controls[i]);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&controls[i]), 2);
            require(controls[i].left >= 0 && controls[i].right <= client.right &&
                        controls[i].top >= 0 && controls[i].bottom < kChartTop &&
                        controls[i].right > controls[i].left,
                    "Controls should fit above the charts.");
            for (std::size_t j = 0; j < i; ++j) {
                RECT overlap = {};
                require(!IntersectRect(&overlap, &controls[i], &controls[j]),
                        "Controls should not overlap.");
            }
        }
        require(client.bottom - 66 - kChartTop > 112,
                "The charts should retain a usable plot area.");
    }
    SetWindowPos(window, nullptr, 0, 0, 1280, 820, SWP_NOMOVE | SWP_NOZORDER);
}

void test_rounding_mode(HWND window) {
    require(g_parameters.ceil_first && !g_histogram.bins.empty(),
            "The default mode should start with ceil.");
    const auto original = g_histogram.bins;
    g_fit = bell::estimate_parameters(g_histogram);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRoundingModeButton, BN_CLICKED), 0);
    require(!g_parameters.ceil_first && !g_histogram.parameters.ceil_first &&
                !g_fit.has_value() && g_histogram.bins.size() == original.size(),
            "The mode button should switch the histogram and clear the old fit.");
    require(g_histogram.bins[1].grains ==
                static_cast<std::uint64_t>(std::floor(original[1].probability /
                                                      g_parameters.grain_size)),
            "Mode zero should start with floor.");
    wchar_t text[80] = {};
    GetWindowTextW(GetDlgItem(window, kRoundingModeButton), text, 80);
    require(std::wstring(text) == L"Mode 0: floor first",
            "The mode button should show the selected pattern.");
    refresh_model();
    require(!g_parameters.ceil_first && !g_histogram.parameters.ceil_first,
            "Recalculation should retain the selected mode.");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRoundingModeButton, BN_CLICKED), 0);
    require(g_parameters.ceil_first && g_histogram.bins[1].grains == original[1].grains,
            "The mode button should switch back to ceil first.");
}

void test_adapter_ui(HWND window) {
    HWND selector = GetDlgItem(window, kEngineSelect);
    const auto& options = engine::available_engines();
    require(!options.empty() &&
                SendMessageW(selector, CB_GETCOUNT, 0, 0) ==
                    static_cast<LRESULT>(options.size() + 1) &&
                selected_engine(selector) == &options[0] &&
                std::wstring(selected_engine(selector)->name) == L"Identity",
            "The selector should default to the available identity rule.");
    for (std::size_t i = 0; i < options.size(); ++i) {
        SendMessageW(selector, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
        const LRESULT length = SendMessageW(selector, CB_GETLBTEXTLEN, static_cast<WPARAM>(i), 0);
        require(length >= 0, "The registered rule should have a visible name.");
        std::wstring name(static_cast<std::size_t>(length) + 1, L'\0');
        SendMessageW(selector, CB_GETLBTEXT, static_cast<WPARAM>(i),
                     reinterpret_cast<LPARAM>(&name[0]));
        name.resize(static_cast<std::size_t>(length));
        require(selected_engine(selector) == &options[i] && name == options[i].name,
                "The selector should contain each registered engine in order.");
    }
    SendMessageW(selector, CB_SETCURSEL, 0, 0);
    SetWindowTextW(GetDlgItem(window, kIterationEdit), L"2");
    const bell::Histogram original = g_histogram;
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRunEngineButton, BN_CLICKED), 0);
    require(g_history.has_value() && g_history->iterations.size() == 3 && !g_show_history &&
                g_view_iteration == 2,
            "Running identity should show the last iteration in the normal graphs.");
    {
        HDC screen = GetDC(nullptr);
        HDC first = CreateCompatibleDC(screen);
        HDC second = CreateCompatibleDC(screen);
        HBITMAP first_bitmap = CreateCompatibleBitmap(screen, 600, 500);
        HBITMAP second_bitmap = CreateCompatibleBitmap(screen, 600, 500);
        ReleaseDC(nullptr, screen);
        HGDIOBJ first_previous = SelectObject(first, first_bitmap);
        HGDIOBJ second_previous = SelectObject(second, second_bitmap);
        g_view_iteration = 0;
        draw_density_panel(first, {0, 0, 600, 500});
        draw_histogram_panel(first, {0, 0, 600, 500});
        g_view_iteration = 1;
        draw_density_panel(second, {0, 0, 600, 500});
        draw_histogram_panel(second, {0, 0, 600, 500});
        bool same = true;
        for (int y = 0; y < 500 && same; ++y) {
            for (int x = 0; x < 600; ++x) {
                if (GetPixel(first, x, y) != GetPixel(second, x, y)) {
                    same = false;
                    break;
                }
            }
        }
        require(same, "Identity iteration 1 should draw exactly like iteration 0.");
        g_view_iteration = 2;
        SelectObject(first, first_previous);
        SelectObject(second, second_previous);
        DeleteObject(first_bitmap);
        DeleteObject(second_bitmap);
        DeleteDC(first);
        DeleteDC(second);
    }
    g_show_history = true;
    for (const adapter::Iteration& item : g_history->iterations) {
        require(item.histogram.parameters.mean == original.parameters.mean &&
                    item.histogram.parameters.sigma == original.parameters.sigma,
                "Identity history should plot the original Gaussian parameters without drift.");
    }
    require(g_histogram.bins.size() == original.bins.size() &&
                g_histogram.bins[1].grains == original.bins[1].grains,
            "Running the adapter should leave the source histogram unchanged.");
    HDC screen = GetDC(nullptr);
    require(screen != nullptr, "Could not obtain history drawing context.");
    HDC buffer = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 500, 500);
    ReleaseDC(nullptr, screen);
    require(buffer != nullptr && bitmap != nullptr, "Could not create history drawing buffer.");
    HGDIOBJ previous = SelectObject(buffer, bitmap);
    bool mean_drawn = false;
    bool sigma_drawn = false;
    draw_history_panel(buffer, {0, 0, 500, 500}, true);
    for (int y = 70; y < 458; ++y) {
        for (int x = 88; x < 100; ++x) {
            const COLORREF pixel = GetPixel(buffer, x, y);
            mean_drawn = mean_drawn || (GetBValue(pixel) > 160 && GetGValue(pixel) > 100);
        }
    }
    draw_history_panel(buffer, {0, 0, 500, 500}, false);
    for (int y = 70; y < 458; ++y) {
        for (int x = 88; x < 100; ++x) {
            const COLORREF pixel = GetPixel(buffer, x, y);
            sigma_drawn = sigma_drawn || (GetRValue(pixel) > 160 && GetGValue(pixel) > 90);
        }
    }
    SelectObject(buffer, previous);
    DeleteObject(bitmap);
    DeleteDC(buffer);
    require(mean_drawn && sigma_drawn, "Both parameter history plots should render.");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kViewHistoryButton, BN_CLICKED), 0);
    require(!g_show_history, "The history view button should restore the graph view.");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kViewHistoryButton, BN_CLICKED), 0);
    require(g_show_history, "The history view button should reopen the saved history.");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kViewHistoryButton, BN_CLICKED), 0);
}

class ShiftRule final : public engine::Transformation {
public:
    mutable std::size_t calls = 0;
    engine::Histogram apply(const engine::Histogram& input, std::size_t iteration) const override {
        require(iteration == calls + 1, "The selected rule should receive each iteration number.");
        ++calls;
        engine::Histogram result = input;
        ++result.first_index;
        return result;
    }
};

void test_engine_selection(HWND window) {
    HWND selector = GetDlgItem(window, kEngineSelect);
    ShiftRule shift;
    const engine::EngineOption option = {L"Test shift", &shift};
    const LRESULT index = SendMessageW(selector, CB_GETCOUNT, 0, 0);
    require(add_engine_option(selector, option), "Could not add the test rule.");
    require(SendMessageW(selector, CB_SETCURSEL, static_cast<WPARAM>(index), 0) == index,
            "Could not select the test rule.");
    require(g_history_rule == L"Identity", "Changing selection should not relabel old history.");
    SetWindowTextW(GetDlgItem(window, kIterationEdit), L"2");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRunEngineButton, BN_CLICKED), 0);
    require(shift.calls == 2 && g_history.has_value() && g_history->iterations.size() == 3 &&
                g_history->iterations.back().histogram.bins.front().index ==
                    g_histogram.bins.front().index + 2 &&
                g_history_rule == L"Test shift",
            "Running should apply the selected rule and retain its resulting history.");

    SetWindowTextW(GetDlgItem(window, kIterationEdit), L"0");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRunEngineButton, BN_CLICKED), 0);
    require(shift.calls == 2 && g_history->iterations.size() == 1 &&
                !IsWindowEnabled(g_iteration_track),
            "Zero iterations should retain the initial histogram without applying the rule.");
    SendMessageW(selector, CB_SETCURSEL, static_cast<WPARAM>(-1), 0);
    require(selected_engine(selector) == nullptr, "A missing selection should not resolve to a rule.");
    SendMessageW(selector, CB_SETCURSEL, 0, 0);
    SendMessageW(selector, CB_DELETESTRING, static_cast<WPARAM>(index), 0);
}

void test_custom_kernel(HWND window) {
    HWND selector = GetDlgItem(window, kEngineSelect);
    HWND kernel = GetDlgItem(window, kKernelEdit);
    const std::vector<std::int64_t> expected = {1, 2, 1};
    require(parse_kernel(L"[1, 2 1]") == expected, "Kernel text should parse.");
    bool rejected = false;
    try {
        (void)parse_kernel(L"1 x 1");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "Non-numeric kernel text should be rejected.");

    const LRESULT custom = SendMessageW(selector, CB_GETCOUNT, 0, 0) - 1;
    for (LRESULT i = 0; i <= custom; ++i) {
        SendMessageW(selector, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(kEngineSelect, CBN_SELCHANGE), 0);
        require((IsWindowEnabled(kernel) != FALSE) == (selected_engine(selector) == &g_custom_option),
                "The kernel box should be enabled only for the custom rule.");
    }
    SetWindowTextW(kernel, L"1 1 1");
    SetWindowTextW(GetDlgItem(window, kIterationEdit), L"2");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRunEngineButton, BN_CLICKED), 0);
    require(g_history.has_value() && g_history->iterations.size() == 3 &&
                g_history_rule == L"Custom kernel...",
            "A valid custom kernel should run.");
    SetWindowTextW(kernel, L"1 2 1");
    require(!g_history.has_value() && !IsWindowEnabled(g_iteration_track),
            "Editing a custom kernel should invalidate the old history.");
    SendMessageW(selector, CB_SETCURSEL, 0, 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kEngineSelect, CBN_SELCHANGE), 0);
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
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kRoundingModeButton, BN_CLICKED), 0);
    require(!g_parameters.ceil_first && close_enough(g_zoom, zoom) &&
                close_enough(g_zoom_base_half_range, base_range),
            "Changing rounding mode should retain the selected zoom.");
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

    POINT point = {200, kChartTop + 30};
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

void test_smooth_curve() {
    const UINT original_dpi = g_dpi;
    g_dpi = 96;
    const RECT plot = {20, 20, 480, 480};
    const int full_samples = density_sample_count(plot, -2.0, 2.0, -2.0, 2.0);
    const int partial_samples = density_sample_count(plot, -2.0, 2.0, -1.0, 1.0);
    require(full_samples >= 2 * (plot.right - plot.left) &&
                partial_samples < full_samples && partial_samples >= (plot.right - plot.left),
            "Curve sampling should follow the visible pixel width.");
    g_dpi = 192;
    require(density_sample_count(plot, -2.0, 2.0, -2.0, 2.0) >= 2 * full_samples,
            "High-DPI curves should sample at physical-pixel resolution.");
    g_dpi = 96;

    HDC screen = GetDC(nullptr);
    require(screen != nullptr, "Could not obtain curve drawing context.");
    HDC buffer = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 500, 500);
    ReleaseDC(nullptr, screen);
    require(buffer != nullptr && bitmap != nullptr, "Could not create curve drawing buffer.");
    HGDIOBJ previous = SelectObject(buffer, bitmap);
    fill_rect(buffer, {0, 0, 500, 500}, RGB(0, 0, 0));
    draw_density_curve(buffer, plot, -2.0, 2.0, -2.0, 2.0, 0.5, 0.0, 1.0,
                       RGB(80, 190, 255), 2);
    bool has_curve = false;
    bool has_blended_edge = false;
    for (int y = plot.top; y < plot.bottom; ++y) {
        for (int x = plot.left; x < plot.right; ++x) {
            const COLORREF pixel = GetPixel(buffer, x, y);
            has_curve = has_curve || pixel == RGB(80, 190, 255);
            has_blended_edge = has_blended_edge ||
                (GetRValue(pixel) > 0 && GetRValue(pixel) < 80 &&
                 GetGValue(pixel) > 0 && GetBValue(pixel) > 0);
        }
    }
    fill_rect(buffer, {0, 0, 500, 500}, RGB(0, 0, 0));
    draw_smooth_lines(buffer, plot, {Gdiplus::PointF(100.0f, 100.0f)},
                      RGB(80, 190, 255), 2);
    bool has_point = false;
    for (int y = 98; y <= 102; ++y) {
        for (int x = 98; x <= 102; ++x) {
            has_point = has_point || GetBValue(GetPixel(buffer, x, y)) > 0;
        }
    }
    SelectObject(buffer, previous);
    DeleteObject(bitmap);
    DeleteDC(buffer);
    g_dpi = original_dpi;
    require(has_curve && has_blended_edge, "Curve edges should be antialiased.");
    require(has_point, "A one-iteration history should still render its point.");
}

void test_dpi_scaling(HWND window) {
    const UINT original_dpi = g_dpi;
    RECT original = {};
    GetWindowRect(window, &original);
    RECT suggested = {original.left, original.top, original.left + 1380, original.top + 1020};
    SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(144, 144),
                 reinterpret_cast<LPARAM>(&suggested));
    require(g_dpi == 144, "DPI change should update the display scale.");
    RECT edit = {};
    GetWindowRect(GetDlgItem(window, kMeanEdit), &edit);
    MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&edit), 2);
    require(edit.left == scale_for_dpi(38) && edit.top == scale_for_dpi(128) &&
                edit.right - edit.left == scale_for_dpi(84),
            "Controls should be laid out at the new DPI.");
    LOGFONTW font = {};
    const HFONT control_font = reinterpret_cast<HFONT>(
        SendMessageW(GetDlgItem(window, kMeanEdit), WM_GETFONT, 0, 0));
    require(GetObjectW(control_font, sizeof(font), &font) == sizeof(font) &&
                font.lfHeight == scale_for_dpi(15),
            "Control fonts should be recreated at the new DPI.");
    MINMAXINFO limits = {};
    SendMessageW(window, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limits));
    require(limits.ptMinTrackSize.x == scale_for_dpi(1040) &&
                limits.ptMinTrackSize.y == scale_for_dpi(680),
            "Minimum window size should scale with DPI.");

    g_parameters = {};
    g_zoom_active = false;
    refresh_model();
    HDC screen = GetDC(nullptr);
    require(screen != nullptr, "Could not obtain scaled drawing context.");
    HDC buffer = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 1920, 1230);
    ReleaseDC(nullptr, screen);
    require(buffer != nullptr && bitmap != nullptr, "Could not create scaled drawing buffer.");
    HGDIOBJ previous = SelectObject(buffer, bitmap);
    draw_scaled_window(buffer, {0, 0, 1920, 1230});
    bool curve_drawn = false;
    for (int y = scale_for_dpi(kChartTop + 70); y < scale_for_dpi(740); ++y) {
        for (int x = scale_for_dpi(110); x < scale_for_dpi(580); ++x) {
            const COLORREF pixel = GetPixel(buffer, x, y);
            curve_drawn = curve_drawn || pixel == RGB(80, 190, 255);
        }
    }
    SelectObject(buffer, previous);
    DeleteObject(bitmap);
    DeleteDC(buffer);
    require(curve_drawn, "The scaled density curve should appear inside its scaled plot.");

    POINT point = {scale_for_dpi(200), scale_for_dpi(kChartTop + 30)};
    ClientToScreen(window, &point);
    SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA),
                 MAKELPARAM(static_cast<short>(point.x), static_cast<short>(point.y)));
    require(g_zoom_active, "Mouse-wheel zoom should hit the scaled chart.");
    reset_zoom();
    SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(original_dpi, original_dpi),
                 reinterpret_cast<LPARAM>(&original));
}

}  // namespace

int main() {
    HWND window = nullptr;
    try {
        GdiPlusSession graphics;
        require(graphics.status() == Gdiplus::Ok, "Could not initialize GDI+.");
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
        test_layout(window);
        test_automatic_history(window);
        test_rounding_mode(window);
        test_adapter_ui(window);
        test_engine_selection(window);
        test_custom_kernel(window);
        test_zoom(window);
        test_clipping();
        test_smooth_curve();
        test_dpi_scaling(window);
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
