"""
Pipeline 解析、override_pipeline 和 get_node_data/get_node_object 测试

测试范围：
1. Resource 级别: 加载资源后的 get_node_data / get_node_object
2. Context 级别: override_pipeline / override_next 后的 get_node_data / get_node_object
3. Pipeline 各字段解析: recognition, action, next, on_error, delays, wait_freezes, etc.
4. v1/v2 格式兼容性
5. And/Or 复合识别
6. Node 属性: jump_back, anchor
"""

import os
from itertools import groupby
from pathlib import Path
import sys
import json
import io
import tempfile
from threading import Event, Timer
from time import monotonic, sleep
import unittest
from unittest.mock import patch

# Fix encoding issues on Windows
if sys.stdout.encoding != "utf-8":
    sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8", errors="replace")
if sys.stderr.encoding != "utf-8":
    sys.stderr = io.TextIOWrapper(sys.stderr.buffer, encoding="utf-8", errors="replace")

if len(sys.argv) < 3:
    print("Usage: python pipeline_test.py <binding_dir> <install_dir>")
    sys.exit(1)

binding_dir = Path(sys.argv[1]).resolve()
install_dir = Path(sys.argv[2]).resolve()

os.environ["MAAFW_BINARY_PATH"] = str(f"{install_dir}/bin")
print(f"binding_dir: {binding_dir}")
print(f"install_dir: {install_dir}")

if str(binding_dir) not in sys.path:
    sys.path.insert(0, str(binding_dir))

import numpy as np

from maa.library import Library
from maa.resource import Resource
from maa.controller import CustomController, DbgController, ReplayController
from maa.tasker import Tasker
from maa.toolkit import Toolkit
from maa.custom_action import CustomAction
from maa.custom_recognition import CustomRecognition
from maa.define import LoggingLevelEnum
from maa.context import Context, ContextEventSink
from maa.pipeline import (
    JPipelineData,
    JRecognitionType,
    JActionType,
    JDirectHit,
    JTemplateMatch,
    JFeatureMatch,
    JColorMatch,
    JOCR,
    JNeuralNetworkClassify,
    JNeuralNetworkDetect,
    JAnd,
    JOr,
    JCustomRecognition,
    JClick,
    JLongPress,
    JSwipe,
    JMultiSwipe,
    JTouch,
    JInputText,
    JBindTarget,
    JStartApp,
    JStopApp,
    JScroll,
    JCommand,
    JShell,
    JScreencap,
    JCustomAction,
    JNodeAttr,
    JKey,
    JWaitFreezes,
)


def assert_eq(actual, expected, msg=""):
    if actual != expected:
        raise AssertionError(f"{msg}: expected {expected!r}, got {actual!r}")


def assert_true(condition, msg=""):
    if not condition:
        raise AssertionError(f"{msg}: expected True")


def assert_false(condition, msg=""):
    if condition:
        raise AssertionError(f"{msg}: expected False")


def assert_not_none(value, msg=""):
    if value is None:
        raise AssertionError(f"{msg}: expected not None")


# ============================================================================
# Resource 级别测试
# ============================================================================


def test_resource_get_node_data(resource: Resource):
    """测试 Resource.get_node_data 返回原始 JSON dict"""
    print("\n=== test_resource_get_node_data ===")

    # 测试存在的节点
    node_data = resource.get_node_data("TestBasic")
    assert_not_none(node_data, "TestBasic node_data")
    assert_true(isinstance(node_data, dict), "node_data should be dict")

    # 检查基本字段存在
    assert_true("recognition" in node_data, "recognition field")
    assert_true("action" in node_data, "action field")

    # 测试不存在的节点
    non_exist = resource.get_node_data("NonExistentNode12345")
    assert_eq(non_exist, None, "non-existent node should return None")

    print("  PASS: resource.get_node_data")


def test_resource_get_node_object(resource: Resource):
    """测试 Resource.get_node_object 返回解析后的 JPipelineData 对象"""
    print("\n=== test_resource_get_node_object ===")

    node_obj = resource.get_node_object("TestBasic")
    assert_not_none(node_obj, "TestBasic node_obj")
    assert_true(isinstance(node_obj, JPipelineData), "should be JPipelineData")

    # 验证 recognition
    assert_eq(node_obj.recognition.type, JRecognitionType.DirectHit, "reco type")

    # 验证 action
    assert_eq(node_obj.action.type, JActionType.DoNothing, "action type")

    print("  PASS: resource.get_node_object")


def test_resource_node_list(resource: Resource):
    """测试 Resource.node_list 获取所有节点名列表"""
    print("\n=== test_resource_node_list ===")

    node_list = resource.node_list
    assert_true(isinstance(node_list, list), "node_list should be list")
    assert_true(len(node_list) > 0, "node_list should not be empty")
    assert_true("TestBasic" in node_list, "TestBasic should be in node_list")

    print(f"  Found {len(node_list)} nodes: {node_list[:5]}...")
    print("  PASS: resource.node_list")


def test_and_sub_recognition_dumper_roundtrip():
    """And 内联子识别经过 dump 后仍然可以重新加载"""
    print("\n=== test_and_sub_recognition_dumper_roundtrip ===")

    with tempfile.TemporaryDirectory() as tmp_dir:
        tmp_path = Path(tmp_dir)
        source_dir = tmp_path / "source"
        source_pipeline_dir = source_dir / "pipeline"
        source_pipeline_dir.mkdir(parents=True)
        with open(source_pipeline_dir / "source.json", "w", encoding="utf-8") as file:
            json.dump(
                {
                    "AndTask": {
                        "recognition": {
                            "type": "And",
                            "param": {
                                "all_of": [
                                    {
                                        "sub_name": "OCR1",
                                        "recognition": {
                                            "type": "OCR",
                                            "param": {"expected": ["test"]},
                                        },
                                    }
                                ]
                            },
                        }
                    }
                },
                file,
                indent=4,
            )

        resource = Resource()
        resource.post_bundle(str(source_dir)).wait()
        assert_true(resource.loaded, "source resource should load")

        dumped = resource.get_node_data("AndTask")
        assert_not_none(dumped, "dumped And node")

        roundtrip_dir = tmp_path / "roundtrip"
        roundtrip_pipeline_dir = roundtrip_dir / "pipeline"
        roundtrip_pipeline_dir.mkdir(parents=True)
        with open(roundtrip_pipeline_dir / "roundtrip.json", "w", encoding="utf-8") as file:
            json.dump({"AndTask": dumped}, file, indent=4)

        roundtrip_resource = Resource()
        roundtrip_resource.post_bundle(str(roundtrip_dir)).wait()
        assert_true(roundtrip_resource.loaded, "dumped resource should load again")

    print("  PASS: And sub-recognition dumper/parser round-trip")

def test_color_match_dumper_roundtrip():
    """空的 ColorMatch lower/upper 经过 dump 后仍然可以重新加载"""
    print("\n=== test_color_match_dumper_roundtrip ===")

    with tempfile.TemporaryDirectory() as tmp_dir:
        tmp_path = Path(tmp_dir)
        source_dir = tmp_path / "source"
        source_pipeline_dir = source_dir / "pipeline"
        source_pipeline_dir.mkdir(parents=True)
        with open(source_pipeline_dir / "source.json", "w", encoding="utf-8") as file:
            json.dump(
                {"ColorMatchDefault": {"recognition": "ColorMatch"}},
                file,
                indent=4,
            )

        resource = Resource()
        resource.post_bundle(str(source_dir)).wait()
        assert_true(resource.loaded, "source resource should load")

        dumped = resource.get_node_data("ColorMatchDefault")
        assert_not_none(dumped, "dumped ColorMatch node")

        roundtrip_dir = tmp_path / "roundtrip"
        roundtrip_pipeline_dir = roundtrip_dir / "pipeline"
        roundtrip_pipeline_dir.mkdir(parents=True)
        with open(roundtrip_pipeline_dir / "roundtrip.json", "w", encoding="utf-8") as file:
            json.dump({"ColorMatchDefault": dumped}, file, indent=4)

        roundtrip_resource = Resource()
        roundtrip_resource.post_bundle(str(roundtrip_dir)).wait()
        assert_true(roundtrip_resource.loaded, "dumped resource should load again")

    print("  PASS: ColorMatch dumper/parser round-trip")


# ============================================================================
# Context 级别测试
# ============================================================================


class PipelineTestRecognition(CustomRecognition):
    """用于测试 Context 级别 pipeline 操作的自定义识别器"""

    test_results = {}

    def analyze(
        self, context: Context, argv: CustomRecognition.AnalyzeArg
    ) -> CustomRecognition.AnalyzeResult:
        print(
            f"\n=== PipelineTestRecognition.analyze: {argv.custom_recognition_name} ==="
        )

        try:
            self._run_context_tests(context)
            PipelineTestRecognition.test_results["context_tests"] = True
        except Exception as e:
            print(f"  FAIL: {e}")
            PipelineTestRecognition.test_results["context_tests"] = False
            raise

        return CustomRecognition.AnalyzeResult(box=(0, 0, 100, 100), detail="test")

    def _run_context_tests(self, context: Context):
        # 1. 测试 context.get_node_data
        self._test_context_get_node_data(context)

        # 2. 测试 context.get_node_object
        self._test_context_get_node_object(context)

        # 3. 测试 context.override_pipeline
        self._test_context_override_pipeline(context)

        # 4. 测试 context.override_next
        self._test_context_override_next(context)

        # 5. 测试 And/Or 识别的 override 继承
        self._test_and_or_override_inheritance(context)

        # 5.5 测试 And/Or 节点名称引用
        self._test_and_or_node_reference(context)

        # 6. 测试各种识别类型的解析
        self._test_recognition_types(context)

        # 7. 测试各种动作类型的解析
        self._test_action_types(context)

        # 8. 测试 Node 属性
        self._test_node_attributes(context)

        # 9. 测试 anchor 对象格式
        self._test_anchor_object_format(context)

        # 10. 测试 roi/target 的 anchor 引用
        self._test_roi_target_anchor(context)

        # 11. 测试 v2 格式
        self._test_v2_format(context)

        # 12. 比较 Context 和 Resource 级别
        self._test_context_vs_resource(context)

        self._test_ocr_engine(context)

    def _test_ocr_engine(self, context: Context):
        print("  Testing OCR engine parsing and override...")
        new_ctx = context.clone()
        assert_true(
            new_ctx.override_pipeline(
                {"OcrEngine": {"recognition": "OCR", "expected": "开始"}}
            ),
            "create default OCR node",
        )
        assert_eq(
            new_ctx.get_node_object("OcrEngine").recognition.param.engine,
            "Default",
            "existing OCR nodes retain the default engine",
        )
        assert_true(
            new_ctx.override_pipeline({"OcrEngine": {"engine": "WeChatOCR"}}),
            "select WeChatOCR with v1 override",
        )
        param = new_ctx.get_node_object("OcrEngine").recognition.param
        assert_eq(param.engine, "WeChatOCR", "engine dataclass round trip")
        assert_eq(param.expected, ["开始"], "engine override retains expected")
        assert_eq(
            new_ctx.get_node_data("OcrEngine")["recognition"]["param"]["engine"],
            "WeChatOCR",
            "engine serialized in v2 get_node_data",
        )
        assert_true(
            new_ctx.override_pipeline(
                {
                    "OcrEngine": {
                        "recognition": {
                            "type": "OCR",
                            "param": {"engine": "Default", "only_rec": True},
                        }
                    }
                }
            ),
            "select default engine with v2 override",
        )
        assert_eq(
            new_ctx.get_node_object("OcrEngine").recognition.param.engine,
            "Default",
            "v2 engine round trip",
        )
        assert_false(
            new_ctx.override_pipeline({"OcrEngine": {"engine": "WeChatOCR"}}),
            "WeChatOCR rejects inherited only_rec",
        )
        for name, invalid_param in {
            "UnknownOcrEngine": {"engine": "Unknown"},
            "WeChatOnlyRec": {"engine": "WeChatOCR", "only_rec": True},
            "WeChatModel": {"engine": "WeChatOCR", "model": "custom_model"},
        }.items():
            assert_false(
                new_ctx.override_pipeline(
                    {name: {"recognition": {"type": "OCR", "param": invalid_param}}}
                ),
                f"reject invalid engine configuration: {name}",
            )
        print("    PASS: OCR engine parsing and override")

    def _test_context_get_node_data(self, context: Context):
        print("  Testing context.get_node_data...")

        # 获取原始资源中的节点
        node_data = context.get_node_data("TestBasic")
        assert_not_none(node_data, "context get_node_data")
        assert_true(isinstance(node_data, dict), "should be dict")
        print("    PASS: context.get_node_data")

    def _test_context_get_node_object(self, context: Context):
        print("  Testing context.get_node_object...")

        node_obj = context.get_node_object("TestBasic")
        assert_not_none(node_obj, "context get_node_object")
        assert_true(isinstance(node_obj, JPipelineData), "should be JPipelineData")
        print("    PASS: context.get_node_object")

    def _test_context_override_pipeline(self, context: Context):
        print("  Testing context.override_pipeline...")

        new_ctx = context.clone()

        # 先创建被引用的节点（框架会检查 next 列表中的节点是否存在）
        new_ctx.override_pipeline({"NodeA": {}, "NodeB": {}})

        # 创建新节点
        new_ctx.override_pipeline(
            {
                "OverrideTestNode": {
                    "recognition": "OCR",
                    "expected": ["TestText"],
                    "action": "Click",
                    "target": [100, 200, 50, 50],
                    "next": ["NodeA", "NodeB"],
                    "timeout": 5000,
                    "rate_limit": 500,
                    "pre_delay": 100,
                    "post_delay": 300,
                    "max_hit": 3,
                    "enabled": True,
                    "inverse": False,
                    "anchor": ["my_anchor"],
                    "focus": {"key": "value"},
                    "attach": {"custom_data": 123},
                }
            }
        )

        node_obj = new_ctx.get_node_object("OverrideTestNode")
        assert_not_none(node_obj, "override node should exist")

        # 验证 recognition
        assert_eq(node_obj.recognition.type, JRecognitionType.OCR, "reco type")
        assert_true(isinstance(node_obj.recognition.param, JOCR), "reco param type")
        assert_eq(node_obj.recognition.param.expected, ["TestText"], "expected")

        # 验证 action
        assert_eq(node_obj.action.type, JActionType.Click, "action type")
        assert_true(isinstance(node_obj.action.param, JClick), "action param type")

        # 验证其他字段
        assert_eq(node_obj.timeout, 5000, "timeout")
        assert_eq(node_obj.rate_limit, 500, "rate_limit")
        assert_eq(node_obj.pre_delay, 100, "pre_delay")
        assert_eq(node_obj.post_delay, 300, "post_delay")
        assert_eq(node_obj.max_hit, 3, "max_hit")
        assert_eq(node_obj.enabled, True, "enabled")
        assert_eq(node_obj.inverse, False, "inverse")
        assert_eq(node_obj.anchor, {"my_anchor": "OverrideTestNode"}, "anchor")  # Array format converted to dict with node name
        assert_eq(node_obj.attach.get("custom_data"), 123, "attach")

        # 验证 next 列表解析
        assert_eq(len(node_obj.next), 2, "next length")
        assert_eq(node_obj.next[0].name, "NodeA", "next[0].name")
        assert_eq(node_obj.next[1].name, "NodeB", "next[1].name")

        print("    PASS: context.override_pipeline")

    def _test_context_override_next(self, context: Context):
        print("  Testing context.override_next...")

        new_ctx = context.clone()

        # 先创建被引用的节点（框架会检查 next 列表中的节点是否存在）
        # 对于 [Anchor] 节点，它是锚点引用而不是真正的节点，所以不需要创建
        new_ctx.override_pipeline(
            {
                "OverrideNextTestNode": {},
                "NextNode1": {},
                "NextNode2": {},
                "MyAnchor": {"anchor": ["MyAnchor"]},  # 创建一个带 anchor 的节点
            }
        )

        # 使用 override_next 修改 next 列表
        result = new_ctx.override_next(
            "OverrideNextTestNode",
            ["NextNode1", "[JumpBack]NextNode2", "[Anchor]MyAnchor"],
        )
        assert_true(result, "override_next should succeed")

        node_obj = new_ctx.get_node_object("OverrideNextTestNode")
        assert_eq(len(node_obj.next), 3, "next length after override")
        assert_eq(node_obj.next[0].name, "NextNode1", "next[0].name")
        assert_eq(node_obj.next[0].jump_back, False, "next[0].jump_back")
        assert_eq(node_obj.next[1].name, "NextNode2", "next[1].name")
        assert_eq(node_obj.next[1].jump_back, True, "next[1].jump_back")
        assert_eq(node_obj.next[2].name, "MyAnchor", "next[2].name")
        assert_eq(node_obj.next[2].anchor, True, "next[2].anchor")

        print("    PASS: context.override_next")

    def _test_and_or_override_inheritance(self, context: Context):
        print("  Testing And/Or override inheritance...")

        new_ctx = context.clone()

        # 创建 And 识别节点
        new_ctx.override_pipeline(
            {
                "AndTestNode": {
                    "recognition": {
                        "type": "And",
                        "param": {
                            "all_of": [
                                {"recognition": {"type": "DirectHit"}},
                                {"recognition": {"type": "DirectHit"}},
                            ],
                            "box_index": 1,
                        },
                    },
                },
            }
        )

        # 只修改 box_index，all_of 应该被继承
        new_ctx.override_pipeline(
            {
                "AndTestNode": {
                    "recognition": {"param": {"box_index": 0}},
                },
            }
        )

        and_node_obj = new_ctx.get_node_object("AndTestNode")
        assert_eq(and_node_obj.recognition.type, JRecognitionType.And, "And type")
        assert_true(isinstance(and_node_obj.recognition.param, JAnd), "And param type")
        assert_eq(
            len(and_node_obj.recognition.param.all_of), 2, "all_of should be inherited"
        )
        assert_eq(
            and_node_obj.recognition.param.box_index, 0, "box_index should be updated"
        )

        # 创建 Or 识别节点
        new_ctx.override_pipeline(
            {
                "OrTestNode": {
                    "recognition": {
                        "type": "Or",
                        "param": {
                            "any_of": [
                                {"recognition": {"type": "DirectHit"}},
                            ],
                        },
                    },
                },
            }
        )

        # 用空对象 override，any_of 应该被继承
        new_ctx.override_pipeline({"OrTestNode": {}})

        or_node_obj = new_ctx.get_node_object("OrTestNode")
        assert_eq(or_node_obj.recognition.type, JRecognitionType.Or, "Or type")
        assert_true(isinstance(or_node_obj.recognition.param, JOr), "Or param type")
        assert_eq(
            len(or_node_obj.recognition.param.any_of), 1, "any_of should be inherited"
        )

        print("    PASS: And/Or override inheritance")

    def _test_and_or_node_reference(self, context: Context):
        print("  Testing And/Or node name reference...")

        new_ctx = context.clone()

        # 创建基础识别节点
        new_ctx.override_pipeline(
            {
                "BaseTemplateNode": {
                    "recognition": "TemplateMatch",
                    "template": ["test.png"],
                    "threshold": 0.8,
                },
                "BaseOCRNode": {
                    "recognition": "OCR",
                    "expected": ["hello"],
                },
            }
        )

        # 创建 And 节点，使用节点名称引用
        new_ctx.override_pipeline(
            {
                "AndWithNodeRef": {
                    "recognition": {
                        "type": "And",
                        "param": {
                            "all_of": [
                                "BaseTemplateNode",  # 节点名称引用
                                "BaseOCRNode",  # 节点名称引用
                                {"recognition": {"type": "DirectHit"}},  # 内联定义
                            ],
                            "box_index": 0,
                        },
                    },
                },
            }
        )

        and_node_obj = new_ctx.get_node_object("AndWithNodeRef")
        assert_eq(and_node_obj.recognition.type, JRecognitionType.And, "And type")
        assert_true(isinstance(and_node_obj.recognition.param, JAnd), "And param type")
        # all_of 应该有 3 个元素：2 个字符串引用 + 1 个内联对象
        assert_eq(len(and_node_obj.recognition.param.all_of), 3, "all_of length")
        # 字符串引用保持为字符串
        assert_eq(
            and_node_obj.recognition.param.all_of[0],
            "BaseTemplateNode",
            "all_of[0] is node name reference",
        )
        assert_eq(
            and_node_obj.recognition.param.all_of[1],
            "BaseOCRNode",
            "all_of[1] is node name reference",
        )
        # 内联定义是对象
        assert_true(
            isinstance(and_node_obj.recognition.param.all_of[2], dict),
            "all_of[2] is inline object",
        )

        # 创建 Or 节点，使用节点名称引用
        new_ctx.override_pipeline(
            {
                "OrWithNodeRef": {
                    "recognition": {
                        "type": "Or",
                        "param": {
                            "any_of": [
                                "BaseTemplateNode",  # 节点名称引用
                                {"recognition": {"type": "DirectHit"}},  # 内联定义
                            ],
                        },
                    },
                },
            }
        )

        or_node_obj = new_ctx.get_node_object("OrWithNodeRef")
        assert_eq(or_node_obj.recognition.type, JRecognitionType.Or, "Or type")
        assert_true(isinstance(or_node_obj.recognition.param, JOr), "Or param type")
        assert_eq(len(or_node_obj.recognition.param.any_of), 2, "any_of length")
        assert_eq(
            or_node_obj.recognition.param.any_of[0],
            "BaseTemplateNode",
            "any_of[0] is node name reference",
        )
        assert_true(
            isinstance(or_node_obj.recognition.param.any_of[1], dict),
            "any_of[1] is inline object",
        )

        print("    PASS: And/Or node name reference")

    def _test_recognition_types(self, context: Context):
        print("  Testing recognition types parsing...")

        new_ctx = context.clone()

        # TemplateMatch
        new_ctx.override_pipeline(
            {
                "RecoTemplateMatch": {
                    "recognition": "TemplateMatch",
                    "template": ["test.png"],
                    "threshold": 0.8,
                    "roi": [10, 20, 100, 200],
                    "order_by": "Score",
                    "index": 1,
                    "method": 3,
                    "green_mask": True,
                }
            }
        )
        obj = new_ctx.get_node_object("RecoTemplateMatch")
        assert_eq(
            obj.recognition.type, JRecognitionType.TemplateMatch, "TemplateMatch type"
        )
        param = obj.recognition.param
        assert_true(isinstance(param, JTemplateMatch), "TemplateMatch param")
        assert_eq(param.template, ["test.png"], "template")
        assert_eq(param.threshold, [0.8], "threshold")
        assert_eq(param.order_by, "Score", "order_by")
        assert_eq(param.index, 1, "index")
        assert_eq(param.method, 3, "method")
        assert_eq(param.green_mask, True, "green_mask")

        # FeatureMatch
        new_ctx.override_pipeline(
            {
                "RecoFeatureMatch": {
                    "recognition": "FeatureMatch",
                    "template": ["feature.png"],
                    "detector": "ORB",
                    "count": 10,
                    "ratio": 0.75,
                }
            }
        )
        obj = new_ctx.get_node_object("RecoFeatureMatch")
        assert_eq(
            obj.recognition.type, JRecognitionType.FeatureMatch, "FeatureMatch type"
        )
        param = obj.recognition.param
        assert_true(isinstance(param, JFeatureMatch), "FeatureMatch param")
        assert_eq(param.detector, "ORB", "detector")
        assert_eq(param.count, 10, "count")
        assert_eq(param.ratio, 0.75, "ratio")

        # ColorMatch
        new_ctx.override_pipeline(
            {
                "RecoColorMatch": {
                    "recognition": "ColorMatch",
                    "lower": [[100, 100, 100]],
                    "upper": [[255, 255, 255]],
                    "count": 50,
                    "method": 40,
                    "connected": True,
                }
            }
        )
        obj = new_ctx.get_node_object("RecoColorMatch")
        assert_eq(obj.recognition.type, JRecognitionType.ColorMatch, "ColorMatch type")
        param = obj.recognition.param
        assert_true(isinstance(param, JColorMatch), "ColorMatch param")
        assert_eq(param.lower, [[100, 100, 100]], "lower")
        assert_eq(param.upper, [[255, 255, 255]], "upper")
        assert_eq(param.count, 50, "count")
        assert_eq(param.method, 40, "method")
        assert_eq(param.connected, True, "connected")

        # OCR
        new_ctx.override_pipeline(
            {
                "RecoOCR": {
                    "recognition": "OCR",
                    "expected": ["Hello", "World"],
                    "condition": "$0 != 0",
                    "threshold": 0.5,
                    "replace": [["0", "O"], ["1", "I"]],
                    "only_rec": True,
                    "model": "custom_model",
                    "color_filter": "RecoColorMatch",
                }
            }
        )
        obj = new_ctx.get_node_object("RecoOCR")
        assert_eq(obj.recognition.type, JRecognitionType.OCR, "OCR type")
        param = obj.recognition.param
        assert_true(isinstance(param, JOCR), "OCR param")
        assert_eq(param.expected, ["Hello", "World"], "expected")
        assert_eq(param.condition, "$0 != 0", "condition")
        assert_eq(param.threshold, 0.5, "threshold")
        assert_eq(param.replace, [["0", "O"], ["1", "I"]], "replace")
        assert_eq(param.only_rec, True, "only_rec")
        assert_eq(param.model, "custom_model", "model")
        assert_eq(param.color_filter, "RecoColorMatch", "color_filter")

        # NeuralNetworkClassify
        new_ctx.override_pipeline(
            {
                "RecoNNClassify": {
                    "recognition": "NeuralNetworkClassify",
                    "model": "classify.onnx",
                    "expected": [0, 2],
                    "labels": ["Cat", "Dog", "Mouse"],
                }
            }
        )
        obj = new_ctx.get_node_object("RecoNNClassify")
        assert_eq(
            obj.recognition.type,
            JRecognitionType.NeuralNetworkClassify,
            "NNClassify type",
        )
        param = obj.recognition.param
        assert_true(isinstance(param, JNeuralNetworkClassify), "NNClassify param")
        assert_eq(param.model, "classify.onnx", "model")
        assert_eq(param.expected, [0, 2], "expected")
        assert_eq(param.labels, ["Cat", "Dog", "Mouse"], "labels")

        # NeuralNetworkDetect
        new_ctx.override_pipeline(
            {
                "RecoNNDetect": {
                    "recognition": "NeuralNetworkDetect",
                    "model": "detect.onnx",
                    "expected": [1],
                    "threshold": [0.5],
                }
            }
        )
        obj = new_ctx.get_node_object("RecoNNDetect")
        assert_eq(
            obj.recognition.type, JRecognitionType.NeuralNetworkDetect, "NNDetect type"
        )
        param = obj.recognition.param
        assert_true(isinstance(param, JNeuralNetworkDetect), "NNDetect param")
        assert_eq(param.model, "detect.onnx", "model")
        assert_eq(param.expected, [1], "expected")
        assert_eq(param.threshold, [0.5], "threshold")

        # Custom
        new_ctx.override_pipeline(
            {
                "RecoCustom": {
                    "recognition": "Custom",
                    "custom_recognition": "MyCustomReco",
                    "custom_recognition_param": {"key": "value"},
                    "roi": [0, 0, 100, 100],
                    "index": -1,
                }
            }
        )
        obj = new_ctx.get_node_object("RecoCustom")
        assert_eq(obj.recognition.type, JRecognitionType.Custom, "Custom type")
        param = obj.recognition.param
        assert_true(isinstance(param, JCustomRecognition), "Custom param")
        assert_eq(param.custom_recognition, "MyCustomReco", "custom_recognition")
        assert_eq(
            param.custom_recognition_param, {"key": "value"}, "custom_recognition_param"
        )
        assert_eq(param.index, -1, "index")

        # Custom 的结果顺序由回调决定，order_by 不受支持
        assert_false(
            new_ctx.override_pipeline(
                {
                    "RecoCustomOrderBy": {
                        "recognition": "Custom",
                        "custom_recognition": "MyCustomReco",
                        "order_by": "Horizontal",
                    }
                }
            ),
            "custom order_by should be rejected",
        )

        print("    PASS: recognition types parsing")

    def _test_action_types(self, context: Context):
        print("  Testing action types parsing...")

        new_ctx = context.clone()

        # Click
        new_ctx.override_pipeline(
            {
                "ActClick": {
                    "action": "Click",
                    "target": [100, 200, 50, 50],
                    "target_offset": [10, 10, 0, 0],
                    "contact": 1,
                }
            }
        )
        obj = new_ctx.get_node_object("ActClick")
        assert_eq(obj.action.type, JActionType.Click, "Click type")
        param = obj.action.param
        assert_true(isinstance(param, JClick), "Click param")
        assert_eq(param.contact, 1, "contact")

        # LongPress
        new_ctx.override_pipeline(
            {"ActLongPress": {"action": "LongPress", "duration": 2000}}
        )
        obj = new_ctx.get_node_object("ActLongPress")
        assert_eq(obj.action.type, JActionType.LongPress, "LongPress type")
        param = obj.action.param
        assert_true(isinstance(param, JLongPress), "LongPress param")
        assert_eq(param.duration, 2000, "duration")

        # Swipe
        new_ctx.override_pipeline(
            {
                "ActSwipe": {
                    "action": "Swipe",
                    "begin": [100, 100],
                    "end": [300, 300],
                    "duration": 500,
                }
            }
        )
        obj = new_ctx.get_node_object("ActSwipe")
        assert_eq(obj.action.type, JActionType.Swipe, "Swipe type")
        param = obj.action.param
        assert_true(isinstance(param, JSwipe), "Swipe param")

        # MultiSwipe
        new_ctx.override_pipeline(
            {
                "ActMultiSwipe": {
                    "action": "MultiSwipe",
                    "swipes": [
                        {"begin": [100, 100], "end": [200, 200]},
                        {"starting": 500, "begin": [300, 300], "end": [400, 400]},
                    ],
                }
            }
        )
        obj = new_ctx.get_node_object("ActMultiSwipe")
        assert_eq(obj.action.type, JActionType.MultiSwipe, "MultiSwipe type")
        param = obj.action.param
        assert_true(isinstance(param, JMultiSwipe), "MultiSwipe param")
        assert_eq(len(param.swipes), 2, "swipes count")

        # InputText
        new_ctx.override_pipeline(
            {"ActInputText": {"action": "InputText", "input_text": "Hello World"}}
        )
        obj = new_ctx.get_node_object("ActInputText")
        assert_eq(obj.action.type, JActionType.InputText, "InputText type")
        param = obj.action.param
        assert_true(isinstance(param, JInputText), "InputText param")
        assert_eq(param.input_text, "Hello World", "input_text")

        # StartApp
        new_ctx.override_pipeline(
            {"ActStartApp": {"action": "StartApp", "package": "com.example.app"}}
        )
        obj = new_ctx.get_node_object("ActStartApp")
        assert_eq(obj.action.type, JActionType.StartApp, "StartApp type")
        param = obj.action.param
        assert_true(isinstance(param, JStartApp), "StartApp param")
        assert_eq(param.package, "com.example.app", "package")

        # StopApp
        new_ctx.override_pipeline(
            {"ActStopApp": {"action": "StopApp", "package": "com.example.app"}}
        )
        obj = new_ctx.get_node_object("ActStopApp")
        assert_eq(obj.action.type, JActionType.StopApp, "StopApp type")
        param = obj.action.param
        assert_true(isinstance(param, JStopApp), "StopApp param")
        assert_eq(param.package, "com.example.app", "package")

        # BindTarget
        new_ctx.override_pipeline({"ActBind": {"action": "BindTarget", "win32": {"method": "Desktop"}}})
        param = new_ctx.get_node_object("ActBind").action.param
        assert_true(isinstance(param, JBindTarget), "BindTarget param")
        assert_eq(param.win32, {"method": "Desktop"}, "desktop selector")
        assert_eq(param.bind_timeout, 20000, "default bind_timeout")

        # Command
        new_ctx.override_pipeline(
            {
                "ActCommand": {
                    "action": "Command",
                    "exec": "python",
                    "args": ["script.py", "--arg1"],
                    "detach": True,
                }
            }
        )
        obj = new_ctx.get_node_object("ActCommand")
        assert_eq(obj.action.type, JActionType.Command, "Command type")
        param = obj.action.param
        assert_true(isinstance(param, JCommand), "Command param")
        assert_eq(param.exec, "python", "exec")
        assert_eq(param.args, ["script.py", "--arg1"], "args")
        assert_eq(param.detach, True, "detach")

        # Shell
        new_ctx.override_pipeline(
            {"ActShell": {"action": "Shell", "cmd": "ls -la", "shell_timeout": 30000}}
        )
        obj = new_ctx.get_node_object("ActShell")
        assert_eq(obj.action.type, JActionType.Shell, "Shell type")
        param = obj.action.param
        assert_true(isinstance(param, JShell), "Shell param")
        assert_eq(param.cmd, "ls -la", "cmd")
        assert_eq(param.shell_timeout, 30000, "shell_timeout")

        # Screencap
        new_ctx.override_pipeline(
            {
                "ActScreencap": {
                    "action": "Screencap",
                    "filename": "test_capture",
                    "format": "jpg",
                    "quality": 85,
                }
            }
        )
        obj = new_ctx.get_node_object("ActScreencap")
        assert_eq(obj.action.type, JActionType.Screencap, "Screencap type")
        param = obj.action.param
        assert_true(isinstance(param, JScreencap), "Screencap param")
        assert_eq(param.filename, "test_capture", "filename")
        assert_eq(param.format, "jpg", "format")
        assert_eq(param.quality, 85, "quality")

        # Screencap with defaults
        new_ctx.override_pipeline(
            {"ActScreencapDefault": {"action": "Screencap"}}
        )
        obj = new_ctx.get_node_object("ActScreencapDefault")
        assert_eq(obj.action.type, JActionType.Screencap, "Screencap default type")
        param = obj.action.param
        assert_true(isinstance(param, JScreencap), "Screencap default param")
        assert_eq(param.filename, "", "default filename")
        assert_eq(param.format, "png", "default format")
        assert_eq(param.quality, 100, "default quality")

        # Custom
        new_ctx.override_pipeline(
            {
                "ActCustom": {
                    "action": "Custom",
                    "custom_action": "MyCustomAction",
                    "custom_action_param": {"data": 123},
                }
            }
        )
        obj = new_ctx.get_node_object("ActCustom")
        assert_eq(obj.action.type, JActionType.Custom, "Custom type")
        param = obj.action.param
        assert_true(isinstance(param, JCustomAction), "Custom param")
        assert_eq(param.custom_action, "MyCustomAction", "custom_action")
        assert_eq(param.custom_action_param, {"data": 123}, "custom_action_param")

        # Scroll
        new_ctx.override_pipeline(
            {
                "ActScroll": {
                    "action": "Scroll",
                    "target": [100, 200, 50, 50],
                    "target_offset": [10, 10, 0, 0],
                    "dx": 0,
                    "dy": -360,
                }
            }
        )
        obj = new_ctx.get_node_object("ActScroll")
        assert_eq(obj.action.type, JActionType.Scroll, "Scroll type")
        param = obj.action.param
        assert_true(isinstance(param, JScroll), "Scroll param")
        assert_eq(param.target, [100, 200, 50, 50], "target")
        assert_eq(param.target_offset, [10, 10, 0, 0], "target_offset")
        assert_eq(param.dx, 0, "dx")
        assert_eq(param.dy, -360, "dy")

        # TouchDown
        new_ctx.override_pipeline(
            {
                "ActTouchDown": {
                    "action": "TouchDown",
                    "target": [100, 200, 50, 50],
                    "contact": 1,
                    "pressure": 2,
                    "auto_up": True,
                }
            }
        )
        obj = new_ctx.get_node_object("ActTouchDown")
        assert_eq(obj.action.type, JActionType.TouchDown, "TouchDown type")
        param = obj.action.param
        assert_true(isinstance(param, JTouch), "TouchDown param")
        assert_eq(param.contact, 1, "contact")
        assert_eq(param.pressure, 2, "pressure")
        assert_eq(param.auto_up, True, "auto_up")

        # TouchDown default auto_up
        new_ctx.override_pipeline({"ActTouchDownDefault": {"action": "TouchDown"}})
        obj = new_ctx.get_node_object("ActTouchDownDefault")
        assert_eq(obj.action.type, JActionType.TouchDown, "TouchDown default type")
        param = obj.action.param
        assert_true(isinstance(param, JTouch), "TouchDown default param")
        assert_eq(param.auto_up, False, "default auto_up")

        # KeyDown
        new_ctx.override_pipeline(
            {"ActKeyDown": {"action": "KeyDown", "key": 65, "auto_up": True}}
        )
        obj = new_ctx.get_node_object("ActKeyDown")
        assert_eq(obj.action.type, JActionType.KeyDown, "KeyDown type")
        param = obj.action.param
        assert_true(isinstance(param, JKey), "KeyDown param")
        assert_eq(param.key, 65, "key")
        assert_eq(param.auto_up, True, "auto_up")

        # KeyDown default auto_up
        new_ctx.override_pipeline({"ActKeyDownDefault": {"action": "KeyDown", "key": 66}})
        obj = new_ctx.get_node_object("ActKeyDownDefault")
        assert_eq(obj.action.type, JActionType.KeyDown, "KeyDown default type")
        param = obj.action.param
        assert_true(isinstance(param, JKey), "KeyDown default param")
        assert_eq(param.key, 66, "key")
        assert_eq(param.auto_up, False, "default auto_up")

        print("    PASS: action types parsing")

    def _test_node_attributes(self, context: Context):
        print("  Testing node attributes...")

        new_ctx = context.clone()

        # 先创建被引用的节点（框架会检查 next 列表中的节点是否存在）
        # 注意：[Anchor] 节点是锚点引用，需要有对应的锚点
        new_ctx.override_pipeline(
            {
                "PlainNode": {},
                "JumpBackNode": {},
                "AnchorRef": {"anchor": ["AnchorRef"]},  # 创建带 anchor 的节点
                "ObjectNode": {},
                "AnchorObjNode": {"anchor": ["AnchorObjNode"]},
                "ErrorHandler": {},
            }
        )

        # 测试 next 列表中的节点属性
        new_ctx.override_pipeline(
            {
                "NodeAttrTest": {
                    "next": [
                        "PlainNode",
                        "[JumpBack]JumpBackNode",
                        "[Anchor]AnchorRef",
                        {"name": "ObjectNode", "jump_back": True},
                        {"name": "AnchorObjNode", "anchor": True},
                    ],
                    "on_error": ["[JumpBack]ErrorHandler"],
                }
            }
        )

        obj = new_ctx.get_node_object("NodeAttrTest")

        # 验证 next
        assert_eq(len(obj.next), 5, "next length")
        assert_eq(obj.next[0].name, "PlainNode", "next[0].name")
        assert_eq(obj.next[0].jump_back, False, "next[0].jump_back")
        assert_eq(obj.next[0].anchor, False, "next[0].anchor")

        assert_eq(obj.next[1].name, "JumpBackNode", "next[1].name")
        assert_eq(obj.next[1].jump_back, True, "next[1].jump_back")

        assert_eq(obj.next[2].name, "AnchorRef", "next[2].name")
        assert_eq(obj.next[2].anchor, True, "next[2].anchor")

        assert_eq(obj.next[3].name, "ObjectNode", "next[3].name")
        assert_eq(obj.next[3].jump_back, True, "next[3].jump_back")

        assert_eq(obj.next[4].name, "AnchorObjNode", "next[4].name")
        assert_eq(obj.next[4].anchor, True, "next[4].anchor")

        # 验证 on_error
        assert_eq(len(obj.on_error), 1, "on_error length")
        assert_eq(obj.on_error[0].name, "ErrorHandler", "on_error[0].name")
        assert_eq(obj.on_error[0].jump_back, True, "on_error[0].jump_back")

        print("    PASS: node attributes")

    def _test_anchor_object_format(self, context: Context):
        print("  Testing anchor object format...")

        new_ctx = context.clone()

        # 测试 anchor 的三种格式
        new_ctx.override_pipeline(
            {
                # 格式 1: 字符串
                "AnchorString": {
                    "anchor": "StringAnchor"
                },
                # 格式 2: 字符串数组
                "AnchorArray": {
                    "anchor": ["ArrayAnchor1", "ArrayAnchor2"]
                },
                # 格式 3: 对象 - 映射到特定节点或清除
                "AnchorObject": {
                    "anchor": {
                        "ObjAnchor1": "TargetNode1",
                        "ObjAnchor2": "",  # 空字符串表示清除锚点
                        "ObjAnchor3": "TargetNode2"
                    }
                },
                # 目标节点
                "TargetNode1": {},
                "TargetNode2": {},
            }
        )

        # 验证格式 1: 字符串 (解析时直接设置为当前节点名)
        obj1 = new_ctx.get_node_object("AnchorString")
        assert_not_none(obj1, "AnchorString should exist")
        assert_eq(obj1.anchor, {"StringAnchor": "AnchorString"}, "anchor string format")

        # 验证格式 2: 字符串数组 (解析时直接设置为当前节点名)
        obj2 = new_ctx.get_node_object("AnchorArray")
        assert_not_none(obj2, "AnchorArray should exist")
        assert_eq(obj2.anchor, {"ArrayAnchor1": "AnchorArray", "ArrayAnchor2": "AnchorArray"}, "anchor array format")

        # 验证格式 3: 对象
        obj3 = new_ctx.get_node_object("AnchorObject")
        assert_not_none(obj3, "AnchorObject should exist")
        assert_eq(obj3.anchor.get("ObjAnchor1"), "TargetNode1", "anchor object mapping 1")
        assert_eq(obj3.anchor.get("ObjAnchor2"), "", "anchor object mapping 2 (empty = clear)")
        assert_eq(obj3.anchor.get("ObjAnchor3"), "TargetNode2", "anchor object mapping 3")

        print("    PASS: anchor object format")

    def _test_roi_target_anchor(self, context: Context):
        print("  Testing roi/target anchor reference...")

        new_ctx = context.clone()

        new_ctx.override_pipeline(
            {
                "RoiAnchorTest": {
                    "recognition": "TemplateMatch",
                    "template": ["test.png"],
                    "roi": "[Anchor]MyRoiAnchor",
                    "roi_offset": [10, 20, 0, 0],
                },
                "TargetAnchorClick": {
                    "action": "Click",
                    "target": "[Anchor]MyTargetAnchor",
                    "target_offset": [5, 5, 0, 0],
                },
                "TargetAnchorScroll": {
                    "action": "Scroll",
                    "target": "[Anchor]ScrollAnchor",
                    "dx": 0,
                    "dy": -100,
                },
                "TargetAnchorSwipeBegin": {
                    "action": "Swipe",
                    "begin": "[Anchor]SwipeBeginAnchor",
                    "end": [300, 300],
                },
            }
        )

        # roi anchor
        obj = new_ctx.get_node_object("RoiAnchorTest")
        assert_eq(
            obj.recognition.param.roi,
            "[Anchor]MyRoiAnchor",
            "roi anchor string",
        )
        assert_eq(
            obj.recognition.param.roi_offset, [10, 20, 0, 0], "roi_offset with anchor"
        )

        # target anchor (Click)
        obj = new_ctx.get_node_object("TargetAnchorClick")
        assert_eq(
            obj.action.param.target,
            "[Anchor]MyTargetAnchor",
            "target anchor string",
        )
        assert_eq(
            obj.action.param.target_offset, [5, 5, 0, 0], "target_offset with anchor"
        )

        # target anchor (Scroll)
        obj = new_ctx.get_node_object("TargetAnchorScroll")
        assert_eq(
            obj.action.param.target,
            "[Anchor]ScrollAnchor",
            "scroll target anchor string",
        )

        # begin anchor (Swipe)
        obj = new_ctx.get_node_object("TargetAnchorSwipeBegin")
        assert_eq(
            obj.action.param.begin,
            "[Anchor]SwipeBeginAnchor",
            "swipe begin anchor string",
        )

        print("    PASS: roi/target anchor reference")

    def _test_v2_format(self, context: Context):
        print("  Testing v2 format parsing...")

        new_ctx = context.clone()

        # v2 格式
        new_ctx.override_pipeline(
            {
                "V2FormatNode": {
                    "recognition": {
                        "type": "TemplateMatch",
                        "param": {
                            "template": ["v2.png"],
                            "threshold": 0.9,
                            "roi": [0, 0, 100, 100],
                        },
                    },
                    "action": {
                        "type": "Click",
                        "param": {"target": True, "contact": 2},
                    },
                    "pre_delay": 50,
                    "post_delay": 150,
                }
            }
        )

        obj = new_ctx.get_node_object("V2FormatNode")

        assert_eq(obj.recognition.type, JRecognitionType.TemplateMatch, "v2 reco type")
        assert_eq(obj.recognition.param.template, ["v2.png"], "v2 template")
        assert_eq(obj.recognition.param.threshold, [0.9], "v2 threshold")

        assert_eq(obj.action.type, JActionType.Click, "v2 action type")
        assert_eq(obj.action.param.contact, 2, "v2 contact")

        assert_eq(obj.pre_delay, 50, "v2 pre_delay")
        assert_eq(obj.post_delay, 150, "v2 post_delay")

        print("    PASS: v2 format parsing")

    def _test_context_vs_resource(self, context: Context):
        print("  Testing Context vs Resource get_node...")

        # 从 Resource 获取
        res_data = context.tasker.resource.get_node_data("TestBasic")
        res_obj = context.tasker.resource.get_node_object("TestBasic")

        # 从 Context 获取（未 override 时应该相同）
        ctx_data = context.get_node_data("TestBasic")
        ctx_obj = context.get_node_object("TestBasic")

        assert_eq(res_data, ctx_data, "resource and context node_data should match")
        assert_eq(res_obj.recognition.type, ctx_obj.recognition.type, "reco type match")
        assert_eq(res_obj.action.type, ctx_obj.action.type, "action type match")

        # override 后 Context 应该返回新数据，Resource 不变
        new_ctx = context.clone()
        new_ctx.override_pipeline({"TestBasic": {"action": "Click", "timeout": 99999}})

        new_ctx_obj = new_ctx.get_node_object("TestBasic")
        res_obj_after = context.tasker.resource.get_node_object("TestBasic")

        assert_eq(
            new_ctx_obj.action.type, JActionType.Click, "context overridden action"
        )
        assert_eq(new_ctx_obj.timeout, 99999, "context overridden timeout")
        assert_eq(
            res_obj_after.action.type, JActionType.DoNothing, "resource unchanged"
        )

        print("    PASS: Context vs Resource")


class PipelineTestAction(CustomAction):
    def run(
        self, context: Context, argv: CustomAction.RunArg
    ) -> CustomAction.RunResult:
        return CustomAction.RunResult(success=True)


# ============================================================================
# wait_freezes 测试
# ============================================================================


def test_wait_freezes(context: Context):
    """测试 wait_freezes 参数解析"""
    print("\n=== test_wait_freezes ===")

    new_ctx = context.clone()

    # 简单数值格式
    new_ctx.override_pipeline(
        {"WaitFreezesSimple": {"pre_wait_freezes": 500, "post_wait_freezes": 1000}}
    )

    obj = new_ctx.get_node_object("WaitFreezesSimple")
    assert_eq(obj.pre_wait_freezes.time, 500, "pre_wait_freezes.time")
    assert_eq(obj.post_wait_freezes.time, 1000, "post_wait_freezes.time")

    # 对象格式
    new_ctx.override_pipeline(
        {
            "WaitFreezesObject": {
                "pre_wait_freezes": {
                    "time": 800,
                    "target": [100, 100, 200, 200],
                    "threshold": 0.98,
                    "method": 3,
                    "rate_limit": 500,
                    "timeout": 10000,
                }
            }
        }
    )

    obj = new_ctx.get_node_object("WaitFreezesObject")
    assert_eq(obj.pre_wait_freezes.time, 800, "pre_wait_freezes.time")
    assert_eq(obj.pre_wait_freezes.threshold, 0.98, "threshold")
    assert_eq(obj.pre_wait_freezes.method, 3, "method")
    assert_eq(obj.pre_wait_freezes.rate_limit, 500, "rate_limit")
    assert_eq(obj.pre_wait_freezes.timeout, 10000, "timeout")

    print("  PASS: wait_freezes")


# ============================================================================
# repeat 参数测试
# ============================================================================


def test_repeat_params(context: Context):
    """测试 repeat 相关参数"""
    print("\n=== test_repeat_params ===")

    new_ctx = context.clone()

    new_ctx.override_pipeline(
        {
            "RepeatTest": {
                "repeat": 5,
                "repeat_delay": 300,
                "repeat_wait_freezes": {"time": 200, "threshold": 0.9},
            }
        }
    )

    obj = new_ctx.get_node_object("RepeatTest")
    assert_eq(obj.repeat, 5, "repeat")
    assert_eq(obj.repeat_delay, 300, "repeat_delay")
    assert_eq(obj.repeat_wait_freezes.time, 200, "repeat_wait_freezes.time")
    assert_eq(obj.repeat_wait_freezes.threshold, 0.9, "repeat_wait_freezes.threshold")

    print("  PASS: repeat params")


# ============================================================================
# 负数 roi 和 target 参数测试
# ============================================================================


class TargetController(CustomController):
    def __init__(self):
        super().__init__()
        self.screenshot_count = 0
        self.image_available = False
        self.image_shape = (720, 1280, 3)
        self.scale_points = False
        self.use_touch = False
        self.inputs = []
        self.touch_events = []

    def connect(self):
        return True

    def request_uuid(self):
        return "directhit-target-test"

    def get_features(self):
        # 禁用坐标缩放，避免其初始化截图干扰目标解析测试。
        return (0 if self.scale_points else 1 << 2) | int(self.use_touch)

    def screencap(self):
        self.screenshot_count += 1
        shape = self.image_shape if self.image_available else (0, 0, 3)
        return np.zeros(shape, dtype=np.uint8)

    def click(self, x, y):
        self.inputs.append(("click", x, y))
        return True

    def swipe(self, x1, y1, x2, y2, duration):
        self.inputs.append(("swipe", x1, y1, x2, y2))
        return True

    def touch_down(self, contact, x, y, pressure):
        self.touch_events.append((monotonic(), ("down", contact, x, y, pressure)))
        self.inputs.append(("down", x, y))
        return True

    def touch_move(self, contact, x, y, pressure):
        self.touch_events.append((monotonic(), ("move", contact, x, y, pressure)))
        self.inputs.append(("move", x, y))
        return True

    def touch_up(self, contact):
        self.touch_events.append((monotonic(), ("up", contact)))
        return True

    def scroll(self, dx, dy):
        self.inputs.append(("scroll", dx, dy))
        return True

    def start_app(self, intent):
        return True

    def stop_app(self, intent):
        return True

    def click_key(self, keycode):
        return True

    def input_text(self, text):
        return True

    def key_down(self, keycode):
        return True

    def key_up(self, keycode):
        return True


class TargetAction(CustomAction):
    def __init__(self):
        super().__init__()
        self.boxes = []

    def run(self, context, argv):
        self.boxes.append([argv.box.x, argv.box.y, argv.box.w, argv.box.h])
        return True


class WaitFreezesAction(CustomAction):
    def __init__(self, param, box=None):
        super().__init__()
        self.param = param
        self.box = box
        self.result = None

    def run(self, context, argv):
        self.result = context.wait_freezes(
            box=self.box, wait_freezes_param=self.param
        )
        return True


class WaitFreezesSink(ContextEventSink):
    def __init__(self):
        super().__init__()
        self.succeeded = []

    def on_raw_notification(self, context, msg, details):
        if msg == "Node.WaitFreezes.Succeeded":
            self.succeeded.append(details)


class DirectHitTargetTest(unittest.TestCase):
    def setUp(self):
        self.bundle = tempfile.TemporaryDirectory()
        self.addCleanup(self.bundle.cleanup)
        pipeline_dir = Path(self.bundle.name) / "pipeline"
        pipeline_dir.mkdir()
        (pipeline_dir / "test.json").write_text("{}", encoding="utf-8")
        self.resource = Resource()
        self.assertTrue(self.resource.post_bundle(self.bundle.name).wait().succeeded)
        self.action = TargetAction()
        self.assertTrue(
            self.resource.register_custom_action("TargetProbe", self.action)
        )
        self.controller = TargetController()
        self.assertTrue(self.controller.post_connection().wait().succeeded)
        self.tasker = Tasker()
        self.assertTrue(self.tasker.bind(self.resource, self.controller))

    def run_node(self, node, entry="Target", extra=None):
        node = {"recognition": "DirectHit", "pre_delay": 0, "post_delay": 0, **node}
        pipeline = {"Target": node, **(extra or {})}
        job = self.tasker.post_task(entry, pipeline).wait()
        self.assertTrue(job.succeeded)
        detail = job.get()
        self.assertIsNotNone(detail)
        self.assertTrue(all(n.completed for n in detail.nodes), detail.nodes)
        return detail

    def check_custom(self, param, expected, v2=False, entry="Target", extra=None):
        action_param = {"custom_action": "TargetProbe", **param}
        node = {"roi": [100, 200, 50, 60]}
        if v2:
            node["action"] = {"type": "Custom", "param": action_param}
        else:
            node.update({"action": "Custom", **action_param})
        before = len(self.action.boxes)
        self.run_node(node, entry, extra)
        self.assertEqual(self.action.boxes[before:], [expected])

    def test_custom_without_screenshot(self):
        cases = [
            ({"target": [100, 200, 50, 60]}, [100, 200, 50, 60]),
            ({"target": [100, 200]}, [100, 200, 1, 1]),
            (
                {"target": [100, 200, 50, 60], "target_offset": [5, -10, 2, 3]},
                [105, 190, 52, 63],
            ),
            ({"target": True}, [100, 200, 50, 60]),
            ({}, [100, 200, 50, 60]),
        ]
        for v2 in (False, True):
            for param, expected in cases:
                with self.subTest(v2=v2, param=param):
                    self.check_custom(param, expected, v2)
        self.assertEqual(self.controller.screenshot_count, 0)

    def test_no_controller_uses_same_target_semantics(self):
        cases = [
            (
                {"target": [100, 200, 50, 60], "target_offset": [5, -10, 2, 3]},
                [105, 190, 52, 63],
            ),
            ({"target": [-10, -20, 5, 6]}, [-10, -20, 5, 6]),
            ({"target": [100, 200, 0, 0]}, [100, 200, 0, 0]),
            ({"target": [100, 200, -50, -60]}, [100, 200, -50, -60]),
            ({"target": True, "target_offset": [0, 0, -80, -90]}, [100, 200, -30, -30]),
            ({"target": [5000, 5000, 10, 10]}, [5000, 5000, 10, 10]),
        ]
        for with_controller in (True, False):
            if not with_controller:
                self.tasker = Tasker()
                self.assertTrue(
                    Library.framework().MaaTaskerBindResource(
                        self.tasker._handle, self.resource._handle
                    )
                )
            for param, expected in cases:
                with self.subTest(with_controller=with_controller, param=param):
                    self.check_custom(param, expected)
        self.assertEqual(self.controller.screenshot_count, 0)

    def test_default_directhit_box_stays_empty(self):
        for warm_cache in (False, True):
            if warm_cache:
                self.controller.image_available = True
                self.assertTrue(self.controller.post_screencap().wait().succeeded)
            with self.subTest(warm_cache=warm_cache):
                self.run_node({"action": "Custom", "custom_action": "TargetProbe"})
                self.assertEqual(self.action.boxes[-1], [0, 0, 0, 0])
                self.assertEqual(self.controller.screenshot_count, int(warm_cache))

    def test_targets_after_failed_screenshot(self):
        self.controller.image_available = True
        self.assertTrue(self.controller.post_screencap().wait().succeeded)
        self.controller.image_available = False
        self.assertTrue(self.controller.post_screencap().wait().failed)
        before = self.controller.screenshot_count
        self.check_custom({"target": [100, 200, 50, 60]}, [100, 200, 50, 60])
        self.assertEqual(self.controller.screenshot_count, before)

    def test_previous_node_and_anchor_without_screenshot(self):
        source = {
            "Source": {
                "recognition": "DirectHit",
                "roi": [100, 200, 50, 60],
                "anchor": {"KnownTarget": "Source"},
                "next": ["Target"],
                "pre_delay": 0,
                "post_delay": 0,
            }
        }
        for target in ("Source", "[Anchor]KnownTarget"):
            with self.subTest(target=target):
                self.check_custom(
                    {"target": target, "target_offset": [5, -10, 2, 3]},
                    [105, 190, 52, 63],
                    entry="Source",
                    extra=source,
                )
        self.assertEqual(self.controller.screenshot_count, 0)

    def test_cached_image_normalization_is_preserved(self):
        self.controller.image_available = True
        self.assertTrue(self.controller.post_screencap().wait().succeeded)
        cases = [
            ({"target": [1270, 710, 50, 60]}, [1270, 710, 10, 10]),
            ({"target": [-10, -20, 5, 6]}, [1270, 700, 5, 6]),
            ({"target": [100, 200, 0, 0]}, [100, 200, 1180, 520]),
            ({"target": [100, 200, -50, -60]}, [50, 140, 50, 60]),
            ({"target": True, "target_offset": [0, 0, -80, -90]}, [70, 170, 30, 30]),
            (
                {"target": [5, 5, 10, 10], "target_offset": [-10, -10, 0, 0]},
                [0, 0, 10, 10],
            ),
        ]
        for param, expected in cases:
            with self.subTest(param=param):
                self.check_custom(param, expected)
        self.assertEqual(self.controller.screenshot_count, 1)

    def test_input_actions_without_screenshot(self):
        cases = [
            ({"action": "Click", "target": [100, 200]}, ("click", 100, 200)),
            (
                {"action": "LongPress", "target": [100, 200], "duration": 1},
                ("down", 100, 200),
            ),
            (
                {
                    "action": "Swipe",
                    "begin": [100, 200],
                    "end": [300, 400],
                    "duration": 1,
                },
                ("swipe", 100, 200, 300, 400),
            ),
            (
                {
                    "action": "MultiSwipe",
                    "swipes": [
                        {"begin": [100, 200], "end": [300, 400], "duration": 20}
                    ],
                },
                ("down", 100, 200),
            ),
            ({"action": "TouchDown", "target": [100, 200]}, ("down", 100, 200)),
            ({"action": "TouchMove", "target": [100, 200]}, ("move", 100, 200)),
        ]
        for node, expected in cases:
            with self.subTest(action=node["action"]):
                self.controller.use_touch = node["action"] in (
                    "LongPress",
                    "MultiSwipe",
                )
                before = len(self.controller.inputs)
                self.run_node(node)
                self.assertIn(expected, self.controller.inputs[before:])
        self.assertEqual(self.controller.screenshot_count, 0)

    def test_direct_action_without_screenshot(self):
        job = self.tasker.post_action("Click", JClick(target=(100, 200, 1, 1))).wait()
        self.assertTrue(job.succeeded)
        self.assertTrue(all(n.completed for n in job.get().nodes))
        self.assertEqual(self.controller.inputs, [("click", 100, 200)])
        self.assertEqual(self.controller.screenshot_count, 0)

    def test_target_method_after_offset(self):
        cases = [
            ("Click", {}, "click"),
            ("LongPress", {"duration": 1}, "down"),
            ("TouchDown", {}, "down"),
            ("TouchMove", {}, "move"),
            ("Scroll", {"dy": 1}, "move"),
        ]
        for action, extra, event in cases:
            with self.subTest(action=action):
                self.controller.use_touch = action == "LongPress"
                self.controller.inputs.clear()
                self.run_node({
                    "action": action,
                    "roi": [10, 20, 4, 3],
                    "target": True,
                    "target_offset": [3, 4, 2, 2],
                    "target_method": "Center",
                    **extra,
                })
                self.assertIn((event, 16, 26), self.controller.inputs)

    def assert_sampled_point(self, point, rect, method):
        left, top, width, height = rect
        x, y = point[0] - left, point[1] - top
        self.assertIn(x, range(width))
        self.assertIn(y, range(height))
        if method == "UniformInset":
            self.assertIn(x, range(width // 4, width - width // 4))
            self.assertIn(y, range(height // 4, height - height // 4))
        elif method == "Gaussian" and min(width, height) <= 2:
            self.assertEqual((x, y), (width // 2, height // 2))

    def test_random_target_methods(self):
        for method in ("Gaussian", "Uniform", "UniformInset"):
            for width, height in ((1, 1), (1, 9), (8, 1), (7, 12), (12, 8)):
                with self.subTest(method=method, size=(width, height)):
                    self.controller.inputs.clear()
                    self.run_node({
                        "action": "Click",
                        "target": [27, 44, width, height],
                        "target_offset": [3, -4, 0, 0],
                        "target_method": method,
                        "repeat": 16,
                        "repeat_delay": 0,
                    })
                    self.assertEqual(len(self.controller.inputs), 16)
                    for _, x, y in self.controller.inputs:
                        self.assert_sampled_point((x, y), (30, 40, width, height), method)

    def test_swipe_waypoint_methods(self):
        swipe = {
            "action": "Swipe",
            "begin": [10, 20, 6, 8],
            "begin_offset": [1, 0, 0, 0],
            "begin_method": "UniformInset",
            "end": [[20, 20, 8, 8], [30, 30, 3, 5], [40, 40, 3, 5]],
            "end_offset": [1, -1, 0, 0],
            "end_method": "Center",
            "duration": 10,
        }
        detail = self.run_node(swipe).nodes[0].action.raw_detail
        self.assert_sampled_point(detail["begin"], (11, 20, 6, 8), "UniformInset")
        self.assertEqual(detail["end"], [[25, 23], [32, 31], [42, 41]])
        points = [detail["begin"], *detail["end"]]
        self.assertEqual(
            self.controller.inputs,
            [("swipe", *begin, *end) for begin, end in zip(points, points[1:])],
        )

    def test_multi_swipe_point_methods(self):
        self.controller.use_touch = True
        swipes = [
            {
                "begin": [10, 20, 6, 8],
                "begin_method": "Center",
                "end": [30, 40, 8, 8],
                "end_method": "UniformInset",
                "duration": 10,
            },
            {
                "begin": [60, 70, 8, 8],
                "begin_method": "UniformInset",
                "end": [80, 90, 3, 5],
                "end_method": "Center",
                "duration": 10,
            },
        ]
        detail = self.run_node({"action": "MultiSwipe", "swipes": swipes}).nodes[0].action.raw_detail
        first, second = detail["swipes"]
        self.assertEqual(first["begin"], [13, 24])
        self.assert_sampled_point(first["end"][0], (30, 40, 8, 8), "UniformInset")
        self.assert_sampled_point(second["begin"], (60, 70, 8, 8), "UniformInset")
        self.assertEqual(second["end"], [[81, 92]])

    def test_input_scaling_remains_lazy(self):
        self.controller.scale_points = True
        self.controller.image_available = True
        self.run_node({"action": "Click", "target": [100, 200]})
        self.assertEqual(self.controller.inputs, [("click", 100, 200)])
        self.assertEqual(self.controller.screenshot_count, 1)

    def test_hover_swipe_and_long_press_events(self):
        self.controller.use_touch = True
        self.run_node({
            "action": "Swipe", "begin": [10, 20], "end": [[30, 40], [50, 60]],
            "only_hover": True, "duration": 0, "contact": 2, "pressure": 42,
        })
        self.run_node({
            "action": "LongPress", "target": [70, 80], "duration": 1,
            "contact": 2, "pressure": 77,
        })
        self.assertEqual([event for _, event in self.controller.touch_events], [
            ("move", 2, 10, 20, 42), ("move", 2, 30, 40, 42), ("move", 2, 50, 60, 42),
            ("down", 2, 70, 80, 77), ("up", 2),
        ])

    def test_hover_on_native_swipe_controller(self):
        hover = {
            "action": "Swipe", "begin": [10, 20], "end": [[30, 40], [50, 60]],
            "only_hover": True, "duration": 0, "contact": 2, "pressure": 42,
            "pre_delay": 0, "post_delay": 0,
        }
        self.run_node(hover)
        self.assertEqual(self.controller.inputs, [("move", 10, 20), ("move", 30, 40), ("move", 50, 60)])
        self.assertEqual([event[0] for _, event in self.controller.touch_events], ["move"] * 3)

        self.controller.inputs.clear()
        self.controller.touch_events.clear()
        with patch.object(self.controller, "touch_move", return_value=False) as move:
            detail = self.tasker.post_task("Hover", {"Hover": hover}).wait().get()
        self.assertFalse(detail.nodes[0].action.success)
        move.assert_called_once_with(2, 10, 20, 42)
        self.assertEqual(self.controller.inputs, [])
        self.assertEqual(self.controller.touch_events, [])

    def test_multi_swipe_holds_each_contact_independently(self):
        self.controller.use_touch = True
        pressed = {
            "begin": [10, 20], "end": [[30, 40], [50, 60]], "duration": 0,
            "end_hold": [500, 120], "pressure": 77,
        }
        hover = {
            "begin": [1, 2], "end": [[16, 17], [31, 32]], "duration": 15,
            "only_hover": True, "pressure": 42,
        }
        # The previous scheduler never completed a segment lasting a fraction of a tick.
        watchdog = Timer(10, self.tasker.post_stop)
        watchdog.start()
        try:
            self.run_node({"action": "MultiSwipe", "swipes": [pressed, hover]})
        finally:
            watchdog.cancel()
            watchdog.join()

        events = [event for _, event in self.controller.touch_events]
        first = [event for event in events if event[1] == 0]
        self.assertEqual(first, [
            ("down", 0, 10, 20, 77), ("move", 0, 30, 40, 77),
            ("move", 0, 50, 60, 77), ("up", 0),
        ])
        second = [event for event in events if event[1] == 1]
        waypoints = [("move", 1, 1, 2, 42), ("move", 1, 16, 17, 42), ("move", 1, 31, 32, 42)]
        self.assertEqual(second[0], waypoints[0])
        self.assertEqual(second[-1], waypoints[-1])
        visited = (event for event in second if event in waypoints)
        self.assertEqual([event for event, _ in groupby(visited)], waypoints)
        self.assertTrue(all(event[0] == "move" and event[-1] == 42 for event in second))

        times = {event: timestamp for timestamp, event in self.controller.touch_events}
        self.assertLess(times[first[1]], times[second[-1]])
        self.assertLess(times[second[-1]], times[first[2]])
        self.assertGreaterEqual(times[first[2]] - times[first[1]], 0.48)
        self.assertGreaterEqual(times[first[3]] - times[first[2]], 0.10)

    def test_multi_swipe_duration_starts_after_touch_down(self):
        self.controller.use_touch = True
        down = self.controller.touch_down

        def delayed_down(contact, x, y, pressure):
            sleep(0.08)
            return down(contact, x, y, pressure)

        with patch.object(self.controller, "touch_down", delayed_down):
            self.run_node({"action": "MultiSwipe", "swipes": [
                {"begin": [1, 2], "end": [30, 40], "duration": 40},
            ]})
        times = {event: timestamp for timestamp, event in self.controller.touch_events}
        self.assertGreaterEqual(times[("move", 0, 30, 40, 1)] - times[("down", 0, 1, 2, 1)], 0.025)

    def test_swipe_rejects_empty_path(self):
        for node in [
            {"action": "Swipe", "end": []},
            {"action": "MultiSwipe", "swipes": [{"end": [1, 2]}, {"end": []}]},
        ]:
            with self.subTest(action=node["action"]):
                self.assertFalse(self.resource.override_pipeline({"EmptyPath": node}))

    def test_multi_swipe_reusing_contact(self):
        self.controller.use_touch = True
        first = {"begin": [10, 20], "end": [30, 40], "duration": 10, "end_hold": 20}
        later = {"contact": 1, "begin": [50, 60], "end": [70, 80], "duration": 0}
        # The second array entry defaults to contact 1 and starts first.
        overlap = {"action": "MultiSwipe", "swipes": [{**later, "starting": 20}, first]}
        detail = self.tasker.post_task("Overlap", {"Overlap": {"pre_delay": 0, **overlap}}).wait().get()
        self.assertFalse(detail.nodes[0].action.success)
        self.assertEqual(self.controller.touch_events, [])

        self.run_node({"action": "MultiSwipe", "swipes": [{**later, "starting": 30}, first]})
        self.assertEqual([event for _, event in self.controller.touch_events], [
            ("down", 1, 10, 20, 1), ("move", 1, 30, 40, 1), ("up", 1),
            ("down", 1, 50, 60, 1), ("move", 1, 70, 80, 1), ("up", 1),
        ])

    def test_stop_during_touch_down(self):
        self.controller.use_touch = True
        down = self.controller.touch_down
        up = self.controller.touch_up
        stop_jobs = []
        injected = Event()
        released = Event()

        def stop_before_injection(contact, x, y, pressure):
            stop_jobs.append(self.tasker.post_stop())
            result = down(contact, x, y, pressure)
            injected.set()
            return result

        def on_up(contact):
            result = up(contact)
            released.set()
            return result

        cases = [
            ({"action": "MultiSwipe", "swipes": [{"begin": [1, 2], "end": [3, 4]}]}, ["down", "up"]),
            ({"action": "TouchDown", "target": [1, 2], "auto_up": False}, ["down"]),
        ]
        for node, expected in cases:
            with self.subTest(action=node["action"]):
                self.controller.touch_events.clear()
                injected.clear()
                released.clear()
                with patch.multiple(self.controller, touch_down=stop_before_injection, touch_up=on_up):
                    self.tasker.post_task("Stop", {"Stop": {"pre_delay": 0, "post_delay": 0, **node}}).wait()
                    self.assertTrue(injected.wait(5))
                    stop_jobs.pop().wait()
                    if "up" in expected:
                        self.assertTrue(released.wait(5))
                self.assertEqual([event[0] for _, event in self.controller.touch_events], expected)

    def test_screencap_without_cached_image(self):
        self.controller.image_available = True
        output = Path(self.bundle.name) / "capture.png"
        detail = self.run_node(
            {"action": "Screencap", "filename": str(output.with_suffix(""))}
        )
        self.assertEqual(self.controller.screenshot_count, 1)
        self.assertTrue(output.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(Path(detail.nodes[0].action.raw_detail["filepath"]), output)
        self.assertEqual(detail.nodes[0].recognition.box.w, 0)

    def test_screencap_reuses_cached_image(self):
        self.controller.image_available = True
        self.assertTrue(self.controller.post_screencap().wait().succeeded)
        self.controller.image_available = False
        output = Path(self.bundle.name) / "cached.png"
        self.run_node({"action": "Screencap", "filename": str(output.with_suffix(""))})
        self.assertTrue(output.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(self.controller.screenshot_count, 1)

    def test_command_image_without_cache_and_reuses_cache(self):
        self.controller.image_available = True
        output = Path(self.bundle.name) / "command.png"
        script = (
            "import shutil,sys; "
            "assert sys.argv[1] == sys.argv[2]; "
            "shutil.copyfile(sys.argv[1], sys.argv[3])"
        )
        param = {
            "exec": sys.executable,
            "args": ["-c", script, "{IMAGE}", "{IMAGE}", str(output)],
        }
        for cached in (False, True):
            with self.subTest(cached=cached):
                if cached:
                    output.unlink()
                    self.controller.image_available = False
                self.run_node({"action": {"type": "Command", "param": param}})
                self.assertTrue(output.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"))
                self.assertEqual(self.controller.screenshot_count, 1)
        reference = Path(self.bundle.name) / "reference.png"
        self.run_node(
            {"action": "Screencap", "filename": str(reference.with_suffix(""))}
        )
        self.assertEqual(output.read_bytes(), reference.read_bytes())
        self.assertEqual(self.controller.screenshot_count, 1)

    def test_command_without_image_does_not_capture(self):
        output = Path(self.bundle.name) / "command.txt"
        self.run_node(
            {
                "action": "Command",
                "exec": sys.executable,
                "args": [
                    "-c",
                    "import pathlib,sys; pathlib.Path(sys.argv[1]).write_text(sys.argv[2])",
                    str(output),
                    "{BOX}",
                ],
            }
        )
        self.assertEqual(output.read_text(), "[0,0,0,0]")
        self.assertEqual(self.controller.screenshot_count, 0)

    def test_image_actions_fail_when_capture_fails(self):
        output = Path(self.bundle.name) / "unexpected.txt"
        command = {
            "action": "Command",
            "exec": sys.executable,
            "args": [
                "-c",
                "import pathlib,sys; pathlib.Path(sys.argv[1]).touch()",
                str(output),
                "prefix-{IMAGE}-suffix",
            ],
        }
        cases = [
            {"action": "Screencap", "filename": str(output)},
            command,
            {"action": "Command", "exec": "prefix-{IMAGE}-suffix"},
        ]
        for node in cases:
            with self.subTest(node=node):
                before = self.controller.screenshot_count
                detail = self.tasker.post_task(
                    "Probe", {"Probe": {"pre_delay": 0, "post_delay": 0, **node}}
                ).wait().get()
                self.assertIsNotNone(detail)
                self.assertEqual(len(detail.nodes), 1)
                self.assertFalse(detail.nodes[0].completed)
                self.assertFalse(detail.nodes[0].action.success)
                self.assertEqual(self.controller.screenshot_count, before + 1)
                self.assertFalse(output.exists())
        self.check_custom({"target": [100, 200]}, [100, 200, 1, 1])

    def test_direct_screencap_action_without_cache(self):
        self.controller.image_available = True
        output = Path(self.bundle.name) / "direct.png"
        detail = self.tasker.post_action(
            "Screencap", JScreencap(filename=str(output.with_suffix("")))
        ).wait().get()
        self.assertTrue(all(n.completed for n in detail.nodes))
        self.assertTrue(output.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(self.controller.screenshot_count, 1)

    def check_wait_freezes(self, param, expected, box=None):
        action = WaitFreezesAction(
            JWaitFreezes(time=10, rate_limit=10, timeout=1000, **param), box
        )
        self.assertTrue(self.resource.register_custom_action("FreezeProbe", action))
        sink = WaitFreezesSink()
        sink_id = self.tasker.add_context_sink(sink)
        before = self.controller.screenshot_count
        try:
            self.run_node({"action": "Custom", "custom_action": "FreezeProbe"})
            self.assertEqual(action.result, expected is not None)
            if expected is None:
                self.assertEqual(sink.succeeded, [])
                return
            self.assertEqual(len(sink.succeeded), 1)
            detail = sink.succeeded[0]
            self.assertEqual(detail["roi"], expected)
            self.assertTrue(detail["reco_ids"])
            self.assertEqual(
                self.controller.screenshot_count - before,
                1 + len(detail["reco_ids"]),
            )
            for reco_id in detail["reco_ids"]:
                box = self.tasker.get_recognition_detail(reco_id).box
                self.assertEqual([box.x, box.y, box.w, box.h], expected)
        finally:
            self.tasker.remove_context_sink(sink_id)
            self.resource.unregister_custom_action("FreezeProbe")

    def test_wait_freezes_resolves_target_after_capture(self):
        cases = [
            ({"target": [0, 0, 0, 0]}, [0, 0, 1280, 720]),
            ({"target": [100, 200, -50, -60]}, [50, 140, 50, 60]),
            ({"target": [-100, -100, 50, 60]}, [1180, 620, 50, 60]),
            (
                {"target": [5, 5, 10, 10], "target_offset": [-10, -10, 0, 0]},
                [0, 0, 10, 10],
            ),
        ]
        for param, expected in cases:
            for cached in (False, True):
                with self.subTest(param=param, cached=cached):
                    self.controller.image_available = cached
                    self.controller.post_screencap().wait()
                    self.controller.image_available = True
                    before = self.controller.screenshot_count
                    self.check_wait_freezes(param, expected)
                    self.assertGreaterEqual(self.controller.screenshot_count - before, 2)

    def test_wait_freezes_uses_new_image_size(self):
        self.controller.image_available = True
        self.assertTrue(self.controller.post_screencap().wait().succeeded)
        self.controller.image_shape = (1280, 720, 3)
        self.check_wait_freezes({"target": [0, 0, 0, 0]}, [0, 0, 720, 1280])

    def test_wait_freezes_reresolves_roi_when_screenshot_size_changes(self):
        """横竖屏切换后应按新尺寸重新解析全屏 ROI，而不是沿用首帧 ROI。"""
        self.controller.image_available = True
        self.controller.image_shape = (720, 1280, 3)

        def screencap():
            image = TargetController.screencap(self.controller)
            # 首帧保持 1280x720，之后切到 720x1280。
            if self.controller.screenshot_count == 1:
                self.controller.image_shape = (1280, 720, 3)
            return image

        self.controller.screencap = screencap
        action = WaitFreezesAction(
            JWaitFreezes(
                time=10, rate_limit=10, timeout=1000, target=[0, 0, 0, 0]
            )
        )
        self.assertTrue(self.resource.register_custom_action("FreezeProbe", action))
        sink = WaitFreezesSink()
        sink_id = self.tasker.add_context_sink(sink)
        try:
            self.run_node({"action": "Custom", "custom_action": "FreezeProbe"})
            self.assertTrue(action.result)
            self.assertEqual(len(sink.succeeded), 1)
            self.assertEqual(sink.succeeded[0]["roi"], [0, 0, 720, 1280])

            boxes = []
            missed = 0
            for reco_id in sink.succeeded[0]["reco_ids"]:
                box = self.tasker.get_recognition_detail(reco_id).box
                if box is None:
                    missed += 1
                    continue
                boxes.append([box.x, box.y, box.w, box.h])
            self.assertGreaterEqual(missed, 1)
            self.assertTrue(boxes)
            self.assertTrue(all(box == [0, 0, 720, 1280] for box in boxes))
        finally:
            self.tasker.remove_context_sink(sink_id)
            self.resource.unregister_custom_action("FreezeProbe")

    def test_wait_freezes_empty_self_and_invalid_targets(self):
        self.controller.image_available = True
        for param in ({}, {"target": "MissingNode"}, {"target": "[Anchor]Missing"}):
            with self.subTest(param=param):
                self.check_wait_freezes(param, None)
        self.check_wait_freezes({}, [100, 200, 50, 60], box=(100, 200, 50, 60))
        self.controller.image_available = False
        self.check_wait_freezes({"target": [100, 200, 50, 60]}, None)

    def test_pipeline_wait_freezes_phases(self):
        sink = WaitFreezesSink()
        self.tasker.add_context_sink(sink)
        for phase in ("pre", "post", "repeat"):
            with self.subTest(phase=phase):
                self.controller.image_available = False
                self.controller.post_screencap().wait()
                self.controller.image_available = True
                sink.succeeded.clear()
                node = {
                    "action": "DoNothing",
                    phase + "_wait_freezes": {
                        "time": 10,
                        "target": [0, 0, 0, 0],
                        "rate_limit": 10,
                        "timeout": 1000,
                    },
                }
                if phase == "repeat":
                    node.update(repeat=2, repeat_delay=0)
                self.run_node(node)
                self.assertEqual(len(sink.succeeded), 1)
                self.assertEqual(sink.succeeded[0]["phase"], phase)
                self.assertEqual(sink.succeeded[0]["roi"], [0, 0, 1280, 720])

    def test_mixed_next_still_captures(self):
        self.controller.image_available = True
        self.run_node(
            {
                "action": "Custom",
                "custom_action": "TargetProbe",
                "target": [100, 200, 50, 60],
            },
            entry="Entry",
            extra={
                "Entry": {
                    "next": ["Visual", "Target"],
                    "pre_delay": 0,
                    "post_delay": 0,
                },
                "Visual": {
                    "recognition": "ColorMatch",
                    "lower": [255, 255, 255],
                    "upper": [255, 255, 255],
                },
            },
        )
        self.assertEqual(self.action.boxes, [[100, 200, 50, 60]])
        self.assertEqual(self.controller.screenshot_count, 1)


def run_directhit_target_tests():
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(DirectHitTargetTest)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    if not result.wasSuccessful():
        raise AssertionError("DirectHit target regression tests failed")


def test_negative_roi_and_target(context: Context):
    """测试负数 roi 和 target 参数的解析"""
    print("\n=== test_negative_roi_and_target ===")

    new_ctx = context.clone()

    # 测试负数 roi 坐标（从边缘反向计算）
    new_ctx.override_pipeline(
        {
            "NegativeRoiCoord": {
                "recognition": "TemplateMatch",
                "template": ["test.png"],
                "roi": [-100, -100, 50, 50],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeRoiCoord")
    assert_eq(obj.recognition.param.roi, [-100, -100, 50, 50], "negative roi coords")

    # 测试负数 roi 宽高（xy 作为右下角）
    new_ctx.override_pipeline(
        {
            "NegativeRoiSize": {
                "recognition": "TemplateMatch",
                "template": ["test.png"],
                "roi": [200, 200, -100, -50],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeRoiSize")
    assert_eq(obj.recognition.param.roi, [200, 200, -100, -50], "negative roi size")

    # 测试 roi 宽高为 0（延伸至边缘）
    new_ctx.override_pipeline(
        {
            "ZeroRoiSize": {
                "recognition": "TemplateMatch",
                "template": ["test.png"],
                "roi": [100, 100, 0, 0],
            }
        }
    )
    obj = new_ctx.get_node_object("ZeroRoiSize")
    assert_eq(obj.recognition.param.roi, [100, 100, 0, 0], "zero roi size")

    # 测试组合：负数坐标 + 零宽高（右下角到边缘）
    new_ctx.override_pipeline(
        {
            "NegativeRoiCombo": {
                "recognition": "TemplateMatch",
                "template": ["test.png"],
                "roi": [-100, -100, 0, 0],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeRoiCombo")
    assert_eq(obj.recognition.param.roi, [-100, -100, 0, 0], "negative roi combo")

    # 测试 2 元素数组的负数坐标
    new_ctx.override_pipeline(
        {
            "NegativeRoi2Elem": {
                "recognition": "TemplateMatch",
                "template": ["test.png"],
                "roi": [-50, -50],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeRoi2Elem")
    assert_eq(obj.recognition.param.roi, [-50, -50, 1, 1], "negative roi 2-element")

    # 测试负数 target 坐标
    new_ctx.override_pipeline(
        {
            "NegativeTargetCoord": {
                "action": "Click",
                "target": [-100, -100, 50, 50],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeTargetCoord")
    assert_eq(obj.action.param.target, [-100, -100, 50, 50], "negative target coords")

    # 测试负数 target 宽高
    new_ctx.override_pipeline(
        {
            "NegativeTargetSize": {
                "action": "Click",
                "target": [300, 300, -100, -100],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeTargetSize")
    assert_eq(obj.action.param.target, [300, 300, -100, -100], "negative target size")

    # 测试 2 元素数组的负数 target
    new_ctx.override_pipeline(
        {
            "NegativeTarget2Elem": {
                "action": "Click",
                "target": [-50, -50],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeTarget2Elem")
    assert_eq(obj.action.param.target, [-50, -50, 1, 1], "negative target 2-element")

    # 测试 Swipe 的负数坐标
    new_ctx.override_pipeline(
        {
            "NegativeSwipe": {
                "action": "Swipe",
                "begin": [-100, -100, 50, 50],
                "end": [-50, -50],
            }
        }
    )
    obj = new_ctx.get_node_object("NegativeSwipe")
    assert_eq(obj.action.param.begin, [-100, -100, 50, 50], "negative swipe begin")
    assert_eq(obj.action.param.end[0], [-50, -50, 1, 1], "negative swipe end")

    print("  PASS: negative roi and target")


# ============================================================================
# 主测试流程
# ============================================================================


def create_test_pipeline_resource(resource_dir: Path):
    """创建测试用的 pipeline 资源"""
    pipeline_dir = resource_dir / "pipeline"
    pipeline_dir.mkdir(parents=True, exist_ok=True)

    test_pipeline = {
        "TestBasic": {
            # 使用默认值，用于 Resource 级别测试
        },
        "TestEntry": {
            "next": ["TestReco"],
        },
        "TestReco": {
            "recognition": "Custom",
            "custom_recognition": "PipelineTestReco",
            "action": "Custom",
            "custom_action": "PipelineTestAct",
        },
    }

    with open(pipeline_dir / "test.json", "w", encoding="utf-8") as f:
        json.dump(test_pipeline, f, indent=4)



def pipeline_node_test():
    print(f"MaaFw Version: {Library.version()}")
    Toolkit.init_option(install_dir / "bin")

    PipelineTestRecognition.test_results.clear()

    import tempfile

    with tempfile.TemporaryDirectory() as tmp_dir:
        test_resource_dir = Path(tmp_dir) / "resource"
        create_test_pipeline_resource(test_resource_dir)

        resource = Resource()
        resource.post_bundle(
            str(install_dir / "test" / "PipelineSmoking" / "resource")
        ).wait()
        resource.post_bundle(str(test_resource_dir)).wait()

        if not resource.loaded:
            print("Failed to load resource")
            sys.exit(1)

        resource.register_custom_recognition(
            "PipelineTestReco", PipelineTestRecognition()
        )
        resource.register_custom_action("PipelineTestAct", PipelineTestAction())

        # Resource 级别测试
        test_resource_get_node_data(resource)
        test_resource_get_node_object(resource)
        test_resource_node_list(resource)
        test_and_sub_recognition_dumper_roundtrip()
        test_color_match_dumper_roundtrip()

        dbg_controller = DbgController(
            install_dir / "test" / "PipelineSmoking" / "Screenshot",
        )
        dbg_controller.post_connection().wait()

        tasker = Tasker()
        tasker.bind(resource, dbg_controller)

        if not tasker.inited:
            print("Failed to init tasker")
            sys.exit(1)

        detail = tasker.post_task("TestEntry", {}).wait().get()
        if not detail:
            print("Pipeline task failed")
            sys.exit(1)

        if not PipelineTestRecognition.test_results.get("context_tests"):
            print("Context tests failed")
            sys.exit(1)

        print("\n=== Additional Context-level tests ===")

        class AdditionalTestReco(CustomRecognition):
            def analyze(self, context, argv):
                test_wait_freezes(context)
                test_repeat_params(context)
                test_negative_roi_and_target(context)
                return CustomRecognition.AnalyzeResult(
                    box=(0, 0, 10, 10), detail="done"
                )

        resource.register_custom_recognition("AdditionalTestReco", AdditionalTestReco())

        detail2 = (
            tasker.post_task(
                "AdditionalTest",
                {
                    "AdditionalTest": {
                        "recognition": "Custom",
                        "custom_recognition": "AdditionalTestReco",
                    }
                },
            )
            .wait()
            .get()
        )

        if not detail2:
            print("Additional tests task failed")
            sys.exit(1)

    print("\n" + "=" * 50)
    print("All pipeline tests passed!")
    print("=" * 50)


def pipeline_smoking():
    print("\n" + "=" * 50)
    print("Running pipeline_smoking test...")
    print("=" * 50)

    recording_path = install_dir / "test" / "PipelineSmoking" / "MaaRecording.jsonl"
    resource_dir = install_dir / "test" / "PipelineSmoking" / "resource"

    controller = ReplayController(recording_path)
    ctrl_job = controller.post_connection()

    resource = Resource()
    res_job = resource.post_bundle(str(resource_dir))

    ctrl_job.wait()
    res_job.wait()

    tasker = Tasker()
    tasker.bind(resource, controller)

    if not tasker.inited:
        print("Failed to init tasker")
        sys.exit(1)

    detail = tasker.post_task("Wilderness", {}).wait().get()

    if not detail:
        print("pipeline_smoking task failed")
        sys.exit(1)

    print("pipeline_smoking test passed!")


if __name__ == "__main__":
    run_directhit_target_tests()
    pipeline_node_test()
    pipeline_smoking()
