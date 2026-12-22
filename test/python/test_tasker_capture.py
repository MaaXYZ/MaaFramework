"""Global evidence policy and execution-time configuration regression tests."""
import ctypes
import json
from pathlib import Path
import tempfile
import unittest

import numpy

from maa.context import ContextEventSink
from maa.define import MaaGlobalOptionEnum
from maa.library import Library
from maa.pipeline import JColorMatch, JDirectHit, JFeatureMatch, JRecognitionType, JTemplateMatch
from maa.resource import Resource
from maa.tasker import Tasker
from test_pipeline_execution import MemoryController


class CaptureSink(ContextEventSink):
    def __init__(self):
        super().__init__()
        self.events = []

    def on_raw_notification(self, context, message, details):
        self.events.append((message, details))
        if message == "Node.Recognition.Starting" and details.get("name") == "Probe":
            context.override_pipeline({"Probe": {"recognition": "DirectHit", "roi": [9, 9, 1, 1]}})


class GlobalCaptureTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        root = Path(self.directory.name)
        (root / "pipeline").mkdir()
        (root / "pipeline" / "test.json").write_text(json.dumps({"Probe": {"recognition": "DirectHit", "roi": [1, 2, 3, 4], "action": "DoNothing"}}))
        self.resource = Resource()
        self.assertTrue(self.resource.post_bundle(root).wait().succeeded)
        self.controller = MemoryController()
        self.assertTrue(self.controller.post_connection().wait().succeeded)
        self.first, self.second = Tasker(), Tasker()
        self.assertTrue(self.first.bind(self.resource, self.controller))
        self.assertTrue(self.second.bind(self.resource, self.controller))
        Tasker.set_debug_mode(False)
        Tasker.set_save_draw(False)
        self.assertTrue(Tasker.set_reco_image_raw(False))
        self.assertTrue(Tasker.set_reco_image_draws(False))
        self.assertTrue(Tasker.set_capture_config(False))
        self.assertTrue(Tasker.set_reco_image_cache_limit(4096))
        self.assertTrue(Tasker.set_reco_image_cache_bytes(64 * 1024 * 1024))
        self.image = numpy.zeros((24, 32, 3), dtype=numpy.uint8)

    def tearDown(self):
        Tasker.set_reco_image_raw(False)
        Tasker.set_reco_image_draws(False)
        Tasker.set_capture_config(False)
        Tasker.set_reco_image_cache_limit(4096)
        Tasker.set_reco_image_cache_bytes(ctypes.c_size_t(-1).value)
        del self.first, self.second, self.controller, self.resource
        self.directory.cleanup()

    def recognize(self, tasker, draw=False):
        kind = JRecognitionType.ColorMatch if draw else JRecognitionType.DirectHit
        param = JColorMatch(lower=[[0, 0, 0]], upper=[[255, 255, 255]]) if draw else JDirectHit()
        result = tasker.post_recognition(kind, param, self.image).wait().get()
        self.assertIsNotNone(result)
        return result.nodes[0].recognition

    def test_global_raw_and_draw_policies_apply_to_existing_and_new_taskers(self):
        for raw, draws in [(True, False), (False, True), (True, True), (False, False)]:
            with self.subTest(raw=raw, draws=draws):
                self.assertTrue(Tasker.set_reco_image_raw(raw))
                self.assertTrue(Tasker.set_reco_image_draws(draws))
                for tasker in (self.first, self.second):
                    detail = self.recognize(tasker, draw=True)
                    self.assertEqual(detail.raw_image.size > 0, raw)
                    self.assertEqual(bool(detail.draw_images), draws)
        self.assertTrue(Tasker.set_reco_image_raw(True))
        third = Tasker()
        self.assertTrue(third.bind(self.resource, self.controller))
        numpy.testing.assert_array_equal(self.recognize(third).raw_image, self.image)

    def test_template_match_draw_keeps_score_visible_at_image_edges(self):
        self.assertTrue(Tasker.set_reco_image_draws(True))
        # Above the box, below it, or inside the image when neither side has room.
        for y, height, label_rows in [
            (96, 16, slice(64, 96)),
            (0, 16, slice(16, 48)),
            # The nominal text height fits above the box, but the brackets would be clipped.
            (17, 16, slice(33, 65)),
            (0, 160, slice(0, 24)),
        ]:
            with self.subTest(y=y, height=height):
                template = numpy.full((height, 16, 3), (100, 0, 0), dtype=numpy.uint8)
                self.assertTrue(self.resource.override_image("edge.png", template))
                roi = (624, y, 16, height)
                # TM_CCORR_NORMED gives 1.000 and 0.800 for these two colors.
                param = JTemplateMatch(template=["edge.png"], roi=roi, method=3)
                labels = []
                for color, score in [((100, 0, 0), 1.0), ((80, 60, 0), 0.8)]:
                    image = numpy.zeros((160, 640, 3), dtype=numpy.uint8)
                    image[y : y + height, 624:] = color
                    result = self.first.post_recognition(JRecognitionType.TemplateMatch, param, image).wait().get()
                    detail = result.nodes[0].recognition
                    self.assertEqual(tuple(detail.box), roi)
                    self.assertAlmostEqual(detail.best_result.score, score, places=5)
                    labels.append(detail.draw_images[0][label_rows, 320:560, 2] > 100)

                # Only the score changes here. A fixed marker or just the box coordinates would be identical.
                self.assertGreater(numpy.count_nonzero(labels[0] != labels[1]), 20)

    def test_template_label_scales_down_on_narrow_images(self):
        self.assertTrue(Tasker.set_reco_image_draws(True))
        template = numpy.full((16, 16, 3), (100, 0, 0), dtype=numpy.uint8)
        self.assertTrue(self.resource.override_image("narrow.png", template))
        param = JTemplateMatch(template=["narrow.png"], roi=(144, 0, 16, 16), method=3)
        heights = []
        for width in (640, 160):
            image = numpy.zeros((128, width, 3), dtype=numpy.uint8)
            image[:16, 144:160] = template
            result = self.first.post_recognition(JRecognitionType.TemplateMatch, param, image).wait().get()
            detail = result.nodes[0].recognition
            self.assertTrue(detail.hit)
            # The same label must shrink to fit, rather than losing its right end.
            rows = numpy.any(detail.draw_images[0][18:52, :width, 2] > 100, axis=1)
            heights.append(numpy.count_nonzero(rows))
        self.assertGreater(heights[1], 0)
        self.assertLess(heights[1], heights[0])

    def test_feature_label_stays_on_the_source_side(self):
        self.assertTrue(Tasker.set_reco_image_draws(True))
        template = numpy.random.default_rng(791).integers(0, 256, (192, 192, 3), dtype=numpy.uint8)
        self.assertTrue(self.resource.override_image("feature.png", template))
        image = numpy.zeros((320, 640, 3), dtype=numpy.uint8)
        image[:192, 448:] = template
        param = JFeatureMatch(template=["feature.png"], roi=(448, 0, 192, 192))
        result = self.first.post_recognition(JRecognitionType.FeatureMatch, param, image).wait().get()
        detail = result.nodes[0].recognition
        self.assertTrue(detail.hit)
        # The label fits below the matched region. The adjacent template panel must remain blank there.
        band = detail.draw_images[0][196:232, :, 2]
        self.assertGreater(numpy.count_nonzero(band[:, 320:632] > 100), 20)
        self.assertEqual(numpy.count_nonzero(band[:, 648:] > 100), 0)

    def test_count_byte_budgets_and_native_diagnostics(self):
        Tasker.set_reco_image_raw(True)
        Tasker.set_reco_image_draws(False)
        Tasker.set_reco_image_cache_limit(1)
        sink = CaptureSink()
        self.first.add_context_sink(sink)
        first = self.recognize(self.first)
        other = self.recognize(self.second)
        second = self.recognize(self.first)
        self.assertEqual(self.second.get_recognition_image_status(other.reco_id), "available")
        self.assertEqual(self.first.get_recognition_detail(first.reco_id).raw_image.size, 0)
        self.assertEqual(self.first.get_recognition_image_status(first.reco_id), "evicted")
        self.assertEqual(self.first.get_recognition_image_status(second.reco_id), "available")
        self.assertGreater(self.first.get_recognition_detail(second.reco_id).raw_image.size, 0)
        Tasker.set_reco_image_cache_bytes(1)
        third = self.recognize(self.first)
        self.assertEqual(third.raw_image.size, 0)
        self.assertEqual(self.first.get_recognition_image_status(third.reco_id), "budget_exceeded")
        other = self.recognize(self.second)
        self.assertEqual(self.second.get_recognition_image_status(other.reco_id), "budget_exceeded")
        self.assertIsNone(self.first.get_recognition_image_status(0))
        terminal = [details for message, details in sink.events if message == "Node.Recognition.Succeeded"][-1]
        self.assertEqual(terminal["reco_details"]["image_status"], "budget_exceeded")

    def test_snapshot_is_actual_input_not_later_context_query(self):
        Tasker.set_capture_config(True)
        sink = CaptureSink()
        self.first.add_context_sink(sink)
        self.assertTrue(self.first.post_task("Probe").wait().succeeded)
        recognition = [details for message, details in sink.events if message.startswith("Node.Recognition.")]
        self.assertEqual(len(recognition), 2)
        self.assertEqual(recognition[0]["pipeline"], recognition[1]["pipeline"])
        self.assertEqual(recognition[0]["pipeline"]["recognition"]["param"]["roi"], [1, 2, 3, 4])
        actions = [details for message, details in sink.events if message.startswith("Node.Action.")]
        self.assertEqual(actions[0]["pipeline"]["recognition"]["param"]["roi"], [9, 9, 1, 1])
        self.assertEqual(actions[0]["pipeline"], actions[1]["pipeline"])

    def test_config_capture_is_opt_in(self):
        sink = CaptureSink()
        self.second.add_context_sink(sink)
        self.recognize(self.second)
        self.assertFalse(any("pipeline" in details for _, details in sink.events))
        self.first.add_context_sink(sink)
        Tasker.set_capture_config(True)
        sink.events.clear()
        self.recognize(self.first)
        self.recognize(self.second)
        recognition = [details for message, details in sink.events if message.startswith("Node.Recognition.")]
        self.assertEqual(len(recognition), 4)
        self.assertTrue(all("pipeline" in details for details in recognition))
        with self.assertRaises(ValueError):
            Tasker.set_reco_image_cache_bytes(2**64)
        with self.assertRaises(ValueError):
            Tasker.set_reco_image_cache_bytes(-1)

    def test_global_options_reject_wrong_native_value_sizes(self):
        value = ctypes.c_uint16(1)
        for key in (
            MaaGlobalOptionEnum.RecoImageRaw,
            MaaGlobalOptionEnum.RecoImageDraws,
            MaaGlobalOptionEnum.RecoImageCacheBytes,
            MaaGlobalOptionEnum.CaptureConfig,
        ):
            with self.subTest(option=key):
                self.assertFalse(Library.framework().MaaGlobalSetOption(key, ctypes.byref(value), ctypes.sizeof(value)))
                self.assertFalse(Library.framework().MaaGlobalSetOption(key, None, ctypes.sizeof(value)))


if __name__ == "__main__":
    unittest.main()
