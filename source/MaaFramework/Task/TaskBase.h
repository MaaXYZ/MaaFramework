#pragma once

#include <atomic>
#include <string_view>

#include <meojson/json.hpp>

#include "Common/Conf.h"
#include "Common/MaaTypes.h"
#include "Context.h"
#include "Controller/ControllerAgent.h"
#include "Resource/PipelineTypes.h"
#include "Resource/ResourceMgr.h"
#include "Tasker/RuntimeCache.h"
#include "Tasker/Tasker.h"
#include "Vision/OCRTypes.h"

MAA_VISION_NS_BEGIN
struct NeuralNetworkCache;
MAA_VISION_NS_END

MAA_TASK_NS_BEGIN

class TaskBase : public NonCopyable
{
public:
    TaskBase(std::string entry, Tasker* tasker, std::shared_ptr<Context> context = nullptr);
    virtual ~TaskBase() = default;

public:
    virtual bool run() { return true; }

    virtual bool is_stop_request() const { return false; }

    virtual void post_stop() { context_->need_to_stop() = true; }

public:
    bool override_pipeline(const json::value& pipeline_override);

    Tasker* tasker() const;
    MaaTaskId task_id() const;
    const std::string& entry() const;
    static MaaNodeId generate_node_id();
    std::string termination_reason(bool succeeded) const;

protected:
    MAA_RES_NS::ResourceMgr* resource();
    MAA_CTRL_NS::ControllerAgent* controller();

    RecoResult run_recognition(
        const cv::Mat& image,
        const PipelineData& data,
        std::optional<std::string> anchor_name = std::nullopt,
        std::shared_ptr<MAA_VISION_NS::OCRCache> ocr_cache = nullptr,
        std::shared_ptr<MAA_VISION_NS::NeuralNetworkCache> nn_cache = nullptr);
    ActionResult run_action(const RecoResult& reco, const PipelineData& data);
    cv::Mat screencap();
    void set_node_detail(MaaNodeId node_id, NodeDetail detail);

    void wait_freezes(
        const MAA_RES_NS::WaitFreezesParam& param,
        const cv::Rect& box,
        const std::string& name,
        std::string_view phase,
        const json::value& focus);
    void sleep(std::chrono::milliseconds ms) const;

    bool externally_stopped() const { return context_->need_to_stop() && tasker_->stopping(); }

    bool debug_mode() const;
    void notify(std::string_view msg, const json::value detail);

protected:
    const MaaTaskId task_id_ = ++s_global_task_id;
    Tasker* tasker_ = nullptr;

    const std::string entry_;
    std::string cur_node_;

    std::shared_ptr<Context> context_ = nullptr;
    std::string failure_reason_ = "unknown";

private:
    inline static std::atomic<MaaTaskId> s_global_task_id = kTaskIdBase;
    inline static std::atomic<MaaNodeId> s_global_node_id = kNodeIdBase;
};

MAA_TASK_NS_END
