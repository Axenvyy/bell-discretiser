#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "bell_discretiser.h"
#include "histogram_adapter.h"

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <fstream>
#include <iomanip>
#include <optional>
#include <stdexcept>
#include <sstream>
#include <string>
#include <utility>

namespace {

constexpr int kMeanEdit = 100;
constexpr int kSigmaEdit = 101;
constexpr int kWidthEdit = 102;
constexpr int kGrainEdit = 103;
constexpr int kIterationEdit = 104;
constexpr int kEngineSelect = 105;
constexpr int kMeanTrack = 200;
constexpr int kSigmaTrack = 201;
constexpr int kWidthTrack = 202;
constexpr int kGrainTrack = 203;
constexpr int kEstimateButton = 300;
constexpr int kExportButton = 301;
constexpr int kResetScaleButton = 302;
constexpr int kZoomInButton = 303;
constexpr int kZoomOutButton = 304;
constexpr int kRoundingModeButton = 305;
constexpr int kRunEngineButton = 306;
constexpr int kViewHistoryButton = 307;
constexpr int kIterationTrack = 309;
constexpr int kExportHistoryButton = 308;
constexpr int kChartTop = 311;
constexpr UINT_PTR kZoomTimer = 1;
constexpr double kZoomStep = 1.2;
constexpr double kMinZoom = 0.1;
constexpr double kMaxZoom = 32.0;

struct Range {
    double minimum;
    double maximum;
    bool logarithmic;
};

constexpr Range kRanges[] = {
    {-5.0, 5.0, false},
    {0.1, 4.0, false},
    {0.05, 1.0, false},
    {0.001, 0.1, true},
};

HWND g_window = nullptr;
HWND g_edits[4] = {};
HWND g_tracks[4] = {};
bell::Parameters g_parameters;
bell::Histogram g_histogram;
std::optional<bell::FitResult> g_fit;
std::optional<adapter::History> g_history;
std::wstring g_history_rule;
bool g_show_history = false;
int g_view_iteration = 0;
HWND g_iteration_track = nullptr;

// The graphs show the selected history iteration while a history exists, otherwise the live model.
const adapter::Iteration* viewed_iteration() {
    if (!g_history.has_value() || g_history->iterations.empty()) {
        return nullptr;
    }
    const std::size_t last = g_history->iterations.size() - 1;
    return &g_history->iterations[std::min(static_cast<std::size_t>(std::max(g_view_iteration, 0)),
                                           last)];
}

const bell::Histogram& view_histogram() {
    const adapter::Iteration* item = viewed_iteration();
    return item != nullptr ? item->histogram : g_histogram;
}

const bell::Parameters& view_parameters() {
    return view_histogram().parameters;
}

std::optional<bell::FitResult> view_fit() {
    const adapter::Iteration* item = viewed_iteration();
    return item != nullptr ? item->fit : g_fit;
}
std::wstring g_status = L"Adjust the controls to explore the normalized Gaussian and its grain histogram.";
bool g_syncing_controls = false;
double g_plot_half_range = 0.0;
double g_zoom_base_half_range = 1.0;
double g_zoom = 1.0;
double g_zoom_target = 1.0;
double g_center_blend = 0.0;
bool g_zoom_active = false;
ULONGLONG g_zoom_last_tick = 0;
HWND g_hover_button = nullptr;
HBRUSH g_control_background = nullptr;
HFONT g_control_font = nullptr;

std::wstring format_number(double value) {
    std::wostringstream text;
    text << std::fixed << std::setprecision(4) << value;
    return text.str();
}

double control_value(int index) {
    switch (index) {
        case 0:
            return g_parameters.mean;
        case 1:
            return g_parameters.sigma;
        case 2:
            return g_parameters.bin_width;
        default:
            return g_parameters.grain_size;
    }
}

void set_control_value(int index, double value) {
    switch (index) {
        case 0:
            g_parameters.mean = value;
            break;
        case 1:
            g_parameters.sigma = value;
            break;
        case 2:
            g_parameters.bin_width = value;
            break;
        default:
            g_parameters.grain_size = value;
            break;
    }
}

double value_from_position(int index, int position) {
    const Range range = kRanges[index];
    const double fraction = static_cast<double>(position) / 1000.0;
    if (range.logarithmic) {
        return range.minimum * std::pow(range.maximum / range.minimum, fraction);
    }
    return range.minimum + fraction * (range.maximum - range.minimum);
}

int position_from_value(int index, double value) {
    const Range range = kRanges[index];
    double fraction = 0.0;
    if (range.logarithmic) {
        fraction = std::log(value / range.minimum) /
                   std::log(range.maximum / range.minimum);
    } else {
        fraction = (value - range.minimum) / (range.maximum - range.minimum);
    }
    return static_cast<int>(std::lround(std::clamp(fraction, 0.0, 1.0) * 1000.0));
}

void sync_control(int index, bool update_slider = true) {
    g_syncing_controls = true;
    if (update_slider) {
        const int position = position_from_value(index, control_value(index));
        if (SendMessageW(g_tracks[index], TBM_GETPOS, 0, 0) != position) {
            SendMessageW(g_tracks[index], TBM_SETPOS, TRUE, position);
        }
    }
    const std::wstring text = format_number(control_value(index));
    wchar_t current[128] = {};
    GetWindowTextW(g_edits[index], current, 128);
    if (text != current) {
        SetWindowTextW(g_edits[index], text.c_str());
    }
    g_syncing_controls = false;
}

void update_plot_range(bool reset = false) {
    if (reset) {
        g_plot_half_range = 0.0;
    }
    if (!g_histogram.bins.empty()) {
        const double support_extent =
            std::max(std::abs(g_histogram.bins[1].lower),
                     std::abs(g_histogram.bins[g_histogram.bins.size() - 2].upper));
        const double width = g_parameters.bin_width;
        const double required_range =
            (std::floor(support_extent / width + 1e-9) + 1.0) * width;
        g_plot_half_range = std::max(g_plot_half_range, required_range);
    }
}

void refresh_model() {
    g_histogram = bell::discretise(g_parameters);
    g_fit.reset();
    if (g_history.has_value()) {
        g_history.reset();
        g_history_rule.clear();
        g_show_history = false;
        g_view_iteration = 0;
        if (g_window != nullptr) {
            SetWindowTextW(GetDlgItem(g_window, kViewHistoryButton), L"View history");
            EnableWindow(g_iteration_track, FALSE);
        }
    }
    update_plot_range();
    InvalidateRect(g_window, nullptr, FALSE);
}

void set_status(const std::wstring& text) {
    g_status = text;
    InvalidateRect(g_window, nullptr, FALSE);
}

void change_zoom(double steps) {
    if (!g_zoom_active) {
        g_zoom_base_half_range = g_plot_half_range > 0.0 ? g_plot_half_range : 1.0;
        g_zoom_active = true;
    }
    g_zoom_target = std::clamp(g_zoom_target * std::pow(kZoomStep, steps),
                               kMinZoom, kMaxZoom);
    g_zoom_last_tick = GetTickCount64();
    if (SetTimer(g_window, kZoomTimer, 16, nullptr) == 0) {
        g_zoom = g_zoom_target;
        g_center_blend = 1.0;
        set_status(L"Zoom animation could not start; zoom was applied immediately.");
    }
    InvalidateRect(g_window, nullptr, FALSE);
}

void reset_zoom() {
    KillTimer(g_window, kZoomTimer);
    g_zoom_active = false;
    g_zoom = 1.0;
    g_zoom_target = 1.0;
    g_center_blend = 0.0;
    update_plot_range(true);
    set_status(L"Graph scale reset to the current histogram support.");
}

void draw_text(HDC dc, const wchar_t* text, RECT rect, COLORREF color, int size,
               int weight = FW_NORMAL, UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    HFONT font = CreateFontW(size, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HGDIOBJ previous = SelectObject(dc, font);
    DrawTextW(dc, text, -1, &rect, format);
    SelectObject(dc, previous);
    DeleteObject(font);
}

void draw_line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color, int width = 1) {
    HPEN pen = CreatePen(PS_SOLID, width, color);
    HGDIOBJ previous = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
    SelectObject(dc, previous);
    DeleteObject(pen);
}

void fill_rect(HDC dc, RECT rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

std::wstring widen_ascii(const std::string& text) {
    return std::wstring(text.begin(), text.end());
}

void draw_axes(HDC dc, RECT plot, double y_max, double x_min, double x_max,
               const wchar_t* y_label) {
    const COLORREF grid = RGB(42, 56, 76);
    const COLORREF muted = RGB(145, 161, 181);
    for (int i = 0; i <= 4; ++i) {
        const int y = plot.bottom - (plot.bottom - plot.top) * i / 4;
        draw_line(dc, plot.left, y, plot.right, y, grid);
        const std::wstring value = format_number(y_max * i / 4.0);
        RECT label = {plot.left - 67, y - 10, plot.left - 8, y + 10};
        draw_text(dc, value.c_str(), label, muted, 12, FW_NORMAL, DT_RIGHT | DT_VCENTER);
    }
    if (x_min <= 0.0 && x_max >= 0.0) {
        const int zero_x = plot.left + static_cast<int>(
                                           std::lround((0.0 - x_min) / (x_max - x_min) *
                                                       (plot.right - plot.left)));
        draw_line(dc, zero_x, plot.top, zero_x, plot.bottom, grid);
    }
    draw_line(dc, plot.left, plot.top, plot.left, plot.bottom, muted);
    draw_line(dc, plot.left, plot.bottom, plot.right, plot.bottom, muted);

    RECT x_label = {plot.left, plot.bottom + 5, plot.right, plot.bottom + 26};
    draw_text(dc, L"x", x_label, muted, 12, FW_NORMAL, DT_CENTER | DT_VCENTER);
    RECT axis_label = {plot.left, plot.top - 26, plot.right, plot.top - 4};
    draw_text(dc, y_label, axis_label, muted, 12, FW_NORMAL, DT_CENTER | DT_VCENTER);

    const std::wstring left = format_number(x_min);
    const std::wstring right = format_number(x_max);
    RECT left_label = {plot.left - 20, plot.bottom + 4, plot.left + 55, plot.bottom + 22};
    RECT right_label = {plot.right - 55, plot.bottom + 4, plot.right + 20, plot.bottom + 22};
    draw_text(dc, left.c_str(), left_label, muted, 11, FW_NORMAL, DT_LEFT | DT_VCENTER);
    draw_text(dc, right.c_str(), right_label, muted, 11, FW_NORMAL, DT_RIGHT | DT_VCENTER);
}

int map_x(double x, double x_min, double x_max, const RECT& plot) {
    return plot.left + static_cast<int>(std::lround(
                           (x - x_min) / (x_max - x_min) * (plot.right - plot.left)));
}

int map_y(double y, double y_max, const RECT& plot) {
    return plot.bottom - static_cast<int>(
                            std::lround(y / y_max * (plot.bottom - plot.top)));
}

std::pair<double, double> plot_x_bounds() {
    if (g_zoom_active) {
        const double half_range = g_zoom_base_half_range / g_zoom;
        const double center = g_parameters.mean * g_center_blend;
        return {center - half_range, center + half_range};
    }
    return {-g_plot_half_range, g_plot_half_range};
}

double plot_y_max(double unzoomed_max) {
    return unzoomed_max / g_zoom;
}

void draw_density_curve(HDC dc, const RECT& plot, double axis_min, double axis_max,
                        double curve_min, double curve_max, double y_max, double mean,
                        double sigma, COLORREF color, int pen_width) {
    HPEN pen = CreatePen(PS_SOLID, pen_width, color);
    HGDIOBJ previous = SelectObject(dc, pen);
    constexpr int kSamples = 300;
    for (int i = 0; i <= kSamples; ++i) {
        const double x = curve_min + (curve_max - curve_min) * i / kSamples;
        const int px = map_x(x, axis_min, axis_max, plot);
        const double density = bell::normal_density(x, mean, sigma);
        const int py = map_y(std::min(density, y_max * 1024.0), y_max, plot);
        if (i == 0) {
            MoveToEx(dc, px, py, nullptr);
        } else {
            LineTo(dc, px, py);
        }
    }
    SelectObject(dc, previous);
    DeleteObject(pen);
}

void draw_density_panel(HDC dc, RECT panel) {
    const bell::Histogram& hist = view_histogram();
    const bell::Parameters& params = view_parameters();
    const std::optional<bell::FitResult> fit = view_fit();
    fill_rect(dc, panel, RGB(19, 29, 43));
    draw_text(dc, L"Continuous Gaussian", {panel.left + 20, panel.top + 10, panel.right - 20,
                                          panel.top + 36},
              RGB(235, 241, 249), 17, FW_SEMIBOLD);
    if (hist.bins.empty()) {
        draw_text(dc, L"No bin reaches the selected grain size.",
                  {panel.left + 24, panel.top + 70, panel.right - 24, panel.top + 110},
                  RGB(245, 180, 95), 14);
        return;
    }

    const auto x_bounds = plot_x_bounds();
    const double x_min = x_bounds.first;
    const double x_max = x_bounds.second;
    const double curve_min = std::max(hist.bins[1].lower, x_min);
    const double curve_max =
        std::min(hist.bins[hist.bins.size() - 2].upper, x_max);
    const double y_max = plot_y_max(4.2);
    RECT plot = {panel.left + 87, panel.top + 70, panel.right - 28, panel.bottom - 42};
    draw_axes(dc, plot, y_max, x_min, x_max, L"density");
    if (curve_min < curve_max) {
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, plot.left, plot.top, plot.right, plot.bottom);
        draw_density_curve(dc, plot, x_min, x_max, curve_min, curve_max, y_max,
                           params.mean, params.sigma, RGB(80, 190, 255), 3);
        if (fit.has_value()) {
            draw_density_curve(dc, plot, x_min, x_max, curve_min, curve_max, y_max,
                               fit->mean, fit->sigma, RGB(255, 178, 89), 2);
        }
        RestoreDC(dc, saved);
    }

    RECT legend = {plot.left + 12, plot.top + 8, plot.right - 5, plot.top + 25};
    draw_line(dc, legend.left, legend.top + 8, legend.left + 23, legend.top + 8,
              RGB(80, 190, 255), 3);
    draw_text(dc, L"source", {legend.left + 29, legend.top, legend.left + 90, legend.bottom},
              RGB(198, 211, 227), 11);
    if (fit.has_value()) {
        draw_line(dc, legend.left + 105, legend.top + 8, legend.left + 128, legend.top + 8,
                  RGB(255, 178, 89), 2);
        draw_text(dc, L"estimated", {legend.left + 134, legend.top, legend.left + 220,
                                     legend.bottom},
                  RGB(198, 211, 227), 11);
    }
}

void draw_histogram_panel(HDC dc, RECT panel) {
    const bell::Histogram& hist = view_histogram();
    const bell::Parameters& params = view_parameters();
    fill_rect(dc, panel, RGB(19, 29, 43));
    draw_text(dc, L"Quantized bin mass", {panel.left + 20, panel.top + 10, panel.right - 20,
                                         panel.top + 36},
              RGB(235, 241, 249), 17, FW_SEMIBOLD);
    if (hist.bins.empty()) {
        draw_text(dc, L"No visible grains. Reduce grain size or increase bin width.",
                  {panel.left + 24, panel.top + 70, panel.right - 24, panel.top + 110},
                  RGB(245, 180, 95), 14);
        return;
    }

    const auto x_bounds = plot_x_bounds();
    const double x_min = x_bounds.first;
    const double x_max = x_bounds.second;
    const double y_max = plot_y_max(1.15);
    RECT plot = {panel.left + 87, panel.top + 70, panel.right - 28, panel.bottom - 42};
    draw_axes(dc, plot, y_max, x_min, x_max, L"mass / bin");

    const COLORREF bar_color = RGB(119, 124, 255);
    HBRUSH brush = CreateSolidBrush(bar_color);
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, plot.left, plot.top, plot.right, plot.bottom);
    for (const bell::Bin& bin : hist.bins) {
        if (bin.upper <= x_min || bin.lower >= x_max) {
            continue;
        }
        const int left = map_x(std::max(bin.lower, x_min), x_min, x_max, plot) + 1;
        const int right = std::max(left + 1,
                                   map_x(std::min(bin.upper, x_max), x_min, x_max, plot) - 1);
        const int top = map_y(static_cast<double>(bin.grains) * params.grain_size,
                              y_max, plot);
        RECT bar = {left, top, right, plot.bottom};
        FillRect(dc, &bar, brush);
    }
    RestoreDC(dc, saved);
    DeleteObject(brush);
}

void draw_history_panel(HDC dc, RECT panel, bool show_mean) {
    fill_rect(dc, panel, RGB(19, 29, 43));
    draw_text(dc, show_mean ? L"Mean by iteration" : L"Standard deviation by iteration",
              {panel.left + 20, panel.top + 10, panel.right - 20, panel.top + 36},
              RGB(235, 241, 249), 17, FW_SEMIBOLD);
    const auto& iterations = g_history->iterations;
    double minimum = show_mean ? iterations.front().histogram.parameters.mean
                               : iterations.front().histogram.parameters.sigma;
    double maximum = minimum;
    for (const adapter::Iteration& item : iterations) {
        const double value = show_mean ? item.histogram.parameters.mean
                                       : item.histogram.parameters.sigma;
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
    }
    const double padding = maximum > minimum ? (maximum - minimum) * 0.15
                                             : std::max(0.1, std::abs(minimum) * 0.1);
    minimum -= padding;
    maximum += padding;
    RECT plot = {panel.left + 87, panel.top + 70, panel.right - 28, panel.bottom - 42};
    for (int i = 0; i <= 4; ++i) {
        const int y = plot.bottom - (plot.bottom - plot.top) * i / 4;
        draw_line(dc, plot.left, y, plot.right, y, RGB(42, 56, 76));
        const std::wstring label = format_number(minimum + (maximum - minimum) * i / 4.0);
        draw_text(dc, label.c_str(), {plot.left - 67, y - 10, plot.left - 8, y + 10},
                  RGB(145, 161, 181), 12, FW_NORMAL, DT_RIGHT | DT_VCENTER);
    }
    draw_line(dc, plot.left, plot.top, plot.left, plot.bottom, RGB(145, 161, 181));
    draw_line(dc, plot.left, plot.bottom, plot.right, plot.bottom, RGB(145, 161, 181));
    draw_text(dc, L"iteration", {plot.left, plot.bottom + 5, plot.right, plot.bottom + 26},
              RGB(145, 161, 181), 12, FW_NORMAL, DT_CENTER | DT_VCENTER);
    draw_text(dc, L"0", {plot.left - 5, plot.bottom + 5, plot.left + 45, plot.bottom + 24},
              RGB(145, 161, 181), 11);
    const std::wstring last = std::to_wstring(iterations.back().number);
    draw_text(dc, last.c_str(), {plot.right - 50, plot.bottom + 5, plot.right, plot.bottom + 24},
              RGB(145, 161, 181), 11, FW_NORMAL, DT_RIGHT | DT_VCENTER);

    const COLORREF color = show_mean ? RGB(80, 190, 255) : RGB(255, 178, 89);
    HPEN pen = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ previous = SelectObject(dc, pen);
    const std::size_t last_index = iterations.size() - 1;
    for (std::size_t i = 0; i < iterations.size(); ++i) {
        const double value = show_mean ? iterations[i].histogram.parameters.mean
                                       : iterations[i].histogram.parameters.sigma;
        const int x = last_index == 0 ? plot.left
            : plot.left + static_cast<int>((plot.right - plot.left) *
                                           static_cast<double>(i) / last_index);
        const int y = plot.bottom - static_cast<int>((plot.bottom - plot.top) *
                                                      (value - minimum) / (maximum - minimum));
        if (i == 0) {
            MoveToEx(dc, x, y, nullptr);
            SetPixel(dc, x, y, color);
        } else {
            LineTo(dc, x, y);
        }
    }
    SelectObject(dc, previous);
    DeleteObject(pen);
}

void draw_window(HDC dc, RECT client) {
    fill_rect(dc, client, RGB(12, 19, 30));
    draw_text(dc, L"Bell Discretiser", {22, 10, 390, 43}, RGB(243, 247, 252), 24,
              FW_BOLD);
    draw_text(dc, L"Gaussian probability  →  grain-quantized mass", {24, 42, 600, 65},
              RGB(145, 163, 185), 13);

    const int width = client.right - client.left;
    fill_rect(dc, {22, 74, width - 22, 165}, RGB(19, 29, 43));
    fill_rect(dc, {22, 175, width - 22, 299}, RGB(19, 29, 43));
    draw_text(dc, L"PARAMETERS", {38, 81, width - 38, 99}, RGB(117, 146, 177), 11,
              FW_BOLD);
    const int gap = 18;
    const int side = 38;
    const int group_width = (width - 2 * side - 3 * gap) / 4;
    const wchar_t* labels[] = {L"Mean (μ)", L"Standard deviation (σ)", L"Bin width",
                               L"Grain size"};
    for (int i = 0; i < 4; ++i) {
        const int x = side + i * (group_width + gap);
        draw_text(dc, labels[i], {x, 101, x + group_width, 120},
                  RGB(194, 207, 223), 13, FW_SEMIBOLD);
    }

    draw_text(dc, L"MODEL & EXPORT", {38, 180, 400, 197}, RGB(117, 146, 177), 11,
              FW_BOLD);
    draw_text(dc, L"GRAPH ZOOM", {width - 326, 180, width - 38, 197},
              RGB(117, 146, 177), 11, FW_BOLD);
    draw_line(dc, 38, 241, width - 38, 241, RGB(42, 56, 76));
    draw_text(dc, L"Iterations", {38, 258, 105, 284}, RGB(194, 207, 223), 13,
              FW_SEMIBOLD);
    draw_text(dc, L"Rule", {180, 258, 211, 284}, RGB(194, 207, 223), 13,
              FW_SEMIBOLD);
    draw_text(dc, L"View iteration", {638, 258, 733, 284}, RGB(194, 207, 223), 13,
              FW_SEMIBOLD);
    const int chart_top = kChartTop;
    const int chart_gap = 18;
    const int chart_width = (width - 44 - chart_gap) / 2;
    RECT left_panel = {22, chart_top, 22 + chart_width, client.bottom - 66};
    RECT right_panel = {left_panel.right + chart_gap, chart_top, width - 22,
                        client.bottom - 66};
    if (g_show_history && g_history.has_value()) {
        draw_history_panel(dc, left_panel, true);
        draw_history_panel(dc, right_panel, false);
    } else {
        draw_density_panel(dc, left_panel);
        draw_histogram_panel(dc, right_panel);
    }

    draw_text(dc, g_status.c_str(), {24, client.bottom - 56, width - 24, client.bottom - 31},
              RGB(177, 193, 212), 12);
    std::wostringstream summary;
    if (g_history.has_value()) {
        const adapter::Iteration* item = viewed_iteration();
        summary << g_history_rule << L"   ·   iteration " << item->number << L" of "
                << g_history->iterations.size() - 1
                << L"   ·   " << item->histogram.bins.size() - 2 << L" visible bins";
        if (item->fit.has_value()) {
            summary << L"   ·   fit μ = " << format_number(item->fit->mean) << L", σ = "
                    << format_number(item->fit->sigma);
        }
    } else {
        summary << (g_histogram.bins.empty() ? 0 : g_histogram.bins.size() - 2)
                << L" visible bins   ·   normalized area = 1";
        if (g_zoom_active) {
            summary << L"   ·   zoom " << std::fixed << std::setprecision(0)
                    << g_zoom * 100.0 << L"%";
        }
        if (g_fit.has_value()) {
            summary << L"   ·   fit μ = " << format_number(g_fit->mean) << L", σ = "
                    << format_number(g_fit->sigma);
        }
    }
    draw_text(dc, summary.str().c_str(), {24, client.bottom - 30, width - 24, client.bottom - 8},
              RGB(116, 138, 162), 11);
}

void layout_controls(HWND window) {
    RECT client;
    GetClientRect(window, &client);
    const int width = client.right;
    const int side = 38;
    const int gap = 18;
    const int group_width = (width - 2 * side - 3 * gap) / 4;
    for (int i = 0; i < 4; ++i) {
        const int x = side + i * (group_width + gap);
        MoveWindow(g_edits[i], x, 128, 84, 26, TRUE);
        MoveWindow(g_tracks[i], x + 92, 125, group_width - 92, 32, TRUE);
    }
    MoveWindow(GetDlgItem(window, kRoundingModeButton), side, 201, 160, 32, TRUE);
    MoveWindow(GetDlgItem(window, kEstimateButton), 208, 201, 142, 32, TRUE);
    MoveWindow(GetDlgItem(window, kExportButton), 360, 201, 110, 32, TRUE);
    MoveWindow(GetDlgItem(window, kZoomOutButton), width - 326, 201, 84, 32, TRUE);
    MoveWindow(GetDlgItem(window, kZoomInButton), width - 232, 201, 84, 32, TRUE);
    MoveWindow(GetDlgItem(window, kResetScaleButton), width - 138, 201, 100, 32, TRUE);
    MoveWindow(GetDlgItem(window, kIterationEdit), 110, 258, 58, 26, TRUE);
    MoveWindow(GetDlgItem(window, kEngineSelect), 212, 258, 100, 180, TRUE);
    MoveWindow(GetDlgItem(window, kRunEngineButton), 320, 255, 58, 32, TRUE);
    MoveWindow(GetDlgItem(window, kViewHistoryButton), 386, 255, 110, 32, TRUE);
    MoveWindow(GetDlgItem(window, kExportHistoryButton), 504, 255, 122, 32, TRUE);
    MoveWindow(g_iteration_track, 733, 253, std::max(80, width - 38 - 733), 35, TRUE);
    InvalidateRect(window, nullptr, FALSE);
}

LRESULT CALLBACK button_subclass(HWND button, UINT message, WPARAM wparam, LPARAM lparam,
                                 UINT_PTR subclass_id, DWORD_PTR) {
    if (message == WM_MOUSEMOVE && g_hover_button != button) {
        HWND previous = g_hover_button;
        g_hover_button = button;
        if (previous != nullptr) {
            InvalidateRect(previous, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tracking = {sizeof(tracking), TME_LEAVE, button, 0};
        TrackMouseEvent(&tracking);
        InvalidateRect(button, nullptr, FALSE);
    } else if (message == WM_MOUSELEAVE && g_hover_button == button) {
        g_hover_button = nullptr;
        InvalidateRect(button, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        if (g_hover_button == button) {
            g_hover_button = nullptr;
        }
        RemoveWindowSubclass(button, button_subclass, subclass_id);
    }
    return DefSubclassProc(button, message, wparam, lparam);
}

void draw_button(const DRAWITEMSTRUCT& item) {
    const int width = item.rcItem.right - item.rcItem.left;
    const int height = item.rcItem.bottom - item.rcItem.top;
    HDC buffer = CreateCompatibleDC(item.hDC);
    HBITMAP bitmap = buffer == nullptr ? nullptr : CreateCompatibleBitmap(item.hDC, width, height);
    HDC dc = item.hDC;
    HGDIOBJ previous_bitmap = nullptr;
    if (buffer != nullptr && bitmap != nullptr) {
        dc = buffer;
        previous_bitmap = SelectObject(buffer, bitmap);
    }
    RECT rect = {0, 0, width, height};
    fill_rect(dc, rect, RGB(19, 29, 43));
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool hovered = item.hwndItem == g_hover_button;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool primary = item.CtlID == kEstimateButton || item.CtlID == kRunEngineButton;
    const COLORREF background = disabled ? RGB(35, 44, 58) :
                                pressed ? RGB(52, 83, 123) :
                                hovered ? RGB(55, 78, 111) :
                                primary ? RGB(37, 76, 116) : RGB(34, 51, 74);
    HPEN pen = CreatePen(PS_SOLID, 1, hovered ? RGB(105, 163, 222) : RGB(63, 84, 111));
    HBRUSH brush = CreateSolidBrush(background);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, brush);
    RoundRect(dc, 0, 0, width, height, 10, 10);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(brush);
    DeleteObject(pen);

    wchar_t text[80] = {};
    GetWindowTextW(item.hwndItem, text, 80);
    draw_text(dc, text, rect, disabled ? RGB(128, 141, 156) : RGB(225, 235, 248),
              13, FW_SEMIBOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if ((item.itemState & ODS_FOCUS) != 0 && (item.itemState & ODS_NOFOCUSRECT) == 0) {
        RECT focus = {5, 5, width - 5, height - 5};
        DrawFocusRect(dc, &focus);
    }
    if (dc == buffer) {
        BitBlt(item.hDC, item.rcItem.left, item.rcItem.top, width, height, buffer, 0, 0,
               SRCCOPY);
        SelectObject(buffer, previous_bitmap);
    }
    if (bitmap != nullptr) {
        DeleteObject(bitmap);
    }
    if (buffer != nullptr) {
        DeleteDC(buffer);
    }
}

bool add_engine_option(HWND selector, const engine::EngineOption& option) {
    const LRESULT index = SendMessageW(selector, CB_ADDSTRING, 0,
                                       reinterpret_cast<LPARAM>(option.name));
    if (index == CB_ERR || index == CB_ERRSPACE) {
        return false;
    }
    if (SendMessageW(selector, CB_SETITEMDATA, static_cast<WPARAM>(index),
                     reinterpret_cast<LPARAM>(&option)) == CB_ERR) {
        SendMessageW(selector, CB_DELETESTRING, static_cast<WPARAM>(index), 0);
        return false;
    }
    return true;
}

const engine::EngineOption* selected_engine(HWND selector) {
    const LRESULT index = SendMessageW(selector, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR) {
        return nullptr;
    }
    const LRESULT data = SendMessageW(selector, CB_GETITEMDATA, static_cast<WPARAM>(index), 0);
    if (data == CB_ERR) {
        return nullptr;
    }
    return reinterpret_cast<const engine::EngineOption*>(data);
}

bool create_controls(HWND window) {
    const wchar_t* labels[] = {L"", L"", L"", L""};
    const int edit_ids[] = {kMeanEdit, kSigmaEdit, kWidthEdit, kGrainEdit};
    const int track_ids[] = {kMeanTrack, kSigmaTrack, kWidthTrack, kGrainTrack};
    for (int i = 0; i < 4; ++i) {
        g_edits[i] = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_RIGHT,
                                     0, 0, 0, 0, window,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(edit_ids[i])),
                                     GetModuleHandleW(nullptr), nullptr);
        g_tracks[i] = CreateWindowExW(0, TRACKBAR_CLASSW, labels[i],
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_NOTICKS | TBS_BOTH |
                                          TBS_HORZ,
                                      0, 0, 0, 0, window,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(track_ids[i])),
                                      GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_tracks[i], TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
        if (g_control_font != nullptr) {
            SendMessageW(g_edits[i], WM_SETFONT, reinterpret_cast<WPARAM>(g_control_font), TRUE);
        }
    }
    CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"10",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_RIGHT,
                    0, 0, 0, 0, window,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIterationEdit)),
                    GetModuleHandleW(nullptr), nullptr);
    HWND selector = CreateWindowExW(0, L"COMBOBOX", L"",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                        CBS_DROPDOWNLIST,
                                    0, 0, 0, 0, window,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEngineSelect)),
                                    GetModuleHandleW(nullptr), nullptr);
    if (selector == nullptr) {
        return false;
    }
    for (const engine::EngineOption& option : engine::available_engines()) {
        if (!add_engine_option(selector, option)) {
            return false;
        }
    }
    if (SendMessageW(selector, CB_SETCURSEL, 0, 0) == CB_ERR) {
        return false;
    }
    g_iteration_track = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_NOTICKS | TBS_BOTH |
                                            TBS_HORZ | WS_DISABLED,
                                        0, 0, 0, 0, window,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIterationTrack)),
                                        GetModuleHandleW(nullptr), nullptr);
    if (g_control_font != nullptr) {
        SendMessageW(GetDlgItem(window, kIterationEdit), WM_SETFONT,
                     reinterpret_cast<WPARAM>(g_control_font), TRUE);
        SendMessageW(selector, WM_SETFONT, reinterpret_cast<WPARAM>(g_control_font), TRUE);
    }
    const int button_ids[] = {kEstimateButton, kExportButton, kZoomOutButton,
                              kZoomInButton, kResetScaleButton, kRoundingModeButton,
                              kRunEngineButton, kViewHistoryButton, kExportHistoryButton};
    const wchar_t* button_labels[] = {L"Estimate μ and σ", L"Export JSON", L"Zoom −",
                                      L"Zoom +", L"Reset scale", L"Mode 1: ceil first",
                                      L"Run", L"View history", L"Export history"};
    for (int i = 0; i < 9; ++i) {
        HWND button = CreateWindowExW(
            0, L"BUTTON", button_labels[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(button_ids[i])),
            GetModuleHandleW(nullptr), nullptr);
        if (button != nullptr && !SetWindowSubclass(button, button_subclass, 1, 0)) {
            set_status(L"Button hover styling could not be initialized.");
        }
    }
    for (int i = 0; i < 4; ++i) {
        sync_control(i);
    }
    layout_controls(window);
    return true;
}

bool commit_edit(int control_id) {
    int index = control_id - kMeanEdit;
    if (index < 0 || index >= 4) {
        return false;
    }
    wchar_t buffer[128] = {};
    GetWindowTextW(g_edits[index], buffer, 128);
    wchar_t* end = nullptr;
    const double value = std::wcstod(buffer, &end);
    const Range range = kRanges[index];
    if (end == buffer || *end != L'\0' || !std::isfinite(value) ||
        value < range.minimum || value > range.maximum) {
        MessageBoxW(g_window, L"Enter a finite value within the slider's displayed range.",
                    L"Invalid value", MB_OK | MB_ICONWARNING);
        sync_control(index);
        return false;
    }
    set_control_value(index, value);
    sync_control(index);
    refresh_model();
    return true;
}

void export_json(HWND window, const std::string& json, const wchar_t* default_name) {
    wchar_t path[MAX_PATH] = {};
    std::wcsncpy(path, default_name, MAX_PATH - 1);
    OPENFILENAMEW dialog = {};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window;
    dialog.lpstrFilter = L"JSON files (*.json)\0*.json\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrDefExt = L"json";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&dialog)) {
        if (CommDlgExtendedError() != 0) {
            MessageBoxW(window, L"The file save dialog could not be opened.",
                        L"Export error", MB_OK | MB_ICONERROR);
        }
        return;
    }

    try {
        std::ofstream file(path, std::ios::binary);
        if (!file) {
            throw std::runtime_error("Could not open the selected file for writing.");
        }
        file.write(json.data(), static_cast<std::streamsize>(json.size()));
        if (!file) {
            throw std::runtime_error("The JSON data could not be written completely.");
        }
        set_status(L"JSON export completed.");
    } catch (const std::exception& error) {
        const std::wstring message = widen_ascii(error.what());
        MessageBoxW(window, message.c_str(), L"Export error", MB_OK | MB_ICONERROR);
    }
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_CREATE: {
            g_window = window;
            g_control_background = CreateSolidBrush(RGB(19, 29, 43));
            g_control_font = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                         CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                         L"Segoe UI");
            INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_BAR_CLASSES};
            InitCommonControlsEx(&controls);
            if (!create_controls(window)) {
                MessageBoxW(window, L"The transformation rule selector could not be initialized.",
                            L"Startup error", MB_OK | MB_ICONERROR);
                return -1;
            }
            try {
                refresh_model();
            } catch (const std::exception& error) {
                set_status(widen_ascii(error.what()));
            }
            return 0;
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC:
            if (g_control_background != nullptr) {
                HDC dc = reinterpret_cast<HDC>(wparam);
                SetTextColor(dc, RGB(225, 235, 248));
                SetBkColor(dc, RGB(19, 29, 43));
                return reinterpret_cast<LRESULT>(g_control_background);
            }
            return DefWindowProcW(window, message, wparam, lparam);
        case WM_DRAWITEM:
            if (wparam >= kEstimateButton && wparam <= kExportHistoryButton) {
                draw_button(*reinterpret_cast<DRAWITEMSTRUCT*>(lparam));
                return TRUE;
            }
            return DefWindowProcW(window, message, wparam, lparam);
        case WM_MOUSEWHEEL: {
            POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ScreenToClient(window, &point);
            RECT client;
            GetClientRect(window, &client);
            if (!g_show_history && point.x >= 22 && point.x < client.right - 22 &&
                point.y >= kChartTop && point.y < client.bottom - 66) {
                change_zoom(static_cast<double>(GET_WHEEL_DELTA_WPARAM(wparam)) /
                            WHEEL_DELTA);
                return 0;
            }
            return DefWindowProcW(window, message, wparam, lparam);
        }
        case WM_TIMER:
            if (wparam == kZoomTimer) {
                const ULONGLONG now = GetTickCount64();
                const double elapsed = static_cast<double>(now - g_zoom_last_tick);
                g_zoom_last_tick = now;
                const double fraction = 1.0 - std::exp(-elapsed / 90.0);
                g_zoom = std::exp(std::log(g_zoom) +
                                  fraction * (std::log(g_zoom_target) - std::log(g_zoom)));
                g_center_blend += fraction * (1.0 - g_center_blend);
                if (std::abs(std::log(g_zoom_target / g_zoom)) < 0.001 &&
                    1.0 - g_center_blend < 0.001) {
                    g_zoom = g_zoom_target;
                    g_center_blend = 1.0;
                    KillTimer(window, kZoomTimer);
                }
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            return DefWindowProcW(window, message, wparam, lparam);
        case WM_SIZE:
            if (g_edits[0] != nullptr) {
                layout_controls(window);
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lparam);
            limits->ptMinTrackSize.x = 920;
            limits->ptMinTrackSize.y = 680;
            return 0;
        }
        case WM_HSCROLL: {
            HWND source = reinterpret_cast<HWND>(lparam);
            if (source == g_iteration_track && g_history.has_value()) {
                g_view_iteration = static_cast<int>(SendMessageW(source, TBM_GETPOS, 0, 0));
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            for (int i = 0; i < 4; ++i) {
                if (source == g_tracks[i]) {
                    set_control_value(i, value_from_position(
                                             i, static_cast<int>(SendMessageW(source, TBM_GETPOS,
                                                                              0, 0))));
                    sync_control(i, false);
                    try {
                        refresh_model();
                    } catch (const std::exception& error) {
                        set_status(widen_ascii(error.what()));
                    }
                    return 0;
                }
            }
            return 0;
        }
        case WM_COMMAND:
            if (HIWORD(wparam) == EN_KILLFOCUS && !g_syncing_controls) {
                commit_edit(LOWORD(wparam));
                return 0;
            }
            if (LOWORD(wparam) == kEstimateButton && HIWORD(wparam) == BN_CLICKED) {
                try {
                    g_fit = bell::estimate_parameters(g_histogram);
                    set_status(L"Best-fit estimate computed from the quantized bin masses.");
                } catch (const std::exception& error) {
                    g_fit.reset();
                    const std::wstring message = widen_ascii(error.what());
                    set_status(message);
                    MessageBoxW(window, message.c_str(), L"Estimation error",
                                MB_OK | MB_ICONWARNING);
                }
                return 0;
            }
            if (LOWORD(wparam) == kExportButton && HIWORD(wparam) == BN_CLICKED) {
                export_json(window, bell::to_json(g_histogram, g_fit), L"bell-histogram.json");
                return 0;
            }
            if (LOWORD(wparam) == kRunEngineButton && HIWORD(wparam) == BN_CLICKED) {
                const engine::EngineOption* option = selected_engine(GetDlgItem(window, kEngineSelect));
                if (option == nullptr || option->transformation == nullptr) {
                    set_status(L"Select a valid transformation rule before running.");
                    MessageBoxW(window, L"Select a valid transformation rule before running.",
                                L"No rule selected", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                wchar_t text[64] = {};
                GetWindowTextW(GetDlgItem(window, kIterationEdit), text, 64);
                wchar_t* end = nullptr;
                const unsigned long count = std::wcstoul(text, &end, 10);
                if (end == text || *end != L'\0' || text[0] == L'-' || count > 1000) {
                    MessageBoxW(window, L"Enter an iteration count from 0 to 1000.",
                                L"Invalid iteration count", MB_OK | MB_ICONWARNING);
                    return 0;
                }
                try {
                    set_status(std::wstring(L"Running ") + option->name +
                               L" transformations and fitting parameters...");
                    UpdateWindow(window);
                    g_history = adapter::run(g_histogram, *option->transformation,
                                             static_cast<std::size_t>(count));
                    g_history_rule = option->name;
                    g_show_history = false;
                    g_view_iteration = static_cast<int>(count);
                    SendMessageW(g_iteration_track, TBM_SETRANGE, TRUE,
                                 MAKELPARAM(0, static_cast<int>(count)));
                    SendMessageW(g_iteration_track, TBM_SETPOS, TRUE, g_view_iteration);
                    EnableWindow(g_iteration_track, count > 0 ? TRUE : FALSE);
                    SetWindowTextW(GetDlgItem(window, kViewHistoryButton), L"View history");
                    set_status(std::wstring(L"Showing the ") + option->name +
                               L" result; drag the slider to view any iteration.");
                } catch (const std::exception& error) {
                    const std::wstring message = widen_ascii(error.what());
                    set_status(message);
                    MessageBoxW(window, message.c_str(), L"Iteration error",
                                MB_OK | MB_ICONERROR);
                }
                return 0;
            }
            if (LOWORD(wparam) == kViewHistoryButton && HIWORD(wparam) == BN_CLICKED) {
                if (!g_history.has_value()) {
                    MessageBoxW(window, L"Run a transformation rule first.",
                                L"No history", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                g_show_history = !g_show_history;
                SetWindowTextW(GetDlgItem(window, kViewHistoryButton),
                               g_show_history ? L"View graphs" : L"View history");
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            }
            if (LOWORD(wparam) == kExportHistoryButton && HIWORD(wparam) == BN_CLICKED) {
                if (!g_history.has_value()) {
                    MessageBoxW(window, L"Run a transformation rule first.",
                                L"No history", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
                export_json(window, adapter::to_json(*g_history), L"bell-history.json");
                return 0;
            }
            if (LOWORD(wparam) == kRoundingModeButton && HIWORD(wparam) == BN_CLICKED) {
                g_parameters.ceil_first = !g_parameters.ceil_first;
                try {
                    refresh_model();
                    SetWindowTextW(GetDlgItem(window, kRoundingModeButton),
                                   g_parameters.ceil_first ? L"Mode 1: ceil first"
                                                           : L"Mode 0: floor first");
                    set_status(g_parameters.ceil_first
                                   ? L"Rounding mode 1: ceil, floor, ceil, ..."
                                   : L"Rounding mode 0: floor, ceil, floor, ...");
                } catch (const std::exception& error) {
                    g_parameters.ceil_first = !g_parameters.ceil_first;
                    const std::wstring message = widen_ascii(error.what());
                    set_status(message);
                    MessageBoxW(window, message.c_str(), L"Rounding mode error",
                                MB_OK | MB_ICONERROR);
                }
                return 0;
            }
            if (LOWORD(wparam) == kResetScaleButton && HIWORD(wparam) == BN_CLICKED) {
                reset_zoom();
                return 0;
            }
            if (LOWORD(wparam) == kZoomInButton && HIWORD(wparam) == BN_CLICKED) {
                change_zoom(1.0);
                return 0;
            }
            if (LOWORD(wparam) == kZoomOutButton && HIWORD(wparam) == BN_CLICKED) {
                change_zoom(-1.0);
                return 0;
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT paint;
            HDC target = BeginPaint(window, &paint);
            RECT client;
            GetClientRect(window, &client);
            HDC buffer = CreateCompatibleDC(target);
            HBITMAP bitmap = buffer == nullptr ? nullptr : CreateCompatibleBitmap(
                                                               target, client.right,
                                                               client.bottom);
            if (buffer != nullptr && bitmap != nullptr) {
                HGDIOBJ previous = SelectObject(buffer, bitmap);
                draw_window(buffer, client);
                BitBlt(target, 0, 0, client.right, client.bottom, buffer, 0, 0, SRCCOPY);
                SelectObject(buffer, previous);
                DeleteObject(bitmap);
                DeleteDC(buffer);
            } else {
                if (bitmap != nullptr) {
                    DeleteObject(bitmap);
                }
                if (buffer != nullptr) {
                    DeleteDC(buffer);
                }
                draw_window(target, client);
            }
            EndPaint(window, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            KillTimer(window, kZoomTimer);
            if (g_control_background != nullptr) {
                DeleteObject(g_control_background);
                g_control_background = nullptr;
            }
            if (g_control_font != nullptr) {
                DeleteObject(g_control_font);
                g_control_font = nullptr;
            }
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window, message, wparam, lparam);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
    INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);

    WNDCLASSEXW window_class = {};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_HREDRAW | CS_VREDRAW;
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    window_class.lpszClassName = L"BellDiscretiserWindow";
    if (!RegisterClassExW(&window_class)) {
        MessageBoxW(nullptr, L"The application window could not be registered.",
                    L"Startup error", MB_OK | MB_ICONERROR);
        return 1;
    }

    g_window = CreateWindowExW(0, window_class.lpszClassName, L"Bell Discretiser",
                               WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                               CW_USEDEFAULT, CW_USEDEFAULT, 1280, 820,
                               nullptr, nullptr, instance, nullptr);
    if (g_window == nullptr) {
        MessageBoxW(nullptr, L"The application window could not be created.",
                    L"Startup error", MB_OK | MB_ICONERROR);
        return 1;
    }
    ShowWindow(g_window, show_command);
    UpdateWindow(g_window);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
