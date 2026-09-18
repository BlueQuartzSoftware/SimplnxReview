#include "ComputeLocalAverageCAxisMisalignments.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"

using namespace nx::core;

namespace
{
template <bool CalculateBiasedAverage, bool CalculateUnbiasedAverage>
struct MisalignmentArguments
{
  static constexpr bool k_CalculatingBiasedAverage = CalculateBiasedAverage;
  static constexpr bool k_CalculatingUnbiasedAverage = CalculateUnbiasedAverage;
};

template <class MisalignmentArguments = MisalignmentArguments<false, false>>
class FindLocalAverageMisalignments
{
public:
  /**
   * @brief Builds one misalignment pass over the features.
   *
   * The caller passes a pointer for each object that only one option needs. Each pointer must be valid
   * when its template flag is true. Each pointer can be null when its template flag is false.
   */
  FindLocalAverageMisalignments(const std::atomic_bool& shouldCancel, ThrottledMessageHandler& progressThrottle, const Int32ArrayType& featureParentIds, Int32ArrayType& numFeaturesPerParent,
                                const Float32ArrayType* avgCAxisMisalignments, Float32ArrayType* localCAxisMisalignments, Int32NeighborListType* neighborList,
                                Float32NeighborListType* cAxisMisalignmentList, Float32ArrayType* unbiasedLocalCAxisMisalignments)
  : m_ShouldCancel(shouldCancel)
  , m_Throttle(progressThrottle)
  , m_FeatureParentIds(featureParentIds)
  , m_AvgCAxisMisalignments(avgCAxisMisalignments)
  , m_NeighborList(neighborList)
  , m_CAxisMisalignmentList(cAxisMisalignmentList)
  , m_UnbiasedLocalCAxisMisalignments(unbiasedLocalCAxisMisalignments)
  , m_LocalCAxisMisalignments(localCAxisMisalignments)
  , m_NumFeaturesPerParent(numFeaturesPerParent)
  {
  }
  ~FindLocalAverageMisalignments() noexcept = default;

  FindLocalAverageMisalignments(const FindLocalAverageMisalignments&) = delete;            // Copy Constructor Default Implemented
  FindLocalAverageMisalignments(FindLocalAverageMisalignments&&) = delete;                 // Move Constructor Not Implemented
  FindLocalAverageMisalignments& operator=(const FindLocalAverageMisalignments&) = delete; // Copy Assignment Not Implemented
  FindLocalAverageMisalignments& operator=(FindLocalAverageMisalignments&&) = delete;      // Move Assignment Not Implemented

  Result<> operator()()
  {
    usize numFeatures = m_FeatureParentIds.getNumberOfTuples();
    usize newNumFeatures = m_NumFeaturesPerParent.getNumberOfTuples();

    std::vector<int32> numUnbiasedFeaturesPerParent(1, 0);

    if constexpr(MisalignmentArguments::k_CalculatingUnbiasedAverage)
    {
      // Default value-initialized to zeroes: https://en.cppreference.com/w/cpp/named_req/DefaultInsertable
      numUnbiasedFeaturesPerParent.resize(numFeatures);
    }

    m_Throttle.reset(numFeatures > 1 ? numFeatures - 1 : 0, "Computing Local Average CAxis Misalignments");
    for(usize i = 1; i < numFeatures; i++)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      m_Throttle.updatePercent(i - 1);

      int32 parentId = m_FeatureParentIds[i];
      if constexpr(MisalignmentArguments::k_CalculatingUnbiasedAverage)
      {
        Int32NeighborListType& neighborList = *m_NeighborList;
        Float32NeighborListType& cAxisMisalignmentList = *m_CAxisMisalignmentList;
        for(usize j = 0; j < neighborList[i].size(); j++)
        {
          if(m_FeatureParentIds[neighborList[i][j]] == m_FeatureParentIds[i])
          {
            (*m_UnbiasedLocalCAxisMisalignments)[parentId] += cAxisMisalignmentList[i][j];
            numUnbiasedFeaturesPerParent[parentId]++;
          }
        }
      }

      if constexpr(MisalignmentArguments::k_CalculatingBiasedAverage)
      {
        m_NumFeaturesPerParent[parentId].inc();
        (*m_LocalCAxisMisalignments)[parentId] += (*m_AvgCAxisMisalignments)[i];
      }
    }

    m_Throttle.reset(newNumFeatures > 1 ? newNumFeatures - 1 : 0, "Normalizing Parent Misalignments");
    for(usize i = 1; i < newNumFeatures; i++)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      m_Throttle.updatePercent(i - 1);

      if constexpr(MisalignmentArguments::k_CalculatingBiasedAverage)
      {
        (*m_LocalCAxisMisalignments)[i] /= m_NumFeaturesPerParent[i];
      }

      if constexpr(MisalignmentArguments::k_CalculatingUnbiasedAverage)
      {
        Float32ArrayType& unbiasedLocalCAxisMisalignments = *m_UnbiasedLocalCAxisMisalignments;
        if(numUnbiasedFeaturesPerParent[i] > 0)
        {
          unbiasedLocalCAxisMisalignments[i] /= static_cast<float32>(numUnbiasedFeaturesPerParent[i]);
        }
        else
        {
          unbiasedLocalCAxisMisalignments[i] = 0.0f;
        }
      }
    }

    return {};
  }

private:
  const std::atomic_bool& m_ShouldCancel;
  ThrottledMessageHandler& m_Throttle;

  // Unmodified Arrays
  const Int32ArrayType& m_FeatureParentIds;
  const Float32ArrayType* m_AvgCAxisMisalignments = nullptr;
  Int32NeighborListType* m_NeighborList = nullptr;
  Float32NeighborListType* m_CAxisMisalignmentList = nullptr;

  // Modified Arrays
  Float32ArrayType* m_UnbiasedLocalCAxisMisalignments = nullptr;
  Float32ArrayType* m_LocalCAxisMisalignments = nullptr;
  Int32ArrayType& m_NumFeaturesPerParent;
};
} // namespace

// -----------------------------------------------------------------------------
ComputeLocalAverageCAxisMisalignments::ComputeLocalAverageCAxisMisalignments(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                             ComputeLocalAverageCAxisMisalignmentsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
, m_Throttle(mesgHandler)
{
}

// -----------------------------------------------------------------------------
ComputeLocalAverageCAxisMisalignments::~ComputeLocalAverageCAxisMisalignments() noexcept = default;

// -----------------------------------------------------------------------------
const std::atomic_bool& ComputeLocalAverageCAxisMisalignments::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ComputeLocalAverageCAxisMisalignments::operator()()
{
  const auto& featureParentIds = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->feature_parent_ids_path);
  auto& numFeaturesPerParent = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->num_features_per_parent_path);

  // Each option resolves only the objects that its own code path reads or writes.
  const Float32ArrayType* avgCAxisMisalignments = nullptr;
  Float32ArrayType* localCAxisMisalignments = nullptr;
  if(m_InputValues->calc_biased_avg)
  {
    avgCAxisMisalignments = &m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->avg_c_axis_misalignments_path);
    localCAxisMisalignments = &m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->local_c_axis_misalignments_path);
  }

  Int32NeighborListType* neighborList = nullptr;
  Float32NeighborListType* cAxisMisalignmentList = nullptr;
  Float32ArrayType* unbiasedLocalCAxisMisalignments = nullptr;
  if(m_InputValues->calc_unbiased_avg)
  {
    neighborList = &m_DataStructure.getDataRefAs<Int32NeighborListType>(m_InputValues->neighbor_list_path);
    cAxisMisalignmentList = &m_DataStructure.getDataRefAs<Float32NeighborListType>(m_InputValues->c_axis_misalignment_list_path);
    unbiasedLocalCAxisMisalignments = &m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->unbiased_local_c_axis_misalignments_path);
  }

  if(m_InputValues->calc_biased_avg)
  {
    if(m_InputValues->calc_unbiased_avg)
    {
      return ::FindLocalAverageMisalignments<MisalignmentArguments<true, true>>(getCancel(), m_Throttle, featureParentIds, numFeaturesPerParent, avgCAxisMisalignments, localCAxisMisalignments,
                                                                                neighborList, cAxisMisalignmentList, unbiasedLocalCAxisMisalignments)();
    }
    return ::FindLocalAverageMisalignments<MisalignmentArguments<true, false>>(getCancel(), m_Throttle, featureParentIds, numFeaturesPerParent, avgCAxisMisalignments, localCAxisMisalignments,
                                                                               neighborList, cAxisMisalignmentList, unbiasedLocalCAxisMisalignments)();
  }

  // Preflight rejects the case where both options are off, so calc_unbiased_avg is true here.
  return ::FindLocalAverageMisalignments<MisalignmentArguments<false, true>>(getCancel(), m_Throttle, featureParentIds, numFeaturesPerParent, avgCAxisMisalignments, localCAxisMisalignments,
                                                                             neighborList, cAxisMisalignmentList, unbiasedLocalCAxisMisalignments)();
}
