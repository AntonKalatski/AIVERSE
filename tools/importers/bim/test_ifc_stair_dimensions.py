import unittest
from types import SimpleNamespace as NS
from ifc_stair_dimensions import stair_dimensions


def flight(**overrides):
    attrs = dict(NumberOfRisers=18, NumberOfTreads=17, RiserHeight=180, TreadLength=280)
    attrs.update(overrides)
    return NS(is_a=lambda kind: kind == 'IfcStairFlight', **attrs)


def stair(*flights):
    return NS(IsDecomposedBy=[NS(is_a=lambda kind: kind == 'IfcRelAggregates', RelatedObjects=flights)])


class StairDimensions(unittest.TestCase):
    def test_si_and_legacy(self):
        expected = dict(source='ifc-stair-flight-attributes', risers=18, treads=17, riserHeightM=.18, treadLengthM=.28)
        for f in (flight(), flight(NumberOfRisers=None, NumberOfRiser=18)):
            actual = stair_dimensions(stair(f), 3.24, .001)
            self.assertEqual(actual.keys(), expected.keys())
            for k, v in expected.items():
                if isinstance(v, float): self.assertAlmostEqual(actual[k], v)
                else: self.assertEqual(actual[k], v)

    def test_reject_ambiguous_or_incomplete(self):
        for s in (stair(), stair(flight(), flight()), stair(flight(NumberOfRisers=True)), stair(flight(NumberOfTreads=2)), stair(flight(RiserHeight=None)), stair(flight(TreadLength=float('nan')))):
            with self.assertRaises(ValueError): stair_dimensions(s, 3.24, .001)

    def test_rise_and_scale(self):
        for rise, scale in ((3.3, .001), (3.24, 0), (float('nan'), .001)):
            with self.assertRaises(ValueError): stair_dimensions(stair(flight()), rise, scale)


if __name__ == '__main__': unittest.main()
