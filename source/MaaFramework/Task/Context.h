#pragma once

#include <atomic>
#include <memory>
#include <meojson/json.hpp>

#include "Common/Conf.h"
#include "Common/MaaTypes.h"
#include "MaaFramework/MaaDef.h"
#include "Resource/PipelineTypes.h"
#include "Tasker/Tasker.h"

MAA_TASK_NS_BEGIN

struct TaskState
{
    std::atomic_bool cancelled = false;
    std::atomic_bool finished = false;
    std::unordered_map<std::string, size_t> hit_count;
    std::unordered_map<std::string, std::string> anchors;
};

class Context
    : public MaaContext
    , public std::enable_shared_from_this<Context>
{
private:
    struct PrivateArg
    {
    };

public:
    static std::shared_ptr<Context> create(MaaTaskId id, Tasker* tasker);
    std::shared_ptr<Context> getptr();
    std::shared_ptr<const Context> getptr() const;
    std::shared_ptr<Context> make_clone() const;

    Context(MaaTaskId id, Tasker* tasker, PrivateArg);
    Context(const Context& other);
    Context(Context&& other) = default;

    virtual ~Context() override = default;

public: // from MaaContextAPI
    virtual MaaTaskId run_task(const std::string& entry, const json::value& pipeline_override) override;
    virtual MaaRecoId run_recognition(const std::string& entry, const json::value& pipeline_override, const cv::Mat& image) override;
    virtual MaaActId
        run_action(const std::string& entry, const json::value& pipeline_override, const cv::Rect& box, const std::string& reco_detail)
            override;
    virtual MaaRecoId run_recognition_direct(const std::string& reco_type, const json::value& reco_param, const cv::Mat& image) override;
    virtual MaaActId run_action_direct(
        const std::string& action_type,
        const json::value& action_param,
        const cv::Rect& box,
        const std::string& reco_detail) override;
    virtual bool wait_freezes(std::chrono::milliseconds time, const cv::Rect& box, const json::value& wait_freezes_param) override;
    virtual bool override_pipeline(const json::value& pipeline_override) override;
    virtual bool override_next(const std::string& node_name, const std::vector<std::string>& next) override;
    virtual bool override_image(const std::string& image_name, const cv::Mat& image) override;
    virtual std::optional<json::object> get_node_data(const std::string& node_name) const override;
    virtual Context* clone() const override;
    virtual MaaTaskId task_id() const override;
    virtual Tasker* tasker() const override;
    virtual size_t get_hit_count(const std::string& node_name) const override;
    virtual void clear_hit_count(const std::string& node_name) override;
    virtual void set_anchor(const std::string& anchor_name, const std::string& node_name) override;
    virtual std::optional<std::string> get_anchor(const std::string& anchor_name) const override;

public:
    class OperationScope
    {
    public:
        OperationScope(Context& context, std::string_view kind, MaaId id);
        ~OperationScope();
        OperationScope(const OperationScope&) = delete;
        OperationScope& operator=(const OperationScope&) = delete;

    private:
        Context& context_;
        json::value previous_;
    };

    void begin_task(MaaTaskId id);

    MaaTaskId execution_task_id() const { return execution_task_id_; }

    const json::value& operation() const;
    void notify(std::string_view message, json::value details);

    std::optional<PipelineData> get_pipeline_data(const std::string& node_name) const;
    std::optional<PipelineData> get_pipeline_data(const MAA_RES_NS::NodeAttr& node_attr) const;
    std::vector<cv::Mat> get_images(const std::vector<std::string>& names);

    void cancel() { task_state_->cancelled = true; }
    void finish() { task_state_->finished = true; }
    bool cancelled() const { return task_state_->cancelled; }
    bool need_to_stop() const { return cancelled() || task_state_->finished; }
    bool check_hit_count(const PipelineData& data);
    void increment_hit_count(const std::string& node_name);

private:
    bool override_pipeline_once(const json::object& pipeline_override, const MAA_RES_NS::DefaultPipelineMgr& default_mgr);
    bool check_pipeline() const;

    inline static std::atomic<MaaId> next_context_id_ = 0;
    const MaaId context_id_ = ++next_context_id_;
    MaaTaskId execution_task_id_ = 0;
    MaaTaskId parent_task_id_ = 0;
    json::value parent_operation_;
    json::value operation_;
    MaaTaskId task_id_ = 0;
    Tasker* tasker_ = nullptr;

    // context level
    PipelineDataMap pipeline_override_;
    std::unordered_map<std::string, cv::Mat> image_override_;

    // task level
    std::shared_ptr<TaskState> task_state_ = nullptr;

private:
    mutable std::vector<std::shared_ptr<Context>> clone_holder_;
};

MAA_TASK_NS_END
