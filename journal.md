# Bell Discretiser journal

## 2026-11-30: GUI, engines, and CMake

### Changes made

- Reorganized the Win32 window into clearer parameter, model/export, zoom, and
  transformation-history sections.
- Replaced the identity-only action with a rule selector and a separate Run
  button. The selected rule is used for the iterations; existing history is
  unchanged until another run.
- Split Identity into its own engine source file. The engine folder owns the
  registry and CMake source list; the GUI reads the available rules from the
  registry. See the [engine guide](engine/README.md) for adding a rule and its
  histogram contract.

### CMake diagnosis and resolution

The workspace is `math experiments`; the Git repository and main CMake source
directory are `bell discretiser`. At the time of this diagnosis, `engine` and
`adapter` were siblings of the app directory. They were later moved into the
repository so a clone includes all sources; CMake and the build instructions
were updated to use the new paths.

1. CMake, CTest, and Ninja were not available on the original PATH. Installed
   CMake 4.4.5 and Ninja 1.13.2 for the current user using Python 3.14's pip.
   The scripts are under `%USERPROFILE%\AppData\Roaming\Python\Python314\Scripts`.
2. The existing compiler is MinGW-w64 GCC 15.2.0 at
   `C:\msys64\mingw64\bin\g++.exe`. Added a machine-local `mingw64` configure,
   build, and test preset in
   `CMakeUserPresets.json` in the app directory. It uses
   Ninja, sets the compiler and build tool paths, adds their directories to
   PATH, and writes build output to the workspace's `build` directory.
3. Updated the workspace's `.vscode/settings.json` to point to the app
   source directory, the installed CMake and CTest executables, and preset
   mode. The existing MATLAB setting was retained.
4. CMake configured successfully directly, but VS Code CMake Tools continued
   reporting `No usable generator found`, including after selecting a kit.
   Reloading the VS Code window and selecting the **MinGW 64-bit** configure
   preset allowed CMake Tools to configure and build. Stale extension state
   was suspected, but the precise cause was not established.
5. CMake Tools' test command ran successfully but reported missing
   `DartConfiguration.tcl`. Added `include(CTest)` in the
   [app CMakeLists.txt](CMakeLists.txt); rerunning the
   tests generated the configuration and removed that warning.

### Current state and verification

- CMake Tools built all targets successfully with the selected preset.
- CMake Tools' **CMake: Run Tests** passed all three tests: `bell-core`,
  `histogram-adapter`, and `bell-win32-zoom`. The rerun after the CTest change
  did not report the missing configuration warning.
- Identity is the only production transformation rule currently registered.
  GUI dispatch was also tested with a test-only second rule. An additional
  static-library registration test checked that an explicitly registered
  engine is linked.
- The preset contains machine-specific paths and is not included in the
  repository. Workspace VS Code settings are outside the app's Git repository.
  Preserve or recreate these local files when moving the project; adjust paths
  if Python, MinGW, or the workspace location changes.
- After moving `engine` and `adapter` into the repository, CMake Tools
  rebuilt the project and all three tests passed again. The tracked application
  executable was updated from that Debug build; it needs the MinGW runtime DLLs
  available at run time.

### Future use and troubleshooting

- Open the workspace in VS Code, select **CMake: Select Configure Preset**,
  choose **MinGW 64-bit**, then use **CMake: Build** and **CMake: Run Tests**.
  Check the **CMake/Build** output for the actual command and error details.
- If a generator cannot be found, first check the executable paths in the
  settings and preset, confirm the MinGW and Ninja executables exist, and
  reload VS Code before selecting the preset again. The preset's PATH also
  makes MinGW runtime DLLs available during tests.
- For a direct configure check from the app directory:

  ```powershell
  & "$env:USERPROFILE\AppData\Roaming\Python\Python314\Scripts\cmake.exe" --preset mingw64
  ```

- When changing engines, update the registry and
  [engine CMakeLists.txt](engine/CMakeLists.txt), then rebuild and test. The
  explicit registry references ensure engine objects in the static library
  are linked.

## 2026-12-09: Kernel convolution engine, GUI integration, launcher

- Added `engine/src/kernel_convolution.cpp` (`engine::KernelConvolution`) plus six preset rules and a "Custom kernel..." dropdown entry with a kernel text box. The window's minimum width rose from 920 to 1040 to fit the wider rule row.
- The engine works at grain size <= 1e-12; the first iteration re-grids the coarse input, so its fit jumps once.
- `engine` now links `bell_discretiser` (it uses the fit and discretiser).
- `applications/run_bell_discretiser.ps1` (in the repo) configures with Ninja into `build/`, builds, optionally tests (`-Test`), and launches. The earlier launcher outside the repo no longer exists.
- Verified: all three CTest tests pass, and the script ran from another directory and started a responsive app. Not yet committed; the tracked `bell-discretiser.exe` is stale.

## 2D separable grid + OpenGL surface viewer
- Added grid2d library (separable per-axis rules, Sheppard-corrected moment match, default grain 1e-14 because 1e-12 drifted sigma ~4e-9/iter) and bell-surface-viewer (legacy OpenGL, GDI+ PNG screenshots).
- Tests: grid2d and surface-viewer-selftest (CTest). Run viewer via applications\run_bell_discretiser.ps1 -Viewer.
- Gotcha: Start-Process -ArgumentList with paths containing spaces splits args and the viewer shows its help box; use relative paths.
- Not done: coupled 2D rules, GUI integration, D3D11/shader upgrade.
- Fixed: viewer exited immediately because the multisample probe window (same class) posted WM_QUIT on destroy; floor lines z-fought with the flat surface (now drawn after the mesh, lifted, depth-write off); footer help was clipped (now two lines).
- Added applications\run_surface_viewer.ps1. Known: correlated (rho != 0) starts compute slowly (~0.2 s/iteration); optimisation idea: share erf evaluations across cells in grid2d discretise.

## Integrated iteration controls
- The 2D viewer has main-window inputs for both axis rules, Gaussian parameters, grid widths, grain and iteration count, plus a timeline. It computes the initial history on a worker; edits require Recalculate and disable the stale timeline. The worker reports progress and limits history to 64 million cells.
- The 1D app calculates its initial history automatically. Changes invalidate its main-window timeline until Recalc. Its calculation currently runs on the UI thread.
- Focused Win32 tests cover startup, recalculation, independent axis selection, invalid inputs and timeline selection. Screenshot self-test still checks the OpenGL render.
