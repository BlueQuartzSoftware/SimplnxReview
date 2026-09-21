#include "SimplnxReview/Filters/ComputeSaltykovSizesFilter.hpp"
#include "SimplnxReview/SimplnxReview_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <set>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
namespace Fixtures
{
using FilterType = ComputeSaltykovSizesFilter;

const std::string k_DataGroupName = "Data";
const std::string k_FeatureAMName = "CellFeatureData";
const std::string k_EquivalentDiametersName = "EquivalentDiameters";
const std::string k_DefaultOutputName = "Saltykov Equivalent Diameters";

const DataPath k_DataGroupPath({k_DataGroupName});
const DataPath k_FeatureAMPath = k_DataGroupPath.createChildPath(k_FeatureAMName);
const DataPath k_EquivalentDiametersPath = k_FeatureAMPath.createChildPath(k_EquivalentDiametersName);
const DataPath k_DefaultOutputPath = k_FeatureAMPath.createChildPath(k_DefaultOutputName);

// The fixture of section 4 of the test plan holds one background tuple and five real features.
constexpr usize k_DistinctNumFeatures = 6;
// The gate fixture of section 5 of the test plan holds one background tuple and six real features.
constexpr usize k_GateNumFeatures = 7;
// The large fixture holds one background tuple and 4999 real features.
constexpr usize k_LargeNumFeatures = 5000;
// The large fixture forms 2499 tied pairs and one single largest feature.
constexpr usize k_LargeNumGroups = 2500;

// A float32 array below this size becomes a contiguous HDF5 dataset. The large fixture stays above
// it, so the store writes a chunked dataset instead.
constexpr usize k_SmallArrayThresholdBytes = 16ULL * 1024ULL;

// Every correctness case fixes the seed. With the seed off the filter reads the steady clock, so
// the output changes between runs.
constexpr uint64 k_Seed = 42;
constexpr uint64 k_OtherSeed = 4242;

/**
 * @struct FixtureData
 * @brief Holds the DataStructure of one Saltykov fixture.
 */
struct FixtureData
{
  DataStructure ds;
};

/**
 * @brief Builds a feature Attribute Matrix and one Equivalent Diameters array.
 * @param diameters Equivalent diameter of each feature, index 0 first.
 * @return The fixture.
 *
 * Index 0 is the background feature. The algorithm skips it on input and never writes it on
 * output. CreateDataStore obeys the storage preference, so a sentinel puts the input on disk.
 */
FixtureData BuildFixture(const std::vector<float32>& diameters)
{
  FixtureData td;

  auto* dataGroup = DataGroup::Create(td.ds, k_DataGroupName);
  REQUIRE(dataGroup != nullptr);

  auto* featureAM = AttributeMatrix::Create(td.ds, k_FeatureAMName, ShapeType{diameters.size()}, dataGroup->getId());
  REQUIRE(featureAM != nullptr);

  auto diameterStore = DataStoreUtilities::CreateDataStore<float32>(td.ds, k_EquivalentDiametersPath, ShapeType{diameters.size()}, ShapeType{1});
  REQUIRE(diameterStore != nullptr);
  auto* diameterArray = Float32Array::Create(td.ds, k_EquivalentDiametersName, diameterStore, featureAM->getId());
  REQUIRE(diameterArray != nullptr);

  for(usize i = 0; i < diameters.size(); i++)
  {
    (*diameterArray)[i] = diameters[i];
  }

  return td;
}

/**
 * @brief Builds the fixture of section 4 of the test plan.
 * @return The fixture with five distinct real diameters.
 *
 * The five real diameters are distinct, so the matching loop forms five groups of one feature
 * each. The bin search reaches the feature count on its first pass with these values, and it draws
 * no random number before it stops. The unbounded loop of defect 3 of the test plan therefore
 * cannot run forever here, for any seed.
 */
FixtureData BuildDistinctFixture()
{
  return BuildFixture({0.0F, 1.0F, 2.0F, 3.0F, 4.0F, 7.0F});
}

/**
 * @brief Builds the gate fixture of section 5 of the test plan.
 * @return The fixture with three tied real diameters.
 *
 * The six real diameters form four groups in ascending order: 1.0 holds feature 1, 2.0 holds
 * features 2, 3 and 4, 4.0 holds feature 5, and 8.0 holds feature 6. The bin search reaches the
 * feature count on its first pass with these values, and it draws no random number before it
 * stops. The unbounded loop of defect 3 of the test plan therefore cannot run forever here, for
 * any seed.
 */
FixtureData BuildDuplicateGateFixture()
{
  return BuildFixture({0.0F, 1.0F, 2.0F, 2.0F, 2.0F, 4.0F, 8.0F});
}

/**
 * @brief Builds the large fixture that crosses the contiguous-storage threshold.
 * @return The fixture with 4999 real diameters in 2500 groups.
 *
 * Features 1 and 2 share the diameter 1.0, features 3 and 4 share 2.0, and the pattern repeats to
 * feature 4998. Feature 4999 holds 2500.0 alone, so it is the largest group. The array holds 5000
 * float32 elements, which is 20000 bytes and above the 16 KiB contiguous-storage threshold.
 *
 * The bin search reaches the feature count on its eighth pass with these values, and it draws no
 * random number before it stops. The unbounded loop of defect 3 of the test plan therefore cannot
 * run forever here, for any seed.
 */
FixtureData BuildLargeTiedFixture()
{
  std::vector<float32> diameters(k_LargeNumFeatures, 0.0F);
  for(usize i = 1; i < k_LargeNumFeatures; i++)
  {
    diameters[i] = 1.0F + static_cast<float32>((i - 1) / 2);
  }
  return BuildFixture(diameters);
}

/**
 * @brief Builds the filter arguments.
 * @param useSeed Value of the linkable seed option.
 * @param seed Seed value.
 * @param outputName Name of the output array.
 * @return The arguments.
 */
Arguments BuildArgs(bool useSeed, uint64 seed, const std::string& outputName)
{
  Arguments args;

  args.insertOrAssign(FilterType::k_UseSeed_Key, std::make_any<bool>(useSeed));
  args.insertOrAssign(FilterType::k_SeedValue_Key, std::make_any<uint64>(seed));
  args.insertOrAssign(FilterType::k_EquivalentDiametersArrayPath_Key, std::make_any<DataPath>(k_EquivalentDiametersPath));
  args.insertOrAssign(FilterType::k_SaltykovEquivalentDiametersName_Key, std::make_any<std::string>(outputName));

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
 *
 * The format string names the backend class only. It does not state the physical HDF5 layout.
 */
void RequireOutOfCoreStore(const IDataArray& array)
{
  if(HasOutOfCoreManager())
  {
    REQUIRE(array.getIDataStoreRef().getDataFormat() == "HDF5-OOC");
  }
}

/**
 * @brief Copies every element of an array into a vector.
 * @param array Array to read.
 * @return The elements in index order.
 */
std::vector<float32> ReadAll(const Float32Array& array)
{
  std::vector<float32> values(array.getNumberOfTuples(), 0.0F);
  for(usize i = 0; i < values.size(); i++)
  {
    values[i] = array[i];
  }
  return values;
}

/**
 * @brief Runs the filter on the gate fixture and returns the output elements.
 * @param seed Seed value.
 * @return The output elements in index order.
 */
std::vector<float32> RunGateFixture(uint64 seed)
{
  FixtureData fixture = BuildDuplicateGateFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*useSeed=*/true, seed, k_DefaultOutputName);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto* output = fixture.ds.getDataAs<Float32Array>(k_DefaultOutputPath);
  REQUIRE(output != nullptr);
  return ReadAll(*output);
}
} // namespace Fixtures
} // namespace

TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: Distinct diameters keep ascending order", "[SimplnxReview][ComputeSaltykovSizesFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  // The sentinel forces a disk-backed store for the input array and for the created output array.
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildDistinctFixture();

  const auto* input = fixture.ds.getDataAs<Float32Array>(k_EquivalentDiametersPath);
  REQUIRE(input != nullptr);
  RequireOutOfCoreStore(*input);

  FilterType filter;
  const Arguments args = BuildArgs(/*useSeed=*/true, k_Seed, k_DefaultOutputName);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto* output = fixture.ds.getDataAs<Float32Array>(k_DefaultOutputPath);
  REQUIRE(output != nullptr);
  REQUIRE(output->getNumberOfTuples() == k_DistinctNumFeatures);
  RequireOutOfCoreStore(*output);

  const std::vector<float32> out = ReadAll(*output);

  // The matching loop starts at index 1, so nothing writes index 0. The store factory writes zero
  // into every created element, in both configurations.
  REQUIRE(out[0] == 0.0F);

  // The five real diameters are distinct and ascending, so group r takes the draw S[r]. S carries
  // the sorted draws, so the output rises with the diameter.
  for(usize i = 2; i < k_DistinctNumFeatures; i++)
  {
    REQUIRE(out[i - 1] <= out[i]);
  }

  // Each draw is a non-negative fraction of a non-negative bin length.
  for(usize i = 1; i < k_DistinctNumFeatures; i++)
  {
    REQUIRE(out[i] >= 0.0F);
  }

  unit_test::CheckArraysInheritTupleDims(fixture.ds);

  // A fixed seed makes the run repeatable.
  FixtureData secondFixture = BuildDistinctFixture();
  FilterType secondFilter;
  auto secondResult = secondFilter.execute(secondFixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(secondResult.result);

  const auto* secondOutput = secondFixture.ds.getDataAs<Float32Array>(k_DefaultOutputPath);
  REQUIRE(secondOutput != nullptr);
  REQUIRE(ReadAll(*secondOutput) == out);
}

// EQUIVALENCE GATE for the planned rank-based rewrite of the matching loop.
//
// Section 3 of the test plan states the three rules of the loop. Rule 1 says that every feature
// which carries the current minimum diameter receives the SAME draw, because the inner loop
// assigns S[i - 1] to each matching feature in one pass. Features 2, 3 and 4 share the diameter
// 2.0, so the three must hold one value. A rank-based rewrite gives the three tied features the
// three different draws S[1], S[2] and S[3], and it fails assertion 1 below.
//
// Keep each exact comparison exact. A tolerance hides the defect that this case exists to catch.
TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: Duplicate diameters share one Saltykov value (equivalence gate)", "[SimplnxReview][ComputeSaltykovSizesFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  // The sentinel forces a disk-backed store for the input array and for the created output array.
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildDuplicateGateFixture();

  const auto* input = fixture.ds.getDataAs<Float32Array>(k_EquivalentDiametersPath);
  REQUIRE(input != nullptr);
  RequireOutOfCoreStore(*input);

  FilterType filter;
  const Arguments args = BuildArgs(/*useSeed=*/true, k_Seed, k_DefaultOutputName);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto* output = fixture.ds.getDataAs<Float32Array>(k_DefaultOutputPath);
  REQUIRE(output != nullptr);
  REQUIRE(output->getNumberOfTuples() == k_GateNumFeatures);
  RequireOutOfCoreStore(*output);

  const std::vector<float32> out = ReadAll(*output);

  // Assertion 1. Rule 1 of section 3 of the test plan. The three tied features hold one value.
  REQUIRE(out[2] == out[3]);
  REQUIRE(out[3] == out[4]);

  // Assertion 2. Rule 2 of section 3, with the ascending sort of S. Group 0 takes S[0], group 1
  // takes S[1], and group 2 takes S[2].
  REQUIRE(out[1] <= out[2]);
  REQUIRE(out[2] <= out[5]);
  REQUIRE(out[5] <= out[6]);

  // Assertion 3. Rule 3 of section 3. The largest group absorbs every remaining pass, so it ends
  // with the largest draw.
  for(usize i = 1; i < k_GateNumFeatures; i++)
  {
    REQUIRE(out[6] >= out[i]);
  }

  // Assertion 4. The matching loop starts at index 1, so nothing writes index 0.
  REQUIRE(out[0] == 0.0F);

  // Assertion 5. The six real features form four groups, so the output holds at most four distinct
  // values. The bound is an upper bound, because two draws can coincide.
  const std::set<float32> distinctValues(out.begin() + 1, out.end());
  REQUIRE(distinctValues.size() <= 4);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);

  // Assertion 6. A fixed seed makes the run repeatable.
  REQUIRE(RunGateFixture(k_Seed) == out);
}

// The large fixture crosses the 16 KiB contiguous-storage threshold, so the out-of-core store
// writes a chunked dataset. It also repeats the tie of the equivalence gate 2499 times across the
// whole extent, so a rewrite that handles only its first block, or that shifts an index at a block
// edge, breaks the tie or the order somewhere in the array.
TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: Tied pairs hold one value across a large store", "[SimplnxReview][ComputeSaltykovSizesFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  // The sentinel forces a disk-backed store for the input array and for the created output array.
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = BuildLargeTiedFixture();

  const auto* input = fixture.ds.getDataAs<Float32Array>(k_EquivalentDiametersPath);
  REQUIRE(input != nullptr);
  RequireOutOfCoreStore(*input);
  REQUIRE(input->getNumberOfTuples() * sizeof(float32) > k_SmallArrayThresholdBytes);

  FilterType filter;
  const Arguments args = BuildArgs(/*useSeed=*/true, k_Seed, k_DefaultOutputName);

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto* output = fixture.ds.getDataAs<Float32Array>(k_DefaultOutputPath);
  REQUIRE(output != nullptr);
  REQUIRE(output->getNumberOfTuples() == k_LargeNumFeatures);
  RequireOutOfCoreStore(*output);
  REQUIRE(output->getNumberOfTuples() * sizeof(float32) > k_SmallArrayThresholdBytes);

  const std::vector<float32> out = ReadAll(*output);

  // The matching loop starts at index 1, so nothing writes index 0.
  REQUIRE(out[0] == 0.0F);

  // Rule 1 of section 3 of the test plan, at every tied pair from feature 1 to feature 4998.
  for(usize i = 1; i + 1 < k_LargeNumFeatures - 1; i += 2)
  {
    REQUIRE(out[i] == out[i + 1]);
  }

  // Rule 2 of section 3. The groups rise with the diameter, and S carries the sorted draws.
  for(usize i = 2; i < k_LargeNumFeatures; i++)
  {
    REQUIRE(out[i - 1] <= out[i]);
    REQUIRE(out[i] >= 0.0F);
  }

  // Rule 3 of section 3. Feature 4999 is the largest group, so it holds the largest draw.
  REQUIRE(out[k_LargeNumFeatures - 1] >= out[1]);

  // The 4999 real features form 2500 groups, so the output holds at most 2500 distinct values.
  const std::set<float32> distinctValues(out.begin() + 1, out.end());
  REQUIRE(distinctValues.size() <= k_LargeNumGroups);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: The same seed gives the same output", "[SimplnxReview][ComputeSaltykovSizesFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  const std::vector<float32> first = RunGateFixture(k_Seed);
  const std::vector<float32> second = RunGateFixture(k_Seed);

  // The seed option is on, so the filter never reads the steady clock. Both runs draw the same
  // numbers in the same order, so the two arrays match bit for bit.
  REQUIRE(first == second);
}

TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: A different seed gives a different output", "[SimplnxReview][ComputeSaltykovSizesFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  const std::vector<float32> first = RunGateFixture(k_Seed);
  const std::vector<float32> second = RunGateFixture(k_OtherSeed);

  REQUIRE(first.size() == second.size());

  // Two seeds can produce one array by chance, so the case states a weak expectation: at least one
  // element differs. The gate fixture reaches the bin count on the first pass, so the search draws
  // no random number and both draw sequences start from the seed itself.
  bool anyDifference = false;
  for(usize i = 0; i < first.size(); i++)
  {
    if(first[i] != second[i])
    {
      anyDifference = true;
    }
  }
  REQUIRE(anyDifference);
}

TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: The output array takes the name parameter and sits beside the input", "[SimplnxReview][ComputeSaltykovSizesFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = BuildDistinctFixture();

  FilterType filter;
  const std::string outputName = "Saltykov";
  const Arguments args = BuildArgs(/*useSeed=*/true, k_Seed, outputName);

  auto preflightResult = filter.preflight(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // The preflight creates the output array and nothing else.
  REQUIRE(preflightResult.output_actions.value().actions.size() == 1);
  REQUIRE(preflightResult.output_actions.value().deferredActions.empty());

  // A preflight reads a const DataStructure, so this case applies the actions to a copy.
  DataStructure preflightDs = fixture.ds;
  const Result<> applyResult = preflightResult.output_actions.value().applyAll(preflightDs, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);

  // executeImpl calls replaceName on the input path, so the output is a sibling of the input.
  const DataPath expectedPath = k_EquivalentDiametersPath.replaceName(outputName);
  REQUIRE(expectedPath == k_FeatureAMPath.createChildPath(outputName));
  REQUIRE(preflightDs.getDataAs<Float32Array>(expectedPath) != nullptr);

  // The default name belongs to no array, because the case passes another name.
  REQUIRE(preflightDs.getDataAs<IDataArray>(k_DefaultOutputPath) == nullptr);

  // The execute path creates the same sibling array.
  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto* output = fixture.ds.getDataAs<Float32Array>(expectedPath);
  REQUIRE(output != nullptr);
  REQUIRE(output->getNumberOfTuples() == k_DistinctNumFeatures);
}

TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: Preflight warns that the filter is experimental", "[SimplnxReview][ComputeSaltykovSizesFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = BuildDistinctFixture();

  FilterType filter;
  const Arguments args = BuildArgs(/*useSeed=*/true, k_Seed, k_DefaultOutputName);

  auto preflightResult = filter.preflight(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // Every successful preflight reports the experimental warning.
  REQUIRE(preflightResult.output_actions.warnings().size() == 1);
  REQUIRE(preflightResult.output_actions.warnings()[0].code == -65432);
}

TEST_CASE("SimplnxReview::ComputeSaltykovSizesFilter: SIMPL Backwards Compatibility", "[SimplnxReview][ComputeSaltykovSizesFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "ComputeSaltykovSizesFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "ComputeSaltykovSizesFilter.json"},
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
      REQUIRE(filterPtr->uuid() == FilterTraits<ComputeSaltykovSizesFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<DataPath>(ComputeSaltykovSizesFilter::k_EquivalentDiametersArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<std::string>(ComputeSaltykovSizesFilter::k_SaltykovEquivalentDiametersName_Key) == "TestArray");
    }
  }
}
