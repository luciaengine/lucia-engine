import unittest

import numpy as np

from train_filter import samples, train


class FilterTests(unittest.TestCase):
    def test_unseen_edges(self):
        weights, bias, output, offset = train()
        features, same = samples(91, 16384)
        logits = np.maximum(0, features @ weights + bias) @ output + offset
        confidence = 1 / (1 + np.exp(-logits))
        self.assertGreater(np.mean((confidence >= .5) == same), .9)
        self.assertLess(np.mean((confidence - same) ** 2), np.var(same))
