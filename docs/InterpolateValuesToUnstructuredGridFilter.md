# Interpolate Values To Unstructured Grid

**THIS FILTER IS UNTESTED, UNVERIFIED AND UNVALIDATED. IT IS AN EXPERIMENTAL FILTER THAT IS UNDERGOING LONG TERM DEVELOPMENT
AND TESTING. USE AT YOUR OWN RISK**

## Group (Subgroup)

Reconstruction (Grouping)

## Description

This filter will sample a point cloud's data onto a target unstructured grid (Vertex, Edge, Triangle, Quad, Hex, Tet Geometry) via a nearest neighbor algorithm.

Each selected array must have one tuple per vertex of the source geometry; tuple *i* holds the value of source vertex *i*. The arrays do not have to be in the source geometry's vertex Attribute Matrix. Each destination vertex receives the complete tuple of the closest source vertex. The selected arrays can have any number of components, and each output array has the same element type and component shape as its input array.

A nonempty destination needs at least one source vertex. An empty destination needs no nearest vertex. If an earlier filter determines the vertex count during execution, preflight still compares all available counts. The filter checks the final counts before finding the nearest vertices.

When *Use Existing Attribute Matrix* is enabled, select a matrix with one row per destination vertex. Its tuple dimensions determine the output array dimensions. A new matrix takes its tuple dimensions from the destination vertex list.

![Initial Input Point Cloud](Images/InterpolateValuesToUnstructuredGridFilter_1.png)

![Input Point Cloud with target unstructured grid](Images/InterpolateValuesToUnstructuredGridFilter_2.png)

![Final data assigned to the target unstructured grid](Images/InterpolateValuesToUnstructuredGridFilter_3.png)

% Auto generated parameter table will be inserted here

## References

## Example Pipelines

## License & Copyright

Please see the description file distributed with this **Plugin**

## DREAM3D-NX Help

If you need help, need to file a bug report or want to request a new feature, please head over to the [DREAM3DNX-Issues](https://github.com/BlueQuartzSoftware/DREAM3DNX-Issues/discussions) GitHub site where the community of DREAM3D-NX users can help answer your questions.
