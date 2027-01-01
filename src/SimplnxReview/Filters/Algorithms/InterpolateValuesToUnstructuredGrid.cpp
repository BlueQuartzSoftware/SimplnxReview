#include "InterpolateValuesToUnstructuredGrid.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry0D.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ParallelAlgorithmUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"

using namespace nx::core;

namespace
{
float32 DistBetweenPoints(const Vec3<float32>& srcPoint, const Vec3<float32>& destPoint)
{
  return static_cast<float32>(powf(destPoint[0] - srcPoint[0], 2.0f) + pow(destPoint[1] - srcPoint[1], 2.0f) + pow(destPoint[2] - srcPoint[2], 2.0f));
}

/**
 * @brief The CalculateClosestVerticesImpl class implements a threaded algorithm that computes the normal of each
 * triangle for a set of triangles
 */
class CalculateClosestVerticesImpl
{
public:
  CalculateClosestVerticesImpl(InterpolateValuesToUnstructuredGrid* filter, const INodeGeometry0D& srcGeom, const INodeGeometry0D& destGeom, std::vector<usize>& closestSrcIds,
                               const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel)
  : m_Filter(filter)
  , m_SrcGeometry(srcGeom)
  , m_DestGeometry(destGeom)
  , m_ClosestSrcIds(closestSrcIds)
  , m_MessageHandler(messageHandler)
  , m_ShouldCancel(shouldCancel)
  {
  }

  void generate(size_t start, size_t end) const
  {
    const usize sourceVertices = m_SrcGeometry.getNumberOfVertices();
    usize counter = 0;
    // A count stride keeps the seam out of the per-vertex hot path. The throttle behind the seam
    // decides when a message is actually due, so this loop never reads the clock.
    const usize increment = std::max<usize>(1, (end - start) / 100);
    for(usize destVertexId = start; destVertexId < end; destVertexId++)
    {
      if(m_ShouldCancel)
      {
        m_Filter->sendThreadSafeProgressMessage(counter);
        return;
      }

      if(counter > increment)
      {
        m_Filter->sendThreadSafeProgressMessage(counter);
        counter = 0;
      }

      Vec3<float32> destVertexCoord = m_DestGeometry.getVertexCoordinate(destVertexId);
      usize closestVertexId = 0;
      float32 closestDist = std::numeric_limits<float32>::max();
      for(usize srcVertexId = 0; srcVertexId < sourceVertices; srcVertexId++)
      {
        Vec3<float32> srcVertexCoord = m_SrcGeometry.getVertexCoordinate(srcVertexId);
        float32 dist = DistBetweenPoints(srcVertexCoord, destVertexCoord);
        closestVertexId = (dist < closestDist) ? srcVertexId : closestVertexId;
        closestDist = (dist < closestDist) ? dist : closestDist;
      }
      m_ClosestSrcIds[destVertexId] = closestVertexId;
      counter++;
    }

    m_Filter->sendThreadSafeProgressMessage(counter);
  }

  void operator()(const Range& range) const
  {
    generate(range.min(), range.max());
  }

private:
  InterpolateValuesToUnstructuredGrid* m_Filter = nullptr;
  const INodeGeometry0D& m_SrcGeometry;
  const INodeGeometry0D& m_DestGeometry;
  std::vector<usize>& m_ClosestSrcIds;
  const IFilter::MessageHandler& m_MessageHandler;
  const std::atomic_bool& m_ShouldCancel;
};

struct ExecuteInterpolation
{
  template <typename Type>
  void operator()(const IDataArray& iSrcDataArray, IDataArray& iDestDataArray, const std::vector<usize>& closestSrcIds)
  {
    const auto& srcStore = dynamic_cast<const DataArray<Type>&>(iSrcDataArray).getDataStoreRef();
    auto& destStore = dynamic_cast<DataArray<Type>&>(iDestDataArray).getDataStoreRef();

    // Copy the complete tuple of the closest source vertex. Preflight gives the output the input's component shape.
    const usize numComponents = srcStore.getNumberOfComponents();
    for(usize destTuple = 0; destTuple < closestSrcIds.size(); destTuple++)
    {
      const usize srcOffset = closestSrcIds[destTuple] * numComponents;
      const usize destOffset = destTuple * numComponents;
      for(usize comp = 0; comp < numComponents; comp++)
      {
        destStore.setValue(destOffset + comp, srcStore.getValue(srcOffset + comp));
      }
    }
  }
};
} // namespace

// -----------------------------------------------------------------------------
InterpolateValuesToUnstructuredGrid::InterpolateValuesToUnstructuredGrid(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                         InterpolateValuesToUnstructuredGridInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(mesgHandler)
{
}

// -----------------------------------------------------------------------------
InterpolateValuesToUnstructuredGrid::~InterpolateValuesToUnstructuredGrid() noexcept = default;

// -----------------------------------------------------------------------------
const std::atomic_bool& InterpolateValuesToUnstructuredGrid::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> InterpolateValuesToUnstructuredGrid::operator()()
{
  auto& srcGeometry = m_DataStructure.getDataRefAs<INodeGeometry0D>(m_InputValues->source_geom_path);
  auto& destGeometry = m_DataStructure.getDataRefAs<INodeGeometry0D>(m_InputValues->destination_geom_path);

  std::vector<DataObject::IdType> requiredIds = {srcGeometry.getVerticesRef().getId(), destGeometry.getVerticesRef().getId()};
  if(m_InputValues->use_existing_attr_matrix)
  {
    requiredIds.push_back(m_DataStructure.getDataRefAs<AttributeMatrix>(m_InputValues->existing_attr_matrix_path).getId());
  }
  for(const auto& path : m_InputValues->input_data_paths)
  {
    requiredIds.push_back(m_DataStructure.getDataRefAs<IDataArray>(path).getId());
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(requiredIds);
  if(resolved.invalid())
  {
    return resolved;
  }
  const usize destinationVertices = destGeometry.getNumberOfVertices();
  std::vector<usize> closestSrcIds(destinationVertices);

  // set up thread-safe messenger
  m_TotalElements = destinationVertices;
  m_Throttle.reset(m_TotalElements, "Calculating Closest Vertices");

  // Parallel algorithm to calculate closest vertices
  ParallelDataAlgorithm dataAlg;
  dataAlg.setRange(0ULL, destinationVertices);
  dataAlg.execute(CalculateClosestVerticesImpl(this, srcGeometry, destGeometry, closestSrcIds, m_MessageHandler, m_ShouldCancel));
  if(m_ShouldCancel)
  {
    return {};
  }
  m_MessageHandler.sendProgressCount("Calculating Closest Vertices", m_TotalElements, m_TotalElements);

  DataPath interpolatedAttrMatrixPath;
  if(m_InputValues->use_existing_attr_matrix)
  {
    interpolatedAttrMatrixPath = m_InputValues->existing_attr_matrix_path;
  }
  else
  {
    interpolatedAttrMatrixPath = m_InputValues->destination_geom_path.createChildPath(m_InputValues->created_attr_matrix_name);
  }

  ProgressEstimator arrayEstimator;
  for(usize i = 0; i < m_InputValues->input_data_paths.size(); i++)
  {
    const auto& dataPath = m_InputValues->input_data_paths[i];

    if(m_ShouldCancel)
    {
      return {};
    }

    m_MessageHandler.sendInfoMessage(fmt::format("Interpolating \"{}\" Array Values", dataPath.getTargetName()));

    const auto& srcDataArray = m_DataStructure.getDataRefAs<IDataArray>(dataPath);
    auto& destDataArray = m_DataStructure.getDataRefAs<IDataArray>(interpolatedAttrMatrixPath.createChildPath(dataPath.getTargetName()));

    ExecuteDataFunction(ExecuteInterpolation{}, srcDataArray.getDataType(), srcDataArray, destDataArray, closestSrcIds);

    m_MessageHandler.sendProgressCount("Interpolating Array Values", i + 1, m_InputValues->input_data_paths.size(), arrayEstimator.estimate(i + 1, m_InputValues->input_data_paths.size()));
  }

  return {};
}

// -----------------------------------------------------------------------------
void InterpolateValuesToUnstructuredGrid::sendThreadSafeProgressMessage(usize counter)
{
  std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  m_Throttle.incrementPercent(counter);
}
