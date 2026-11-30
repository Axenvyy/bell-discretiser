# Histogram iteration

The adapter records the input at iteration 0, then passes each engine output
directly to the next iteration. Engine counts and grid metadata remain exact.

Each transformed histogram receives an independent Gaussian fit. If its counts
and grid metadata are unchanged from the previous iteration, the histogram's
Gaussian parameters and bin probabilities retain their previous values; an
identity transformation therefore preserves the known Gaussian exactly. The
independently estimated parameters and fit score are still available in the
iteration's separate `fit` field and can differ because quantized bins do not
uniquely determine a Gaussian. When the counts or grid change, the fitted
parameters become the histogram's new Gaussian parameters.
