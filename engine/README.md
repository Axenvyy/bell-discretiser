# Histogram transformation engines

Each engine implements `engine::Transformation` in its own source file. The
adapter calls `apply` once per iteration, starting at iteration 1, and passes
the previous output into the next call. Iteration 0 is the original histogram.
The GUI obtains its rule list from `engine::available_engines()`; it does not
need changes when an engine is added.

## Creating an engine

1. Add a `.cpp` file under `src`. Implement `Transformation::apply` and a
   function returning a reference to a long-lived instance. For example,
   `src/increment_middle.cpp` could contain:

   ```cpp
   #include "histogram_engine.h"

   #include <limits>
   #include <stdexcept>

   namespace engine {
   namespace {
   class IncrementMiddle final : public Transformation {
   public:
       Histogram apply(const Histogram& input, std::size_t) const override {
           if (input.grains.size() < 3) {
               throw std::invalid_argument("Histogram needs boundary bins.");
           }
           Histogram result = input;
           auto& count = result.grains[result.grains.size() / 2];
           if (count == std::numeric_limits<std::uint64_t>::max()) {
               throw std::overflow_error("Grain count would overflow.");
           }
           ++count;
           return result;
       }
   };
   }  // namespace

   const Transformation& increment_middle_transformation() {
       static const IncrementMiddle rule;
       return rule;
   }
   }  // namespace engine
   ```

2. In `src/histogram_engine.cpp`, declare the function inside `namespace engine`,
   alongside `identity_transformation`, and add an entry to the vector in
   `available_engines()`:

   ```cpp
   const Transformation& increment_middle_transformation();
   // In the options vector:
   {L"Increment middle", &increment_middle_transformation()},
   ```

   The names and instances must remain valid for the lifetime of the program.
   The shared instance is reused across runs, so rules should be stateless; use
   the supplied iteration number rather than storing per-run state in the rule.
   The first entry is the GUI's default rule.

3. Add `src/increment_middle.cpp` to the `histogram_engine` sources in
   `CMakeLists.txt` in this folder. Explicit registration ensures the linker
   includes the engine even when the library is static. The manual MinGW
   commands in the Bell Discretiser README collect engine source files from
   this folder automatically.
4. Rebuild and run the existing tests. Add focused tests for the rule's output,
   iteration-dependent behavior, and error conditions; then select the rule in
   the GUI and run it.

## Histogram contract

The counts are unsigned 64-bit integers. `first_index` is the index of the
first count; subsequent counts have consecutive indices. `bin_origin`,
`bin_width`, `grain_size`, and `ceil_first` describe the grid and rounding
mode. An engine may change the counts, length, or metadata, but must return:

- At least three bins, with zero counts at both ends and nonzero counts just
  inside both ends. Interior zero counts are allowed.
- A finite origin and finite positive bin width and grain size.
- Consecutive indices and bin edges representable by the adapter.

The adapter rejects invalid output and fits a Gaussian after every successful
transformation. Prefer integer arithmetic for grain counts, check for overflow,
and report invalid inputs or numerical failures with exceptions rather than
silently returning an invalid histogram. See `src/identity.cpp` for the
existing no-op engine and `../adapter/README.md` for iteration and fit behavior.

## Kernel convolution engine

`src/kernel_convolution.cpp` provides `engine::KernelConvolution`, built from an
odd-length vector of non-negative integers with a positive sum, for example
`KernelConvolution({1, 2, 1})`. Each iteration it convolves the histogram with
the kernel divided by its sum, refits the bell curve, and rebuilds the histogram
from that fit on the same grid. The output feeds the next iteration. It works at
a grain size of at most 1e-12 (the input's grain size if already finer), so very
small parameter changes are resolved; the first iteration therefore re-grids a
coarse input, and its fit can jump once. Presets are registered by
`append_kernel_convolution_engines`; to add one, extend the arrays in that
function, or construct `KernelConvolution` with any kernel and register it the
same way as in step 2 above. Presets labelled "step" use a dominant centre weight
so each iteration changes the curve by a very small amount. The GUI's
"Custom kernel..." entry builds a `KernelConvolution` at run time from the kernel
box, so a one-off kernel needs no code change.
