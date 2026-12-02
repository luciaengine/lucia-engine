import unittest

from headed_release_smoke import verify_browser_events


def response(status=200):
    return {"method": "Network.responseReceived", "params": {"response": {
        "url": "http://localhost/core/opengine-core.mt.wasm?v=1", "status": status}}}


def console(message):
    return {"method": "Log.entryAdded", "params": {"entry": {"text": message}}}


class HeadedReleaseSmokeTests(unittest.TestCase):
    def test_shader_warning_exception_applies_only_to_missing_cooked_programs(self):
        observations = {}
        verify_browser_events([console("no cooked program GE_LOD_CROSSFADE"), response()], observations)
        self.assertTrue(observations["threadedBinary"])
        for message in ("WebGPU error", "validation error GE_LOD_CROSSFADE", "no cooked program for Default"):
            with self.subTest(message=message):
                observations = {}
                with self.assertRaises(RuntimeError):
                    verify_browser_events([console(message), response()], observations)
                self.assertEqual(observations["errors"], [message])
                self.assertNotIn("threadedBinary", observations)

    def test_threaded_module_must_load_successfully(self):
        for events in ([], [response(404)]):
            with self.subTest(events=events), self.assertRaises(RuntimeError):
                verify_browser_events(events, {})


if __name__ == "__main__":
    unittest.main()
