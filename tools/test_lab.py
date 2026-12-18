# SPDX-License-Identifier: GPL-2.0-only
import unittest
from unittest.mock import patch
import errno
import lab


class Protocol(unittest.TestCase):
    def test_sample(self):
        self.assertEqual(lab.decode(bytes.fromhex("23 01 34 12 01 00")), (291, 4660, 1))

    def test_short(self):
        for n in (0, 1, 5, 7):
            with self.assertRaises(ValueError):
                lab.decode(bytes(n))

    def test_led(self):
        self.assertEqual(lab.check_led("0"), b"\x00")
        self.assertEqual(lab.check_led("1"), b"\x01")
        for x in ("", "2", "-1", "01"):
            with self.assertRaises(ValueError):
                lab.check_led(x)

    def test_key(self):
        self.assertEqual(lab.read_key(bytes(4)), "press")
        self.assertEqual(lab.read_key(bytes([2, 0, 0, 0])), "idle")
        for x in (bytes(1), bytes([1, 0, 0, 0])):
            with self.assertRaises(ValueError):
                lab.read_key(x)

    @patch("lab.os.close")
    @patch("lab.os.open", side_effect=[3, OSError(errno.EBUSY, "busy"), 4])
    def test_exclusive(self, opened, closed):
        lab.exclusive("mock")
        self.assertEqual(opened.call_count, 3)
        self.assertEqual(closed.call_count, 2)


if __name__ == "__main__":
    unittest.main()
