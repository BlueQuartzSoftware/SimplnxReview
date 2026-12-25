#include "InterpolateValuesToUnstructuredGridFilter.hpp"

#include "SimplnxReview/Filters/Algorithms/InterpolateValuesToUnstructuredGrid.hpp"

#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateAttributeMatrixAction.hpp"
#include "simplnx/Parameters/AttributeMatrixSelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <array>
#include <string>

using namespace nx::core;

namespace
{
constexpr int32 k_SourceCountMismatch = -3002;
constexpr int32 k_DestinationCountMismatch = -3003;
constexpr int32 k_EmptySource = -3004;
} // namespace

namespace nx::core
{

//------------------------------------------------------------------------------
std::string InterpolateValuesToUnstructuredGridFilter::name() const
{
  return FilterTraits<InterpolateValuesToUnstructuredGridFilter>::name;
}

//------------------------------------------------------------------------------
std::string InterpolateValuesToUnstructuredGridFilter::className() const
{
  return FilterTraits<InterpolateValuesToUnstructuredGridFilter>::className;
}

//------------------------------------------------------------------------------
Uuid InterpolateValuesToUnstructuredGridFilter::uuid() const
{
  return FilterTraits<InterpolateValuesToUnstructuredGridFilter>::uuid;
}

//------------------------------------------------------------------------------
std::string InterpolateValuesToUnstructuredGridFilter::humanName() const
{
  return "Interpolate Values To Unstructured Grid";
}

//------------------------------------------------------------------------------
std::vector<std::string> InterpolateValuesToUnstructuredGridFilter::defaultTags() const
{
  return {className(), "Vertex", "Edge", "Triangle", "Quad", "Tetrahedral", "Hexahedral"};
}

//------------------------------------------------------------------------------
Parameters InterpolateValuesToUnstructuredGridFilter::parameters() const
{
  GeometrySelectionParameter::AllowedTypeSetType geomTypes = {IGeometry::Type::Vertex, IGeometry::Type::Edge,        IGeometry::Type::Triangle,
                                                              IGeometry::Type::Quad,   IGeometry::Type::Tetrahedral, IGeometry::Type::Hexahedral};

  Parameters params;

  params.insertSeparator(Parameters::Separator{"Input Data Objects"});
  params.insert(std::make_unique<GeometrySelectionParameter>(k_SourceGeometryPath_Key, "Node-Based Geometry To Interpolate", "DataPath to node-based geometry to interpolate", DataPath(), geomTypes));
  params.insert(std::make_unique<GeometrySelectionParameter>(k_DestinationGeometryPath_Key, "Interpolated Node-Based Geometry", "DataPath to node-based interpolated geometry", DataPath(), geomTypes));

  params.insert(std::make_unique<MultiArraySelectionParameter>(k_InterpolatedArrayPaths_Key, "Attribute Arrays to Interpolate", "DataPaths to interpolate", std::vector<DataPath>(),
                                                               MultiArraySelectionParameter::AllowedArrayTypesType{IArray::ArrayType::DataArray}, GetAllDataTypes()));

  params.insertSeparator(Parameters::Separator{"Output Data Object(s)"});
  params.insertLinkableParameter(
      std::make_unique<BoolParameter>(k_UseExistingAttrMatrix_Key, "Use Existing Attribute Matrix", "Use an existing attribute matrix to store the interpolated arrays.", false));
  params.insert(std::make_unique<AttributeMatrixSelectionParameter>(k_ExistingAttrMatrixPath_Key, "Vertex Attribute Matrix", "Vertex attribute matrix to store the interpolated data",
                                                                    DataPath({"Vertex Data"})));
  params.insert(std::make_unique<DataObjectNameParameter>(k_CreatedAttrMatrixName_Key, "Created Vertex Attribute Matrix", "DataPath to created AttributeMatrix for interpolated data", "Vertex Data"));

  params.linkParameters(k_UseExistingAttrMatrix_Key, k_CreatedAttrMatrixName_Key, false);
  params.linkParameters(k_UseExistingAttrMatrix_Key, k_ExistingAttrMatrixPath_Key, true);

  return params;
}

//------------------------------------------------------------------------------
IFilter::UniquePointerType InterpolateValuesToUnstructuredGridFilter::clone() const
{
  return std::make_unique<InterpolateValuesToUnstructuredGridFilter>();
}

//------------------------------------------------------------------------------
IFilter::VersionType InterpolateValuesToUnstructuredGridFilter::parametersVersion() const
{
  return 1;
}

//------------------------------------------------------------------------------
IFilter::PreflightResult InterpolateValuesToUnstructuredGridFilter::preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& /*messageHandler*/,
                                                                                  const std::atomic_bool& /*shouldCancel*/, const ExecutionContext& /*executionContext*/) const
{
  auto srcGeomPath = filterArgs.value<DataPath>(k_SourceGeometryPath_Key);
  auto destGeomPath = filterArgs.value<DataPath>(k_DestinationGeometryPath_Key);
  auto inputDataPaths = filterArgs.value<std::vector<DataPath>>(k_InterpolatedArrayPaths_Key);
  auto useExistingAttrMatrix = filterArgs.value<BoolParameter::ValueType>(k_UseExistingAttrMatrix_Key);
  auto existingAttrMatrixPath = filterArgs.value<AttributeMatrixSelectionParameter::ValueType>(k_ExistingAttrMatrixPath_Key);
  auto createdAttrMatrixName = filterArgs.value<DataObjectNameParameter::ValueType>(k_CreatedAttrMatrixName_Key);

  OutputActions actions;

  if(inputDataPaths.empty())
  {
    return {.output_actions = MakeErrorResult<OutputActions>(-3000, "There are no attribute arrays to interpolate.  Please select at least one attribute array to interpolate.")};
  }

  const auto& source = dataStructure.getDataRefAs<INodeGeometry0D>(srcGeomPath);
  const auto& sourceVertices = source.getVerticesRef();
  const auto* sourceMatrixPtr = source.getVertexAttributeMatrix();
  const auto sourceCount = sourceVertices.getNumberOfTuples();
  const auto sourceRows = sourceMatrixPtr != nullptr ? sourceMatrixPtr->getNumberOfTuples() : std::nullopt;
  const auto knownSource = sourceCount.has_value() ? sourceCount : sourceRows;
  const DataPath* firstKnownPtr = nullptr;
  TupleCountType firstCount;
  for(const auto& path : inputDataPaths)
  {
    auto result = ValidateMeshTupleCount(dataStructure, srcGeomPath, sourceVertices, sourceMatrixPtr, path, k_SourceCountMismatch);
    if(result.invalid())
    {
      return {.output_actions = ConvertInvalidResult<OutputActions>(std::move(result))};
    }
    // With neither mesh count available, independently selected arrays must still agree.
    if(!knownSource.has_value())
    {
      const auto count = dataStructure.getDataRefAs<IDataArray>(path).getNumberOfTuples();
      if(firstKnownPtr == nullptr && count.has_value())
      {
        firstKnownPtr = &path;
        firstCount = count;
      }
      else if(firstKnownPtr != nullptr && CompareTupleCounts(std::array{firstCount, count}) == ShapeComparison::Different)
      {
        return MakePreflightErrorResult(k_SourceCountMismatch, fmt::format("Array '{}' has {} tuples and '{}' has {}. Select one tuple per source vertex in both arrays.", firstKnownPtr->toString(),
                                                                           FormatTupleCount(firstCount), path.toString(), FormatTupleCount(count)));
      }
    }
  }

  const auto& destination = dataStructure.getDataRefAs<INodeGeometry0D>(destGeomPath);
  auto destinationShape = destination.getVerticesRef().getTupleShape();
  const auto destinationCount = destinationShape.getNumberOfTuples();
  const auto* destinationMatrixPtr = destination.getVertexAttributeMatrix();
  const auto destinationRows = destinationMatrixPtr != nullptr ? destinationMatrixPtr->getNumberOfTuples() : std::nullopt;
  const auto knownDestination = destinationCount.has_value() ? destinationCount : destinationRows;
  if(knownSource.has_value() && knownSource->value == 0 && knownDestination.has_value() && knownDestination->value != 0)
  {
    return MakePreflightErrorResult(k_EmptySource,
                                    fmt::format("Source geometry '{}' has no vertices. Select at least one source vertex to interpolate onto '{}'.", srcGeomPath.toString(), destGeomPath.toString()));
  }
  DataPath interpolatedAttrMatrixPath;
  if(useExistingAttrMatrix)
  {
    const auto& matrix = dataStructure.getDataRefAs<AttributeMatrix>(existingAttrMatrixPath);
    const auto rows = matrix.getNumberOfTuples();
    if(CompareTupleCounts(std::array{knownDestination, rows}) == ShapeComparison::Different)
    {
      return MakePreflightErrorResult(k_DestinationCountMismatch, fmt::format("Matrix '{}' has {} rows. Geometry '{}' requires {}. Select one row per destination vertex.",
                                                                              existingAttrMatrixPath.toString(), FormatTupleCount(rows), destGeomPath.toString(), FormatTupleCount(knownDestination)));
    }
    destinationShape = matrix.getShape();
    interpolatedAttrMatrixPath = existingAttrMatrixPath;
  }
  else
  {
    interpolatedAttrMatrixPath = destGeomPath.createChildPath(createdAttrMatrixName);
    auto createAttrMatrixAction = std::make_unique<CreateAttributeMatrixAction>(interpolatedAttrMatrixPath, destinationShape);
    actions.appendAction(std::move(createAttrMatrixAction));
  }

  for(const auto& inputDataPath : inputDataPaths)
  {
    const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputDataPath);
    DataPath outputDataPath = interpolatedAttrMatrixPath.createChildPath(inputDataPath.getTargetName());

    auto createArrayAction = std::make_unique<CreateArrayAction>(inputArray.getDataType(), destinationShape, inputArray.getComponentShape(), outputDataPath);
    actions.appendAction(std::move(createArrayAction));
  }

  return {.output_actions = {std::move(actions)}};
}

//------------------------------------------------------------------------------
Result<> InterpolateValuesToUnstructuredGridFilter::executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* /*pipelineNode*/, const MessageHandler& messageHandler,
                                                                const std::atomic_bool& shouldCancel, const ExecutionContext& /*executionContext*/) const
{
  InterpolateValuesToUnstructuredGridInputValues inputValues;

  inputValues.source_geom_path = filterArgs.value<DataPath>(k_SourceGeometryPath_Key);
  inputValues.destination_geom_path = filterArgs.value<DataPath>(k_DestinationGeometryPath_Key);
  inputValues.input_data_paths = filterArgs.value<std::vector<DataPath>>(k_InterpolatedArrayPaths_Key);
  inputValues.use_existing_attr_matrix = filterArgs.value<BoolParameter::ValueType>(k_UseExistingAttrMatrix_Key);
  inputValues.existing_attr_matrix_path = filterArgs.value<AttributeMatrixSelectionParameter::ValueType>(k_ExistingAttrMatrixPath_Key);
  inputValues.created_attr_matrix_name = filterArgs.value<DataObjectNameParameter::ValueType>(k_CreatedAttrMatrixName_Key);

  return InterpolateValuesToUnstructuredGrid(dataStructure, messageHandler, shouldCancel, &inputValues)();
}

Result<Arguments> InterpolateValuesToUnstructuredGridFilter::FromSIMPLJson(const nlohmann::json& /*json*/)
{
  Arguments args = InterpolateValuesToUnstructuredGridFilter().getDefaultArguments();

  std::vector<Result<>> results;

  Result<> conversionResult = MergeResults(std::move(results));

  return ConvertResultTo<Arguments>(std::move(conversionResult), std::move(args));
}
} // namespace nx::core
