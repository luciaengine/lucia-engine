import base64
import unittest

import numpy as np

from score import decode, metrics


class CaptureTests(unittest.TestCase):
    def test_linear_hdr(self):
        frame = dict(format="R16G16B16A16_FLOAT", width=1, height=1, writtenThisFrame=True,
                     rawBase64=base64.b64encode(np.array([8, 4, 2, 1], "<f2")).decode(),
                     preExposed=True, preExposure=2)
        np.testing.assert_array_equal(decode(frame), [[[4, 2, 1]]])
        for invalid in [dict(writtenThisFrame=False), dict(preExposure=0), dict(width=2)]:
            with self.assertRaises(ValueError):
                decode(frame | invalid)

    def test_motion_compensation(self):
        target = np.full((1, 1, 3), 2.)
        self.assertEqual(metrics(target, target, None), (0., 1., None))
        self.assertEqual(metrics(target, target, target * 0)[2], 0.)
        self.assertEqual(metrics(target * 2, target, target * 0)[2], 1.)
        with self.assertRaises(ValueError):
            metrics(target, target[:, :0], None)
