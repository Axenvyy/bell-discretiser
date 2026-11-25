#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "bell_discretiser.h"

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
constexpr int kMeanTrack = 200;
constexpr int kSigmaTrack = 201;
constexpr int kWidthTrack = 202;
constexpr int kGrainTrack = 203;
constexpr int kEstimateButton = 300;
constexpr int kExportButton = 301;
constexpr int kResetScaleButton = 302;
constexpr int kZoomInButton = 303;
constexpr int kZoomOutButton = 304;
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
            std::max(std::abs(g_histogram.bins.front().lower),
                     std::abs(g_histogram.bins.back().upper));
        const double width = g_parameters.bin_width;
        const double required_range =
            (std::floor(support_extent / width + 1e-9) + 1.0) * width;
        g_plot_half_range = std::max(g_plot_half_range, required_range);
    }
}

void refresh_model() {
    g_histogram = bell::discretise(g_parameters);
    g_fit.reset();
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
    fill_rect(dc, panel, RGB(19, 29, 43));
    draw_text(dc, L"Continuous Gaussian", {panel.left + 20, panel.top + 10, panel.right - 20,
                                          panel.top + 36},
              RGB(235, 241, 249), 17, FW_SEMIBOLD);
    if (g_histogram.bins.empty()) {
        draw_text(dc, L"No bin reaches the selected grain size.",
                  {panel.left + 24, panel.top + 70, panel.right - 24, panel.top + 110},
                  RGB(245, 180, 95), 14);
        return;
    }

    const auto x_bounds = plot_x_bounds();
    const double x_min = x_bounds.first;
    const double x_max = x_bounds.second;
    const double curve_min = std::max(g_histogram.bins.front().lower, x_min);
    const double curve_max = std::min(g_histogram.bins.back().upper, x_max);
    const double y_max = plot_y_max(4.2);
    RECT plot = {panel.left + 87, panel.top + 70, panel.right - 28, panel.bottom - 42};
    draw_axes(dc, plot, y_max, x_min, x_max, L"density");
    if (curve_min < curve_max) {
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, plot.left, plot.top, plot.right, plot.bottom);
        draw_density_curve(dc, plot, x_min, x_max, curve_min, curve_max, y_max,
                           g_parameters.mean, g_parameters.sigma, RGB(80, 190, 255), 3);
        if (g_fit.has_value()) {
            draw_density_curve(dc, plot, x_min, x_max, curve_min, curve_max, y_max,
                               g_fit->mean, g_fit->sigma, RGB(255, 178, 89), 2);
        }
        RestoreDC(dc, saved);
    }

    RECT legend = {plot.left + 12, plot.top + 8, plot.right - 5, plot.top + 25};
    draw_line(dc, legend.left, legend.top + 8, legend.left + 23, legend.top + 8,
              RGB(80, 190, 255), 3);
    draw_text(dc, L"source", {legend.left + 29, legend.top, legend.left + 90, legend.bottom},
              RGB(198, 211, 227), 11);
    if (g_fit.has_value()) {
        draw_line(dc, legend.left + 105, legend.top + 8, legend.left + 128, legend.top + 8,
                  RGB(255, 178, 89), 2);
        draw_text(dc, L"estimated", {legend.left + 134, legend.top, legend.left + 220,
                                     legend.bottom},
                  RGB(198, 211, 227), 11);
    }
}

void draw_histogram_panel(HDC dc, RECT panel) {
    fill_rect(dc, panel, RGB(19, 29, 43));
    draw_text(dc, L"Quantized bin mass", {panel.left + 20, panel.top + 10, panel.right - 20,
                                         panel.top + 36},
              RGB(235, 241, 249), 17, FW_SEMIBOLD);
    if (g_histogram.bins.empty()) {
        draw_text(dc, L"No visible grains. Reduce grain size or increase bin width.",
                  {panel.left + 24, panel.top + 70, panel.right - 24, panel.top + 110},
                  RGB(245, 180, 95), 14);
        return;
    }

    const auto x_bounds = plot_x_bounds();
    const double x_min = x_bounds.first;
    const double x_max = x_bounds.second;
    const double y_max = plot_y_max(1.05);
    RECT plot = {panel.left + 87, panel.top + 70, panel.right - 28, panel.bottom - 42};
    draw_axes(dc, plot, y_max, x_min, x_max, L"mass / bin");

    const COLORREF bar_color = RGB(119, 124, 255);
    HBRUSH brush = CreateSolidBrush(bar_color);
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, plot.left, plot.top, plot.right, plot.bottom);
    for (const bell::Bin& bin : g_histogram.bins) {
        if (bin.upper <= x_min || bin.lower >= x_max) {
            continue;
        }
        const int left = map_x(std::max(bin.lower, x_min), x_min, x_max, plot) + 1;
        const int right = std::max(left + 1,
                                   map_x(std::min(bin.upper, x_max), x_min, x_max, plot) - 1);
        const int top = map_y(static_cast<double>(bin.grains) * g_parameters.grain_size,
                              y_max, plot);
        RECT bar = {left, top, right, plot.bottom};
        FillRect(dc, &bar, brush);
    }
    RestoreDC(dc, saved);
    DeleteObject(brush);
}

void draw_window(HDC dc, RECT client) {
    fill_rect(dc, client, RGB(12, 19, 30));
    draw_text(dc, L"BELL DISCRETISER", {22, 12, 390, 44}, RGB(243, 247, 252), 23,
              FW_BOLD);
    draw_text(dc, L"Gaussian probability  →  grain-quantized mass", {24, 42, 600, 65},
              RGB(145, 163, 185), 13);

    const int width = client.right - client.left;
    const int gap = 22;
    const int side = 22;
    const int group_width = (width - 2 * side - 3 * gap) / 4;
    const wchar_t* labels[] = {L"Mean (μ)", L"Standard deviation (σ)", L"Bin width",
                               L"Grain size"};
    for (int i = 0; i < 4; ++i) {
        const int x = side + i * (group_width + gap);
        RECT label = {x, 69, x + group_width - 92, 94};
        draw_text(dc, labels[i], label, RGB(194, 207, 223), 13, FW_SEMIBOLD);
        RECT number = {x + group_width - 84, 68, x + group_width, 93};
        HBRUSH brush = CreateSolidBrush(RGB(27, 40, 58));
        FillRect(dc, &number, brush);
        DeleteObject(brush);
    }

    const int chart_top = 200;
    const int chart_gap = 18;
    const int chart_width = (width - 44 - chart_gap) / 2;
    RECT left_panel = {22, chart_top, 22 + chart_width, client.bottom - 66};
    RECT right_panel = {left_panel.right + chart_gap, chart_top, width - 22,
                        client.bottom - 66};
    draw_density_panel(dc, left_panel);
    draw_histogram_panel(dc, right_panel);

    draw_text(dc, g_status.c_str(), {24, client.bottom - 56, width - 24, client.bottom - 31},
              RGB(177, 193, 212), 12);
    std::wostringstream summary;
    summary << g_histogram.bins.size() << L" visible bins   ·   normalized area = 1";
    if (g_zoom_active) {
        summary << L"   ·   zoom " << std::fixed << std::setprecision(0)
                << g_zoom * 100.0 << L"%";
    }
    if (g_fit.has_value()) {
        summary << L"   ·   fit μ = " << format_number(g_fit->mean) << L", σ = "
                << format_number(g_fit->sigma);
    }
    draw_text(dc, summary.str().c_str(), {24, client.bottom - 30, width - 24, client.bottom - 8},
              RGB(116, 138, 162), 11);
}

void layout_controls(HWND window) {
    RECT client;
    GetClientRect(window, &client);
    const int width = client.right;
    const int side = 22;
    const int gap = 22;
    const int group_width = (width - 2 * side - 3 * gap) / 4;
    for (int i = 0; i < 4; ++i) {
        const int x = side + i * (group_width + gap);
        MoveWindow(g_edits[i], x + group_width - 84, 68, 84, 26, TRUE);
        MoveWindow(g_tracks[i], x, 101, group_width, 35, TRUE);
    }
    const int button_width = 116;
    const int button_gap = 10;
    const int button_x = width - side - 5 * button_width - 4 * button_gap;
    MoveWindow(GetDlgItem(window, kEstimateButton), button_x, 158, button_width, 32, TRUE);
    MoveWindow(GetDlgItem(window, kExportButton), button_x + button_width + button_gap, 158,
               button_width, 32, TRUE);
    MoveWindow(GetDlgItem(window, kZoomOutButton),
               button_x + 2 * (button_width + button_gap), 158, button_width, 32, TRUE);
    MoveWindow(GetDlgItem(window, kZoomInButton),
               button_x + 3 * (button_width + button_gap), 158, button_width, 32, TRUE);
    MoveWindow(GetDlgItem(window, kResetScaleButton),
               button_x + 4 * (button_width + button_gap), 158, button_width, 32, TRUE);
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
    fill_rect(dc, rect, RGB(12, 19, 30));
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool hovered = item.hwndItem == g_hover_button;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const COLORREF background = disabled ? RGB(35, 44, 58) :
                                pressed ? RGB(52, 83, 123) :
                                hovered ? RGB(55, 78, 111) : RGB(34, 51, 74);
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

void create_controls(HWND window) {
    const wchar_t* labels[] = {L"", L"", L"", L""};
    const int edit_ids[] = {kMeanEdit, kSigmaEdit, kWidthEdit, kGrainEdit};
    const int track_ids[] = {kMeanTrack, kSigmaTrack, kWidthTrack, kGrainTrack};
    for (int i = 0; i < 4; ++i) {
        g_edits[i] = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_RIGHT,
                                     0, 0, 0, 0, window,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(edit_ids[i])),
                                     GetModuleHandleW(nullptr), nullptr);
        g_tracks[i] = CreateWindowExW(0, TRACKBAR_CLASSW, labels[i],
                                      WS_CHILD | WS_VISIBLE | TBS_NOTICKS | TBS_BOTH |
                                          TBS_HORZ,
                                      0, 0, 0, 0, window,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(track_ids[i])),
                                      GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_tracks[i], TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
    }
    const int button_ids[] = {kEstimateButton, kExportButton, kZoomOutButton,
                              kZoomInButton, kResetScaleButton};
    const wchar_t* button_labels[] = {L"Estimate μ and σ", L"Export JSON", L"Zoom −",
                                      L"Zoom +", L"Reset scale"};
    for (int i = 0; i < 5; ++i) {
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

void export_json(HWND window) {
    wchar_t path[MAX_PATH] = L"bell-histogram.json";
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
        const std::string json = bell::to_json(g_histogram, g_fit);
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
            g_control_background = CreateSolidBrush(RGB(27, 40, 58));
            INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_BAR_CLASSES};
            InitCommonControlsEx(&controls);
            create_controls(window);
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
                SetBkColor(dc, RGB(27, 40, 58));
                return reinterpret_cast<LRESULT>(g_control_background);
            }
            return DefWindowProcW(window, message, wparam, lparam);
        case WM_DRAWITEM:
            if (wparam >= kEstimateButton && wparam <= kZoomOutButton) {
                draw_button(*reinterpret_cast<DRAWITEMSTRUCT*>(lparam));
                return TRUE;
            }
            return DefWindowProcW(window, message, wparam, lparam);
        case WM_MOUSEWHEEL: {
            POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ScreenToClient(window, &point);
            RECT client;
            GetClientRect(window, &client);
            if (point.x >= 22 && point.x < client.right - 22 &&
                point.y >= 200 && point.y < client.bottom - 66) {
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
                export_json(window);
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
