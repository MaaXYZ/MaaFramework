#include "Context.h"

#include <meojson/json.hpp>

#include "ActionTask.h"
#include "Component/ActionHelper.h"
#include "MaaFramework/MaaMsg.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Uuid.h"
#include "PipelineTask.h"
#include "RecognitionTask.h"
#include "Resource/PipelineChecker.h"
#include "Resource/PipelineDumper.h"
#include "Resource/PipelineParser.h"
#include "Tasker/Tasker.h"

MAA_TASK_NS_BEGIN

namespace
{
const PipelineData* find_node(const std::string& name, const PipelineDataMap& overrides, const PipelineDataMap& resource_nodes)
{
    if (auto it = overrides.find(name); it != overrides.end()) {
        return &it->second;
    }
    if (auto it = resource_nodes.find(name); it != resource_nodes.end()) {
        return &it->second;
    }
    return nullptr;
}
} // namespace

std::shared_ptr<Context> Context::create(MaaTaskId id, Tasker* tasker)
{
    LogDebug << VAR(id) << VAR_VOIDP(tasker);

    return std::make_shared<Context>(id, tasker, PrivateArg { });
}

std::shared_ptr<Context> Context::getptr()
{
    return shared_from_this();
}

std::shared_ptr<const Context> Context::getptr() const
{
    return shared_from_this();
}

std::shared_ptr<Context> Context::make_clone() const
{
    return std::make_shared<Context>(*this);
}

Context::Context(MaaTaskId id, Tasker* tasker, PrivateArg)
    : execution_task_id_(id)
    , task_id_(id)
    , tasker_(tasker)
    , task_state_(std::make_shared<TaskState>())
    , need_to_stop_(std::make_shared<std::atomic_bool>(false))
{
    LogDebug << VAR(id) << VAR_VOIDP(tasker);
}

Context::Context(const Context& other)
    : std::enable_shared_from_this<Context>(other)
    , execution_task_id_(other.execution_task_id_)
    , parent_task_id_(other.parent_task_id_)
    , parent_operation_(other.parent_operation_)
    , operation_(other.operation_)
    , task_id_(other.task_id_)
    , tasker_(other.tasker_)
    , image_override_(other.image_override_)
    , task_state_(other.task_state_)
    , need_to_stop_(other.need_to_stop_)
// don't copy clone_holder_
{
    std::lock_guard lock(other.pipeline_mutex_);
    pipeline_override_ = other.pipeline_override_;
    LogDebug << VAR(other.getptr());
}

Context::OperationScope::OperationScope(Context& context, std::string_view kind, MaaId id)
    : context_(context)
    , previous_(context.operation_)
{
    context_.operation_ = json::object { { "kind", std::string(kind) }, { "id", id } };
}

Context::OperationScope::~OperationScope()
{
    context_.operation_ = std::move(previous_);
}

void Context::begin_task(MaaTaskId id)
{
    if (execution_task_id_ != id) {
        parent_task_id_ = execution_task_id_;
        parent_operation_ = operation_;
    }
    execution_task_id_ = id;
    operation_ = json::object { { "kind", "task" }, { "id", id } };
}

const json::value& Context::operation() const
{
    return operation_;
}

void Context::notify(std::string_view message, json::value details)
{
    if (!tasker_) {
        return;
    }
    details["context_id"] = context_id_;
    details["parent_task_id"] = parent_task_id_;
    details["task_parent"] = parent_operation_;
    if (!details.contains("parent")) {
        details["parent"] = operation_;
    }
    tasker_->context_notify(this, message, details);
}

MaaTaskId Context::run_task(const std::string& entry, const json::value& pipeline_override)
{
    LogTrace << VAR(getptr()) << VAR(entry) << VAR(pipeline_override);

    if (!tasker_) {
        LogError << "tasker is null";
        return MaaInvalidId;
    }

    auto child_context = make_clone();
    PipelineTask subtask(entry, tasker_, child_context);
    bool ov = subtask.override_pipeline(pipeline_override);
    if (!ov) {
        LogError << "failed to override_pipeline" << VAR(entry) << VAR(pipeline_override);
        return MaaInvalidId;
    }

    auto& runtime_cache = tasker_->runtime_cache();

    // context 的子任务没有 Pending 状态，直接就是 Running
    runtime_cache.set_task_status(subtask.task_id(), subtask.entry(), MaaStatus_Running);

    json::value details { { "task_id", subtask.task_id() }, { "entry", entry }, { "parent", operation_ } };
    child_context->notify(MaaMsg_Context_Task_Starting, details);
    bool ret = subtask.run();
    runtime_cache.set_task_status(subtask.task_id(), entry, ret ? MaaStatus_Succeeded : MaaStatus_Failed);
    details["reason"] = subtask.termination_reason(ret);
    const bool cancelled = details.at("reason").as_string() == "cancelled";
    child_context->notify(
        cancelled ? MaaMsg_Context_Task_Cancelled : (ret ? MaaMsg_Context_Task_Succeeded : MaaMsg_Context_Task_Failed),
        details);

    return subtask.task_id();
}

MaaRecoId Context::run_recognition(const std::string& entry, const json::value& pipeline_override, const cv::Mat& image)
{
    LogTrace << VAR(getptr()) << VAR(entry) << VAR(pipeline_override);

    RecognitionTask subtask(image, entry, tasker_, make_clone());
    bool ov = subtask.override_pipeline(pipeline_override);
    if (!ov) {
        LogError << "failed to override_pipeline" << VAR(entry) << VAR(pipeline_override);
        return MaaInvalidId;
    }
    return subtask.run_impl();
}

MaaActId
    Context::run_action(const std::string& entry, const json::value& pipeline_override, const cv::Rect& box, const std::string& reco_detail)
{
    LogTrace << VAR(getptr()) << VAR(entry) << VAR(pipeline_override) << VAR(box) << VAR(reco_detail);

    ActionTask subtask(box, reco_detail, entry, tasker_, make_clone());
    bool ov = subtask.override_pipeline(pipeline_override);
    if (!ov) {
        LogError << "failed to override_pipeline" << VAR(entry) << VAR(pipeline_override);
        return MaaInvalidId;
    }
    return subtask.run_impl();
}

MaaRecoId Context::run_recognition_direct(const std::string& reco_type, const json::value& reco_param, const cv::Mat& image)
{
    LogTrace << VAR(getptr()) << VAR(reco_type) << VAR(reco_param);

    std::string entry = std::format("recognition/{}/{}", reco_type, make_uuid());

    json::value pipeline_override;
    pipeline_override[entry]["recognition"] = { { "type", reco_type }, { "param", reco_param } };

    return run_recognition(entry, pipeline_override, image);
}

MaaActId Context::run_action_direct(
    const std::string& action_type,
    const json::value& action_param,
    const cv::Rect& box,
    const std::string& reco_detail)
{
    LogTrace << VAR(getptr()) << VAR(action_type) << VAR(action_param) << VAR(box) << VAR(reco_detail);

    std::string entry = std::format("action/{}/{}", action_type, make_uuid());

    json::value pipeline_override;
    pipeline_override[entry]["action"] = { { "type", action_type }, { "param", action_param } };

    return run_action(entry, pipeline_override, box, reco_detail);
}

bool Context::wait_freezes(std::chrono::milliseconds time, const cv::Rect& box, const json::value& wait_freezes_param)
{
    LogTrace << VAR(getptr()) << VAR(time) << VAR(box) << VAR(wait_freezes_param);

    if (!tasker_) {
        LogError << "tasker is null";
        return false;
    }
    auto* resource = tasker_->resource();
    if (!resource) {
        LogError << "resource is null";
        return false;
    }

    // 从 DefaultPipelineMgr 获取默认值
    MAA_RES_NS::WaitFreezesParam default_param;
    {
        auto lock = resource->lock_resources();
        default_param = resource->default_pipeline().get_pipeline().pre_wait_freezes;
    }

    // 解析 wait_freezes_param
    MAA_RES_NS::WaitFreezesParam param;
    if (!MAA_RES_NS::PipelineParser::parse_wait_freezes_value(wait_freezes_param, param, default_param)) {
        LogError << "failed to parse wait_freezes_param" << VAR(wait_freezes_param);
        return false;
    }

    // 校验并合并 time：两者互斥
    if (time > std::chrono::milliseconds(0) && param.time > std::chrono::milliseconds(0)) {
        LogError << "time and wait_freezes_param.time are mutually exclusive, both are non-zero" << VAR(time) << VAR(param.time);
        return false;
    }
    if (time > std::chrono::milliseconds(0)) {
        param.time = time;
    }
    if (param.time <= std::chrono::milliseconds(0)) {
        LogError << "time is required but not provided" << VAR(time) << VAR(param.time);
        return false;
    }

    ActionHelper helper(this);
    return helper.wait_freezes(param, box, { .phase = "context" });
}

bool Context::override_pipeline(const json::value& pipeline_override)
{
    LogTrace << VAR(getptr()) << VAR(pipeline_override);

    if (pipeline_override.empty()) {
        return true;
    }

    if (!tasker_) {
        LogError << "tasker is null";
        return false;
    }
    auto* resource = tasker_->resource();
    if (!resource) {
        LogError << "resource not bound";
        return false;
    }
    std::lock_guard lock(pipeline_mutex_);
    auto resource_lock = resource->lock_resources();
    auto overrides = pipeline_override_;
    if (pipeline_override.is_object()) {
        if (!override_pipeline_once(pipeline_override.as_object(), overrides, *resource)) {
            return false;
        }
    }
    else if (pipeline_override.is_array()) {
        for (const auto& val : pipeline_override.as_array()) {
            if (!val.is_object()) {
                LogError << "input is not json array of object" << VAR(pipeline_override);
                return false;
            }
            if (!override_pipeline_once(val.as_object(), overrides, *resource)) {
                return false;
            }
        }
    }
    else {
        LogError << "input is invalid" << VAR(pipeline_override);
        return false;
    }

    return commit_pipeline_override(std::move(overrides), resource->pipeline_res().get_pipeline_data_map());
}

bool Context::override_next(const std::string& node_name, const std::vector<std::string>& next)
{
    LogTrace << VAR(getptr()) << VAR(node_name) << VAR(next);

    auto* resource = tasker_ ? tasker_->resource() : nullptr;
    if (!resource) {
        LogError << "resource not bound";
        return false;
    }
    std::lock_guard lock(pipeline_mutex_);
    auto resource_lock = resource->lock_resources();
    const auto& nodes = resource->pipeline_res().get_pipeline_data_map();
    const auto* previous = find_node(node_name, pipeline_override_, nodes);
    if (!previous) {
        LogError << "get_pipeline_data failed, task not exist" << VAR(node_name);
        return false;
    }

    auto node = *previous;
    if (!MAA_RES_NS::PipelineParser::parse_next(next, node.next)) {
        LogError << "failed to parse_next" << VAR(next);
        return false;
    }

    auto overrides = pipeline_override_;
    overrides.insert_or_assign(node_name, std::move(node));
    return commit_pipeline_override(std::move(overrides), nodes);
}

bool Context::override_image(const std::string& image_name, const cv::Mat& image)
{
    LogInfo << VAR(getptr()) << VAR(image_name) << VAR(image);

    image_override_.insert_or_assign(image_name, image);
    return true;
}

std::optional<json::object> Context::get_node_data(const std::string& node_name) const
{
    auto pp_opt = get_pipeline_data(node_name);
    if (!pp_opt) {
        return std::nullopt;
    }

    return MAA_RES_NS::PipelineDumper::dump(*pp_opt);
}

Context* Context::clone() const
{
    auto& ref = clone_holder_.emplace_back(make_clone());
    LogDebug << VAR(getptr()) << VAR(ref);

    return ref.get();
}

MaaTaskId Context::task_id() const
{
    return task_id_;
}

Tasker* Context::tasker() const
{
    return tasker_;
}

size_t Context::get_hit_count(const std::string& node_name) const
{
    auto it = task_state_->hit_count.find(node_name);
    if (it != task_state_->hit_count.end()) {
        return it->second;
    }
    return 0;
}

void Context::clear_hit_count(const std::string& node_name)
{
    task_state_->hit_count.erase(node_name);
}

void Context::set_anchor(const std::string& anchor_name, const std::string& node_name)
{
    LogDebug << VAR(anchor_name) << VAR(node_name);
    if (node_name.empty()) {
        task_state_->anchors.erase(anchor_name);
    }
    else {
        task_state_->anchors[anchor_name] = node_name;
    }
}

std::optional<std::string> Context::get_anchor(const std::string& anchor_name) const
{
    auto it = task_state_->anchors.find(anchor_name);
    if (it != task_state_->anchors.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::optional<PipelineData> Context::get_pipeline_data(const std::string& node_name) const
{
    std::lock_guard lock(pipeline_mutex_);
    auto override_it = pipeline_override_.find(node_name);
    if (override_it != pipeline_override_.end()) {
        LogDebug << "found in override" << VAR(node_name);
        return override_it->second;
    }

    if (!tasker_) {
        LogError << "tasker is null";
        return std::nullopt;
    }
    auto* resource = tasker_->resource();
    if (!resource) {
        LogError << "resource not bound";
        return std::nullopt;
    }

    auto resource_lock = resource->lock_resources();
    const auto& raw_pp_map = resource->pipeline_res().get_pipeline_data_map();
    auto raw_it = raw_pp_map.find(node_name);
    if (raw_it != raw_pp_map.end()) {
        return raw_it->second;
    }

    LogWarn << "task not found" << VAR(node_name);
    return std::nullopt;
}

std::optional<PipelineData> Context::get_pipeline_data(const MAA_RES_NS::NodeAttr& node_attr) const
{
    std::string node_name = node_attr.name;
    if (node_attr.anchor) {
        auto anchor_node = get_anchor(node_attr.name);
        if (!anchor_node) {
            LogDebug << "anchor not set" << VAR(node_attr.name);
            return std::nullopt;
        }
        node_name = *anchor_node;
    }
    return get_pipeline_data(node_name);
}

std::vector<cv::Mat> Context::get_images(const std::vector<std::string>& names)
{
    if (!tasker_) {
        LogError << "tasker is null";
        return { };
    }
    auto* resource = tasker_->resource();
    if (!resource) {
        LogError << "resource not bound";
        return { };
    }

    std::vector<cv::Mat> results;

    for (const std::string& name : names) {
        auto it = image_override_.find(name);
        if (it != image_override_.end()) {
            LogTrace << "image override" << VAR(name);
            results.emplace_back(it->second);
            continue;
        }

        auto imgs = resource->get_image(name);
        results.insert(results.end(), std::make_move_iterator(imgs.begin()), std::make_move_iterator(imgs.end()));
    }

    return results;
}

std::atomic_bool& Context::need_to_stop()
{
    return *need_to_stop_;
}

bool Context::check_hit_count(const PipelineData& data)
{
    size_t current_hit = get_hit_count(data.name);
    if (current_hit >= static_cast<size_t>(data.max_hit)) {
        LogDebug << "max_hit reached" << VAR(data.name) << VAR(current_hit) << VAR(data.max_hit);
        return false;
    }
    return true;
}

void Context::increment_hit_count(const std::string& node_name)
{
    task_state_->hit_count[node_name]++;
}

bool Context::override_pipeline_once(const json::object& input, PipelineDataMap& overrides, const MAA_RES_NS::ResourceMgr& resource)
{
    const auto& default_mgr = resource.default_pipeline();
    const auto& nodes = resource.pipeline_res().get_pipeline_data_map();
    for (const auto& [name, value] : input) {
        const auto* previous = find_node(name, overrides, nodes);
        PipelineData result;
        if (!MAA_RES_NS::PipelineParser::parse_node(name, value, result, previous ? *previous : default_mgr.get_pipeline(), default_mgr)) {
            LogError << "parse_task failed" << VAR(name) << VAR(value);
            return false;
        }
        overrides.insert_or_assign(name, std::move(result));
    }
    return true;
}

bool Context::commit_pipeline_override(PipelineDataMap overrides, const PipelineDataMap& resource_nodes)
{
    auto all = resource_nodes;
    for (const auto& [name, node] : overrides) {
        all.insert_or_assign(name, node);
    }
    if (!MAA_RES_NS::PipelineChecker::check_all_validity(all)) {
        return false;
    }
    pipeline_override_.swap(overrides);
    return true;
}

MAA_TASK_NS_END
