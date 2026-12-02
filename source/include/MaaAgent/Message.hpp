#pragma once

#include <array>
#include <string>
#include <variant>
#include <vector>

#include <meojson/json.hpp>

#include "Common/Conf.h"

MAA_AGENT_NS_BEGIN

// Request: client -> server
// ReverseRequest: server -> client

using MessageTypePlaceholder = int;
inline static constexpr int kProtocolVersion = 9;

struct StartUpRequest
{
    std::string version = MAA_VERSION;
    int protocol = kProtocolVersion;

    bool supports_typed_controllers = false;

    MessageTypePlaceholder _StartUpRequest = 1;
    MEO_JSONIZATION(version, protocol, MEO_OPT supports_typed_controllers, _StartUpRequest);
};

struct StartUpResponse
{
    std::string version = MAA_VERSION;
    int protocol = kProtocolVersion;
    std::vector<std::string> actions;
    std::vector<std::string> recognitions;

    std::vector<std::string> controllers;
    std::string controller_endpoint;

    MessageTypePlaceholder _StartUpResponse = 1;
    MEO_JSONIZATION(version, protocol, actions, recognitions, MEO_OPT controllers, MEO_OPT controller_endpoint, _StartUpResponse);
};

struct ShutDownRequest
{
    MessageTypePlaceholder _ShutDownRequest = 1;
    MEO_JSONIZATION(_ShutDownRequest);
};

struct ShutDownResponse
{
    MessageTypePlaceholder _ShutDownResponse = 1;
    MEO_JSONIZATION(_ShutDownResponse);
};

struct CustomRecognitionRequest
{
    std::string context_id;
    int64_t task_id = 0;
    std::string node_name;
    std::string custom_recognition_name;
    std::string custom_recognition_param;
    std::string image;
    std::array<int32_t, 4> roi { };

    MessageTypePlaceholder _CustomRecognitionRequest = 1;
    MEO_JSONIZATION(
        context_id,
        task_id,
        node_name,
        custom_recognition_name,
        custom_recognition_param,
        image,
        roi,
        _CustomRecognitionRequest);
};

struct CustomRecognitionResponse
{
    bool ret = false;
    std::array<int32_t, 4> out_box { };
    std::string out_detail;

    MessageTypePlaceholder _CustomRecognitionResponse = 1;
    MEO_JSONIZATION(ret, out_box, out_detail, _CustomRecognitionResponse);
};

struct CustomActionRequest
{
    std::string context_id;
    int64_t task_id = 0;
    std::string node_name;
    std::string custom_action_name;
    std::string custom_action_param;
    int64_t reco_id = 0;
    std::array<int32_t, 4> box { };

    MessageTypePlaceholder _CustomActionRequest = 1;
    MEO_JSONIZATION(context_id, task_id, node_name, custom_action_name, custom_action_param, reco_id, box, _CustomActionRequest);
};

struct CustomActionResponse
{
    bool ret = false;

    MessageTypePlaceholder _CustomActionResponse = 1;
    MEO_JSONIZATION(ret, _CustomActionResponse);
};

// Controller callbacks use their own PAIR channel. An action on the primary channel may
// synchronously wait for the controller worker to call back into the same Agent.
struct CustomControllerRequest
{
    enum class Command
    {
        Connect,
        Connected,
        RequestUuid,
        GetFeatures,
        Screencap,
        Inactive,
        GetInfo,
    };

    struct StartApp
    {
        std::string intent;

        MessageTypePlaceholder _StartApp = 1;
        MEO_JSONIZATION(intent, _StartApp);
    };

    struct StopApp
    {
        std::string intent;

        MessageTypePlaceholder _StopApp = 1;
        MEO_JSONIZATION(intent, _StopApp);
    };

    struct Click
    {
        int32_t x = 0;
        int32_t y = 0;

        MessageTypePlaceholder _Click = 1;
        MEO_JSONIZATION(x, y, _Click);
    };

    struct Swipe
    {
        int32_t x1 = 0;
        int32_t y1 = 0;
        int32_t x2 = 0;
        int32_t y2 = 0;
        int32_t duration = 0;

        MessageTypePlaceholder _Swipe = 1;
        MEO_JSONIZATION(x1, y1, x2, y2, duration, _Swipe);
    };

    struct TouchDown
    {
        int32_t contact = 0;
        int32_t x = 0;
        int32_t y = 0;
        int32_t pressure = 0;

        MessageTypePlaceholder _TouchDown = 1;
        MEO_JSONIZATION(contact, x, y, pressure, _TouchDown);
    };

    struct TouchMove
    {
        int32_t contact = 0;
        int32_t x = 0;
        int32_t y = 0;
        int32_t pressure = 0;

        MessageTypePlaceholder _TouchMove = 1;
        MEO_JSONIZATION(contact, x, y, pressure, _TouchMove);
    };

    struct TouchUp
    {
        int32_t contact = 0;

        MessageTypePlaceholder _TouchUp = 1;
        MEO_JSONIZATION(contact, _TouchUp);
    };

    struct ClickKey
    {
        int32_t keycode = 0;

        MessageTypePlaceholder _ClickKey = 1;
        MEO_JSONIZATION(keycode, _ClickKey);
    };

    struct InputText
    {
        std::string text;

        MessageTypePlaceholder _InputText = 1;
        MEO_JSONIZATION(text, _InputText);
    };

    struct KeyDown
    {
        int32_t keycode = 0;

        MessageTypePlaceholder _KeyDown = 1;
        MEO_JSONIZATION(keycode, _KeyDown);
    };

    struct KeyUp
    {
        int32_t keycode = 0;

        MessageTypePlaceholder _KeyUp = 1;
        MEO_JSONIZATION(keycode, _KeyUp);
    };

    struct Scroll
    {
        int32_t dx = 0;
        int32_t dy = 0;

        MessageTypePlaceholder _Scroll = 1;
        MEO_JSONIZATION(dx, dy, _Scroll);
    };

    struct RelativeMove
    {
        int32_t dx = 0;
        int32_t dy = 0;

        MessageTypePlaceholder _RelativeMove = 1;
        MEO_JSONIZATION(dx, dy, _RelativeMove);
    };

    struct Shell
    {
        std::string cmd;
        int64_t timeout = 0;

        MessageTypePlaceholder _Shell = 1;
        MEO_JSONIZATION(cmd, timeout, _Shell);
    };

    using Operation = std::variant<
        Command,
        StartApp,
        StopApp,
        Click,
        Swipe,
        TouchDown,
        TouchMove,
        TouchUp,
        ClickKey,
        InputText,
        KeyDown,
        KeyUp,
        Scroll,
        RelativeMove,
        Shell>;

    std::string name;
    Operation operation;

    bool is_getter() const
    {
        const auto* command = std::get_if<Command>(&operation);
        return command && (*command == Command::Connected || *command == Command::RequestUuid || *command == Command::GetInfo);
    }

    MessageTypePlaceholder _CustomControllerRequest = 1;
    MEO_JSONIZATION(name, operation, _CustomControllerRequest);
};

struct CustomControllerResponse
{
    bool success = false;
    uint64_t features = 0;
    std::string text;
    std::string image;

    bool use_device_channel = false;
    MessageTypePlaceholder _CustomControllerResponse = 1;
    MEO_JSONIZATION(success, features, text, image, use_device_channel, _CustomControllerResponse);
};

struct ResourceEventRequest
{
    std::string resource_id;
    std::string message;
    json::value details;

    MessageTypePlaceholder _ResourceEventRequest = 1;
    MEO_JSONIZATION(resource_id, message, details, _ResourceEventRequest);
};

struct ResourceEventResponse
{
    MessageTypePlaceholder _ResourceEventResponse = 1;
    MEO_JSONIZATION(_ResourceEventResponse);
};

struct ControllerEventRequest
{
    std::string controller_id;
    std::string message;
    json::value details;

    MessageTypePlaceholder _ControllerEventRequest = 1;
    MEO_JSONIZATION(controller_id, message, details, _ControllerEventRequest);
};

struct ControllerEventResponse
{
    MessageTypePlaceholder _ControllerEventResponse = 1;
    MEO_JSONIZATION(_ControllerEventResponse);
};

struct TaskerEventRequest
{
    std::string tasker_id;
    std::string message;
    json::value details;

    MessageTypePlaceholder _TaskerEventRequest = 1;
    MEO_JSONIZATION(tasker_id, message, details, _TaskerEventRequest);
};

struct TaskerEventResponse
{
    MessageTypePlaceholder _TaskerEventResponse = 1;
    MEO_JSONIZATION(_TaskerEventResponse);
};

struct ContextEventRequest
{
    std::string context_id;
    std::string message;
    json::value details;

    MessageTypePlaceholder _ContextEventRequest = 1;
    MEO_JSONIZATION(context_id, message, details, _ContextEventRequest);
};

struct ContextEventResponse
{
    MessageTypePlaceholder _ContextEventResponse = 1;
    MEO_JSONIZATION(_ContextEventResponse);
};

struct ContextRunTaskReverseRequest
{
    std::string context_id;
    std::string entry;
    json::value pipeline_override;

    MessageTypePlaceholder _ContextRunTaskReverseRequest = 1;
    MEO_JSONIZATION(context_id, entry, pipeline_override, _ContextRunTaskReverseRequest);
};

struct ContextRunTaskReverseResponse
{
    int64_t task_id = 0;

    MessageTypePlaceholder _ContextRunTaskReverseResponse = 1;
    MEO_JSONIZATION(task_id, _ContextRunTaskReverseResponse);
};

struct ContextRunRecognitionReverseRequest
{
    std::string context_id;
    std::string entry;
    json::value pipeline_override;
    std::string image;

    MessageTypePlaceholder _ContextRunRecognitionReverseRequest = 1;
    MEO_JSONIZATION(context_id, entry, pipeline_override, image, _ContextRunRecognitionReverseRequest);
};

struct ContextRunRecognitionReverseResponse
{
    int64_t reco_id = 0;

    MessageTypePlaceholder _ContextRunRecognitionReverseResponse = 1;
    MEO_JSONIZATION(reco_id, _ContextRunRecognitionReverseResponse);
};

struct ContextRunActionReverseRequest
{
    std::string context_id;
    std::string entry;
    json::value pipeline_override;
    std::array<int, 4> box { };
    std::string reco_detail;

    MessageTypePlaceholder _ContextRunActionReverseRequest = 1;
    MEO_JSONIZATION(context_id, entry, pipeline_override, box, reco_detail, _ContextRunActionReverseRequest);
};

struct ContextRunActionReverseResponse
{
    int64_t action_id = 0;

    MessageTypePlaceholder _ContextRunActionReverseResponse = 1;
    MEO_JSONIZATION(action_id, _ContextRunActionReverseResponse);
};

struct ContextRunRecognitionDirectReverseRequest
{
    std::string context_id;
    std::string reco_type;
    json::value reco_param;
    std::string image;

    MessageTypePlaceholder _ContextRunRecognitionDirectReverseRequest = 1;
    MEO_JSONIZATION(context_id, reco_type, reco_param, image, _ContextRunRecognitionDirectReverseRequest);
};

struct ContextRunRecognitionDirectReverseResponse
{
    int64_t reco_id = 0;

    MessageTypePlaceholder _ContextRunRecognitionDirectReverseResponse = 1;
    MEO_JSONIZATION(reco_id, _ContextRunRecognitionDirectReverseResponse);
};

struct ContextRunActionDirectReverseRequest
{
    std::string context_id;
    std::string action_type;
    json::value action_param;
    std::array<int, 4> box { };
    std::string reco_detail;

    MessageTypePlaceholder _ContextRunActionDirectReverseRequest = 1;
    MEO_JSONIZATION(context_id, action_type, action_param, box, reco_detail, _ContextRunActionDirectReverseRequest);
};

struct ContextRunActionDirectReverseResponse
{
    int64_t action_id = 0;

    MessageTypePlaceholder _ContextRunActionDirectReverseResponse = 1;
    MEO_JSONIZATION(action_id, _ContextRunActionDirectReverseResponse);
};

struct ContextOverridePipelineReverseRequest
{
    std::string context_id;
    json::value pipeline_override;

    MessageTypePlaceholder _ContextOverridePipelineReverseRequest = 1;
    MEO_JSONIZATION(context_id, pipeline_override, _ContextOverridePipelineReverseRequest);
};

struct ContextOverridePipelineReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ContextOverridePipelineReverseResponse = 1;
    MEO_JSONIZATION(ret, _ContextOverridePipelineReverseResponse);
};

struct ContextOverrideNextReverseRequest
{
    std::string context_id;
    std::string node_name;
    std::vector<std::string> next;

    MessageTypePlaceholder _ContextOverrideNextReverseRequest = 1;
    MEO_JSONIZATION(context_id, node_name, next, _ContextOverrideNextReverseRequest);
};

struct ContextOverrideNextReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ContextOverrideNextReverseResponse = 1;
    MEO_JSONIZATION(ret, _ContextOverrideNextReverseResponse);
};

struct ContextOverrideImageReverseRequest
{
    std::string context_id;
    std::string image_name;
    std::string image;

    MessageTypePlaceholder _ContextOverrideImageReverseRequest = 1;
    MEO_JSONIZATION(context_id, image_name, image, _ContextOverrideImageReverseRequest);
};

struct ContextOverrideImageReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ContextOverrideImageReverseResponse = 1;
    MEO_JSONIZATION(ret, _ContextOverrideImageReverseResponse);
};

struct ContextGetNodeDataReverseRequest
{
    std::string context_id;
    std::string node_name;

    MessageTypePlaceholder _ContextGetNodeDataReverseRequest = 1;
    MEO_JSONIZATION(context_id, node_name, _ContextGetNodeDataReverseRequest);
};

struct ContextGetNodeDataReverseResponse
{
    bool has_value = false;
    json::object node_data;

    MessageTypePlaceholder _ContextGetNodeDataReverseResponse = 1;
    MEO_JSONIZATION(has_value, node_data, _ContextGetNodeDataReverseResponse);
};

struct ContextCloneReverseRequest
{
    std::string context_id;

    MessageTypePlaceholder _ContextClone = 1;
    MEO_JSONIZATION(context_id, _ContextClone);
};

struct ContextCloneReverseResponse
{
    std::string clone_id;

    MessageTypePlaceholder _ContextCloneReverseResponse = 1;
    MEO_JSONIZATION(clone_id, _ContextCloneReverseResponse);
};

struct ContextTaskIdReverseRequest
{
    std::string context_id;

    MessageTypePlaceholder _ContextTaskIdReverseRequest = 1;
    MEO_JSONIZATION(context_id, _ContextTaskIdReverseRequest);
};

struct ContextTaskIdReverseResponse
{
    int64_t task_id = 0;

    MessageTypePlaceholder _ContextTaskIdReverseResponse = 1;
    MEO_JSONIZATION(task_id, _ContextTaskIdReverseResponse);
};

struct ContextTaskerReverseRequest
{
    std::string context_id;

    MessageTypePlaceholder _ContextTaskerReverseRequest = 1;
    MEO_JSONIZATION(context_id, _ContextTaskerReverseRequest);
};

struct ContextTaskerReverseResponse
{
    std::string tasker_id;

    MessageTypePlaceholder _ContextTaskerReverseResponse = 1;
    MEO_JSONIZATION(tasker_id, _ContextTaskerReverseResponse);
};

struct ContextSetAnchorReverseRequest
{
    std::string context_id;
    std::string anchor_name;
    std::string node_name;

    MessageTypePlaceholder _ContextSetAnchorReverseRequest = 1;
    MEO_JSONIZATION(context_id, anchor_name, node_name, _ContextSetAnchorReverseRequest);
};

struct ContextSetAnchorReverseResponse
{
    MessageTypePlaceholder _ContextSetAnchorReverseResponse = 1;
    MEO_JSONIZATION(_ContextSetAnchorReverseResponse);
};

struct ContextGetAnchorReverseRequest
{
    std::string context_id;
    std::string anchor_name;

    MessageTypePlaceholder _ContextGetAnchorReverseRequest = 1;
    MEO_JSONIZATION(context_id, anchor_name, _ContextGetAnchorReverseRequest);
};

struct ContextGetAnchorReverseResponse
{
    bool has_value = false;
    std::string node_name;

    MessageTypePlaceholder _ContextGetAnchorReverseResponse = 1;
    MEO_JSONIZATION(has_value, node_name, _ContextGetAnchorReverseResponse);
};

struct ContextGetHitCountReverseRequest
{
    std::string context_id;
    std::string node_name;

    MessageTypePlaceholder _ContextGetHitCountReverseRequest = 1;
    MEO_JSONIZATION(context_id, node_name, _ContextGetHitCountReverseRequest);
};

struct ContextGetHitCountReverseResponse
{
    size_t count = 0;

    MessageTypePlaceholder _ContextGetHitCountReverseResponse = 1;
    MEO_JSONIZATION(count, _ContextGetHitCountReverseResponse);
};

struct ContextClearHitCountReverseRequest
{
    std::string context_id;
    std::string node_name;

    MessageTypePlaceholder _ContextClearHitCountReverseRequest = 1;
    MEO_JSONIZATION(context_id, node_name, _ContextClearHitCountReverseRequest);
};

struct ContextClearHitCountReverseResponse
{
    MessageTypePlaceholder _ContextClearHitCountReverseResponse = 1;
    MEO_JSONIZATION(_ContextClearHitCountReverseResponse);
};

struct ContextWaitFreezesReverseRequest
{
    std::string context_id;
    int64_t time = 0;
    std::array<int32_t, 4> box = { };
    json::value wait_freezes_param;

    MessageTypePlaceholder _ContextWaitFreezesReverseRequest = 1;
    MEO_JSONIZATION(context_id, time, box, wait_freezes_param, _ContextWaitFreezesReverseRequest);
};

struct ContextWaitFreezesReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ContextWaitFreezesReverseResponse = 1;
    MEO_JSONIZATION(ret, _ContextWaitFreezesReverseResponse);
};

struct TaskerInitedReverseRequest
{
    std::string tasker_id;

    MessageTypePlaceholder _TaskerInitedReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, _TaskerInitedReverseRequest);
};

struct TaskerInitedReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _TaskerInitedReverseResponse = 1;
    MEO_JSONIZATION(ret, _TaskerInitedReverseResponse);
};

struct TaskerPostTaskReverseRequest
{
    std::string tasker_id;
    std::string entry;
    json::value pipeline_override;

    MessageTypePlaceholder _TaskerPostTaskReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, entry, pipeline_override, _TaskerPostTaskReverseRequest);
};

struct TaskerPostTaskReverseResponse
{
    int64_t task_id = 0;

    MessageTypePlaceholder _TaskerPostTaskReverseResponse = 1;
    MEO_JSONIZATION(task_id, _TaskerPostTaskReverseResponse);
};

struct TaskerPostRecognitionReverseRequest
{
    std::string tasker_id;
    std::string reco_type;
    json::value reco_param;
    std::string image;

    MessageTypePlaceholder _TaskerPostRecognitionReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, reco_type, reco_param, image, _TaskerPostRecognitionReverseRequest);
};

struct TaskerPostRecognitionReverseResponse
{
    int64_t task_id = 0;

    MessageTypePlaceholder _TaskerPostRecognitionReverseResponse = 1;
    MEO_JSONIZATION(task_id, _TaskerPostRecognitionReverseResponse);
};

struct TaskerPostActionReverseRequest
{
    std::string tasker_id;
    std::string action_type;
    json::value action_param;
    std::array<int32_t, 4> box { };
    std::string reco_detail;

    MessageTypePlaceholder _TaskerPostActionReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, action_type, action_param, box, reco_detail, _TaskerPostActionReverseRequest);
};

struct TaskerPostActionReverseResponse
{
    int64_t task_id = 0;

    MessageTypePlaceholder _TaskerPostActionReverseResponse = 1;
    MEO_JSONIZATION(task_id, _TaskerPostActionReverseResponse);
};

struct TaskerStatusReverseRequest
{
    std::string tasker_id;
    int64_t task_id = 0;

    MessageTypePlaceholder _TaskerStatusReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, task_id, _TaskerStatusReverseRequest);
};

struct TaskerStatusReverseResponse
{
    int32_t status = 0;

    MessageTypePlaceholder _TaskerStatusReverseResponse = 1;
    MEO_JSONIZATION(status, _TaskerStatusReverseResponse);
};

struct TaskerWaitReverseRequest
{
    std::string tasker_id;
    int64_t task_id = 0;

    MessageTypePlaceholder _TaskerWaitReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, task_id, _TaskerWaitReverseRequest);
};

struct TaskerWaitReverseResponse
{
    int32_t status = 0;

    MessageTypePlaceholder _TaskerWaitReverseResponse = 1;
    MEO_JSONIZATION(status, _TaskerWaitReverseResponse);
};

struct TaskerRunningReverseRequest
{
    std::string tasker_id;

    MessageTypePlaceholder _TaskerRunningReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, _TaskerRunningReverseRequest);
};

struct TaskerRunningReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _TaskerRunningReverseResponse = 1;
    MEO_JSONIZATION(ret, _TaskerRunningReverseResponse);
};

struct TaskerPostStopReverseRequest
{
    std::string tasker_id;

    MessageTypePlaceholder _TaskerPostStopReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, _TaskerPostStopReverseRequest);
};

struct TaskerPostStopReverseResponse
{
    int64_t task_id = 0;

    MessageTypePlaceholder _TaskerPostStopReverseResponse = 1;
    MEO_JSONIZATION(task_id, _TaskerPostStopReverseResponse);
};

struct TaskerStoppingReverseRequest
{
    std::string tasker_id;

    MessageTypePlaceholder _TaskerStoppingReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, _TaskerStoppingReverseRequest);
};

struct TaskerStoppingReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _TaskerStoppingReverseResponse = 1;
    MEO_JSONIZATION(ret, _TaskerStoppingReverseResponse);
};

struct TaskerResourceReverseRequest
{
    std::string tasker_id;

    MessageTypePlaceholder _TaskerResourceReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, _TaskerResourceReverseRequest);
};

struct TaskerResourceReverseResponse
{
    std::string resource_id;

    MessageTypePlaceholder _TaskerResourceReverseResponse = 1;
    MEO_JSONIZATION(resource_id, _TaskerResourceReverseResponse);
};

struct TaskerControllerReverseRequest
{
    std::string tasker_id;

    MessageTypePlaceholder _TaskerControllerReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, _TaskerControllerReverseRequest);
};

struct TaskerControllerReverseResponse
{
    std::string controller_id;

    MessageTypePlaceholder _TaskerControllerReverseResponse = 1;
    MEO_JSONIZATION(controller_id, _TaskerControllerReverseResponse);
};

struct TaskerClearCacheReverseRequest
{
    std::string tasker_id;

    MessageTypePlaceholder _TaskerClearCacheReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, _TaskerClearCacheReverseRequest);
};

struct TaskerClearCacheReverseResponse
{
    MessageTypePlaceholder _TaskerClearCacheReverseResponse = 1;
    MEO_JSONIZATION(_TaskerClearCacheReverseResponse);
};

struct TaskerOverridePipelineReverseRequest
{
    std::string tasker_id;
    int64_t task_id = 0;
    json::value pipeline_override;

    MessageTypePlaceholder _TaskerOverridePipelineReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, task_id, pipeline_override, _TaskerOverridePipelineReverseRequest);
};

struct TaskerOverridePipelineReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _TaskerOverridePipelineReverseResponse = 1;
    MEO_JSONIZATION(ret, _TaskerOverridePipelineReverseResponse);
};

struct TaskerGetTaskDetailReverseRequest
{
    std::string tasker_id;
    int64_t task_id = 0;

    MessageTypePlaceholder _TaskerGetTaskDetailReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, task_id, _TaskerGetTaskDetailReverseRequest);
};

struct TaskerGetTaskDetailReverseResponse
{
    bool has_value = false;
    int64_t task_id = 0;
    std::string entry;
    std::vector<int64_t> node_ids;
    int32_t status = 0;

    MessageTypePlaceholder _TaskerGetTaskDetailReverseResponse = 1;
    MEO_JSONIZATION(has_value, task_id, entry, node_ids, status, _TaskerGetTaskDetailReverseResponse);
};

struct TaskerGetNodeDetailReverseRequest
{
    std::string tasker_id;
    int64_t node_id = 0;

    MessageTypePlaceholder _TaskerGetNodeDetailReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, node_id, _TaskerGetNodeDetailReverseRequest);
};

struct TaskerGetNodeDetailReverseResponse
{
    bool has_value = false;
    int64_t node_id = 0;
    std::string name;
    int64_t reco_id = 0;
    int64_t action_id = 0;
    bool completed = false;

    MessageTypePlaceholder _TaskerGetNodeDetailReverseResponse = 1;
    MEO_JSONIZATION(has_value, node_id, name, reco_id, action_id, completed, _TaskerGetNodeDetailReverseResponse);
};

struct TaskerGetRecoResultReverseRequest
{
    std::string tasker_id;
    int64_t reco_id = 0;

    MessageTypePlaceholder _TaskerGetRecoResultReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, reco_id, _TaskerGetRecoResultReverseRequest);
};

struct TaskerGetRecoResultReverseResponse
{
    bool has_value = false;
    int64_t reco_id = 0;
    std::string name;
    std::string algorithm;
    bool hit = false;
    std::array<int32_t, 4> box { };
    json::value detail;
    std::string raw;
    std::vector<std::string> draws;

    std::string image_status = "not_captured";

    MessageTypePlaceholder _TaskerGetRecoResultReverseResponse = 1;
    MEO_JSONIZATION(has_value, reco_id, name, algorithm, hit, box, detail, raw, draws, image_status, _TaskerGetRecoResultReverseResponse);
};

struct TaskerGetActionResultReverseRequest
{
    std::string tasker_id;
    int64_t action_id = 0;

    MessageTypePlaceholder _TaskerGetActionResultReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, action_id, _TaskerGetActionResultReverseRequest);
};

struct TaskerGetActionResultReverseResponse
{
    bool has_value = false;
    int64_t action_id = 0;
    std::string name;
    std::string action;
    std::array<int32_t, 4> box { };
    bool success = false;
    json::value detail;

    MessageTypePlaceholder _TaskerGetActionResultReverseResponse = 1;
    MEO_JSONIZATION(has_value, action_id, name, action, box, success, detail, _TaskerGetActionResultReverseResponse);
};

struct TaskerGetWfDetailReverseRequest
{
    std::string tasker_id;
    int64_t wf_id = 0;

    MessageTypePlaceholder _TaskerGetWfDetailReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, wf_id, _TaskerGetWfDetailReverseRequest);
};

struct TaskerGetWfDetailReverseResponse
{
    bool has_value = false;
    int64_t wf_id = 0;
    std::string name;
    std::string phase;
    bool success = false;
    int64_t elapsed_ms = 0;
    std::vector<int64_t> reco_ids;
    std::array<int32_t, 4> roi { };

    MessageTypePlaceholder _TaskerGetWfDetailReverseResponse = 1;
    MEO_JSONIZATION(has_value, wf_id, name, phase, success, elapsed_ms, reco_ids, roi, _TaskerGetWfDetailReverseResponse);
};

struct TaskerGetLatestNodeReverseRequest
{
    std::string tasker_id;
    std::string node_name;

    MessageTypePlaceholder _TaskerGetLatestNodeReverseRequest = 1;
    MEO_JSONIZATION(tasker_id, node_name, _TaskerGetLatestNodeReverseRequest);
};

struct TaskerGetLatestNodeReverseResponse
{
    bool has_value = false;
    int64_t latest_id = 0;

    MessageTypePlaceholder _TaskerGetLatestNodeReverseResponse = 1;
    MEO_JSONIZATION(has_value, latest_id, _TaskerGetLatestNodeReverseResponse);
};

struct ResourcePostBundleReverseRequest
{
    std::string resource_id;
    std::string path;

    MessageTypePlaceholder _ResourcePostBundleReverseRequest = 1;
    MEO_JSONIZATION(resource_id, path, _ResourcePostBundleReverseRequest);
};

struct ResourcePostBundleReverseResponse
{
    int64_t res_id = 0;

    MessageTypePlaceholder _ResourcePostBundleReverseResponse = 1;
    MEO_JSONIZATION(res_id, _ResourcePostBundleReverseResponse);
};

struct ResourcePostOcrModelReverseRequest
{
    std::string resource_id;
    std::string path;

    MessageTypePlaceholder _ResourcePostOcrModelReverseRequest = 1;
    MEO_JSONIZATION(resource_id, path, _ResourcePostOcrModelReverseRequest);
};

struct ResourcePostOcrModelReverseResponse
{
    int64_t res_id = 0;

    MessageTypePlaceholder _ResourcePostOcrModelReverseResponse = 1;
    MEO_JSONIZATION(res_id, _ResourcePostOcrModelReverseResponse);
};

struct ResourcePostPipelineReverseRequest
{
    std::string resource_id;
    std::string path;

    MessageTypePlaceholder _ResourcePostPipelineReverseRequest = 1;
    MEO_JSONIZATION(resource_id, path, _ResourcePostPipelineReverseRequest);
};

struct ResourcePostPipelineReverseResponse
{
    int64_t res_id = 0;

    MessageTypePlaceholder _ResourcePostPipelineReverseResponse = 1;
    MEO_JSONIZATION(res_id, _ResourcePostPipelineReverseResponse);
};

struct ResourcePostImageReverseRequest
{
    std::string resource_id;
    std::string path;

    MessageTypePlaceholder _ResourcePostImageReverseRequest = 1;
    MEO_JSONIZATION(resource_id, path, _ResourcePostImageReverseRequest);
};

struct ResourcePostImageReverseResponse
{
    int64_t res_id = 0;

    MessageTypePlaceholder _ResourcePostImageReverseResponse = 1;
    MEO_JSONIZATION(res_id, _ResourcePostImageReverseResponse);
};

struct ResourceStatusReverseRequest
{
    std::string resource_id;
    int64_t res_id = 0;

    MessageTypePlaceholder _ResourceStatusReverseRequest = 1;
    MEO_JSONIZATION(resource_id, res_id, _ResourceStatusReverseRequest);
};

struct ResourceStatusReverseResponse
{
    int32_t status = 0;

    MessageTypePlaceholder _ResourceStatusReverseResponse = 1;
    MEO_JSONIZATION(status, _ResourceStatusReverseResponse);
};

struct ResourceWaitReverseRequest
{
    std::string resource_id;
    int64_t res_id = 0;

    MessageTypePlaceholder _ResourceWaitReverseRequest = 1;
    MEO_JSONIZATION(resource_id, res_id, _ResourceWaitReverseRequest);
};

struct ResourceWaitReverseResponse
{
    int32_t status = 0;

    MessageTypePlaceholder _ResourceWaitReverseResponse = 1;
    MEO_JSONIZATION(status, _ResourceWaitReverseResponse);
};

struct ResourceValidReverseRequest
{
    std::string resource_id;

    MessageTypePlaceholder _ResourceValidReverseRequest = 1;
    MEO_JSONIZATION(resource_id, _ResourceValidReverseRequest);
};

struct ResourceValidReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ResourceValidReverseResponse = 1;
    MEO_JSONIZATION(ret, _ResourceValidReverseResponse);
};

struct ResourceRunningReverseRequest
{
    std::string resource_id;

    MessageTypePlaceholder _ResourceRunningReverseRequest = 1;
    MEO_JSONIZATION(resource_id, _ResourceRunningReverseRequest);
};

struct ResourceRunningReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ResourceRunningReverseResponse = 1;
    MEO_JSONIZATION(ret, _ResourceRunningReverseResponse);
};

struct ResourceClearReverseRequest
{
    std::string resource_id;

    MessageTypePlaceholder _ResourceClearReverseRequest = 1;
    MEO_JSONIZATION(resource_id, _ResourceClearReverseRequest);
};

struct ResourceClearReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ResourceClearReverseResponse = 1;
    MEO_JSONIZATION(ret, _ResourceClearReverseResponse);
};

struct ResourceOverridePipelineReverseRequest
{
    std::string resource_id;
    json::value pipeline_override;

    MessageTypePlaceholder _ResourceOverridePipelineReverseRequest = 1;
    MEO_JSONIZATION(resource_id, pipeline_override, _ResourceOverridePipelineReverseRequest);
};

struct ResourceOverridePipelineReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ResourceOverridePipelineReverseResponse = 1;
    MEO_JSONIZATION(ret, _ResourceOverridePipelineReverseResponse);
};

struct ResourceOverrideNextReverseRequest
{
    std::string resource_id;
    std::string node_name;
    std::vector<std::string> next;

    MessageTypePlaceholder _ResourceOverrideNextReverseRequest = 1;
    MEO_JSONIZATION(resource_id, node_name, next, _ResourceOverrideNextReverseRequest);
};

struct ResourceOverrideNextReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ResourceOverrideNextReverseResponse = 1;
    MEO_JSONIZATION(ret, _ResourceOverrideNextReverseResponse);
};

struct ResourceOverrideImageReverseRequest
{
    std::string resource_id;
    std::string image_name;
    std::string image;

    MessageTypePlaceholder _ResourceOverrideImageReverseRequest = 1;
    MEO_JSONIZATION(resource_id, image_name, image, _ResourceOverrideImageReverseRequest);
};

struct ResourceOverrideImageReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ResourceOverrideImageReverseResponse = 1;
    MEO_JSONIZATION(ret, _ResourceOverrideImageReverseResponse);
};

struct ResourceGetNodeDataReverseRequest
{
    std::string resource_id;
    std::string node_name;

    MessageTypePlaceholder _ResourceGetNodeDataReverseRequest = 1;
    MEO_JSONIZATION(resource_id, node_name, _ResourceGetNodeDataReverseRequest);
};

struct ResourceGetNodeDataReverseResponse
{
    bool has_value = false;
    json::object node_data;

    MessageTypePlaceholder _ResourceGetNodeDataReverseResponse = 1;
    MEO_JSONIZATION(has_value, node_data, _ResourceGetNodeDataReverseResponse);
};

struct ResourceGetLoadDetailReverseRequest
{
    std::string resource_id;
    int64_t res_id = 0;
    MessageTypePlaceholder _ResourceGetLoadDetailReverseRequest = 1;
    MEO_JSONIZATION(resource_id, res_id, _ResourceGetLoadDetailReverseRequest);
};

struct ResourceGetLoadDetailReverseResponse
{
    bool has_value = false;
    json::object detail;
    MessageTypePlaceholder _ResourceGetLoadDetailReverseResponse = 1;
    MEO_JSONIZATION(has_value, detail, _ResourceGetLoadDetailReverseResponse);
};

struct ResourceGetHashReverseRequest
{
    std::string resource_id;

    MessageTypePlaceholder _ResourceGetHashReverseRequest = 1;
    MEO_JSONIZATION(resource_id, _ResourceGetHashReverseRequest);
};

struct ResourceGetHashReverseResponse
{
    std::string hash;

    MessageTypePlaceholder _ResourceGetHashReverseResponse = 1;
    MEO_JSONIZATION(hash, _ResourceGetHashReverseResponse);
};

struct ResourceGetNodeListReverseRequest
{
    std::string resource_id;

    MessageTypePlaceholder _ResourceGetNodeListReverseRequest = 1;
    MEO_JSONIZATION(resource_id, _ResourceGetNodeListReverseRequest);
};

struct ResourceGetNodeListReverseResponse
{
    std::vector<std::string> node_list;

    MessageTypePlaceholder _ResourceGetNodeListReverseResponse = 1;
    MEO_JSONIZATION(node_list, _ResourceGetNodeListReverseResponse);
};

struct ResourceGetCustomRecognitionListReverseRequest
{
    std::string resource_id;

    MessageTypePlaceholder _ResourceGetCustomRecognitionListReverseRequest = 1;
    MEO_JSONIZATION(resource_id, _ResourceGetCustomRecognitionListReverseRequest);
};

struct ResourceGetCustomRecognitionListReverseResponse
{
    std::vector<std::string> custom_recognition_list;

    MessageTypePlaceholder _ResourceGetCustomRecognitionListReverseResponse = 1;
    MEO_JSONIZATION(custom_recognition_list, _ResourceGetCustomRecognitionListReverseResponse);
};

struct ResourceGetCustomActionListReverseRequest
{
    std::string resource_id;

    MessageTypePlaceholder _ResourceGetCustomActionListReverseRequest = 1;
    MEO_JSONIZATION(resource_id, _ResourceGetCustomActionListReverseRequest);
};

struct ResourceGetCustomActionListReverseResponse
{
    std::vector<std::string> custom_action_list;

    MessageTypePlaceholder _ResourceGetCustomActionListReverseResponse = 1;
    MEO_JSONIZATION(custom_action_list, _ResourceGetCustomActionListReverseResponse);
};

struct ResourceGetDefaultRecognitionParamReverseRequest
{
    std::string resource_id;
    std::string reco_type;

    MessageTypePlaceholder _ResourceGetDefaultRecognitionParamReverseRequest = 1;
    MEO_JSONIZATION(resource_id, reco_type, _ResourceGetDefaultRecognitionParamReverseRequest);
};

struct ResourceGetDefaultRecognitionParamReverseResponse
{
    bool has_value = false;
    json::object param;

    MessageTypePlaceholder _ResourceGetDefaultRecognitionParamReverseResponse = 1;
    MEO_JSONIZATION(has_value, param, _ResourceGetDefaultRecognitionParamReverseResponse);
};

struct ResourceGetDefaultActionParamReverseRequest
{
    std::string resource_id;
    std::string action_type;

    MessageTypePlaceholder _ResourceGetDefaultActionParamReverseRequest = 1;
    MEO_JSONIZATION(resource_id, action_type, _ResourceGetDefaultActionParamReverseRequest);
};

struct ResourceGetDefaultActionParamReverseResponse
{
    bool has_value = false;
    json::object param;

    MessageTypePlaceholder _ResourceGetDefaultActionParamReverseResponse = 1;
    MEO_JSONIZATION(has_value, param, _ResourceGetDefaultActionParamReverseResponse);
};

struct ControllerPostConnectionReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerPostConnectionReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerPostConnectionReverseRequest);
};

struct ControllerPostConnectionReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostConnectionReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostConnectionReverseResponse);
};

struct ControllerPostInactiveReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerPostInactiveReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerPostInactiveReverseRequest);
};

struct ControllerPostInactiveReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostInactiveReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostInactiveReverseResponse);
};

struct ControllerPostClickReverseRequest
{
    std::string controller_id;
    int32_t x = 0;
    int32_t y = 0;
    int32_t contact = 0;
    int32_t pressure = 1;

    MessageTypePlaceholder _ControllerPostClickReverseRequest = 1;
    MEO_JSONIZATION(controller_id, x, y, contact, pressure, _ControllerPostClickReverseRequest);
};

struct ControllerPostClickReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostClickReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostClickReverseResponse);
};

struct ControllerPostSwipeReverseRequest
{
    std::string controller_id;
    int32_t x1 = 0;
    int32_t y1 = 0;
    int32_t x2 = 0;
    int32_t y2 = 0;
    int32_t duration = 0;
    int32_t contact = 0;
    int32_t pressure = 1;

    MessageTypePlaceholder _ControllerPostSwipeReverseRequest = 1;
    MEO_JSONIZATION(controller_id, x1, y1, x2, y2, duration, contact, pressure, _ControllerPostSwipeReverseRequest);
};

struct ControllerPostSwipeReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostSwipeReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostSwipeReverseResponse);
};

struct ControllerPostClickKeyReverseRequest
{
    std::string controller_id;
    int32_t keycode = 0;

    MessageTypePlaceholder _ControllerPostClickKeyReverseRequest = 1;
    MEO_JSONIZATION(controller_id, keycode, _ControllerPostClickKeyReverseRequest);
};

struct ControllerPostClickKeyReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostClickKeyReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostClickKeyReverseResponse);
};

struct ControllerPostKeyDownReverseRequest
{
    std::string controller_id;
    int32_t keycode = 0;

    MessageTypePlaceholder _ControllerPostKeyDownReverseRequest = 1;
    MEO_JSONIZATION(controller_id, keycode, _ControllerPostKeyDownReverseRequest);
};

struct ControllerPostKeyDownReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostKeyDownReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostKeyDownReverseResponse);
};

struct ControllerPostKeyUpReverseRequest
{
    std::string controller_id;
    int32_t keycode = 0;

    MessageTypePlaceholder _ControllerPostKeyUpReverseRequest = 1;
    MEO_JSONIZATION(controller_id, keycode, _ControllerPostKeyUpReverseRequest);
};

struct ControllerPostKeyUpReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostKeyUpReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostKeyUpReverseResponse);
};

struct ControllerPostScrollReverseRequest
{
    std::string controller_id;
    int32_t dx = 0;
    int32_t dy = 0;

    MessageTypePlaceholder _ControllerPostScrollReverseRequest = 1;
    MEO_JSONIZATION(controller_id, dx, dy, _ControllerPostScrollReverseRequest);
};

struct ControllerPostScrollReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostScrollReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostScrollReverseResponse);
};

struct ControllerPostInputTextReverseRequest
{
    std::string controller_id;
    std::string text;

    MessageTypePlaceholder _ControllerPostInputTextReverseRequest = 1;
    MEO_JSONIZATION(controller_id, text, _ControllerPostInputTextReverseRequest);
};

struct ControllerPostInputTextReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostInputTextReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostInputTextReverseResponse);
};

struct ControllerPostStartAppReverseRequest
{
    std::string controller_id;
    std::string intent;

    MessageTypePlaceholder _ControllerPostStartAppReverseRequest = 1;
    MEO_JSONIZATION(controller_id, intent, _ControllerPostStartAppReverseRequest);
};

struct ControllerPostStartAppReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostStartAppReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostStartAppReverseResponse);
};

struct ControllerPostStopAppReverseRequest
{
    std::string controller_id;
    std::string intent;

    MessageTypePlaceholder _ControllerPostStopAppReverseRequest = 1;
    MEO_JSONIZATION(controller_id, intent, _ControllerPostStopAppReverseRequest);
};

struct ControllerPostStopAppReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostStopAppReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostStopAppReverseResponse);
};

struct ControllerPostScreencapReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerPostScreencapReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerPostScreencapReverseRequest);
};

struct ControllerPostScreencapReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostScreencapReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostScreencapReverseResponse);
};

struct ControllerPostShellReverseRequest
{
    std::string controller_id;
    std::string cmd;
    int64_t timeout = 20000;

    MessageTypePlaceholder _ControllerPostShellReverseRequest = 1;
    MEO_JSONIZATION(controller_id, cmd, timeout, _ControllerPostShellReverseRequest);
};

struct ControllerPostShellReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostShellReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostShellReverseResponse);
};

struct ControllerPostTouchDownReverseRequest
{
    std::string controller_id;
    int32_t contact = 0;
    int32_t x = 0;
    int32_t y = 0;
    int32_t pressure = 0;

    MessageTypePlaceholder _ControllerPostTouchDownReverseRequest = 1;
    MEO_JSONIZATION(controller_id, contact, x, y, pressure, _ControllerPostTouchDownReverseRequest);
};

struct ControllerPostTouchDownReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostTouchDownReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostTouchDownReverseResponse);
};

struct ControllerPostTouchMoveReverseRequest
{
    std::string controller_id;
    int32_t contact = 0;
    int32_t x = 0;
    int32_t y = 0;
    int32_t pressure = 0;

    MessageTypePlaceholder _ControllerPostTouchMoveReverseRequest = 1;
    MEO_JSONIZATION(controller_id, contact, x, y, pressure, _ControllerPostTouchMoveReverseRequest);
};

struct ControllerPostTouchMoveReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostTouchMoveReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostTouchMoveReverseResponse);
};

struct ControllerPostRelativeMoveReverseRequest
{
    std::string controller_id;
    int32_t dx = 0;
    int32_t dy = 0;

    MessageTypePlaceholder _ControllerPostRelativeMoveReverseRequest = 1;
    MEO_JSONIZATION(controller_id, dx, dy, _ControllerPostRelativeMoveReverseRequest);
};

struct ControllerPostRelativeMoveReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostRelativeMoveReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostRelativeMoveReverseResponse);
};

struct ControllerPostTouchUpReverseRequest
{
    std::string controller_id;
    int32_t contact = 0;

    MessageTypePlaceholder _ControllerPostTouchUpReverseRequest = 1;
    MEO_JSONIZATION(controller_id, contact, _ControllerPostTouchUpReverseRequest);
};

struct ControllerPostTouchUpReverseResponse
{
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerPostTouchUpReverseResponse = 1;
    MEO_JSONIZATION(ctrl_id, _ControllerPostTouchUpReverseResponse);
};

struct ControllerStatusReverseRequest
{
    std::string controller_id;
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerStatusReverseRequest = 1;
    MEO_JSONIZATION(controller_id, ctrl_id, _ControllerStatusReverseRequest);
};

struct ControllerStatusReverseResponse
{
    int32_t status = 0;

    MessageTypePlaceholder _ControllerStatusReverseResponse = 1;
    MEO_JSONIZATION(status, _ControllerStatusReverseResponse);
};

struct ControllerWaitReverseRequest
{
    std::string controller_id;
    int64_t ctrl_id = 0;

    MessageTypePlaceholder _ControllerWaitReverseRequest = 1;
    MEO_JSONIZATION(controller_id, ctrl_id, _ControllerWaitReverseRequest);
};

struct ControllerWaitReverseResponse
{
    int32_t status = 0;

    MessageTypePlaceholder _ControllerWaitReverseResponse = 1;
    MEO_JSONIZATION(status, _ControllerWaitReverseResponse);
};

struct ControllerConnectedReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerConnectedReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerConnectedReverseRequest);
};

struct ControllerConnectedReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ControllerConnectedReverseResponse = 1;
    MEO_JSONIZATION(ret, _ControllerConnectedReverseResponse);
};

struct ControllerRunningReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerRunningReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerRunningReverseRequest);
};

struct ControllerRunningReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ControllerRunningReverseResponse = 1;
    MEO_JSONIZATION(ret, _ControllerRunningReverseResponse);
};

struct ControllerCachedImageReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerCachedImageReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerCachedImageReverseRequest);
};

struct ControllerCachedImageReverseResponse
{
    std::string image;

    MessageTypePlaceholder _ControllerCachedImageReverseResponse = 1;
    MEO_JSONIZATION(image, _ControllerCachedImageReverseResponse);
};

struct ControllerGetShellOutputReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerGetShellOutputReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerGetShellOutputReverseRequest);
};

struct ControllerGetShellOutputReverseResponse
{
    std::string output;

    MessageTypePlaceholder _ControllerGetShellOutputReverseResponse = 1;
    MEO_JSONIZATION(output, _ControllerGetShellOutputReverseResponse);
};

struct ControllerGetUuidReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerGetUuidReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerGetUuidReverseRequest);
};

struct ControllerGetUuidReverseResponse
{
    std::string uuid;

    MessageTypePlaceholder _ControllerGetUuidReverseResponse = 1;
    MEO_JSONIZATION(uuid, _ControllerGetUuidReverseResponse);
};

struct ControllerGetResolutionReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerGetResolutionReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerGetResolutionReverseRequest);
};

struct ControllerGetResolutionReverseResponse
{
    bool success = false;
    int32_t width = 0;
    int32_t height = 0;

    MessageTypePlaceholder _ControllerGetResolutionReverseResponse = 1;
    MEO_JSONIZATION(success, width, height, _ControllerGetResolutionReverseResponse);
};

struct ControllerGetInfoReverseRequest
{
    std::string controller_id;

    MessageTypePlaceholder _ControllerGetInfoReverseRequest = 1;
    MEO_JSONIZATION(controller_id, _ControllerGetInfoReverseRequest);
};

struct ControllerGetInfoReverseResponse
{
    json::object info;

    MessageTypePlaceholder _ControllerGetInfoReverseResponse = 1;
    MEO_JSONIZATION(info, _ControllerGetInfoReverseResponse);
};

struct ControllerSetOptionReverseRequest
{
    std::string controller_id;
    int32_t key = 0;
    json::value value;

    MessageTypePlaceholder _ControllerSetOptionReverseRequest = 1;
    MEO_JSONIZATION(controller_id, key, value, _ControllerSetOptionReverseRequest);
};

struct ControllerSetOptionReverseResponse
{
    bool ret = false;

    MessageTypePlaceholder _ControllerSetOptionReverseResponse = 1;
    MEO_JSONIZATION(ret, _ControllerSetOptionReverseResponse);
};

struct ImageHeader
{
    std::string uuid;

    int rows = 0;
    int cols = 0;
    int type = 0;
    size_t size = 0;

    MessageTypePlaceholder _ImageHeader = 1;

    MEO_JSONIZATION(uuid, rows, cols, type, size, _ImageHeader);
};

struct ImageEncodedHeader
{
    std::string uuid;
    size_t size = 0;

    MessageTypePlaceholder _ImageEncodedHeader = 1;

    MEO_JSONIZATION(uuid, size, _ImageEncodedHeader);
};

MAA_AGENT_NS_END
