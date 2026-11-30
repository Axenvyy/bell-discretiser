create an adapter/iterator that takes a histogram, stores/logs its parameters from bell discretiser and takes an algorithm(from engines) that applies a transformation like a convolution and then pass it back to the discretiser that will estimate new parameter values.

Thus the apadter loops transformations and logs histogram and parameter values as they evolve.The number of loops can be taken as an input and should be able to flow between the engine algorithm(in case a tranformation algorithm is contingentent upon iteration number)

this whole module can be thought of as a wrapper-with-gui encasing the bell discretiser, which will run the discretiser a specific number of times with specific inputs

the adapter will also provide the option to visualise/plot how the parameters evolve with time (iteration number) and later discuss how to create the visual of the transforming gaussian and histogram as a video/gif or an embedded animation with slider

the API between discretiser and adapter should also provide option to pass bin and grainsize for next interation of histogram/gaussian estimation by the discretiser output. This would be exercised by an algorithm in engines if some transformation/algorithm scheme chooses to do so.
