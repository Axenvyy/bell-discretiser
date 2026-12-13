# grid2d - separable 2D Bell Discretiser

A 2D extension of the 1D engine. A bivariate Gaussian is discretised on a grid
(`Grid`, row-major `cells[iy*nx+ix]`, per-axis bin widths, grain size) and each
iteration:

1. convolves along x with the x rule's kernel and along y with the y rule's kernel
   (separable; each kernel is divided by its sum),
2. measures mean, sigma and rho, applying the Sheppard correction (`variance - w^2/12`),
3. rebuilds the grid from the fitted Gaussian at the same bin widths and grain.

Each axis has its own `AxisRule` (`kernel(iteration)` may vary per iteration);
`FixedKernel` is the standard one. Presets: identity, `[1 1 1]`, `[1 2 1]`,
`[1 4 6 4 1]`, `[1 0 0 0 1]`, `[1 1000 1]`, `[1 100000 1]`, `[1 1 0]` (drift left),
`[0 1 1]` (drift right).

Default grain is 1e-14 (minimum 1e-15): coarser grains truncate tails and make
identity iterations drift. Grids are capped at 4M cells. With a separable rule and
rho = 0 the grid stays rank-1; an initial rho decays over iterations.

## Surface viewer (`bell-surface-viewer`, OpenGL 1.1)

Run with `applications\run_surface_viewer.ps1`, or run the exe directly. The initial
history starts calculating automatically in the background. Select the X and Y
rules, Gaussian parameters, grid widths, grain and iteration count in the main
window. After changing settings, select **Recalculate**. The main-window iteration
slider becomes available when the calculation completes; dragging it pauses playback.
The history is limited to 64 million stored cells to prevent excessive memory use.

Options: `--mean-x --mean-y --sigma-x --sigma-y --rho`, `--bin-width[-x|-y]`, `--grain`,
`--iterations N`, `--start-iteration K`, `--rule-x I --rule-y I` (preset index),
`--kernel-x "1 2 1" --kernel-y "..."`, `--size WxH`, `--yaw`, `--pitch`,
`--screenshot file.png` (renders one frame and exits), `--selftest`.
Use relative or quoted-free paths with `Start-Process -ArgumentList`, since spaces split arguments.

`applications\run_surface_viewer.ps1 [-Config Debug|Release] [-Clean] [-ViewerArgs '--rho','0.6',...]` builds and launches the viewer (Release by default).

Performance: the whole history is computed before the slider becomes active. With `rho = 0` this is fast; with `rho != 0` each iteration integrates every cell numerically, so a correlated history can take substantially longer. The window shows progress while it calculates.

Controls: drag rotates, wheel zooms, Space plays, Left/Right step, Up/Down speed,
X/Y change the selected axis rules (Shift = back; select **Recalculate** to apply),
N auto height, W wireframe, R reset, Esc quits. Click the surface to focus its
keyboard shortcuts after editing a field.

## Adding an axis rule

Subclass `grid2d::AxisRule`, return an odd-length kernel from `kernel(iteration)`, and
append it to the preset list in `grid2d.cpp`.
