#!/usr/bin/env python3
"""Synthetic WASM section tests for the payload report (no Emscripten needed)."""
import importlib.util
import pathlib
import unittest

spec = importlib.util.spec_from_file_location("report", pathlib.Path(__file__).with_name("wasm-payload-report.py"))
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)


def leb(value):
    out = bytearray()
    while value > 127:
        out.append((value & 127) | 128)
        value >>= 7
    out.append(value)
    return bytes(out)


def section(kind, body):
    return bytes([kind]) + leb(len(body)) + body


class ReportTest(unittest.TestCase):
    def test_sections_and_duplicates(self):
        shader = b"void main() {\n" + b"float x = 1.0;\n" * 25 + b"}"
        data = b"\0" + shader + b"\0" + shader + b"\0"
        wasm = b"\x00asm\x01\x00\x00\x00" + section(10, b"abc") + section(11, data)
        self.assertEqual(report.inspect_sections(wasm), (3, len(data), 2, len(shader)))

    def test_empty(self):
        self.assertEqual(report.inspect_sections(b"\x00asm\x01\x00\x00\x00"), (0, 0, 0, 0))

    def test_truncated(self):
        with self.assertRaises(ValueError):
            report.inspect_sections(b"\x00asm\x01\x00\x00\x00\x0b\x05x")
        with self.assertRaises(ValueError):
            report.read_uleb(b"\x80", 0)


if __name__ == "__main__":
    unittest.main()
