the aim of this program is to create a tool for interconversion of a continous normalised gaussians defined over an infinite range (reals) and their counter histogram plot of finite discrete bell shaped mass distributions with a given bin size and a minimum mass of a grain, along with graphing and visualisations of both

Preferred language would be java or c++ with a polished frontend

the application should be dynamic and interactive, that is given a gaussian with given parameters, binsize and grainsize, we should be able to change binsize, grainsize(preferably with appropriate sliders) and the parameters and see the changes in real time.

the information from the histogram along with the fact that the corresponding gaussian has area under the curve equal to 1 should be used to output the most likely values for the parameters
the height of mass in a bin with boundaries a1,a2 being floor((integral_a1_a2(gaussian)/grainsize)), the boundaries of the generated histogram determined by where the floor drops to 0.
The project can also memoize large amount of values of the error function(perhaps at the frequency of the smallest bin size, other bin sizes being multiples of this) to be able to make the calculations quickly and precisely

Also plan out the possibility of this program acting as a module for other programs interchanging parameter values and generated histograms and also deducing most likely parameters for a histogram and relay this information in a defined/usable way

Create a md file for its documentation and specifications and choices made during implementation