import importlib.util
from pathlib import Path
import unittest

path = Path(__file__).with_name("ifc_extract.py")
spec = importlib.util.spec_from_file_location("ifc_extract",path)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

class RectangleTests(unittest.TestCase):
    def test_exact(self):
        self.assertEqual(m.rectangle_bounds([(3,2,1),(3,5,1),(7,2,1),(7,5,1)]),[3,2,7,5,1])
    def test_reject_approximation(self):
        for points in [
            [(0,1,0),(1,0,0),(2,1,0),(1,2,0)],
            [(0,0,0),(0,1,0),(1,0,0),(1,1,1)],
            [(0,0,0),(0,0,0),(1,0,0),(1,1,0)],
            [(0,0,0),(0,1,0),(1,0,0),(float("nan"),1,0)]
        ]:
            with self.assertRaises(ValueError):
                m.rectangle_bounds(points)

if __name__ == "__main__":
    unittest.main()
