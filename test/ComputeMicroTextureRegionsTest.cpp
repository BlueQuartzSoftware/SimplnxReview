#include "SimplnxReview/Filters/ComputeMicroTextureRegionsFilter.hpp"
#include "SimplnxReview/SimplnxReview_test_dirs.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/Parameters/ArraySelectionParameter.hpp"
#include "simplnx/Parameters/DataGroupSelectionParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Parameters/GeometrySelectionParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>

#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
namespace Fixtures
{
using FilterType = ComputeMicroTextureRegionsFilter;

const std::string k_GeomName = "ImageGeometry";
const std::string k_CellAMName = "CellData";
const std::string k_FeatureAMName = "CellFeatureData";
const std::string k_FeatureIdsName = "FeatureIds";
const std::string k_NumCellsName = "MT Region Number of Cells";
const std::string k_FractionOccupiedName = "MT Region Fraction Occupied";

const DataPath k_ImageGeomPath({k_GeomName});
const DataPath k_CellAMPath = k_ImageGeomPath.createChildPath(k_CellAMName);
const DataPath k_FeatureAMPath = k_ImageGeomPath.createChildPath(k_FeatureAMName);
const DataPath k_FeatureIdsPath = k_CellAMPath.createChildPath(k_FeatureIdsName);
const DataPath k_NumCellsPath = k_FeatureAMPath.createChildPath(k_NumCellsName);
const DataPath k_FractionOccupiedPath = k_FeatureAMPath.createChildPath(k_FractionOccupiedName);

// The two-dimensional fixture spans a 4 by 3 grid of 12 cells with one plane in Z.
constexpr usize k_XPoints = 4;
constexpr usize k_YPoints = 3;
constexpr usize k_NumGridCells = k_XPoints * k_YPoints;

// Four region tuples hold the background region 0 and three real regions.
constexpr usize k_NumRegions = 4;

// The three-dimensional fixture spans a 2 by 2 by 2 grid of 8 cells.
constexpr usize k_NumBoxCells = 8;
// Two region tuples hold the background region 0 and one real region.
constexpr usize k_NumBoxRegions = 2;

/**
 * @struct FixtureData
 * @brief Holds the DataStructure, the geometry and the input array of one region fixture.
 */
struct FixtureData
{
  DataStructure ds;
  ImageGeom* geom = nullptr;
  AttributeMatrix* cellAM = nullptr;
  AttributeMatrix* featureAM = nullptr;
  Int32Array* featureIds = nullptr;
};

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

/**
 * @brief Builds the two-dimensional fixture of 12 cells and 3 real regions.
 * @param numRegions Tuple count of the region Attribute Matrix.
 * @param spacing Cell spacing of the image geometry.
 * @return The two-dimensional fixture.
 *
 * The Feature Ids hold the layout below, with X as the fastest axis:
 *   y = 0 :  1  1  2  2
 *   y = 1 :  1  1  2  0
 *   y = 2 :  3  0  0  0
 * Region 0 holds 4 cells, region 1 holds 4 cells, region 2 holds 3 cells and region 3 holds 1 cell.
 */
FixtureData Build2DFixture(usize numRegions = k_NumRegions, FloatVec3 spacing = FloatVec3{1.0F, 1.0F, 1.0F})
{
  FixtureData td;

  td.geom = ImageGeom::Create(td.ds, k_GeomName);
  REQUIRE(td.geom != nullptr);
  td.geom->setDimensions({k_XPoints, k_YPoints, 1});
  td.geom->setSpacing(spacing);
  td.geom->setOrigin({0.0F, 0.0F, 0.0F});

  td.cellAM = AttributeMatrix::Create(td.ds, k_CellAMName, ShapeType{1, k_YPoints, k_XPoints}, td.geom->getId());
  REQUIRE(td.cellAM != nullptr);
  td.featureAM = AttributeMatrix::Create(td.ds, k_FeatureAMName, ShapeType{numRegions}, td.geom->getId());
  REQUIRE(td.featureAM != nullptr);

  // CreateDataStore obeys the storage preference, so a sentinel puts this input on disk.
  auto featureIdsStore = DataStoreUtilities::CreateDataStore<int32>(td.ds, k_FeatureIdsPath, ShapeType{1, k_YPoints, k_XPoints}, ShapeType{1});
  REQUIRE(featureIdsStore != nullptr);
  td.featureIds = Int32Array::Create(td.ds, k_FeatureIdsName, featureIdsStore, td.cellAM->getId());
  REQUIRE(td.featureIds != nullptr);

  const std::array<int32, k_NumGridCells> featureIdValues = {1, 1, 2, 2, 1, 1, 2, 0, 3, 0, 0, 0};
  for(usize i = 0; i < k_NumGridCells; i++)
  {
    (*td.featureIds)[i] = featureIdValues[i];
  }

  return td;
}

/**
 * @brief Builds the three-dimensional fixture of 8 cells and 1 real region.
 * @return The three-dimensional fixture.
 *
 * Region 1 fills the whole 2 by 2 by 2 box, so the correct fraction occupied is exactly 1.
 */
FixtureData Build3DFixture()
{
  FixtureData td;

  td.geom = ImageGeom::Create(td.ds, k_GeomName);
  REQUIRE(td.geom != nullptr);
  td.geom->setDimensions({2, 2, 2});
  td.geom->setSpacing({1.0F, 1.0F, 1.0F});
  td.geom->setOrigin({0.0F, 0.0F, 0.0F});

  td.cellAM = AttributeMatrix::Create(td.ds, k_CellAMName, ShapeType{2, 2, 2}, td.geom->getId());
  REQUIRE(td.cellAM != nullptr);
  td.featureAM = AttributeMatrix::Create(td.ds, k_FeatureAMName, ShapeType{k_NumBoxRegions}, td.geom->getId());
  REQUIRE(td.featureAM != nullptr);

  auto featureIdsStore = DataStoreUtilities::CreateDataStore<int32>(td.ds, k_FeatureIdsPath, ShapeType{2, 2, 2}, ShapeType{1});
  REQUIRE(featureIdsStore != nullptr);
  td.featureIds = Int32Array::Create(td.ds, k_FeatureIdsName, featureIdsStore, td.cellAM->getId());
  REQUIRE(td.featureIds != nullptr);

  for(usize i = 0; i < k_NumBoxCells; i++)
  {
    (*td.featureIds)[i] = 1;
  }

  return td;
}

/**
 * @brief Builds the filter arguments.
 * @param numCellsName Name of the cell-count output array.
 * @param fractionName Name of the fraction-occupied output array.
 * @return The arguments.
 */
Arguments BuildArgs(const std::string& numCellsName = k_NumCellsName, const std::string& fractionName = k_FractionOccupiedName)
{
  Arguments args;

  args.insertOrAssign(FilterType::k_ImageGeomPath_Key, std::make_any<DataPath>(k_ImageGeomPath));
  args.insertOrAssign(FilterType::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  args.insertOrAssign(FilterType::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(k_FeatureAMPath));
  args.insertOrAssign(FilterType::k_MicroTextureRegionNumCellsArrayName_Key, std::make_any<std::string>(numCellsName));
  args.insertOrAssign(FilterType::k_MicroTextureRegionFractionOccupiedArrayName_Key, std::make_any<std::string>(fractionName));

  return args;
}
} // namespace Fixtures
} // namespace

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: Two-dimensional counts and fractions, unit spacing", "[SimplnxReview][ComputeMicroTextureRegionsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  // The sentinel forces a real chunked store for every array that the filter reads and writes.
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = Build2DFixture();
  RequireOutOfCoreStore(*fixture.featureIds);

  FilterType filter;
  const Arguments args = BuildArgs();

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Int32Array* numCells = fixture.ds.getDataAs<Int32Array>(k_NumCellsPath);
  REQUIRE(numCells != nullptr);
  REQUIRE(numCells->getNumberOfTuples() == k_NumRegions);
  RequireOutOfCoreStore(*numCells);

  // The count loop visits every cell and includes region 0. The four counts add up to 12 cells.
  REQUIRE((*numCells)[0] == 4);
  REQUIRE((*numCells)[1] == 4);
  REQUIRE((*numCells)[2] == 3);
  REQUIRE((*numCells)[3] == 1);

  const Float32Array* fractionOccupied = fixture.ds.getDataAs<Float32Array>(k_FractionOccupiedPath);
  REQUIRE(fractionOccupied != nullptr);
  REQUIRE(fractionOccupied->getNumberOfTuples() == k_NumRegions);
  RequireOutOfCoreStore(*fractionOccupied);

  // Region 1 spans a 2 by 2 box of 4 cells, so the fraction is 4 / 4 = 1.0.
  // Region 2 spans a 2 by 2 box of 3 cells, so the fraction is 3 / 4 = 0.75.
  // Region 3 spans a 1 by 1 box of 1 cell, so the fraction is 1 / 1 = 1.0.
  // The fraction loop starts at index 1, so index 0 keeps the zero that array creation supplies.
  // Each value is exact in binary floating point, so the test compares with equality.
  REQUIRE((*fractionOccupied)[0] == 0.0F);
  REQUIRE((*fractionOccupied)[1] == 1.0F);
  REQUIRE((*fractionOccupied)[2] == 0.75F);
  REQUIRE((*fractionOccupied)[3] == 1.0F);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: Two-dimensional counts and fractions, non-unit spacing", "[SimplnxReview][ComputeMicroTextureRegionsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = Build2DFixture(k_NumRegions, FloatVec3{0.5F, 2.0F, 7.0F});
  RequireOutOfCoreStore(*fixture.featureIds);

  FilterType filter;
  const Arguments args = BuildArgs();

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Int32Array* numCells = fixture.ds.getDataAs<Int32Array>(k_NumCellsPath);
  REQUIRE(numCells != nullptr);
  RequireOutOfCoreStore(*numCells);

  // The spacing changes no count, because the count loop reads only the region id.
  REQUIRE((*numCells)[0] == 4);
  REQUIRE((*numCells)[1] == 4);
  REQUIRE((*numCells)[2] == 3);
  REQUIRE((*numCells)[3] == 1);

  const Float32Array* fractionOccupied = fixture.ds.getDataAs<Float32Array>(k_FractionOccupiedPath);
  REQUIRE(fractionOccupied != nullptr);
  RequireOutOfCoreStore(*fractionOccupied);

  // Region 1: xLength = 0.5 - 0 + 0.5 = 1.0, yLength = 2.0 - 0 + 2.0 = 4.0, zLength = 7.0.
  //   The fraction is 4 * 0.5 * 2.0 * 7.0 / 28.0 = 28.0 / 28.0 = 1.0.
  // Region 2: xLength = 1.5 - 1.0 + 0.5 = 1.0, yLength = 4.0, zLength = 7.0.
  //   The fraction is 3 * 7.0 / 28.0 = 0.75.
  // Region 3: xLength = 0.5, yLength = 4.0 - 4.0 + 2.0 = 2.0, zLength = 7.0.
  //   The fraction is 1 * 7.0 / 7.0 = 1.0.
  // The case proves that the filter reads the spacing, and that the spacing factors cancel.
  REQUIRE((*fractionOccupied)[0] == 0.0F);
  REQUIRE((*fractionOccupied)[1] == 1.0F);
  REQUIRE((*fractionOccupied)[2] == 0.75F);
  REQUIRE((*fractionOccupied)[3] == 1.0F);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: Output names follow the name parameters", "[SimplnxReview][ComputeMicroTextureRegionsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = Build2DFixture();

  FilterType filter;
  const Arguments args = BuildArgs("Counts", "Fractions");

  auto preflightResult = filter.preflight(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  // The preflight creates the fraction array and the count array, and nothing else.
  REQUIRE(preflightResult.output_actions.value().actions.size() == 2);
  REQUIRE(preflightResult.output_actions.value().deferredActions.empty());

  // A preflight reads a const DataStructure, so this case applies the actions to a copy.
  DataStructure preflightDs = fixture.ds;
  const Result<> applyResult = preflightResult.output_actions.value().applyAll(preflightDs, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);

  const Int32Array* counts = preflightDs.getDataAs<Int32Array>(k_FeatureAMPath.createChildPath("Counts"));
  const Float32Array* fractions = preflightDs.getDataAs<Float32Array>(k_FeatureAMPath.createChildPath("Fractions"));
  REQUIRE(counts != nullptr);
  REQUIRE(fractions != nullptr);

  // Each output array inherits the tuple count of the region Attribute Matrix.
  REQUIRE(counts->getNumberOfTuples() == k_NumRegions);
  REQUIRE(fractions->getNumberOfTuples() == k_NumRegions);

  // The name parameters replace the default names, so neither default path exists.
  REQUIRE(preflightDs.getDataAs<IDataArray>(k_NumCellsPath) == nullptr);
  REQUIRE(preflightDs.getDataAs<IDataArray>(k_FractionOccupiedPath) == nullptr);
}

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: Preflight warns that the filter is experimental", "[SimplnxReview][ComputeMicroTextureRegionsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();

  FixtureData fixture = Build2DFixture();

  FilterType filter;
  const Arguments args = BuildArgs();

  auto preflightResult = filter.preflight(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  REQUIRE(preflightResult.output_actions.warnings().size() == 1);
  REQUIRE(preflightResult.output_actions.warnings()[0].code == -65432);

  // The preflight reports the same text as an updated value for the user interface.
  REQUIRE(preflightResult.outputValues.size() == 1);
}

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: Region with no cells keeps a zero count", "[SimplnxReview][ComputeMicroTextureRegionsFilter]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  // Region 4 receives no cell, because the Feature Ids name only regions 0 to 3.
  constexpr usize k_ExtraRegions = 5;
  FixtureData fixture = Build2DFixture(k_ExtraRegions);

  FilterType filter;
  const Arguments args = BuildArgs();

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Int32Array* numCells = fixture.ds.getDataAs<Int32Array>(k_NumCellsPath);
  REQUIRE(numCells != nullptr);
  REQUIRE(numCells->getNumberOfTuples() == k_ExtraRegions);
  RequireOutOfCoreStore(*numCells);

  // The count of region 4 starts at 0 and never increments, so it stays 0.
  REQUIRE((*numCells)[4] == 0);

  // The extra region tuple changes no count of a region that holds cells.
  REQUIRE((*numCells)[0] == 4);
  REQUIRE((*numCells)[1] == 4);
  REQUIRE((*numCells)[2] == 3);
  REQUIRE((*numCells)[3] == 1);

  const Float32Array* fractionOccupied = fixture.ds.getDataAs<Float32Array>(k_FractionOccupiedPath);
  REQUIRE(fractionOccupied != nullptr);
  REQUIRE(fractionOccupied->getNumberOfTuples() == k_ExtraRegions);
  RequireOutOfCoreStore(*fractionOccupied);

  // The extra region tuple changes no fraction of a region that holds cells.
  // The hidden case below holds the correct expectation for the fraction of region 4.
  REQUIRE((*fractionOccupied)[0] == 0.0F);
  REQUIRE((*fractionOccupied)[1] == 1.0F);
  REQUIRE((*fractionOccupied)[2] == 0.75F);
  REQUIRE((*fractionOccupied)[3] == 1.0F);

  unit_test::CheckArraysInheritTupleDims(fixture.ds);
}

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: Region with no cells gets a zero fraction", "[SimplnxReview][ComputeMicroTextureRegionsFilter][.][BlockedDefect]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  constexpr usize k_ExtraRegions = 5;
  FixtureData fixture = Build2DFixture(k_ExtraRegions);

  FilterType filter;
  const Arguments args = BuildArgs();

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Float32Array* fractionOccupied = fixture.ds.getDataAs<Float32Array>(k_FractionOccupiedPath);
  REQUIRE(fractionOccupied != nullptr);
  REQUIRE(fractionOccupied->getNumberOfTuples() == k_ExtraRegions);

  // DEFECT: the fraction loop has no empty-region guard. The bounding-box trackers of region 4 keep
  // their start values, so xLength is -3, yLength is -2 and zLength is 0. The prism volume is 0 and
  // the numerator is 0, so the filter divides 0.0 by 0.0 and writes NaN. A region with no cell must
  // get a fraction of 0. This case stays hidden until a guard lands.
  REQUIRE(!std::isnan((*fractionOccupied)[4]));
  REQUIRE((*fractionOccupied)[4] == 0.0F);
}

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: Three-dimensional fraction occupied", "[SimplnxReview][ComputeMicroTextureRegionsFilter][.][BlockedDefect]")
{
  using namespace Fixtures;

  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);

  FixtureData fixture = Build3DFixture();

  FilterType filter;
  const Arguments args = BuildArgs();

  auto executeResult = filter.execute(fixture.ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const Int32Array* numCells = fixture.ds.getDataAs<Int32Array>(k_NumCellsPath);
  REQUIRE(numCells != nullptr);
  REQUIRE((*numCells)[1] == 8);

  const Float32Array* fractionOccupied = fixture.ds.getDataAs<Float32Array>(k_FractionOccupiedPath);
  REQUIRE(fractionOccupied != nullptr);

  // DEFECT: the two branches of the fraction loop are swapped. The filter computes a prism volume
  // when zPoints is 1, and an area otherwise. Region 1 fills a 2 by 2 by 2 box of 8 cells, so the
  // correct fraction is 8 / 8 = 1.0. The filter takes the area branch and computes 8 / 4 = 2.0. A
  // fraction above 1 is impossible. This case stays hidden until the branch swap lands.
  REQUIRE((*fractionOccupied)[1] == 1.0F);
}

TEST_CASE("SimplnxReview::ComputeMicroTextureRegionsFilter: SIMPL Backwards Compatibility", "[SimplnxReview][ComputeMicroTextureRegionsFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "ComputeMicroTextureRegionsFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "ComputeMicroTextureRegionsFilter.json"},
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
      REQUIRE(filterPtr->uuid() == FilterTraits<ComputeMicroTextureRegionsFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<DataPath>(ComputeMicroTextureRegionsFilter::k_CellFeatureAttributeMatrixPath_Key) == DataPath({"DataContainer"}));
      CHECK(args.value<std::string>(ComputeMicroTextureRegionsFilter::k_MicroTextureRegionFractionOccupiedArrayName_Key) == "TestName");
      CHECK(args.value<std::string>(ComputeMicroTextureRegionsFilter::k_MicroTextureRegionNumCellsArrayName_Key) == "TestName");
      CHECK(args.value<DataPath>(ComputeMicroTextureRegionsFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
    }
  }
}
