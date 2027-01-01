#include <catch2/catch.hpp>

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/DataObjectNameParameter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "SimplnxReview/Filters/MergeColoniesFilter.hpp"
#include "SimplnxReview/SimplnxReview_test_dirs.hpp"

#include <fstream>

using namespace nx::core;

TEST_CASE("SimplnxReview::MergeColoniesFilter: Valid Filter Execution", "[SimplnxReview][MergeColoniesFilter]")
{
  // Instantiate the filter, a DataStructure object and an Arguments Object
  MergeColoniesFilter filter;
  DataStructure dataStructure;
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(MergeColoniesFilter::k_UseNonContiguousNeighbors_Key, std::make_any<bool>(false));
  args.insertOrAssign(MergeColoniesFilter::k_NonContiguousNeighborListArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_ContiguousNeighborListArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_AxisTolerance_Key, std::make_any<float32>(1.23345f));
  args.insertOrAssign(MergeColoniesFilter::k_AngleTolerance_Key, std::make_any<float32>(1.23345f));
  args.insertOrAssign(MergeColoniesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_CellParentIdsArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(""));
  args.insertOrAssign(MergeColoniesFilter::k_NewCellFeatureAttributeMatrixName_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(MergeColoniesFilter::k_FeatureParentIdsArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(""));
  args.insertOrAssign(MergeColoniesFilter::k_ActiveArrayName_Key, std::make_any<DataObjectNameParameter::ValueType>(""));
}

TEST_CASE("SimplnxReview::MergeColoniesFilter: Preserve input shapes in parent ID actions", "[SimplnxReview][MergeColoniesFilter]")
{
  DataStructure data;
  const CreateArrayAction phases(DataType::int32, TupleShapeType::ExecutionDependent(), ShapeType{1}, DataPath({"Feature Phases"}));
  const auto appliedPhases = phases.apply(data, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(appliedPhases);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Ids", {2, 3}, {1}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Phases", {2, 3}, {1}) != nullptr);
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Quats", {3}, {4}) != nullptr);
  REQUIRE(UInt32ArrayType::CreateWithStore<DataStore<uint32>>(data, "Structures", {2}, {1}) != nullptr);
  REQUIRE(NeighborList<int32>::Create(data, "Neighbors", ShapeType{3}) != nullptr);

  Arguments args;
  args.insertOrAssign(MergeColoniesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Feature Phases"})));
  args.insertOrAssign(MergeColoniesFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Ids"})));
  args.insertOrAssign(MergeColoniesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Phases"})));
  args.insertOrAssign(MergeColoniesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Quats"})));
  args.insertOrAssign(MergeColoniesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Structures"})));
  args.insertOrAssign(MergeColoniesFilter::k_ContiguousNeighborListArrayPath_Key, std::make_any<DataPath>(DataPath({"Neighbors"})));
  args.insertOrAssign(MergeColoniesFilter::k_NewCellFeatureAttributeMatrixName_Key, std::make_any<DataPath>(DataPath({"Parents"})));

  const auto preflight = MergeColoniesFilter{}.preflight(data, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto& actions = preflight.output_actions.value().actions;
  REQUIRE(actions.size() == 4);
  const auto* activePtr = dynamic_cast<const CreateArrayAction*>(actions[1].get());
  const auto* featurePtr = dynamic_cast<const CreateArrayAction*>(actions[2].get());
  const auto* cellPtr = dynamic_cast<const CreateArrayAction*>(actions[3].get());
  REQUIRE(activePtr != nullptr);
  REQUIRE(featurePtr != nullptr);
  REQUIRE(cellPtr != nullptr);
  CHECK_FALSE(activePtr->dims().getNumberOfTuples().has_value());
  const auto applied = preflight.output_actions.value().applyAll(data, IDataAction::Mode::Preflight);
  SIMPLNX_RESULT_REQUIRE_VALID(applied);
  CHECK_FALSE(unit_test::GetRequiredData<AttributeMatrix>(data, DataPath({"Parents"})).getNumberOfTuples().has_value());
  CHECK_FALSE(featurePtr->dims().getNumberOfTuples().has_value());
  CHECK(cellPtr->dims().compareShape(TupleShapeType({2, 3})) == ShapeComparison::Equal);
}

TEST_CASE("SimplnxReview::MergeColoniesFilter: SIMPL Backwards Compatibility", "[SimplnxReview][MergeColoniesFilter][BackwardsCompatibility]")
{
  auto app = Application::GetOrCreateInstance();
  unit_test::LoadPlugins();
  auto* filterListPtr = app->getFilterList();

  const fs::path conversionDir = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion";

  const std::vector<std::pair<std::string, fs::path>> fixtures = {
      {"SIMPL 6.5 (UUID)", conversionDir / "6_5" / "MergeColoniesFilter.json"},
      {"SIMPL 6.4 (Filter_Name)", conversionDir / "6_4" / "MergeColoniesFilter.json"},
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
      REQUIRE(filterPtr->uuid() == FilterTraits<MergeColoniesFilter>::uuid);

      CHECK(pipelineFilterPtr->getComments().empty());

      const Arguments args = pipelineFilterPtr->getArguments();
      CHECK(args.value<std::string>(MergeColoniesFilter::k_ActiveArrayName_Key) == "TestName");
      CHECK(args.value<float32>(MergeColoniesFilter::k_AngleTolerance_Key) == 2.5f);
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_AvgQuatsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<float32>(MergeColoniesFilter::k_AxisTolerance_Key) == 2.5f);
      CHECK(args.value<std::string>(MergeColoniesFilter::k_CellParentIdsArrayName_Key) == "TestName");
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_CellPhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_ContiguousNeighborListArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_CrystalStructuresArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_FeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<std::string>(MergeColoniesFilter::k_FeatureParentIdsArrayName_Key) == "TestName");
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_FeaturePhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      // AMPathBuilderFilterParameterConverter - verified by successful pipeline loading
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_NewCellFeatureAttributeMatrixName_Key) == DataPath({"DataContainer", "TestName"}));
      CHECK(args.value<DataPath>(MergeColoniesFilter::k_NonContiguousNeighborListArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
      CHECK(args.value<bool>(MergeColoniesFilter::k_UseNonContiguousNeighbors_Key) == true);
    }
  }
}

TEST_CASE("SimplnxReview::MergeColoniesFilter: no groups retains the grouping error", "[SimplnxReview][MergeColoniesFilter]")
{
  DataStructure data;
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Feature Phases", {1}, {1}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Ids", {1}, {1}) != nullptr);
  REQUIRE(Int32ArrayType::CreateWithStore<DataStore<int32>>(data, "Phases", {1}, {1}) != nullptr);
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(data, "Quats", {1}, {4}) != nullptr);
  REQUIRE(UInt32ArrayType::CreateWithStore<DataStore<uint32>>(data, "Structures", {1}, {1}) != nullptr);
  REQUIRE(NeighborList<int32>::Create(data, "Neighbors", ShapeType{1}) != nullptr);
  MergeColoniesFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(MergeColoniesFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Feature Phases"})));
  args.insertOrAssign(MergeColoniesFilter::k_FeatureIdsArrayPath_Key, std::make_any<DataPath>(DataPath({"Ids"})));
  args.insertOrAssign(MergeColoniesFilter::k_CellPhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Phases"})));
  args.insertOrAssign(MergeColoniesFilter::k_AvgQuatsArrayPath_Key, std::make_any<DataPath>(DataPath({"Quats"})));
  args.insertOrAssign(MergeColoniesFilter::k_CrystalStructuresArrayPath_Key, std::make_any<DataPath>(DataPath({"Structures"})));
  args.insertOrAssign(MergeColoniesFilter::k_ContiguousNeighborListArrayPath_Key, std::make_any<DataPath>(DataPath({"Neighbors"})));
  args.insertOrAssign(MergeColoniesFilter::k_UseNonContiguousNeighbors_Key, std::make_any<bool>(true));
  args.insertOrAssign(MergeColoniesFilter::k_NonContiguousNeighborListArrayPath_Key, std::make_any<DataPath>(DataPath({"Neighbors"})));
  args.insertOrAssign(MergeColoniesFilter::k_NewCellFeatureAttributeMatrixName_Key, std::make_any<DataPath>(DataPath({"Parents"})));
  const auto executed = filter.execute(data, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executed.result);
  REQUIRE_FALSE(executed.result.errors().empty());
  CHECK(executed.result.errors().front().code == -87000);
  const auto& parents = unit_test::GetRequiredData<AttributeMatrix>(data, DataPath({"Parents"}));
  CHECK(RequireTupleCount(parents.getNumberOfTuples()) == 1);
  const auto& active = unit_test::GetRequiredData<BoolArrayType>(data, DataPath({"Parents", "Active Features"}));
  CHECK(active.getTupleShape().compareShape(parents.getShape()) == ShapeComparison::Equal);
}
