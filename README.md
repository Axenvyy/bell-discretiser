# Bell Discretiser

An interactive Windows desktop tool and reusable C++17 library for converting a normalized Gaussian into a finite, grain-quantized histogram, and estimating Gaussian parameters from that histogram.

## Build

Requirements: Windows 10 version 1607 or later and a C++17 compiler. The graphical app uses the Win32 API,
Windows common controls, and GDI+, so no additional UI framework is needed.

In VS Code, select a configure preset or compiler kit in CMake Tools, then use
**CMake: Build** and **CMake: Run Tests**. The local `mingw64` user preset
described in the [journal](journal.md) is specific to the original machine and
is not included in the repository.

The simplest way to build and run is the launcher script, which works from any
directory:

```powershell
.\applications\run_bell_discretiser.ps1            # configure, build, launch
.\applications\run_bell_discretiser.ps1 -Test      # also run CTest first
.\applications\run_bell_discretiser.ps1 -Config Release -Clean -NoRun
```

It locates CMake, Ninja, and the MinGW `g++` (on PATH, in the user Python
`Scripts` folder, or under `C:\msys64\mingw64\bin`), configures with the Ninja
generator into `build\` in this folder, builds, and starts `bell-discretiser.exe`
with the MinGW runtime directory on its PATH. Options: `-Config Debug|Release`,
`-Clean`, `-Test`, `-NoRun`.

The tracked `bell-discretiser.exe` is a MinGW Debug build. It requires the MinGW
runtime DLLs (including `libgcc_s_seh-1.dll` and `libstdc++-6.dll`) to be
available when it runs, for example through PATH.

With CMake:

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

For MinGW-w64 without CMake, from this directory:

```powershell
$engineSources = @(Get-ChildItem engine\src -Filter *.cpp | ForEach-Object { $_.FullName })
g++ -std=c++17 -O2 -Wall -Wextra -municode -mwindows -Iinclude -Iadapter\include -Iengine\include src\win32_app.cpp src\bell_discretiser.cpp adapter\src\histogram_adapter.cpp $engineSources -o bell-discretiser.exe -lcomctl32 -lcomdlg32 -lgdiplus -lgdi32 -luser32
g++ -std=c++17 -O2 -Wall -Wextra -Iinclude tests\core_tests.cpp src\bell_discretiser.cpp -o core-tests.exe
.\core-tests.exe
g++ -std=c++17 -O2 -Wall -Wextra -Iinclude -Iadapter\include -Iengine\include tests\win32_zoom_tests.cpp src\bell_discretiser.cpp adapter\src\histogram_adapter.cpp $engineSources -o win32-zoom-tests.exe -lcomctl32 -lcomdlg32 -lgdiplus -lgdi32 -luser32
.\win32-zoom-tests.exe
```

## Use

- The parameter controls are grouped at the top. Model and export actions, graph zoom, and transformation-history controls are grouped below them.
- Adjust mean, standard deviation, bin width, and grain size with the sliders or numeric fields; the plots update immediately.
- **Estimate μ and σ** fits the current quantized histogram and overlays the fitted Gaussian.
- **Export JSON** saves the source parameters, generated bins, and (if computed) fit.
- The default transformation history is calculated at startup. Use the main-window iteration slider to explore it, or use **View history** and **Export history**. After changing inputs, a rule, or the iteration count, select **Recalc** to calculate a new history; the slider is disabled while the old history is invalid.
- Rules: **Identity**; several **Convolve [...]** presets that convolve the histogram with a sum-normalised odd-length kernel, refit the bell curve, and rebuild the histogram at a grain size of at most 1e-12 so tiny parameter changes register (the "small step" and "tiny step" presets change the curve very slowly); and **Custom kernel...**, which enables the kernel box so you can type an odd-length list of non-negative integers with a positive sum, such as `1 2 1` or `[1, 4, 6, 4, 1]`. The first iteration of a convolution rule re-grids the coarse input, so its fit can jump once. See [engine/README.md](engine/README.md).
- Scroll over either graph or use **Zoom +** / **Zoom −** to smoothly zoom both graphs. Zoom scales both axes, keeps y=0 fixed, and centers x on the Gaussian mean. The selected zoom and x-span persist when parameters change; the view follows the mean. Zoom is limited to 10%–3200%.
- Graph lines are antialiased and the window scales for display DPI. On Windows
  10 version 1703 and later, it also rescales when moved between monitors;
  earlier supported versions use system DPI scaling.
- Before zooming, the plots share an x-range centered on zero; it expands when needed but does not shrink during interaction. **Reset scale** clears zoom and fits the current histogram. The Gaussian curves are clipped to the first and last visible histogram bin.

Bins are anchored at integer multiples of the bin width from zero. The display omits zero-grain bins at both ends. For each bin, the grain count is `floor(P(bin) / grainSize)`, where `P(bin)` is its Gaussian probability mass.

## Library API

Include `bell_discretiser.h` and link `bell_discretiser.cpp` (or the CMake library). The `bell::Parameters`, `bell::discretise`, `bell::estimate_parameters`, and `bell::to_json` APIs support use from other C++ programs. The bin origin is exposed in the API and defaults to zero.

For adding transformation rules, see the [engine guide](engine/README.md).

## 2D grid and surface viewer

`grid2d` extends the engine to a 2D grid with independent per-axis (separable) rules, and `bell-surface-viewer` renders it as a rotatable OpenGL surface. Launch it with `applications\run_surface_viewer.ps1`. Choose the rules and parameters above the surface and use its main-window slider to explore the calculated iterations. See [grid2d/README.md](grid2d/README.md).

## Interchange format

JSON export has `schemaVersion: 1`, a model identifier, parameters, and a `bins` array. Each bin carries its integer grid index, lower/upper edges, grain count, and represented mass. An optional `fit` object gives estimated mean, sigma, objective score, and the number of fit samples. Keep `binWidth`, `grainSize`, and `binOrigin` with histogram data; counts alone do not define physical bin locations.

## Estimation and limitations

An exact floor-quantized histogram does not generally identify a unique Gaussian: each count specifies a range of possible bin masses. The estimator therefore minimizes squared residuals to the midpoint of each count's allowed mass interval, including one zero-count bin beyond each visible edge. The displayed objective is a fit score, not a probability or a statistical maximum-likelihood confidence measure. The source Gaussian is normalized to area one by construction.

The implementation evaluates each bin integral using the error function (`erfc`); it does not need a large lookup table. This avoids table memory and interpolation error while keeping the calculation direct.

Generated support is limited to 100,000 visible bins so invalid or extreme parameter combinations cannot trigger unbounded work.
