engines will define the rules of histogram transformation
it should functionally be similar to a program that outputs a transformed vector of different or same length, that will be used by the adapter, all that is does is that takes in an integer vector, performs some arbitrary tranformation (we will mostly implement convolutions, dynamic kernel(varying kernel with iteration number or bin number) convolutions)

make sure to design it to minimise floating point errors and losses

there is a caveat with the current output of discretiser api, for convoultions to work properly, the output of the discretiser should start with an empty bin and end with an empty bin too, change the discretiser(not any other module) so that its output is naturally starting and ending between empty bins, that is include one empty bin on both ends(before and after the first and last non-zero bin) in the current implementation of discretiser.

for beginning implement the identity transformation which takes in the vector, does nothing and outputs a vector of the same size