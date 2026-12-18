import unittest

import numpy as np

from rdnn import decode_light, encode_light, infer, source


class NetworkTests(unittest.TestCase):
    def test_hdr_round_trip(self):
        values = np.array([0, 1.e-7, 1.e-4, .18, 1, 200, 50000])
        np.testing.assert_allclose(decode_light(encode_light(values)), values, atol=1e-8)

    def test_pool_and_upsample(self):
        planes = {"input": np.arange(16).reshape(4, 4, 1)}
        planes["pooled"] = source(planes, {"from": "input", "mode": "pool"})
        restored = source(planes, {"from": "pooled", "mode": "up"})
        np.testing.assert_array_equal(restored[:, :, 0], [[5, 5, 7, 7], [5, 5, 7, 7],
                                                        [13, 13, 15, 15], [13, 13, 15, 15]])

    def test_unknown_weights_are_refused(self):
        with self.assertRaises(ValueError):
            infer(b"RDNN", np.ones((16, 16, 3)))
