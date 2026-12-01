#include <catch2/catch.hpp>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "SimplnxReview/Filters/InterpolateValuesToUnstructuredGridFilter.hpp"

#include <array>
#include <vector>

using namespace nx::core;

namespace
{
/**
 * @brief Creates a vertex geometry with a "Vertex Data" Attribute Matrix.
 * @param dataStructure Receives the geometry.
 * @param name Name of the geometry.
 * @param coordinates Three coordinates per vertex.
 * @return The vertex Attribute Matrix.
 */
AttributeMatrix& CreateVertexGeometry(DataStructure& dataStructure, const std::string& name, const std::vector<float32>& coordinates)
{
  const usize numVertices = coordinates.size() / 3;
  auto* geometryPtr = VertexGeom::Create(dataStructure, name);
  REQUIRE(geometryPtr != nullptr);
  auto* verticesPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Vertices", {numVertices}, {3}, geometryPtr->getId());
  REQUIRE(verticesPtr != nullptr);
  for(usize index = 0; index < coordinates.size(); ++index)
  {
    (*verticesPtr)[index] = coordinates[index];
  }
  geometryPtr->setVertices(*verticesPtr);
  auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, "Vertex Data", {numVertices}, geometryPtr->getId());
  REQUIRE(vertexDataPtr != nullptr);
  geometryPtr->setVertexAttributeMatrix(*vertexDataPtr);
  return *vertexDataPtr;
}

/**
 * @brief Runs the filter from geometry "Source" to geometry "Destination" for one array.
 * @param dataStructure Holds both geometries.
 * @param arrayPath The source array to interpolate.
 */
void RunInterpolation(DataStructure& dataStructure, const DataPath& arrayPath)
{
  const InterpolateValuesToUnstructuredGridFilter filter;
  Arguments args;
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_SourceGeometryPath_Key, std::make_any<DataPath>(DataPath({"Source"})));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_DestinationGeometryPath_Key, std::make_any<DataPath>(DataPath({"Destination"})));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_InterpolatedArrayPaths_Key, std::make_any<std::vector<DataPath>>(std::vector<DataPath>{arrayPath}));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_UseExistingAttrMatrix_Key, std::make_any<bool>(false));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_CreatedAttrMatrixName_Key, std::make_any<std::string>("Interpolated Data"));
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}
} // namespace

TEST_CASE("SimplnxReview::InterpolateValuesToUnstructuredGridFilter: copies the complete tuple of the closest vertex", "[SimplnxReview][InterpolateValuesToUnstructuredGridFilter]")
{
  // Source vertices (0,0,0) and (1,0,0); the single destination vertex coincides with the second source vertex.
  DataStructure dataStructure;
  auto& sourceData = CreateVertexGeometry(dataStructure, "Source", {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F});
  CreateVertexGeometry(dataStructure, "Destination", {1.0F, 0.0F, 0.0F});
  const DataPath outputDataPath({"Destination", "Interpolated Data"});

  SECTION("Two-component Boolean array")
  {
    auto* valuesPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Values", {2}, {2}, sourceData.getId());
    REQUIRE(valuesPtr != nullptr);
    const std::array<bool, 4> values = {false, true, false, false};
    for(usize index = 0; index < values.size(); ++index)
    {
      (*valuesPtr)[index] = values[index];
    }
    RunInterpolation(dataStructure, DataPath({"Source", "Vertex Data", "Values"}));

    const auto& output = dataStructure.getDataRefAs<BoolArrayType>(outputDataPath.createChildPath("Values"));
    REQUIRE(output.getNumberOfTuples() == 1);
    REQUIRE(output.getComponentShape() == ShapeType{2});
    CHECK(output[0] == false);
    CHECK(output[1] == false);
  }

  SECTION("Three-component float32 array keeps its component shape")
  {
    auto* valuesPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Vectors", {2}, {1, 3}, sourceData.getId());
    REQUIRE(valuesPtr != nullptr);
    const std::array<float32, 6> values = {1.0F, 2.0F, 3.0F, 4.0F, 5.0F, 6.0F};
    for(usize index = 0; index < values.size(); ++index)
    {
      (*valuesPtr)[index] = values[index];
    }
    RunInterpolation(dataStructure, DataPath({"Source", "Vertex Data", "Vectors"}));

    const auto& output = dataStructure.getDataRefAs<Float32ArrayType>(outputDataPath.createChildPath("Vectors"));
    REQUIRE(output.getNumberOfTuples() == 1);
    REQUIRE(output.getComponentShape() == ShapeType{1, 3});
    CHECK(output[0] == 4.0F);
    CHECK(output[1] == 5.0F);
    CHECK(output[2] == 6.0F);
  }

  SECTION("Scalar Boolean control")
  {
    auto* valuesPtr = BoolArrayType::CreateWithStore<DataStore<bool>>(dataStructure, "Scalars", {2}, {1}, sourceData.getId());
    REQUIRE(valuesPtr != nullptr);
    (*valuesPtr)[0] = false;
    (*valuesPtr)[1] = true;
    RunInterpolation(dataStructure, DataPath({"Source", "Vertex Data", "Scalars"}));

    const auto& output = dataStructure.getDataRefAs<BoolArrayType>(outputDataPath.createChildPath("Scalars"));
    REQUIRE(output.getNumberOfTuples() == 1);
    REQUIRE(output.getComponentShape() == ShapeType{1});
    CHECK(output[0] == true);
  }
}
