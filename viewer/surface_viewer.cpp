// OpenGL surface viewer for the 2D separable grid iteration.
// Controls are listed in the HUD and in grid2d/README.md.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "grid2d.h"

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <gdiplus.h>
#include <GL/gl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr UINT_PTR kTimer = 1;
constexpr GLenum kMultisample = 0x809D;
constexpr double kHeight = 0.85;  // world height of the initial peak
constexpr int kMaxVerticesPerAxis = 420;
constexpr int kPanelHeight = 150;
constexpr int kFieldBase = 100;
constexpr int kRuleX = 120;
constexpr int kRuleY = 121;
constexpr int kRecalculate = 122;
constexpr int kTimeline = 123;
constexpr int kStatus = 124;

struct AxisChoice {
    int preset = 0;  // index into available_axis_rules(), or -1 for custom
    std::unique_ptr<grid2d::FixedKernel> custom;
    std::wstring label;

    const grid2d::AxisRule& rule() const {
        return custom ? static_cast<const grid2d::AxisRule&>(*custom)
                      : *grid2d::available_axis_rules()[static_cast<std::size_t>(preset)].rule;
    }
    void select_preset(int index) {
        const auto& rules = grid2d::available_axis_rules();
        const int count = static_cast<int>(rules.size());
        preset = ((index % count) + count) % count;
        custom.reset();
        label = rules[static_cast<std::size_t>(preset)].name;
    }
};

struct Options {
    grid2d::Parameters parameters;
    Options() {
        parameters.sigma_x = parameters.sigma_y = 0.5;
        parameters.bin_width_x = parameters.bin_width_y = 0.05;
    }
    std::size_t iterations = 300;
    std::size_t start_iteration = 0;
    int width = 1280;
    int height = 800;
    bool selftest = false;
    std::wstring screenshot;
    double yaw = 35.0;
    double pitch = 32.0;
};

struct Mesh {
    std::vector<float> position, normal, color;
    std::vector<unsigned> index;
};

struct Viewer {
    Options options;
    AxisChoice rule_x, rule_y;
    grid2d::History history;
    std::size_t current = 0;
    bool playing = true;
    bool auto_height = false;
    bool wireframe = false;
    double rate = 20.0;  // iterations per second
    double pending = 0.0;
    ULONGLONG last_tick = 0;
    double extent = 1.0;
    double peak_reference = 1.0;
    double yaw = 35.0, pitch = 32.0, distance = 3.4;
    bool dragging = false;
    POINT last_mouse = {};
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC context = nullptr;
    GLuint font_base = 0;
    int width = 1, height = 1;
    Mesh mesh;
    bool mesh_dirty = true;
    std::wstring error;
    bool panel = false;
    bool updating_controls = false;
    HWND fields[9] = {};
    HWND selectors[2] = {};
    HWND recalculate = nullptr;
    HWND timeline = nullptr;
    HWND status = nullptr;
    std::future<grid2d::History> calculation;
    std::shared_ptr<std::atomic_bool> cancelled;
    std::shared_ptr<std::atomic_size_t> progress;
    std::vector<std::int64_t> custom_kernels[2];
    std::wstring custom_labels[2];
};

Viewer g;

double density_at(const grid2d::Grid& grid, double x, double y) {
    const double fx = std::floor(x / grid.bin_width_x) - static_cast<double>(grid.first_x);
    const double fy = std::floor(y / grid.bin_width_y) - static_cast<double>(grid.first_y);
    if (fx < 0.0 || fy < 0.0 || fx >= static_cast<double>(grid.nx) ||
        fy >= static_cast<double>(grid.ny)) {
        return 0.0;
    }
    return static_cast<double>(grid.at(static_cast<std::size_t>(fx), static_cast<std::size_t>(fy))) *
           grid.grain_size / (grid.bin_width_x * grid.bin_width_y);
}

double peak_density(const grid2d::Grid& grid) {
    std::uint64_t peak = 0;
    for (const std::uint64_t cell : grid.cells) {
        peak = std::max(peak, cell);
    }
    return static_cast<double>(peak) * grid.grain_size / (grid.bin_width_x * grid.bin_width_y);
}

void color_map(double t, float* rgb) {
    static const double stops[][3] = {
        {0.04, 0.10, 0.32}, {0.08, 0.32, 0.62}, {0.10, 0.62, 0.64},
        {0.55, 0.85, 0.42}, {0.98, 0.84, 0.30}, {0.98, 0.45, 0.28}};
    const int count = static_cast<int>(sizeof(stops) / sizeof(stops[0]));
    t = std::clamp(t, 0.0, 1.0) * (count - 1);
    const int i = std::min(static_cast<int>(t), count - 2);
    const double f = t - i;
    for (int c = 0; c < 3; ++c) {
        rgb[c] = static_cast<float>(stops[i][c] + (stops[i + 1][c] - stops[i][c]) * f);
    }
}

// Rebuilds the vertex data for the current iteration over a fixed viewing window.
void build_mesh() {
    const grid2d::Grid& grid = g.history.iterations[g.current].grid;
    const double wx = grid.bin_width_x, wy = grid.bin_width_y;
    const int stride_x = std::max(1, static_cast<int>(std::ceil(2.0 * g.extent / wx / kMaxVerticesPerAxis)));
    const int stride_y = std::max(1, static_cast<int>(std::ceil(2.0 * g.extent / wy / kMaxVerticesPerAxis)));
    std::vector<double> xs, ys;
    for (double k = std::ceil(-g.extent / wx - 0.5); (k + 0.5) * wx <= g.extent; k += stride_x) {
        xs.push_back((k + 0.5) * wx);
    }
    for (double k = std::ceil(-g.extent / wy - 0.5); (k + 0.5) * wy <= g.extent; k += stride_y) {
        ys.push_back((k + 0.5) * wy);
    }
    const std::size_t nx = xs.size(), ny = ys.size();
    Mesh& m = g.mesh;
    m = Mesh();
    if (nx < 2 || ny < 2) {
        return;
    }
    const double reference = g.auto_height ? peak_density(grid) : g.peak_reference;
    const double height_scale = reference > 0.0 ? kHeight / reference : 0.0;
    std::vector<double> z(nx * ny);
    for (std::size_t j = 0; j < ny; ++j) {
        for (std::size_t i = 0; i < nx; ++i) {
            z[j * nx + i] = density_at(grid, xs[i], ys[j]) * height_scale;
        }
    }
    const double dx = (xs[1] - xs[0]) / g.extent;
    const double dy = (ys[1] - ys[0]) / g.extent;
    m.position.reserve(nx * ny * 3);
    m.normal.reserve(nx * ny * 3);
    m.color.reserve(nx * ny * 3);
    for (std::size_t j = 0; j < ny; ++j) {
        for (std::size_t i = 0; i < nx; ++i) {
            const std::size_t i0 = i > 0 ? i - 1 : i, i1 = i + 1 < nx ? i + 1 : i;
            const std::size_t j0 = j > 0 ? j - 1 : j, j1 = j + 1 < ny ? j + 1 : j;
            const double gx = (z[j * nx + i1] - z[j * nx + i0]) / (dx * static_cast<double>(i1 - i0));
            const double gy = (z[j1 * nx + i] - z[j0 * nx + i]) / (dy * static_cast<double>(j1 - j0));
            const double length = std::sqrt(gx * gx + gy * gy + 1.0);
            const double height = z[j * nx + i];
            m.position.push_back(static_cast<float>(xs[i] / g.extent));
            m.position.push_back(static_cast<float>(height));
            m.position.push_back(static_cast<float>(ys[j] / g.extent));
            m.normal.push_back(static_cast<float>(-gx / length));
            m.normal.push_back(static_cast<float>(1.0 / length));
            m.normal.push_back(static_cast<float>(-gy / length));
            float rgb[3];
            color_map(height / kHeight, rgb);
            m.color.insert(m.color.end(), rgb, rgb + 3);
        }
    }
    m.index.reserve((nx - 1) * (ny - 1) * 6);
    for (std::size_t j = 0; j + 1 < ny; ++j) {
        for (std::size_t i = 0; i + 1 < nx; ++i) {
            const unsigned a = static_cast<unsigned>(j * nx + i);
            const unsigned b = a + 1;
            const unsigned c = static_cast<unsigned>((j + 1) * nx + i);
            const unsigned d = c + 1;
            const unsigned quad[] = {a, c, b, b, c, d};
            m.index.insert(m.index.end(), quad, quad + 6);
        }
    }
}

void prepare_history() {
    double sigma = 0.0, shift = 0.0;
    for (const grid2d::Iteration& it : g.history.iterations) {
        sigma = std::max({sigma, it.fit.sigma_x, it.fit.sigma_y});
        shift = std::max({shift, std::abs(it.fit.mean_x), std::abs(it.fit.mean_y)});
    }
    g.extent = std::max(4.2 * sigma + shift, 8.0 * g.options.parameters.bin_width_x);
    g.peak_reference = std::max(peak_density(g.history.iterations.front().grid), 1e-300);
    g.current = std::min(g.current, g.history.iterations.size() - 1);
    g.mesh_dirty = true;
}

bool recompute() {
    try {
        g.history = grid2d::run(g.options.parameters, g.rule_x.rule(), g.rule_y.rule(),
                                g.options.iterations);
        prepare_history();
        return true;
    } catch (const std::exception& error) {
        const char* what = error.what();
        g.error.assign(what, what + std::strlen(what));
        return false;
    }
}

void draw_background() {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, 1, 0, 1, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glBegin(GL_QUADS);
    glColor3f(0.10f, 0.14f, 0.24f);
    glVertex2f(0, 0);
    glVertex2f(1, 0);
    glColor3f(0.02f, 0.03f, 0.07f);
    glVertex2f(1, 1);
    glVertex2f(0, 1);
    glEnd();
    glEnable(GL_DEPTH_TEST);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

double nice_step(double raw) {
    const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    const double f = raw / magnitude;
    return (f < 1.5 ? 1.0 : f < 3.5 ? 2.0 : f < 7.5 ? 5.0 : 10.0) * magnitude;
}

// Lines sit just above the y=0 plane so they never z-fight with the flat part of the surface.
constexpr float kLift = 0.004f;

double draw_floor() {
    const double step = nice_step(g.extent / 4.0);
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_LINE_SMOOTH);
    glLineWidth(1.0f);
    glBegin(GL_LINES);
    for (double v = -std::floor(g.extent / step) * step; v <= g.extent + 1e-9; v += step) {
        const bool axis = std::abs(v) < step * 1e-6;
        glColor4f(0.75f, 0.85f, 1.0f, axis ? 0.55f : 0.16f);
        const float t = static_cast<float>(v / g.extent);
        glVertex3f(t, kLift, -1.0f);
        glVertex3f(t, kLift, 1.0f);
        glVertex3f(-1.0f, kLift, t);
        glVertex3f(1.0f, kLift, t);
    }
    glEnd();
    glColor4f(0.75f, 0.85f, 1.0f, 0.5f);
    glBegin(GL_LINE_LOOP);
    glVertex3f(-1, kLift, -1);
    glVertex3f(1, kLift, -1);
    glVertex3f(1, kLift, 1);
    glVertex3f(-1, kLift, 1);
    glEnd();
    glDisable(GL_BLEND);
    return step;
}

void draw_text(float x, float y, const std::string& text) {
    glRasterPos2f(x, y);
    glListBase(g.font_base - 32);
    glCallLists(static_cast<GLsizei>(text.size()), GL_UNSIGNED_BYTE, text.data());
}

std::string narrow(const std::wstring& text) {
    std::string result;
    for (const wchar_t c : text) {
        result.push_back(c < 128 ? static_cast<char>(c) : '?');
    }
    return result;
}

void draw_hud(double grid_step) {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, g.width, 0, g.height, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    if (g.error.empty() && !g.history.iterations.empty()) {
        const grid2d::Iteration& it = g.history.iterations[g.current];
        char line[256];
        glColor3f(0.96f, 0.98f, 1.0f);
        std::snprintf(line, sizeof(line), "Iteration %zu / %zu%s", it.number,
                      g.history.iterations.size() - 1, g.playing ? "  (playing)" : "  (paused)");
        draw_text(22, static_cast<float>(g.height) - 30, line);
        glColor3f(0.72f, 0.82f, 0.95f);
        std::snprintf(line, sizeof(line), "mean  x %+.6f   y %+.6f", it.fit.mean_x, it.fit.mean_y);
        draw_text(22, static_cast<float>(g.height) - 52, line);
        std::snprintf(line, sizeof(line), "sigma x %.6f   y %.6f   rho %+.6f", it.fit.sigma_x,
                      it.fit.sigma_y, it.fit.rho);
        draw_text(22, static_cast<float>(g.height) - 72, line);
        std::snprintf(line, sizeof(line), "rule x %s   rule y %s", narrow(g.rule_x.label).c_str(),
                      narrow(g.rule_y.label).c_str());
        draw_text(22, static_cast<float>(g.height) - 92, line);
        std::snprintf(line, sizeof(line), "grid %zux%zu  bin %.4g x %.4g  grain %.1e  line spacing %.4g  height %s",
                      it.grid.nx, it.grid.ny, it.grid.bin_width_x, it.grid.bin_width_y,
                      it.grid.grain_size, grid_step, g.auto_height ? "auto" : "fixed");
        draw_text(22, static_cast<float>(g.height) - 112, line);
    } else {
        glColor3f(1.0f, 0.6f, 0.5f);
        draw_text(22, static_cast<float>(g.height) - 30, narrow(g.error));
    }
    glColor3f(0.55f, 0.65f, 0.78f);
    draw_text(22, 34, "drag: rotate  wheel: zoom  Space: play  Left/Right: step  Up/Down: speed");
    draw_text(22, 14, "X/Y: rule (Shift: back)  N: height  W: wireframe  R: reset  Esc: quit");
    glEnable(GL_DEPTH_TEST);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void render() {
    glViewport(0, 0, g.width, g.height);
    glClearColor(0.02f, 0.03f, 0.07f, 1.0f);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, g.width, g.height);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    draw_background();
    if (g.mesh_dirty && !g.history.iterations.empty()) {
        build_mesh();
        g.mesh_dirty = false;
    }

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    const double aspect = static_cast<double>(g.width) / std::max(1, g.height);
    const double top = 0.1 * std::tan(20.0 * 3.14159265358979 / 180.0);
    glFrustum(-top * aspect, top * aspect, -top, top, 0.1, 60.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glTranslatef(0.0f, -0.25f, -static_cast<float>(g.distance));
    glRotatef(static_cast<float>(g.pitch), 1, 0, 0);
    glRotatef(static_cast<float>(g.yaw), 0, 1, 0);

    glEnable(GL_DEPTH_TEST);
    glEnable(kMultisample);
    double grid_step = 0.0;

    if (!g.mesh.index.empty()) {
        const GLfloat light_position[] = {-0.5f, 1.0f, 0.7f, 0.0f};
        const GLfloat ambient[] = {0.38f, 0.40f, 0.46f, 1.0f};
        const GLfloat diffuse[] = {0.95f, 0.93f, 0.88f, 1.0f};
        const GLfloat specular[] = {0.35f, 0.35f, 0.35f, 1.0f};
        glEnable(GL_LIGHTING);
        glEnable(GL_LIGHT0);
        glEnable(GL_NORMALIZE);
        glEnable(GL_COLOR_MATERIAL);
        glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
        glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, GL_TRUE);
        glLightfv(GL_LIGHT0, GL_POSITION, light_position);
        glLightfv(GL_LIGHT0, GL_DIFFUSE, diffuse);
        glLightfv(GL_LIGHT0, GL_SPECULAR, specular);
        glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
        glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, specular);
        glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 48.0f);
        glShadeModel(GL_SMOOTH);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_NORMAL_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, g.mesh.position.data());
        glNormalPointer(GL_FLOAT, 0, g.mesh.normal.data());
        glColorPointer(3, GL_FLOAT, 0, g.mesh.color.data());
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.0f, 1.0f);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(g.mesh.index.size()), GL_UNSIGNED_INT,
                       g.mesh.index.data());
        glDisable(GL_POLYGON_OFFSET_FILL);
        if (g.wireframe) {
            glDisableClientState(GL_COLOR_ARRAY);
            glDisable(GL_LIGHTING);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(0.0f, 0.0f, 0.0f, 0.22f);
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(g.mesh.index.size()), GL_UNSIGNED_INT,
                           g.mesh.index.data());
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            glDisable(GL_BLEND);
        }
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_NORMAL_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisable(GL_LIGHTING);
    }
    if (!g.history.iterations.empty()) {
        glDepthMask(GL_FALSE);
        grid_step = draw_floor();
        glDepthMask(GL_TRUE);
    }
    draw_hud(grid_step);
}

bool read_frame(std::vector<unsigned char>& rgba) {
    rgba.assign(static_cast<std::size_t>(g.width) * g.height * 4, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, g.width, g.height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    return glGetError() == GL_NO_ERROR;
}

bool save_png(const std::wstring& path, const std::vector<unsigned char>& rgba) {
    std::vector<unsigned char> bgra(rgba.size());
    for (int y = 0; y < g.height; ++y) {
        const unsigned char* source = &rgba[static_cast<std::size_t>(g.height - 1 - y) * g.width * 4];
        unsigned char* target = &bgra[static_cast<std::size_t>(y) * g.width * 4];
        for (int x = 0; x < g.width; ++x) {
            target[x * 4 + 0] = source[x * 4 + 2];
            target[x * 4 + 1] = source[x * 4 + 1];
            target[x * 4 + 2] = source[x * 4 + 0];
            target[x * 4 + 3] = 255;
        }
    }
    UINT count = 0, bytes = 0;
    Gdiplus::GetImageEncodersSize(&count, &bytes);
    if (bytes == 0) {
        return false;
    }
    std::vector<unsigned char> storage(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(storage.data());
    Gdiplus::GetImageEncoders(count, bytes, encoders);
    for (UINT i = 0; i < count; ++i) {
        if (std::wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            Gdiplus::Bitmap bitmap(g.width, g.height, g.width * 4, PixelFormat32bppARGB, bgra.data());
            return bitmap.Save(path.c_str(), &encoders[i].Clsid, nullptr) == Gdiplus::Ok;
        }
    }
    return false;
}

// Number of pixel colours that differ from the first pixel, as a crude blank-frame check.
std::size_t distinct_colors(const std::vector<unsigned char>& rgba) {
    std::vector<unsigned> seen;
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4 * 7) {
        seen.push_back((static_cast<unsigned>(rgba[i]) >> 3) << 10 |
                       (static_cast<unsigned>(rgba[i + 1]) >> 3) << 5 |
                       (static_cast<unsigned>(rgba[i + 2]) >> 3));
    }
    std::sort(seen.begin(), seen.end());
    return static_cast<std::size_t>(std::unique(seen.begin(), seen.end()) - seen.begin());
}

void set_iteration(std::size_t value) {
    if (g.history.iterations.empty()) {
        return;
    }
    g.current = std::min(value, g.history.iterations.size() - 1);
    g.mesh_dirty = true;
    if (g.timeline != nullptr) {
        SendMessageW(g.timeline, TBM_SETPOS, TRUE, static_cast<LPARAM>(g.current));
    }
}

void set_controls_enabled(bool enabled) {
    for (HWND field : g.fields) EnableWindow(field, enabled);
    for (HWND selector : g.selectors) EnableWindow(selector, enabled);
    EnableWindow(g.recalculate, enabled);
}

void mark_settings_changed() {
    if (!g.panel || g.updating_controls || g.calculation.valid()) return;
    g.playing = false;
    EnableWindow(g.timeline, FALSE);
    SetWindowTextW(g.status, L"Settings changed - select Recalculate.");
}

void start_calculation() {
    if (g.calculation.valid()) return;
    double values[8] = {};
    for (int i = 0; i < 8; ++i) {
        wchar_t text[128] = {};
        GetWindowTextW(g.fields[i], text, 128);
        wchar_t* end = nullptr;
        values[i] = std::wcstod(text, &end);
        if (end == text || *end != L'\0' || !std::isfinite(values[i])) {
            SetWindowTextW(g.status, L"Enter finite numeric parameters.");
            return;
        }
    }
    wchar_t text[64] = {};
    GetWindowTextW(g.fields[8], text, 64);
    wchar_t* end = nullptr;
    const unsigned long count = std::wcstoul(text, &end, 10);
    if (end == text || *end != L'\0' || text[0] == L'-' || count > 1000) {
        SetWindowTextW(g.status, L"Iterations must be between 0 and 1000.");
        return;
    }
    grid2d::Parameters p = g.options.parameters;
    p.mean_x = values[0]; p.mean_y = values[1];
    p.sigma_x = values[2]; p.sigma_y = values[3]; p.rho = values[4];
    p.bin_width_x = values[5]; p.bin_width_y = values[6]; p.grain_size = values[7];
    if (p.sigma_x <= 0 || p.sigma_y <= 0 || p.bin_width_x <= 0 ||
        p.bin_width_y <= 0 || p.grain_size < 1e-15 || std::abs(p.rho) >= 1.0) {
        SetWindowTextW(g.status, L"Check sigma, bin widths, grain and correlation.");
        return;
    }
    const int x = static_cast<int>(SendMessageW(g.selectors[0], CB_GETCURSEL, 0, 0));
    const int y = static_cast<int>(SendMessageW(g.selectors[1], CB_GETCURSEL, 0, 0));
    const int rule_count = static_cast<int>(grid2d::available_axis_rules().size());
    if (x < 0 || y < 0 || x > rule_count || y > rule_count ||
        (x == rule_count && g.custom_kernels[0].empty()) ||
        (y == rule_count && g.custom_kernels[1].empty())) {
        SetWindowTextW(g.status, L"Select a rule for each axis.");
        return;
    }
    AxisChoice* axes[] = {&g.rule_x, &g.rule_y};
    const int selections[] = {x, y};
    for (int i = 0; i < 2; ++i) {
        if (selections[i] < rule_count) {
            axes[i]->select_preset(selections[i]);
        } else {
            axes[i]->custom = std::make_unique<grid2d::FixedKernel>(g.custom_kernels[i]);
            axes[i]->preset = -1;
            axes[i]->label = g.custom_labels[i];
        }
    }
    const auto custom_x = g.rule_x.custom
        ? std::make_shared<grid2d::FixedKernel>(g.rule_x.custom->kernel(1)) : nullptr;
    const auto custom_y = g.rule_y.custom
        ? std::make_shared<grid2d::FixedKernel>(g.rule_y.custom->kernel(1)) : nullptr;
    const grid2d::AxisRule* rule_x = custom_x ? custom_x.get() : &g.rule_x.rule();
    const grid2d::AxisRule* rule_y = custom_y ? custom_y.get() : &g.rule_y.rule();
    g.options.parameters = p;
    g.options.iterations = static_cast<std::size_t>(count);
    g.playing = false;
    g.error.clear();
    g.history = {};
    g.mesh = {};
    g.current = 0;
    EnableWindow(g.timeline, FALSE);
    set_controls_enabled(false);
    SetWindowTextW(g.status, L"Calculating...");
    g.cancelled = std::make_shared<std::atomic_bool>(false);
    g.progress = std::make_shared<std::atomic_size_t>(0);
    const auto cancelled = g.cancelled;
    const auto progress = g.progress;
    try {
        g.calculation = std::async(std::launch::async,
            [p, count, rule_x, rule_y, custom_x, custom_y, cancelled, progress]() {
                grid2d::History history;
                grid2d::Iteration first;
                first.grid = grid2d::discretise(p);
                first.fit = grid2d::measure(first.grid);
                std::size_t cells = first.grid.cells.size();
                history.iterations.push_back(std::move(first));
                for (std::size_t i = 1; i <= count; ++i) {
                    if (*cancelled) return grid2d::History{};
                    auto next = grid2d::advance(history.iterations.back().grid, *rule_x, *rule_y, i);
                    cells += next.grid.cells.size();
                    if (cells > 64000000) {
                        throw std::length_error("History exceeds 64 million cells; reduce iterations or increase bin width.");
                    }
                    history.iterations.push_back(std::move(next));
                    *progress = i;
                }
                return history;
            });
    } catch (const std::exception& error) {
        set_controls_enabled(true);
        const char* message = error.what();
        g.error.assign(message, message + std::strlen(message));
        SetWindowTextW(g.status, g.error.c_str());
    }
}

void finish_calculation() {
    if (!g.calculation.valid() ||
        g.calculation.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        g.history = g.calculation.get();
        prepare_history();
        g.error.clear();
        SendMessageW(g.timeline, TBM_SETRANGEMIN, FALSE, 0);
        SendMessageW(g.timeline, TBM_SETRANGEMAX, TRUE,
                     static_cast<LPARAM>(g.history.iterations.size() - 1));
        set_iteration(std::min(g.options.start_iteration, g.history.iterations.size() - 1));
        EnableWindow(g.timeline, g.history.iterations.size() > 1);
        SetWindowTextW(g.status, L"Ready - drag the iteration slider.");
    } catch (const std::exception& error) {
        const char* message = error.what();
        g.error.assign(message, message + std::strlen(message));
        g.history = {};
        g.mesh = {};
        SetWindowTextW(g.status, g.error.c_str());
    }
    set_controls_enabled(true);
    InvalidateRect(g.window, nullptr, FALSE);
}

void reset_camera() {
    g.yaw = g.options.yaw;
    g.pitch = g.options.pitch;
    g.distance = 3.4;
}

void change_rule(AxisChoice& axis, int delta) {
    if (g.panel) {
        const int index = &axis == &g.rule_x ? 0 : 1;
        if (!IsWindowEnabled(g.selectors[index])) return;
        const int selected = static_cast<int>(SendMessageW(g.selectors[index], CB_GETCURSEL, 0, 0));
        const int count = static_cast<int>(grid2d::available_axis_rules().size());
        SendMessageW(g.selectors[index], CB_SETCURSEL, (selected + delta + count) % count, 0);
        mark_settings_changed();
        return;
    }
    axis.select_preset((axis.custom ? 0 : axis.preset) + delta);
    if (recompute()) {
        g.error.clear();
    }
}

bool create_controls() {
    INITCOMMONCONTROLSEX common = {sizeof(common), ICC_BAR_CLASSES};
    if (!InitCommonControlsEx(&common)) return false;
    g.updating_controls = true;
    const wchar_t* labels[] = {L"Mean X", L"Mean Y", L"Sigma X", L"Sigma Y", L"Rho",
                               L"Bin X", L"Bin Y", L"Grain", L"Iterations"};
    const double values[] = {g.options.parameters.mean_x, g.options.parameters.mean_y,
                             g.options.parameters.sigma_x, g.options.parameters.sigma_y,
                             g.options.parameters.rho, g.options.parameters.bin_width_x,
                             g.options.parameters.bin_width_y, g.options.parameters.grain_size};
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    const HFONT font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    for (int i = 0; i < 9; ++i) {
        const int x = 12 + (i % 5) * 200;
        const int y = 10 + (i / 5) * 30;
        HWND label = CreateWindowExW(0, L"STATIC", labels[i], WS_CHILD | WS_VISIBLE,
                                     x, y + 4, 70, 20, g.window, nullptr, instance, nullptr);
        wchar_t value[64];
        if (i == 8) std::swprintf(value, 64, L"%zu", g.options.iterations);
        else std::swprintf(value, 64, L"%.12g", values[i]);
        g.fields[i] = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", value,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            x + 72, y, 112, 24, g.window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kFieldBase + i)), instance, nullptr);
        if (!label || !g.fields[i]) return false;
        SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(g.fields[i], WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    for (int i = 0; i < 2; ++i) {
        const int x = 12 + i * 320;
        HWND label = CreateWindowExW(0, L"STATIC", i == 0 ? L"X rule" : L"Y rule",
                                     WS_CHILD | WS_VISIBLE, x, 73, 60, 20,
                                     g.window, nullptr, instance, nullptr);
        g.selectors[i] = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
            x + 72, 70, 225, 300, g.window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(i == 0 ? kRuleX : kRuleY)),
            instance, nullptr);
        if (!label || !g.selectors[i]) return false;
        SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(g.selectors[i], WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        for (const auto& option : grid2d::available_axis_rules()) {
            if (SendMessageW(g.selectors[i], CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(option.name)) < 0) return false;
        }
        const AxisChoice& axis = i == 0 ? g.rule_x : g.rule_y;
        int selected = axis.preset;
        if (axis.custom) {
            g.custom_kernels[i] = axis.custom->kernel(1);
            g.custom_labels[i] = axis.label;
            selected = static_cast<int>(grid2d::available_axis_rules().size());
            if (SendMessageW(g.selectors[i], CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(axis.label.c_str())) < 0) return false;
        }
        SendMessageW(g.selectors[i], CB_SETCURSEL, selected, 0);
    }
    g.recalculate = CreateWindowExW(0, L"BUTTON", L"Recalculate",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 660, 69, 120, 26, g.window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRecalculate)), instance, nullptr);
    HWND label = CreateWindowExW(0, L"STATIC", L"Iteration", WS_CHILD | WS_VISIBLE,
                                 12, 109, 65, 20, g.window, nullptr, instance, nullptr);
    g.timeline = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_DISABLED | TBS_HORZ | TBS_NOTICKS,
        82, 102, 698, 28, g.window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kTimeline)), instance, nullptr);
    g.status = CreateWindowExW(0, L"STATIC", L"Preparing calculation...",
        WS_CHILD | WS_VISIBLE, 12, 130, 980, 20, g.window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStatus)), instance, nullptr);
    if (!g.recalculate || !label || !g.timeline || !g.status) return false;
    for (HWND control : {g.recalculate, label, g.status}) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    g.updating_controls = false;
    return true;
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_SIZE:
            g.width = std::max(1, static_cast<int>(LOWORD(lparam)));
            g.height = std::max(1, static_cast<int>(HIWORD(lparam)) -
                                      (g.panel ? kPanelHeight : 0));
            if (g.timeline) MoveWindow(g.timeline, 82, 102, std::max(100, g.width - 105), 28, TRUE);
            return 0;
        case WM_GETMINMAXINFO:
            if (g.panel) {
                auto* limits = reinterpret_cast<MINMAXINFO*>(lparam);
                limits->ptMinTrackSize.x = 1050;
                limits->ptMinTrackSize.y = 600;
            }
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wparam);
            SetTextColor(dc, RGB(225, 235, 248));
            SetBkColor(dc, RGB(19, 29, 43));
            static HBRUSH brush = CreateSolidBrush(RGB(19, 29, 43));
            return reinterpret_cast<LRESULT>(brush);
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint;
            BeginPaint(window, &paint);
            if (g.context != nullptr) {
                render();
                SwapBuffers(g.dc);
            }
            if (g.panel) {
                RECT panel = {0, 0, g.width, kPanelHeight};
                HBRUSH brush = CreateSolidBrush(RGB(19, 29, 43));
                FillRect(paint.hdc, &panel, brush);
                DeleteObject(brush);
            }
            EndPaint(window, &paint);
            return 0;
        }
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(lparam) == g.timeline && IsWindowEnabled(g.timeline)) {
                g.playing = false;
                set_iteration(static_cast<std::size_t>(SendMessageW(g.timeline, TBM_GETPOS, 0, 0)));
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        case WM_COMMAND:
            if (LOWORD(wparam) == kRecalculate && HIWORD(wparam) == BN_CLICKED) {
                start_calculation();
            } else if ((LOWORD(wparam) >= kFieldBase && LOWORD(wparam) < kFieldBase + 9 &&
                        HIWORD(wparam) == EN_CHANGE) ||
                       ((LOWORD(wparam) == kRuleX || LOWORD(wparam) == kRuleY) &&
                        HIWORD(wparam) == CBN_SELCHANGE)) {
                mark_settings_changed();
            }
            return 0;
        case WM_TIMER: {
            finish_calculation();
            if (g.calculation.valid()) {
                wchar_t status[80];
                std::swprintf(status, 80, L"Calculating iteration %zu of %zu...",
                              g.progress->load(), g.options.iterations);
                SetWindowTextW(g.status, status);
            }
            const ULONGLONG now = GetTickCount64();
            if (g.playing && !g.history.iterations.empty()) {
                g.pending += g.rate * static_cast<double>(now - g.last_tick) / 1000.0;
                const std::size_t steps = static_cast<std::size_t>(g.pending);
                if (steps > 0) {
                    g.pending -= static_cast<double>(steps);
                    const std::size_t last = g.history.iterations.size() - 1;
                    set_iteration(g.current + steps >= last ? (g.current == last ? 0 : last)
                                                            : g.current + steps);
                }
            }
            g.last_tick = now;
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDOWN:
            SetFocus(window);
            g.dragging = true;
            g.last_mouse = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            SetCapture(window);
            return 0;
        case WM_LBUTTONUP:
            g.dragging = false;
            ReleaseCapture();
            return 0;
        case WM_MOUSEMOVE:
            if (g.dragging) {
                const POINT p = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                g.yaw += (p.x - g.last_mouse.x) * 0.4;
                g.pitch = std::clamp(g.pitch + (p.y - g.last_mouse.y) * 0.4, 4.0, 88.0);
                g.last_mouse = p;
            }
            return 0;
        case WM_MOUSEWHEEL:
            g.distance = std::clamp(
                g.distance * std::pow(0.9, GET_WHEEL_DELTA_WPARAM(wparam) / 120.0), 1.3, 14.0);
            return 0;
        case WM_KEYDOWN: {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            switch (wparam) {
                case VK_ESCAPE:
                    DestroyWindow(window);
                    break;
                case VK_SPACE:
                    if (!g.panel || IsWindowEnabled(g.timeline)) g.playing = !g.playing;
                    break;
                case VK_LEFT:
                    if (g.panel && !IsWindowEnabled(g.timeline)) break;
                    g.playing = false;
                    set_iteration(g.current > 0 ? g.current - 1 : 0);
                    break;
                case VK_RIGHT:
                    if (g.panel && !IsWindowEnabled(g.timeline)) break;
                    g.playing = false;
                    set_iteration(g.current + 1);
                    break;
                case VK_HOME:
                    if (g.panel && !IsWindowEnabled(g.timeline)) break;
                    set_iteration(0);
                    break;
                case VK_END:
                    if (g.panel && !IsWindowEnabled(g.timeline)) break;
                    set_iteration(g.history.iterations.size());
                    break;
                case VK_UP:
                    g.rate = std::min(400.0, g.rate * 1.5);
                    break;
                case VK_DOWN:
                    g.rate = std::max(0.5, g.rate / 1.5);
                    break;
                case 'X':
                    change_rule(g.rule_x, shift ? -1 : 1);
                    break;
                case 'Y':
                    change_rule(g.rule_y, shift ? -1 : 1);
                    break;
                case 'N':
                    g.auto_height = !g.auto_height;
                    g.mesh_dirty = true;
                    break;
                case 'W':
                    g.wireframe = !g.wireframe;
                    break;
                case 'R':
                    reset_camera();
                    break;
                default:
                    break;
            }
            return 0;
        }
        case WM_DESTROY:
            // The multisample probe window shares this class and must not end the app.
            if (window == g.window) {
                if (g.cancelled) *g.cancelled = true;
                PostQuitMessage(0);
            }
            return 0;
        default:
            return DefWindowProcW(window, message, wparam, lparam);
    }
}

using ChoosePixelFormatArb = BOOL(WINAPI*)(HDC, const int*, const FLOAT*, UINT, int*, UINT*);

// Asks the driver for a multisampled format; returns 0 if none is available.
int find_multisample_format(HINSTANCE instance) {
    HWND probe = CreateWindowExW(0, L"BellSurfaceViewer", L"", WS_OVERLAPPEDWINDOW, 0, 0, 16, 16,
                                 nullptr, nullptr, instance, nullptr);
    if (probe == nullptr) {
        return 0;
    }
    HDC dc = GetDC(probe);
    PIXELFORMATDESCRIPTOR descriptor = {};
    descriptor.nSize = sizeof(descriptor);
    descriptor.nVersion = 1;
    descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    descriptor.iPixelType = PFD_TYPE_RGBA;
    descriptor.cColorBits = 32;
    descriptor.cDepthBits = 24;
    int result = 0;
    const int format = ChoosePixelFormat(dc, &descriptor);
    if (format != 0 && SetPixelFormat(dc, format, &descriptor)) {
        HGLRC context = wglCreateContext(dc);
        if (context != nullptr && wglMakeCurrent(dc, context)) {
            auto choose = reinterpret_cast<ChoosePixelFormatArb>(
                reinterpret_cast<void*>(wglGetProcAddress("wglChoosePixelFormatARB")));
            if (choose != nullptr) {
                for (const int samples : {8, 4, 2}) {
                    const int attributes[] = {0x2001, 1, 0x2010, 1, 0x2011, 1, 0x2013, 0x202B,
                                              0x2014, 32, 0x2022, 24, 0x2041, 1, 0x2042, samples, 0};
                    int candidate = 0;
                    UINT count = 0;
                    if (choose(dc, attributes, nullptr, 1, &candidate, &count) && count > 0) {
                        result = candidate;
                        break;
                    }
                }
            }
            wglMakeCurrent(nullptr, nullptr);
        }
        if (context != nullptr) {
            wglDeleteContext(context);
        }
    }
    ReleaseDC(probe, dc);
    DestroyWindow(probe);
    return result;
}

bool init_gl(int multisample_format) {
    g.dc = GetDC(g.window);
    PIXELFORMATDESCRIPTOR descriptor = {};
    descriptor.nSize = sizeof(descriptor);
    descriptor.nVersion = 1;
    descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    descriptor.iPixelType = PFD_TYPE_RGBA;
    descriptor.cColorBits = 32;
    descriptor.cDepthBits = 24;
    int format = multisample_format != 0 ? multisample_format : ChoosePixelFormat(g.dc, &descriptor);
    if (format == 0) {
        return false;
    }
    DescribePixelFormat(g.dc, format, sizeof(descriptor), &descriptor);
    if (!SetPixelFormat(g.dc, format, &descriptor)) {
        return false;
    }
    g.context = wglCreateContext(g.dc);
    if (g.context == nullptr || !wglMakeCurrent(g.dc, g.context)) {
        return false;
    }
    HFONT font = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, ANSI_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             FIXED_PITCH | FF_MODERN, L"Consolas");
    HGDIOBJ previous = SelectObject(g.dc, font);
    g.font_base = glGenLists(96);
    const BOOL built = wglUseFontBitmapsW(g.dc, 32, 96, g.font_base);
    SelectObject(g.dc, previous);
    DeleteObject(font);
    return built != FALSE;
}

std::vector<std::int64_t> parse_kernel(const std::wstring& text) {
    std::vector<std::int64_t> kernel;
    const wchar_t* cursor = text.c_str();
    while (*cursor != L'\0') {
        if (std::wcschr(L" \t,;[]()", *cursor) != nullptr) {
            ++cursor;
            continue;
        }
        wchar_t* end = nullptr;
        const long long value = std::wcstoll(cursor, &end, 10);
        if (end == cursor) {
            throw std::invalid_argument("The kernel must be a list of integers, e.g. \"1 2 1\".");
        }
        kernel.push_back(value);
        cursor = end;
    }
    return kernel;
}

void print_help() {
    MessageBoxW(nullptr,
                L"bell-surface-viewer [options]\n\n"
                L"--mean-x --mean-y --sigma-x --sigma-y --rho   initial Gaussian\n"
                L"--bin-width W   both axes    --bin-width-x / --bin-width-y\n"
                L"--grain G       grain size (default 1e-14)\n"
                L"--iterations N  (default 300)    --start-iteration K\n"
                L"--rule-x I / --rule-y I   preset index 0-8\n"
                L"--kernel-x \"1 2 1\" / --kernel-y \"...\"   custom odd-length kernel\n"
                L"--size WxH   --screenshot file.png   --selftest",
                L"Bell surface viewer", MB_OK | MB_ICONINFORMATION);
}

bool parse_arguments(int argc, wchar_t** argv, Options& o, std::wstring& kernel_x,
                     std::wstring& kernel_y, int& rule_x, int& rule_y) {
    for (int i = 1; i < argc; ++i) {
        const std::wstring name = argv[i];
        const auto value = [&]() -> const wchar_t* { return i + 1 < argc ? argv[++i] : L""; };
        if (name == L"--selftest") {
            o.selftest = true;
        } else if (name == L"--mean-x") {
            o.parameters.mean_x = std::wcstod(value(), nullptr);
        } else if (name == L"--mean-y") {
            o.parameters.mean_y = std::wcstod(value(), nullptr);
        } else if (name == L"--sigma-x") {
            o.parameters.sigma_x = std::wcstod(value(), nullptr);
        } else if (name == L"--sigma-y") {
            o.parameters.sigma_y = std::wcstod(value(), nullptr);
        } else if (name == L"--rho") {
            o.parameters.rho = std::wcstod(value(), nullptr);
        } else if (name == L"--bin-width") {
            o.parameters.bin_width_x = o.parameters.bin_width_y = std::wcstod(value(), nullptr);
        } else if (name == L"--bin-width-x") {
            o.parameters.bin_width_x = std::wcstod(value(), nullptr);
        } else if (name == L"--bin-width-y") {
            o.parameters.bin_width_y = std::wcstod(value(), nullptr);
        } else if (name == L"--grain") {
            o.parameters.grain_size = std::wcstod(value(), nullptr);
        } else if (name == L"--iterations") {
            o.iterations = static_cast<std::size_t>(std::wcstoul(value(), nullptr, 10));
        } else if (name == L"--start-iteration") {
            o.start_iteration = static_cast<std::size_t>(std::wcstoul(value(), nullptr, 10));
        } else if (name == L"--rule-x") {
            rule_x = static_cast<int>(std::wcstol(value(), nullptr, 10));
        } else if (name == L"--rule-y") {
            rule_y = static_cast<int>(std::wcstol(value(), nullptr, 10));
        } else if (name == L"--kernel-x") {
            kernel_x = value();
        } else if (name == L"--kernel-y") {
            kernel_y = value();
        } else if (name == L"--screenshot") {
            o.screenshot = value();
        } else if (name == L"--yaw") {
            o.yaw = std::wcstod(value(), nullptr);
        } else if (name == L"--pitch") {
            o.pitch = std::wcstod(value(), nullptr);
        } else if (name == L"--size") {
            int w = 0, h = 0;
            if (std::swscanf(value(), L"%dx%d", &w, &h) == 2 && w >= 200 && h >= 150) {
                o.width = w;
                o.height = h;
            }
        } else {
            print_help();
            return false;
        }
    }
    return true;
}

class GdiPlusSession {
public:
    GdiPlusSession() {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token_, &input, nullptr);
    }
    ~GdiPlusSession() { Gdiplus::GdiplusShutdown(token_); }

private:
    ULONG_PTR token_ = 0;
};

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring kernel_x, kernel_y;
    int preset_x = 3, preset_y = 2;
    if (argv == nullptr || !parse_arguments(argc, argv, g.options, kernel_x, kernel_y, preset_x, preset_y)) {
        return 1;
    }
    LocalFree(argv);
    g.rule_x.select_preset(preset_x);
    g.rule_y.select_preset(preset_y);
    try {
        if (!kernel_x.empty()) {
            g.rule_x.custom = std::make_unique<grid2d::FixedKernel>(parse_kernel(kernel_x));
            g.rule_x.label = L"[" + kernel_x + L"]";
        }
        if (!kernel_y.empty()) {
            g.rule_y.custom = std::make_unique<grid2d::FixedKernel>(parse_kernel(kernel_y));
            g.rule_y.label = L"[" + kernel_y + L"]";
        }
    } catch (const std::exception& error) {
        const char* what = error.what();
        MessageBoxW(nullptr, std::wstring(what, what + std::strlen(what)).c_str(), L"Invalid kernel",
                    MB_OK | MB_ICONERROR);
        return 1;
    }
    GdiPlusSession gdiplus;
    g.yaw = g.options.yaw;
    g.pitch = g.options.pitch;

    WNDCLASSEXW window_class = {};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_OWNDC;
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = L"BellSurfaceViewer";
    if (RegisterClassExW(&window_class) == 0) {
        return 1;
    }
    const int multisample_format = find_multisample_format(instance);

    RECT frame = {0, 0, g.options.width, g.options.height};
    AdjustWindowRect(&frame, WS_OVERLAPPEDWINDOW, FALSE);
    g.panel = !g.options.selftest && g.options.screenshot.empty();
    g.window = CreateWindowExW(0, L"BellSurfaceViewer", L"Bell Discretiser - 2D surface",
                               WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                               frame.right - frame.left, frame.bottom - frame.top, nullptr, nullptr,
                               instance, nullptr);
    if (g.window == nullptr || !init_gl(multisample_format)) {
        MessageBoxW(nullptr, L"OpenGL could not be initialised.", L"Bell surface viewer",
                    MB_OK | MB_ICONERROR);
        return 3;
    }
    RECT client;
    GetClientRect(g.window, &client);
    g.width = client.right;
    g.height = std::max(1, static_cast<int>(client.bottom) - (g.panel ? kPanelHeight : 0));

    if (!g.panel) {
        if (!recompute()) return 5;
        set_iteration(g.options.start_iteration);
        render();
        std::vector<unsigned char> pixels;
        const bool read = read_frame(pixels);
        int code = 0;
        if (!read || distinct_colors(pixels) < 40) {
            code = 4;
        }
        if (code == 0 && !g.options.screenshot.empty() && !save_png(g.options.screenshot, pixels)) {
            code = 6;
        }
        DestroyWindow(g.window);
        return code;
    }

    if (!create_controls()) {
        MessageBoxW(g.window, L"The viewer controls could not be initialized.",
                    L"Startup error", MB_OK | MB_ICONERROR);
        DestroyWindow(g.window);
        return 1;
    }
    SendMessageW(g.window, WM_SIZE, 0, MAKELPARAM(client.right, client.bottom));
    g.playing = false;
    ShowWindow(g.window, SW_SHOW);
    UpdateWindow(g.window);
    start_calculation();
    g.last_tick = GetTickCount64();
    if (!SetTimer(g.window, kTimer, 16, nullptr)) {
        MessageBoxW(g.window, L"The viewer timer could not be started.",
                    L"Startup error", MB_OK | MB_ICONERROR);
        if (g.cancelled) *g.cancelled = true;
        if (g.calculation.valid()) g.calculation.wait();
        DestroyWindow(g.window);
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(g.context);
        return 1;
    }
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (g.calculation.valid()) g.calculation.wait();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(g.context);
    return 0;
}
