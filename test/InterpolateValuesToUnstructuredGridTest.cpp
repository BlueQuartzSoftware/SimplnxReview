#include <catch2/catch.hpp>

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/UnitTest/PendingDataStore.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "SimplnxReview/Filters/InterpolateValuesToUnstructuredGridFilter.hpp"

#include <fmt/format.h>

#include <array>
#include <string>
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
  auto* vertexDataPtr = AttributeMatrix::Create(dataStructure, "Vertex Data", TupleShapeType({numVertices}), geometryPtr->getId());
  REQUIRE(vertexDataPtr != nullptr);
  geometryPtr->setVertexAttributeMatrix(*vertexDataPtr);
  return *vertexDataPtr;
}

/**
 * @brief Creates the arguments that interpolate from geometry "Source" to geometry "Destination".
 * @param arrayPaths The source arrays to interpolate.
 * @return The filter arguments.
 */
Arguments MakeArguments(const std::vector<DataPath>& arrayPaths)
{
  Arguments args;
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_SourceGeometryPath_Key, std::make_any<DataPath>(DataPath({"Source"})));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_DestinationGeometryPath_Key, std::make_any<DataPath>(DataPath({"Destination"})));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_InterpolatedArrayPaths_Key, std::make_any<std::vector<DataPath>>(arrayPaths));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_UseExistingAttrMatrix_Key, std::make_any<bool>(false));
  args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_CreatedAttrMatrixName_Key, std::make_any<std::string>("Interpolated Data"));
  return args;
}

/**
 * @brief Runs the filter from geometry "Source" to geometry "Destination" for one array.
 * @param dataStructure Holds both geometries.
 * @param arrayPath The source array to interpolate.
 */
void RunInterpolation(DataStructure& dataStructure, const DataPath& arrayPath)
{
  const InterpolateValuesToUnstructuredGridFilter filter;
  const Arguments args = MakeArguments({arrayPath});
  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}
} // namespace

TEST_CASE("SimplnxReview::InterpolateValuesToUnstructuredGridFilter: pending source still checks known input lengths", "[SimplnxReview][InterpolateValuesToUnstructuredGridFilter]")
{
  DataStructure data;
  auto* sourcePtr = VertexGeom::Create(data, "Source");
  REQUIRE(sourcePtr != nullptr);
  auto* verticesPtr = Float32ArrayType::Create(data, "Vertices", std::make_shared<unit_test::PendingDataStore<float32>>(3), sourcePtr->getId());
  REQUIRE(verticesPtr != nullptr);
  sourcePtr->setVertices(*verticesPtr);
  CreateVertexGeometry(data, "Destination", {0.0F, 0.0F, 0.0F});
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "First", {2}, {1}) != nullptr);
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Second", {3}, {1}) != nullptr);
  const InterpolateValuesToUnstructuredGridFilter filter;
  const auto valid = filter.preflight(data, MakeArguments({DataPath({"First"})}));
  SIMPLNX_RESULT_REQUIRE_VALID(valid.output_actions);
  const auto invalid = filter.preflight(data, MakeArguments({DataPath({"First"}), DataPath({"Second"})}));
  SIMPLNX_RESULT_REQUIRE_INVALID(invalid.output_actions);
  REQUIRE(invalid.output_actions.errors().size() == 1);
  CHECK(invalid.output_actions.errors().front().code == -3002);
}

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
    REQUIRE(RequireTupleCount(output.getNumberOfTuples()) == 1);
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
    REQUIRE(RequireTupleCount(output.getNumberOfTuples()) == 1);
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
    REQUIRE(RequireTupleCount(output.getNumberOfTuples()) == 1);
    REQUIRE(output.getComponentShape() == ShapeType{1});
    CHECK(output[0] == true);
  }
}

TEST_CASE("SimplnxReview::InterpolateValuesToUnstructuredGridFilter: arrays need one tuple per source vertex", "[SimplnxReview][InterpolateValuesToUnstructuredGridFilter]")
{
  // The source geometry has two vertices. Execution copies tuple i for source vertex i, so a shorter array would be
  // read beyond its end.
  DataStructure dataStructure;
  auto& sourceData = CreateVertexGeometry(dataStructure, "Source", {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F});
  CreateVertexGeometry(dataStructure, "Destination", {1.0F, 0.0F, 0.0F});

  const auto createArray = [&dataStructure](const std::string& name, usize numTuples, const ShapeType& componentShape, DataObject::IdType parentId) {
    auto* arrayPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, name, {numTuples}, componentShape, parentId);
    REQUIRE(arrayPtr != nullptr);
    for(usize index = 0; index < arrayPtr->getSize(); ++index)
    {
      (*arrayPtr)[index] = static_cast<float32>(10 + index);
    }
  };
  // A vertex Attribute Matrix only holds arrays with one tuple per vertex, so the wrongly sized arrays are in a group,
  // as an edge array would be in the edge Attribute Matrix. "Edge Vectors" has one tuple for the single edge between
  // the two source vertices.
  auto* otherDataPtr = DataGroup::Create(dataStructure, "Other Data");
  REQUIRE(otherDataPtr != nullptr);
  createArray("Edge Vectors", 1, {2}, otherDataPtr->getId());
  createArray("Edge Scalars", 1, {1}, otherDataPtr->getId());
  createArray("Surplus Values", 3, {1}, otherDataPtr->getId());
  createArray("Vertex Values", 2, {2}, sourceData.getId());
  // A correctly sized array outside the vertex Attribute Matrix, with a multidimensional tuple shape.
  auto* rootValuesPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Root Values", {1, 2}, {1});
  REQUIRE(rootValuesPtr != nullptr);
  (*rootValuesPtr)[0] = 5.0F;
  (*rootValuesPtr)[1] = 7.0F;

  const DataPath otherDataPath({"Other Data"});
  const DataPath edgeVectorsPath = otherDataPath.createChildPath("Edge Vectors");
  const DataPath edgeScalarsPath = otherDataPath.createChildPath("Edge Scalars");
  const DataPath surplusValuesPath = otherDataPath.createChildPath("Surplus Values");
  const DataPath vertexValuesPath({"Source", "Vertex Data", "Vertex Values"});
  const InterpolateValuesToUnstructuredGridFilter filter;

  const auto requireTupleCountError = [&](const std::vector<DataPath>& arrayPaths, const DataPath& offendingPath, usize tupleCount) {
    const auto preflightResult = filter.preflight(dataStructure, MakeArguments(arrayPaths));
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    const auto& errors = preflightResult.output_actions.errors();
    REQUIRE(errors.size() == 1);
    REQUIRE(errors[0].code == -3002);
    CHECK(errors[0].message.find(offendingPath.toString()) != std::string::npos);
    CHECK(errors[0].message.find(fmt::format("has {} tuples", tupleCount)) != std::string::npos);
    CHECK(errors[0].message.find("Geometry 'Source' requires 2 tuples") != std::string::npos);
  };

  SECTION("One short array")
  {
    requireTupleCountError({edgeVectorsPath}, edgeVectorsPath, 1);
  }
  SECTION("Two equally short arrays")
  {
    requireTupleCountError({edgeVectorsPath, edgeScalarsPath}, edgeVectorsPath, 1);
  }
  SECTION("A valid array and a short array")
  {
    requireTupleCountError({vertexValuesPath, edgeScalarsPath}, edgeScalarsPath, 1);
  }
  SECTION("An array with more tuples than source vertices")
  {
    requireTupleCountError({surplusValuesPath}, surplusValuesPath, 3);
  }
  SECTION("An empty selection keeps its own error")
  {
    const auto preflightResult = filter.preflight(dataStructure, MakeArguments({}));
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors()[0].code == -3000);
  }
  SECTION("Correctly sized arrays inside and outside the vertex Attribute Matrix")
  {
    const auto args = MakeArguments({vertexValuesPath, DataPath({"Root Values"})});
    const auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    const auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const DataPath outputDataPath({"Destination", "Interpolated Data"});
    const auto& vertexOutput = dataStructure.getDataRefAs<Float32ArrayType>(outputDataPath.createChildPath("Vertex Values"));
    REQUIRE(vertexOutput.getComponentShape() == ShapeType{2});
    CHECK(vertexOutput[0] == 12.0F);
    CHECK(vertexOutput[1] == 13.0F);
    const auto& rootOutput = dataStructure.getDataRefAs<Float32ArrayType>(outputDataPath.createChildPath("Root Values"));
    REQUIRE(RequireTupleCount(rootOutput.getNumberOfTuples()) == 1);
    CHECK(rootOutput[0] == 7.0F);
  }
}

TEST_CASE("SimplnxReview::InterpolateValuesToUnstructuredGridFilter: destination shape follows its owner", "[SimplnxReview][InterpolateValuesToUnstructuredGridFilter]")
{
  DataStructure data;
  CreateVertexGeometry(data, "Source", {0, 0, 0});
  CreateVertexGeometry(data, "Destination", {0, 0, 0, 1, 1, 1});
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Values", {1}, {1}) != nullptr);
  const bool existing = GENERATE(false, true);
  const bool pending = GENERATE(false, true);
  const auto shape = pending ? TupleShapeType::ExecutionDependent() : TupleShapeType({1, 2});
  auto args = MakeArguments({DataPath({"Values"})});
  const DataPath matrix = existing ? DataPath({"Output"}) : DataPath({"Destination", "Interpolated Data"});
  if(existing)
  {
    REQUIRE(AttributeMatrix::Create(data, "Output", shape) != nullptr);
    args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_UseExistingAttrMatrix_Key, true);
    args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_ExistingAttrMatrixPath_Key, matrix);
  }
  else
  {
    auto* meshPtr = data.getDataAs<VertexGeom>(DataPath({"Destination"}));
    REQUIRE(meshPtr != nullptr);
    const DataPath points({"Destination", "Other Points"});
    const auto created = CreateArrayAction(DataType::float32, shape, {3}, points).apply(data, IDataAction::Mode::Execute);
    SIMPLNX_RESULT_REQUIRE_VALID(created);
    meshPtr->setVertexListId(data.getId(points));
  }

  const InterpolateValuesToUnstructuredGridFilter filter;
  const auto preview = filter.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  DataStructure snapshot = data;
  const auto applied = preview.output_actions.value().applyAll(snapshot, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  const auto* valuesPtr = snapshot.getDataAs<Float32ArrayType>(matrix.createChildPath("Values"));
  REQUIRE(valuesPtr != nullptr);
  if(pending)
  {
    CHECK_FALSE(valuesPtr->getNumberOfTuples().has_value());
    const auto execution = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
    REQUIRE(execution.result.errors().size() == 1);
    CHECK(execution.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
  }
  else
  {
    CHECK(valuesPtr->getTupleShape().compareShape(shape) == ShapeComparison::Equal);
    const auto execution = filter.execute(data, args);
    SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
    const auto* outputPtr = data.getDataAs<Float32ArrayType>(matrix.createChildPath("Values"));
    REQUIRE(outputPtr != nullptr);
    CHECK(outputPtr->getTupleShape().compareShape(shape) == ShapeComparison::Equal);
  }
}

TEST_CASE("SimplnxReview::InterpolateValuesToUnstructuredGridFilter: known constraints survive pending vertices", "[SimplnxReview][InterpolateValuesToUnstructuredGridFilter]")
{
  DataStructure data;
  CreateVertexGeometry(data, "Source", {0, 0, 0});
  CreateVertexGeometry(data, "Destination", {0, 0, 0});
  const bool source = GENERATE(true, false);
  const DataPath path({source ? "Source" : "Destination"});
  auto* meshPtr = data.getDataAs<VertexGeom>(path);
  REQUIRE(meshPtr != nullptr);
  const auto points = path.createChildPath("Pending Points");
  const auto created = CreateArrayAction(DataType::float32, TupleShapeType::ExecutionDependent(), {3}, points).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  meshPtr->setVertexListId(data.getId(points));
  const usize rows = source ? 2 : 1;
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Values", {rows}, {1}) != nullptr);
  auto args = MakeArguments({DataPath({"Values"})});
  if(!source)
  {
    REQUIRE(AttributeMatrix::Create(data, "Output", TupleShapeType({2})) != nullptr);
    args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_UseExistingAttrMatrix_Key, true);
    args.insertOrAssign(InterpolateValuesToUnstructuredGridFilter::k_ExistingAttrMatrixPath_Key, DataPath({"Output"}));
  }
  const auto result = InterpolateValuesToUnstructuredGridFilter{}.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == (source ? -3002 : -3003));
}

TEST_CASE("SimplnxReview::InterpolateValuesToUnstructuredGridFilter: an empty destination needs no nearest vertex", "[SimplnxReview][InterpolateValuesToUnstructuredGridFilter]")
{
  DataStructure data;
  CreateVertexGeometry(data, "Source", {});
  const bool empty = GENERATE(true, false);
  CreateVertexGeometry(data, "Destination", empty ? std::vector<float32>{} : std::vector<float32>{0, 0, 0});
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Values", {0}, {1}) != nullptr);
  const auto args = MakeArguments({DataPath({"Values"})});
  const auto result = InterpolateValuesToUnstructuredGridFilter{}.preflight(data, args);
  if(empty)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    CHECK(result.output_actions.errors().front().code == -3004);
  }
}

TEST_CASE("SimplnxReview::InterpolateValuesToUnstructuredGridFilter: pending source arrays do not hide conflicts", "[SimplnxReview][InterpolateValuesToUnstructuredGridFilter]")
{
  DataStructure data;
  CreateVertexGeometry(data, "Source", {0, 0, 0});
  CreateVertexGeometry(data, "Destination", {0, 0, 0});
  auto* meshPtr = data.getDataAs<VertexGeom>(DataPath({"Source"}));
  REQUIRE(meshPtr != nullptr);
  meshPtr->setVertexDataId({});
  const DataPath points({"Source", "Pending Vertices"});
  const auto pending = TupleShapeType::ExecutionDependent();
  const auto vertices = CreateArrayAction(DataType::float32, pending, {3}, points).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(vertices);
  meshPtr->setVertexListId(data.getId(points));

  const DataPath values({"Pending Values"});
  const auto created = CreateArrayAction(DataType::float32, pending, {1}, values).apply(data, IDataAction::Mode::Execute);
  SIMPLNX_RESULT_REQUIRE_VALID(created);
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "First", {1}, {1}) != nullptr);
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Second", {2}, {1}) != nullptr);
  const InterpolateValuesToUnstructuredGridFilter filter;
  const auto result = filter.preflight(data, MakeArguments({values, DataPath({"First"}), DataPath({"Second"})}));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -3002);
  CHECK(result.output_actions.errors().front().message.find("First") != std::string::npos);
  CHECK(result.output_actions.errors().front().message.find("Second") != std::string::npos);
  const auto compatible = MakeArguments({values, DataPath({"First"})});
  const auto preview = filter.preflight(data, compatible);
  SIMPLNX_RESULT_REQUIRE_VALID(preview.output_actions);
  const auto execution = filter.execute(data, compatible);
  SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
  REQUIRE(execution.result.errors().size() == 1);
  CHECK(execution.result.errors().front().code == TupleShapeType::k_UnresolvedCount);
}
