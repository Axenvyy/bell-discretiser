# Bell Discretiser

An interactive Windows desktop tool and reusable C++17 library for converting a normalized Gaussian into a finite, grain-quantized histogram, and estimating Gaussian parameters from that histogram.

## Build

Requirements: Windows and a C++17 compiler. The graphical app uses only the Win32 API and Windows common controls, so no additional UI framework is needed.

With CMake:

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

For MinGW-w64 without CMake, from this directory:

```powershell
g++ -std=c++17 -O2 -Wall -Wextra -municode -mwindows -Iinclude src\win32_app.cpp src\bell_discretiser.cpp -o bell-discretiser.exe -lcomctl32 -lcomdlg32 -lgdi32 -luser32
g++ -std=c++17 -O2 -Wall -Wextra -Iinclude tests\core_tests.cpp src\bell_discretiser.cpp -o core-tests.exe
.\core-tests.exe
```

## Use

- Adjust mean, standard deviation, bin width, and grain size with the sliders or numeric fields; the plots update immediately.
- **Estimate μ and σ** fits the current quantized histogram and overlays the fitted Gaussian.
- **Export JSON** saves the source parameters, generated bins, and (if computed) fit.
- The plots share an x-range centered on zero, with a fixed y-scale. The Gaussian curves are clipped to the first and last visible histogram bin. The x-range expands when needed but does not shrink during interaction; use **Reset scale** to fit the current histogram.

Bins are anchored at integer multiples of the bin width from zero. The display omits zero-grain bins at both ends. For each bin, the grain count is `floor(P(bin) / grainSize)`, where `P(bin)` is its Gaussian probability mass.

## Library API

Include `bell_discretiser.h` and link `bell_discretiser.cpp` (or the CMake library). The `bell::Parameters`, `bell::discretise`, `bell::estimate_parameters`, and `bell::to_json` APIs support use from other C++ programs. The bin origin is exposed in the API and defaults to zero.

## Interchange format

JSON export has `schemaVersion: 1`, a model identifier, parameters, and a `bins` array. Each bin carries its integer grid index, lower/upper edges, grain count, and represented mass. An optional `fit` object gives estimated mean, sigma, objective score, and the number of fit samples. Keep `binWidth`, `grainSize`, and `binOrigin` with histogram data; counts alone do not define physical bin locations.

## Estimation and limitations

An exact floor-quantized histogram does not generally identify a unique Gaussian: each count specifies a range of possible bin masses. The estimator therefore minimizes squared residuals to the midpoint of each count's allowed mass interval, including one zero-count bin beyond each visible edge. The displayed objective is a fit score, not a probability or a statistical maximum-likelihood confidence measure. The source Gaussian is normalized to area one by construction.

The implementation evaluates each bin integral using the error function (`erfc`); it does not need a large lookup table. This avoids table memory and interpolation error while keeping the calculation direct.

Generated support is limited to 100,000 visible bins so invalid or extreme parameter combinations cannot trigger unbounded work.
