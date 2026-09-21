#include "SimplnxReview/Filters/ComputeLocalAverageCAxisMisalignmentsFilter.hpp"
#include "SimplnxReview/SimplnxReview_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
namespace Fixtures
{
using FilterType = ComputeLocalAverageCAxisMisalignmentsFilter;

const std::string k_DataGroupName = "Data";
const std::string k_FeatureAMName = "CellFeatureData";
const std::string k_ParentAMName = "ParentData";

const std::string k_FeatureParentIdsName = "FeatureParentIds";
const std::string k_NeighborListName = "NeighborList";
const std::string k_CAxisMisalignmentListName = "CAxisMisalignmentList";
const std::string k_AvgCAxisMisalignmentsName = "AvgCAxisMisalignments";

const std::string k_NumFeaturesPerParentName = "NumFeaturesPerParent";
const std::string k_LocalCAxisMisalignmentsName = "LocalCAxisMisalignments";
const std::string k_UnbiasedLocalCAxisMisalignmentsName = "UnbiasedLocalCAxisMisalignments";

const DataPath k_DataGroupPath({k_DataGroupName});
const DataPath k_FeatureAMPath = k_DataGroupPath.createChildPath(k_FeatureAMName);
const DataPath k_ParentAMPath = k_DataGroupPath.createChildPath(k_ParentAMName);

const DataPath k_FeatureParentIdsPath = k_FeatureAMPath.createChildPath(k_FeatureParentIdsName);
const DataPath k_NeighborListPath = k_FeatureAMPath.createChildPath(k_NeighborListName);
const DataPath k_CAxisMisalignmentListPath = k_FeatureAMPath.createChildPath(k_CAxisMisalignmentListName);
const DataPath k_AvgCAxisMisalignmentsPath = k_FeatureAMPath.createChildPath(k_AvgCAxisMisalignmentsName);

const DataPath k_NumFeaturesPerParentPath = k_ParentAMPath.createChildPath(k_NumFeaturesPerParentName);
const DataPath k_LocalCAxisMisalignmentsPath = k_ParentAMPath.createChildPath(k_LocalCAxisMisalignmentsName);
const DataPath k_UnbiasedLocalCAxisMisalignmentsPath = k_ParentAMPath.createChildPath(k_UnbiasedLocalCAxisMisalignmentsName);

// An earlier version of this filter created a placeholder array at each of these two paths. The
// filter must never create them again, so several cases assert that both paths stay empty.
const DataPath k_AvgTempPath({"AvgCAxisMisalignments-Temp"});
const DataPath k_LocalTempPath({"LocalCAxisMisalignments-Temp"});

// Six feature tuples hold one background tuple and five real features.
constexpr usize k_NumFeatures = 6;
// Four parent tuples hold one background tuple and three real parents.
constexpr usize k_NumParents = 4;

/**
 * @struct FixtureData
 * @brief Holds the DataStructure and the arrays of one misalignment fixture.
 */
struct FixtureData
{
  DataStructure ds;
  DataObject::IdType featureAMId = 0;
  DataObject::IdType parentAMId = 0;
  Int32Array* featureParentIds = nullptr;
  NeighborList<int32>* neighborList = nullptr;
  NeighborList<float32>* cAxisMisalignmentList = nullptr;
  Float32Array* avgCAxisMisalignments = nullptr;
};

/**
 * @brief Builds the feature Attribute Matrix, the parent Attribute Matrix, and the parent ids.
 * @param numParents Tuple count of the parent Attribute Matrix.
 * @return The scaffold fixture.
 *
 * The parent id array puts features 1 and 2 in parent 1, features 3 and 4 in parent 2, and
 * feature 5 in parent 3. Feature 0 stays the background tuple.
 */
FixtureData BuildScaffold(usize numParents)
{
  FixtureData td;

  auto* dataGroup = DataGroup::Create(td.ds, k_DataGroupName);
  REQUIRE(dataGroup != nullptr);

  auto* featureAM = AttributeMatrix::Create(td.ds, k_FeatureAMName, ShapeType{k_NumFeatures}, dataGroup->getId());
  REQUIRE(featureAM != nullptr);
  td.featureAMId = featureAM->getId();

  auto* parentAM = AttributeMatrix::Create(td.ds, k_ParentAMName, ShapeType{numParents}, dataGroup->getId());
  REQUIRE(parentAM != nullptr);
  td.parentAMId = parentAM->getId();

  // CreateDataStore obeys the storage preference, so a sentinel puts this input on disk.
  auto featureParentIdsStore = DataStoreUtilities::CreateDataStore<int32>(td.ds, k_FeatureParentIdsPath, ShapeType{k_NumFeatures}, ShapeType{1});
  REQUIRE(featureParentIdsStore != nullptr);
  td.featureParentIds = Int32Array::Create(td.ds, k_FeatureParentIdsName, featureParentIdsStore, td.featureAMId);
  REQUIRE(td.featureParentIds != nullptr);

  const std::array<int32, k_NumFeatures> parentIds = {0, 1, 1, 2, 2, 3};
  for(usize i = 0; i < k_NumFeatures; i++)
  {
    (*td.featureParentIds)[i] = parentIds[i];
  }

  return td;
}

/**
 * @brief Sets one neighbor list entry.
 * @tparam T List element type.
 * @param neighborList List to change.
 * @param featureIdx Feature index of the entry.
 * @param neighbors Neighbor values.
 */
template <typename T>
void SetList(NeighborList<T>* neighborList, int32 featureIdx, std::vector<T> neighbors)
{
  neighborList->setList(featureIdx, std::make_shared<std::vector<T>>(std::move(neighbors)));
}

/**
 * @brief Adds the two neighbor lists that the unbiased average reads.
 * @param td Fixture to extend.
 *
 * Each real feature except feature 5 holds two neighbors. Exactly one neighbor of each of those
 * features shares the parent of that feature, so the accumulation loop adds one value per feature.
 */
void AddNeighborLists(FixtureData& td)
{
  td.neighborList = NeighborList<int32>::Create(td.ds, k_NeighborListName, ShapeType{k_NumFeatures}, td.featureAMId);
  REQUIRE(td.neighborList != nullptr);
  td.cAxisMisalignmentList = NeighborList<float32>::Create(td.ds, k_CAxisMisalignmentListName, ShapeType{k_NumFeatures}, td.featureAMId);
  REQUIRE(td.cAxisMisalignmentList != nullptr);

  SetList<int32>(td.neighborList, 0, {});
  SetList<int32>(td.neighborList, 1, {2, 3});
  SetList<int32>(td.neighborList, 2, {1, 4});
  SetList<int32>(td.neighborList, 3, {4, 1});
  SetList<int32>(td.neighborList, 4, {3, 2});
  SetList<int32>(td.neighborList, 5, {1});

  SetList<float32>(td.cAxisMisalignmentList, 0, {});
  SetList<float32>(td.cAxisMisalignmentList, 1, {10.0F, 50.0F});
  SetList<float32>(td.cAxisMisalignmentList, 2, {20.0F, 60.0F});
  SetList<float32>(td.cAxisMisalignmentList, 3, {30.0F, 70.0F});
  SetList<float32>(td.cAxisMisalignmentList, 4, {40.0F, 80.0F});
  SetList<float32>(td.cAxisMisalignmentList, 5, {99.0F});
}

/**
 * @brief Adds the feature-level average array that the biased average reads.
 * @param td Fixture to extend.
 */
void AddAvgCAxisMisalignments(FixtureData& td)
{
  auto avgStore = DataStoreUtilities::CreateDataStore<float32>(td.ds, k_AvgCAxisMisalignmentsPath, ShapeType{k_NumFeatures}, ShapeType{1});
  REQUIRE(avgStore != nullptr);
  td.avgCAxisMisalignments = Float32Array::Create(td.ds, k_AvgCAxisMisalignmentsName, avgStore, td.featureAMId);
  REQUIRE(td.avgCAxisMisalignments != nullptr);

  const std::array<float32, k_NumFeatures> avgValues = {0.0F, 4.0F, 6.0F, 9.0F, 11.0F, 20.0F};
  for(usize i = 0; i < k_NumFeatures; i++)
  {
    (*td.avgCAxisMisalignments)[i] = avgValues[i];
  }
}

/**
 * @brief Builds the fixture that the unbiased average reads.
 * @return The unbiased fixture.
 *
 * The fixture holds no AvgCAxisMisalignments array. The biased option stays off, so the filter
 * must not require the array that only the biased branch reads.
 */
FixtureData BuildUnbiasedFixture()
{
  FixtureData td = BuildScaffold(k_NumParents);
  AddNeighborLists(td);
  return td;
}

/**
 * @brief Builds the fixture that the biased average reads.
 * @param numParents Tuple count of the parent Attribute Matrix.
 * @return The biased fixture.
 *
 * The fixture holds no neighbor list. The unbiased option stays off, so the filter must not
 * require the objects that only the unbiased branch reads.
 */
FixtureData BuildBiasedFixture(usize numParents = k_NumParents)
{
  FixtureData td = BuildScaffold(numParents);
  AddAvgCAxisMisalignments(td);
  return td;
}

/**
 * @brief Builds the fixture that both averages read.
 * @return The combined fixture.
 */
FixtureData BuildCombinedFixture()
{
  FixtureData td = BuildScaffold(k_NumParents);
  AddNeighborLists(td);
  AddAvgCAxisMisalignments(td);
  return td;
}

/**
 * @brief Builds the filter arguments.
 * @param calcBiasedAvg Value of the biased average option.
 * @param calcUnbiasedAvg Value of the unbiased average option.
 * @return The arguments.
 *
 * Every path argument always carries the fixture path. A parameter that its linkable option turns
 * off stays inactive, so preflight never validates that parameter.
 */
Arguments BuildArgs(bool calcBiasedAvg, bool calcUnbiasedAvg)
{
  Arguments args;

  args.insertOrAssign(FilterType::k_CalcBiasedAvg_Key, std::make_any<bool>(calcBiasedAvg));
  args.insertOrAssign(FilterType::k_CalcUnbiasedAvg_Key, std::make_any<bool>(calcUnbiasedAvg));
  args.insertOrAssign(FilterType::k_FeatureParentIdsPath_Key, std::make_any<DataPath>(k_FeatureParentIdsPath));
  args.insertOrAssign(FilterType::k_NeighborListPath_Key, std::make_any<DataPath>(k_NeighborListPath));
  args.insertOrAssign(FilterType::k_CAxisMisalignmentListPath_Key, std::make_any<DataPath>(k_CAxisMisalignmentListPath));
  args.insertOrAssign(FilterType::k_AvgCAxisMisalignmentsPath_Key, std::make_any<DataPath>(k_AvgCAxisMisalignmentsPath));
  args.insertOrAssign(FilterType::k_NewCellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(k_ParentAMPath));
  args.insertOrAssign(FilterType::k_NumFeaturesPerParentName_Key, std::make_any<std::string>(k_NumFeaturesPerParentName));
  args.insertOrAssign(FilterType::k_LocalCAxisMisalignmentsName_Key, std::make_any<std::string>(k_LocalCAxisMisalignmentsName));
  args.insertOrAssign(FilterType::k_UnbiasedLocalCAxisMisalignmentsName_Key, std::make_any<std::string>(k_UnbiasedLocalCAxisMisalignmentsName));

  return args;
}

/**
 * @brief Reports whether the process registers the out-of-core HDF5 manager.
 * @return True when the "HDF5-OOC" manager exists.
 *
 * The in-core build registers no such manager, so a store-format assertion must skip there.
 */
bool HasOutOfCoreManager()
{
  return Application::Instance()->getIOManager("HDF5-OOC") != nullptr;
}

/**
 * @brief Requires that an array uses the out-of-core HDF5 store.
 * @param array Array to check.
 */
void RequireOutOfCoreStore(const IDataArray& array)
{
  if(HasOutOfCoreManager())
  {
    REQUIRE(array.getIDataStoreRef().getDataFormat() == "HDF5-OOC");
  }
}
} // namespace Fixtures
} // namespace

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Unbiased average over shared parents", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  // The sentinel forces a real chunked store for every array that the filter reads and writes.
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildUnbiasedFixture();
  RequireOutOfCoreStore(*fixture.featureParentIds);

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/false, /*calcUnbiasedAvg=*/true);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Float32Array* unbiased = fixture.ds.getDataAs<Float32Array>(k_UnbiasedLocalCAxisMisalignmentsPath);
  REQUIRE(unbiased != nullptr);
  REQUIRE(unbiased->getNumberOfTuples() == k_NumParents);
  RequireOutOfCoreStore(*unbiased);

  // Parent 1 sums 10.0 and 20.0 over 2 shared-parent neighbors, so the average is 15.0.
  // Parent 2 sums 30.0 and 40.0 over 2 shared-parent neighbors, so the average is 35.0.
  // Each value is exact in binary floating point, so the test compares with equality.
  REQUIRE((*unbiased)[1] == 15.0F);
  REQUIRE((*unbiased)[2] == 35.0F);

  // Index 0 is the background tuple. Both loops start at index 1, so the filter never writes it.
  REQUIRE((*unbiased)[0] == 0.0F);

  const Int32Array* numFeaturesPerParent = fixture.ds.getDataAs<Int32Array>(k_NumFeaturesPerParentPath);
  REQUIRE(numFeaturesPerParent != nullptr);
  REQUIRE(numFeaturesPerParent->getNumberOfTuples() == k_NumParents);
  RequireOutOfCoreStore(*numFeaturesPerParent);

  // DEFECT: the filter always creates NumFeaturesPerParent, but only the biased branch increments
  // it. An unbiased-only run therefore reports a count of zero for every parent. The proposed fix
  // moves the increment out of the biased branch. This case pins the present behavior.
  for(usize i = 0; i < k_NumParents; i++)
  {
    REQUIRE((*numFeaturesPerParent)[i] == 0);
  }

  // The biased option is off, so the filter must not create the biased output array.
  REQUIRE(fixture.ds.getDataAs<IDataArray>(k_LocalCAxisMisalignmentsPath) == nullptr);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Parent with no shared-parent neighbor gets zero", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildUnbiasedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/false, /*calcUnbiasedAvg=*/true);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Float32Array* unbiased = fixture.ds.getDataAs<Float32Array>(k_UnbiasedLocalCAxisMisalignmentsPath);
  REQUIRE(unbiased != nullptr);
  RequireOutOfCoreStore(*unbiased);

  // Parent 3 holds only feature 5. The one neighbor of feature 5 belongs to parent 1, so the
  // counter of parent 3 stays 0 and the zero-counter branch writes 0.0.
  REQUIRE((*unbiased)[3] == 0.0F);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Both options false returns an error", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = BuildUnbiasedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/false, /*calcUnbiasedAvg=*/false);

  auto preflightResult = filter.preflight(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -43160);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Preflight creates the unbiased output only", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = BuildUnbiasedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/false, /*calcUnbiasedAvg=*/true);

  auto preflightResult = filter.preflight(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // The preflight creates the parent counter array and the unbiased output array, and nothing else.
  REQUIRE(preflightResult.output_actions.value().actions.size() == 2);
  REQUIRE(preflightResult.output_actions.value().deferredActions.empty());

  // A preflight reads a const DataStructure, so this case applies the actions to a copy.
  DataStructure preflightDs = fixture.ds;
  const Result<> applyResult = preflightResult.output_actions.value().applyAll(preflightDs, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);

  REQUIRE(preflightDs.getDataAs<Int32Array>(k_NumFeaturesPerParentPath) != nullptr);
  REQUIRE(preflightDs.getDataAs<Float32Array>(k_UnbiasedLocalCAxisMisalignmentsPath) != nullptr);

  // The biased option is off, so the preflight creates neither its output nor a placeholder.
  REQUIRE(preflightDs.getDataAs<IDataArray>(k_LocalCAxisMisalignmentsPath) == nullptr);
  REQUIRE(preflightDs.getDataAs<IDataArray>(k_AvgTempPath) == nullptr);
  REQUIRE(preflightDs.getDataAs<IDataArray>(k_LocalTempPath) == nullptr);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Preflight warns that the filter is experimental", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = BuildUnbiasedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/false, /*calcUnbiasedAvg=*/true);

  auto preflightResult = filter.preflight(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  REQUIRE(preflightResult.output_actions.warnings().size() == 1);
  REQUIRE(preflightResult.output_actions.warnings()[0].code == -65432);

  // The preflight reports the same text as an updated value for the user interface.
  REQUIRE(preflightResult.outputValues.size() == 1);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: The run leaves no temporary array behind", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = BuildUnbiasedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/false, /*calcUnbiasedAvg=*/true);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // An earlier version of this filter created a placeholder array at each of these paths and then
  // deleted it with a deferred action. The filter now creates only what a branch reads, so neither
  // path exists at any time.
  REQUIRE(fixture.ds.getDataAs<IDataArray>(k_AvgTempPath) == nullptr);
  REQUIRE(fixture.ds.getDataAs<IDataArray>(k_LocalTempPath) == nullptr);

  // The fixture DataGroup stays the only top-level object.
  REQUIRE(fixture.ds.getTopLevelData().size() == 1);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: NumFeaturesPerParent counts features per parent", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildBiasedFixture();
  RequireOutOfCoreStore(*fixture.featureParentIds);
  RequireOutOfCoreStore(*fixture.avgCAxisMisalignments);

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/true, /*calcUnbiasedAvg=*/false);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Int32Array* numFeaturesPerParent = fixture.ds.getDataAs<Int32Array>(k_NumFeaturesPerParentPath);
  REQUIRE(numFeaturesPerParent != nullptr);
  REQUIRE(numFeaturesPerParent->getNumberOfTuples() == k_NumParents);
  RequireOutOfCoreStore(*numFeaturesPerParent);

  // Parent 1 holds features 1 and 2, parent 2 holds features 3 and 4, and parent 3 holds feature 5.
  // The loop starts at feature 1, so parent 0 keeps a count of 0.
  REQUIRE((*numFeaturesPerParent)[0] == 0);
  REQUIRE((*numFeaturesPerParent)[1] == 2);
  REQUIRE((*numFeaturesPerParent)[2] == 2);
  REQUIRE((*numFeaturesPerParent)[3] == 1);

  // The unbiased option is off, so the filter must not create the unbiased output array.
  REQUIRE(fixture.ds.getDataAs<IDataArray>(k_UnbiasedLocalCAxisMisalignmentsPath) == nullptr);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Biased average over parent features", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildBiasedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/true, /*calcUnbiasedAvg=*/false);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Float32Array* local = fixture.ds.getDataAs<Float32Array>(k_LocalCAxisMisalignmentsPath);
  REQUIRE(local != nullptr);
  REQUIRE(local->getNumberOfTuples() == k_NumParents);
  RequireOutOfCoreStore(*local);

  // Parent 1 averages features 1 and 2, so the result is (4.0 + 6.0) / 2 = 5.0.
  // Parent 2 averages features 3 and 4, so the result is (9.0 + 11.0) / 2 = 10.0.
  // Parent 3 averages feature 5 alone, so the result is 20.0 / 1 = 20.0.
  // Both loops start at index 1, so index 0 stays 0.0.
  REQUIRE((*local)[0] == 0.0F);
  REQUIRE((*local)[1] == 5.0F);
  REQUIRE((*local)[2] == 10.0F);
  REQUIRE((*local)[3] == 20.0F);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Both averages run together", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildCombinedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/true, /*calcUnbiasedAvg=*/true);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Int32Array* numFeaturesPerParent = fixture.ds.getDataAs<Int32Array>(k_NumFeaturesPerParentPath);
  const Float32Array* local = fixture.ds.getDataAs<Float32Array>(k_LocalCAxisMisalignmentsPath);
  const Float32Array* unbiased = fixture.ds.getDataAs<Float32Array>(k_UnbiasedLocalCAxisMisalignmentsPath);
  REQUIRE(numFeaturesPerParent != nullptr);
  REQUIRE(local != nullptr);
  REQUIRE(unbiased != nullptr);
  RequireOutOfCoreStore(*numFeaturesPerParent);
  RequireOutOfCoreStore(*local);
  RequireOutOfCoreStore(*unbiased);

  // Each branch writes the same values that it writes alone, because neither branch reads an
  // output of the other branch.
  REQUIRE((*numFeaturesPerParent)[0] == 0);
  REQUIRE((*numFeaturesPerParent)[1] == 2);
  REQUIRE((*numFeaturesPerParent)[2] == 2);
  REQUIRE((*numFeaturesPerParent)[3] == 1);

  REQUIRE((*local)[0] == 0.0F);
  REQUIRE((*local)[1] == 5.0F);
  REQUIRE((*local)[2] == 10.0F);
  REQUIRE((*local)[3] == 20.0F);

  REQUIRE((*unbiased)[0] == 0.0F);
  REQUIRE((*unbiased)[1] == 15.0F);
  REQUIRE((*unbiased)[2] == 35.0F);
  REQUIRE((*unbiased)[3] == 0.0F);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: A created output element starts at zero on a disk-backed store",
          "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter][OutOfCore]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildUnbiasedFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/false, /*calcUnbiasedAvg=*/true);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Int32Array* numFeaturesPerParent = fixture.ds.getDataAs<Int32Array>(k_NumFeaturesPerParentPath);
  const Float32Array* unbiased = fixture.ds.getDataAs<Float32Array>(k_UnbiasedLocalCAxisMisalignmentsPath);
  REQUIRE(numFeaturesPerParent != nullptr);
  REQUIRE(unbiased != nullptr);

  // The in-core build registers no out-of-core manager, so it skips this whole block. The
  // out-of-core build reads each element below from a real chunked HDF5 store.
  if(HasOutOfCoreManager())
  {
    REQUIRE(numFeaturesPerParent->getIDataStoreRef().getDataFormat() == "HDF5-OOC");
    REQUIRE(unbiased->getIDataStoreRef().getDataFormat() == "HDF5-OOC");

    // The unbiased-only run never writes NumFeaturesPerParent, so every element of that array is
    // an unwritten element of a created out-of-core array. The HDF5 default fill value must make
    // each element read as zero.
    for(usize i = 0; i < k_NumParents; i++)
    {
      REQUIRE((*numFeaturesPerParent)[i] == 0);
    }

    // Index 0 of the unbiased output is an unwritten element of a created float32 array.
    REQUIRE((*unbiased)[0] == 0.0F);
  }
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: Parent with zero features does not produce NaN",
          "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter][.][BlockedDefect]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  // Parent 4 holds no feature, because the parent id array names only parents 0 to 3.
  constexpr usize k_ExtraParents = 5;
  FixtureData fixture = BuildBiasedFixture(k_ExtraParents);

  FilterType filter;
  const Arguments args = BuildArgs(/*calcBiasedAvg=*/true, /*calcUnbiasedAvg=*/false);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Float32Array* local = fixture.ds.getDataAs<Float32Array>(k_LocalCAxisMisalignmentsPath);
  REQUIRE(local != nullptr);
  REQUIRE(local->getNumberOfTuples() == k_ExtraParents);

  // DEFECT: the biased division has no zero guard. The sum of parent 4 is 0.0 and the count is 0,
  // so the filter computes 0.0 / 0 and writes NaN. The unbiased branch holds the guard that the
  // biased branch needs. This case stays hidden until a guard lands.
  REQUIRE(!std::isnan((*local)[4]));
  REQUIRE((*local)[4] == 0.0F);
}

TEST_CASE("SimplnxReview::ComputeLocalAverageCAxisMisalignmentsFilter: SIMPL Backwards Compatibility", "[SimplnxReview][ComputeLocalAverageCAxisMisalignmentsFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "ComputeLocalAverageCAxisMisalignmentsFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "ComputeLocalAverageCAxisMisalignmentsFilter.json"},
  };

  for(const auto& [label, fixturePath] : fixtures)
  {
    DYNAMIC_SECTION(label)
    {
      auto pipelineResult = Pipeline::FromSIMPLFile(fixturePath, filterListPtr);
      REQUIRE(pipelineResult.valid());

      auto& pipeline = pipelineResult.value();
      REQUIRE(pipeline.size() == 1);

      auto* pipelineFilterPtr = dynamic_cast<PipelineFilter*>(pipeline.at(0));
      REQUIRE(pipelineFilterPtr != nullptr);

      const IFilter* filterPtr = pipelineFilterPtr->getFilter();
      REQUIRE(filterPtr != nullptr);
      REQUIRE(filterPtr->uuid() == FilterTraits<ComputeLocalAverageCAxisMisalignmentsFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<DataPath>(ComputeLocalAverageCAxisMisalignmentsFilter::k_AvgCAxisMisalignmentsPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(ComputeLocalAverageCAxisMisalignmentsFilter::k_CAxisMisalignmentListPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<bool>(ComputeLocalAverageCAxisMisalignmentsFilter::k_CalcBiasedAvg_Key) == true);
      CHECK(args.value<bool>(ComputeLocalAverageCAxisMisalignmentsFilter::k_CalcUnbiasedAvg_Key) == true);
      CHECK(args.value<DataPath>(ComputeLocalAverageCAxisMisalignmentsFilter::k_FeatureParentIdsPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<std::string>(ComputeLocalAverageCAxisMisalignmentsFilter::k_LocalCAxisMisalignmentsName_Key) == "TestName");
      CHECK(args.value<DataPath>(ComputeLocalAverageCAxisMisalignmentsFilter::k_NeighborListPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<std::string>(ComputeLocalAverageCAxisMisalignmentsFilter::k_NumFeaturesPerParentName_Key) == "TestName");
      CHECK(args.value<DataPath>(ComputeLocalAverageCAxisMisalignmentsFilter::k_NewCellFeatureAttributeMatrixPath_Key) == DataPath({"DataContainer"}));
      CHECK(args.value<std::string>(ComputeLocalAverageCAxisMisalignmentsFilter::k_UnbiasedLocalCAxisMisalignmentsName_Key) == "TestName");
    }
  }
}
