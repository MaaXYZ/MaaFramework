/**
 * @file MaaMsg.h
 * @author
 * @brief Contains the callback message definitions.
 *
 * A callback consists of a message and a payload. The message is a string that indicates the type
 * of the message. The payload is a JSON object that contains the details of the message.
 * Recognition/action notifications optionally include pipeline (the execution-time
 * configuration) when MaaGlobalOption_CaptureConfig is enabled. Recognition result
 * JSON also includes image_status at cache insertion time; use
 * MaaTaskerGetRecognitionImageStatus to query current retention.
 *
 * @copyright Copyright (c) 2024
 *
 */

#pragma once

/**
 * @defgroup MaaMsg Message Definitions
 *
 * @{
 */

/** Plugin-only lifecycle notifications. details_json is {}.
 * Created is sent after initialization. Destroying is sent after the worker has
 * stopped, before members are destroyed. Handles are borrowed; do not destroy
 * them, retain them beyond Destroying, or enqueue work from Destroying.
 */
#define MaaMsg_Resource_Created ("Resource.Created")
#define MaaMsg_Resource_Destroying ("Resource.Destroying")
#define MaaMsg_Controller_Created ("Controller.Created")
#define MaaMsg_Controller_Destroying ("Controller.Destroying")
#define MaaMsg_Tasker_Created ("Tasker.Created")
#define MaaMsg_Tasker_Destroying ("Tasker.Destroying")

/**
 * @{
 * @brief The message for the resource loading.
 *
 * details_json: {
 *      res_id: number,
 *      path: string,
 *      type: string,  // "Bundle" | "OcrModel" | "Pipeline" | "Image"
 *      hash: string,
 *      status?: number,  // terminal notifications only
 *      errors?: object[], // same diagnostics as MaaResourceGetLoadDetail
 * }
 */
#define MaaMsg_Resource_Loading_Starting ("Resource.Loading.Starting")
#define MaaMsg_Resource_Loading_Succeeded ("Resource.Loading.Succeeded")
#define MaaMsg_Resource_Loading_Failed ("Resource.Loading.Failed")
/// @}

/**
 * @{
 * @brief Message for the controller actions.
 *
 * details_json: {
 *     ctrl_id: number,
 *     uuid: string,
 *     action: string,
 *     param: object,
 *     info: object,
 * }
 */
#define MaaMsg_Controller_Action_Starting ("Controller.Action.Starting")
#define MaaMsg_Controller_Action_Succeeded ("Controller.Action.Succeeded")
#define MaaMsg_Controller_Action_Failed ("Controller.Action.Failed")
/// @}

/**
 * @{
 * @brief Message for the task. Terminal messages also include status (MaaStatus) and reason (string).
 *
 * details_json: {
 *     task_id: number,
 *     entry: string,
 *     uuid: string,
 *     hash: string
 * }
 */
#define MaaMsg_Tasker_Task_Starting ("Tasker.Task.Starting")
#define MaaMsg_Tasker_Task_Succeeded ("Tasker.Task.Succeeded")
#define MaaMsg_Tasker_Task_Failed ("Tasker.Task.Failed")
#define MaaMsg_Tasker_Task_Cancelled ("Tasker.Task.Cancelled")
/// @}

/**
 * @{
 * @brief Message for the node.
 *
 * details_json: {
 *     task_id: number,
 *     node_id: number
 *     name: string,
 *     focus: any,
 * }
 */
#define MaaMsg_Node_PipelineNode_Starting ("Node.PipelineNode.Starting")
#define MaaMsg_Node_PipelineNode_Succeeded ("Node.PipelineNode.Succeeded")
#define MaaMsg_Node_PipelineNode_Failed ("Node.PipelineNode.Failed")
/// @}

/**
 * @{
 * @brief Message for the node.
 *
 * details_json: {
 *     task_id: number,
 *     node_id: number
 *     name: string,
 *     focus: any,
 * }
 */
#define MaaMsg_Node_RecognitionNode_Starting ("Node.RecognitionNode.Starting")
#define MaaMsg_Node_RecognitionNode_Succeeded ("Node.RecognitionNode.Succeeded")
#define MaaMsg_Node_RecognitionNode_Failed ("Node.RecognitionNode.Failed")
/// @}

/**
 * @{
 * @brief Message for the node.
 *
 * details_json: {
 *     task_id: number,
 *     node_id: number
 *     name: string,
 *     focus: any,
 * }
 */
#define MaaMsg_Node_ActionNode_Starting ("Node.ActionNode.Starting")
#define MaaMsg_Node_ActionNode_Succeeded ("Node.ActionNode.Succeeded")
#define MaaMsg_Node_ActionNode_Failed ("Node.ActionNode.Failed")
/// @}

/**
 * @{
 * @brief Message for the next list of node.
 *
 * details_json: {
 *     task_id: number,
 *     name: string,
 *     list: [
 *       {
 *         "name": string,
 *         "jump_back": boolean,
 *         "anchor": boolean,
 *       },
 *       ...
 *     ],
 *     focus: any,
 * }
 */
#define MaaMsg_Node_NextList_Starting ("Node.NextList.Starting")
#define MaaMsg_Node_NextList_Succeeded ("Node.NextList.Succeeded")
#define MaaMsg_Node_NextList_Failed ("Node.NextList.Failed")
/// @}

/**
 * @{
 * @brief Message for the recognition list of node.
 *
 * details_json: {
 *     task_id: number,
 *     reco_id: number,
 *     name: string,
 *     focus: any,
 *     anchor?: string,
 * }
 */
#define MaaMsg_Node_Recognition_Starting ("Node.Recognition.Starting")
#define MaaMsg_Node_Recognition_Succeeded ("Node.Recognition.Succeeded")
#define MaaMsg_Node_Recognition_Failed ("Node.Recognition.Failed")
/// @}

/**
 * @{
 * @brief Message for the action of node.
 *
 * details_json: {
 *     task_id: number,
 *     action_id: number,
 *     name: string,
 *     focus: any,
 * }
 */
#define MaaMsg_Node_Action_Starting ("Node.Action.Starting")
#define MaaMsg_Node_Action_Succeeded ("Node.Action.Succeeded")
#define MaaMsg_Node_Action_Failed ("Node.Action.Failed")
/// @}

/**
 * @{
 * @brief Message for wait freezes.
 *
 * details_json: {
 *     task_id: number,
 *     wf_id: number,
 *     name: string,
 *     phase: string,  // "pre" | "post" | "repeat" | "context"
 *     roi: [number, number, number, number],
 *     param: {
 *         time: number,
 *         threshold: number,
 *         method: number,
 *         rate_limit: number,
 *         timeout: number,
 *     },
 *     reco_ids?: number[],  // Succeeded / Failed only
 *     elapsed?: number,     // Succeeded / Failed only
 *     focus: any,
 * }
 */
#define MaaMsg_Node_WaitFreezes_Starting ("Node.WaitFreezes.Starting")
#define MaaMsg_Node_WaitFreezes_Succeeded ("Node.WaitFreezes.Succeeded")
#define MaaMsg_Node_WaitFreezes_Failed ("Node.WaitFreezes.Failed")
/// @}

/** Additive runtime correlation. Context notifications include context_id,
 * parent_task_id (0 for a root task), task_parent and parent ({kind, id} or null).
 * IDs identify executions, never node definitions or pointer addresses.
 * Terminal reason is independent of legacy MaaStatus, including cancelled.
 */
#define MaaMsg_Context_Task_Starting ("Context.Task.Starting")
#define MaaMsg_Context_Task_Succeeded ("Context.Task.Succeeded")
#define MaaMsg_Context_Task_Failed ("Context.Task.Failed")
#define MaaMsg_Context_Task_Cancelled ("Context.Task.Cancelled")
#define MaaMsg_Node_PipelineNode_Cancelled ("Node.PipelineNode.Cancelled")
#define MaaMsg_Node_RecognitionNode_Cancelled ("Node.RecognitionNode.Cancelled")
#define MaaMsg_Node_ActionNode_Cancelled ("Node.ActionNode.Cancelled")
#define MaaMsg_Node_NextList_Cancelled ("Node.NextList.Cancelled")
#define MaaMsg_Node_Recognition_Cancelled ("Node.Recognition.Cancelled")
#define MaaMsg_Node_Action_Cancelled ("Node.Action.Cancelled")
#define MaaMsg_Node_WaitFreezes_Cancelled ("Node.WaitFreezes.Cancelled")

/** Actual scheduler transition: task_id, from_node_id, to_node_id, from, to,
 * reason (entry/next/on_error/jump_back). An ID of 0 denotes no previous execution.
 * NextList notifications additionally carry list_id, node_id, round, list_type;
 * successful selection carries selected_index (zero based) and reco_id.
 */
#define MaaMsg_Node_Transition ("Node.Transition")

/** @} */
