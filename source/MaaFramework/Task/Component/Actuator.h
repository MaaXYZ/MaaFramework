#pragma once

#include <atomic>
#include <optional>

#include <meojson/json.hpp>

#include "Common/Conf.h"
#include "Common/MaaTypes.h"
#include "Common/TaskResultTypes.h"
#include "Controller/ControllerAgent.h"
#include "Resource/PipelineTypes.h"
#include "Task/Component/ActionHelper.h"
#include "Task/Context.h"
#include "Tasker/Tasker.h"

MAA_TASK_NS_BEGIN

class Actuator : public NonCopyable
{
public:
    using PreTaskBoxes = std::map<std::string, cv::Rect>;

public:
    Actuator(Tasker* tasker, Context& context);

    ActionResult run(const cv::Rect& reco_hit, MaaRecoId reco_id, const PipelineData& pipeline_data, const std::string& entry);

    MaaActId get_id() const { return action_id_; }

private:
    inline static std::atomic<MaaActId> s_global_action_id = kActIdBase;

private:
    ActionResult click(const MAA_RES_NS::Action::ClickParam& param, const cv::Rect& box, const std::string& name);
    ActionResult long_press(const MAA_RES_NS::Action::LongPressParam& param, const cv::Rect& box, const std::string& name);
    ActionResult swipe(const MAA_RES_NS::Action::SwipeParam& param, const cv::Rect& box, const std::string& name);
    ActionResult multi_swipe(const MAA_RES_NS::Action::MultiSwipeParam& param, const cv::Rect& box, const std::string& name);
    ActionResult touch_down(const MAA_RES_NS::Action::TouchParam& param, const cv::Rect& box, const std::string& name);
    ActionResult touch_move(const MAA_RES_NS::Action::TouchParam& param, const cv::Rect& box, const std::string& name);
    ActionResult touch_up(const MAA_RES_NS::Action::TouchUpParam& param, const std::string& name);
    ActionResult click_key(const MAA_RES_NS::Action::ClickKeyParam& param, const std::string& name);
    ActionResult long_press_key(const MAA_RES_NS::Action::LongPressKeyParam& param, const std::string& name);
    ActionResult key_down(const MAA_RES_NS::Action::KeyParam& param, const std::string& name);
    ActionResult key_up(const MAA_RES_NS::Action::KeyParam& param, const std::string& name);
    ActionResult input_text(const MAA_RES_NS::Action::InputTextParam& param, const std::string& name);
    ActionResult scroll(const MAA_RES_NS::Action::ScrollParam& param, const cv::Rect& box, const std::string& name);
    ActionResult shell(const MAA_RES_NS::Action::ShellParam& param, const std::string& name);
    ActionResult screencap(const MAA_RES_NS::Action::ScreencapParam& param, const std::string& name);

    ActionResult bind_target(const MAA_RES_NS::Action::BindTargetParam& param, const std::string& name);
    ActionResult start_app(const MAA_RES_NS::Action::AppParam& param, const std::string& name);
    ActionResult stop_app(const MAA_RES_NS::Action::AppParam& param, const std::string& name);

    ActionResult
        command(const MAA_RES_NS::Action::CommandParam& param, const cv::Rect& box, const std::string& name, const std::string& entry);
    ActionResult
        custom_action(const MAA_RES_NS::Action::CustomParam& param, const cv::Rect& box, MaaRecoId reco_id, const std::string& name);
    ActionResult do_nothing(const std::string& name);
    ActionResult stop_task(const std::string& name);

private:
    std::optional<MAA_CTRL_NS::SwipeParam>
        resolve_swipe(const MAA_RES_NS::Action::SwipeParam& param, const cv::Rect& box, const std::string& name);
    MAA_CTRL_NS::ControllerAgent* controller();

private:
    Tasker* tasker_ = nullptr;
    Context& context_;
    const MaaActId action_id_ = ++s_global_action_id;

    ActionHelper helper_;
};

MAA_TASK_NS_END
