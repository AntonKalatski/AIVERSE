"""Explicit IFC single-flight dimensions; not a mesh or accessibility proof."""
import math


def stair_dimensions(stair, rise_m, unit_scale):
    if not math.isfinite(rise_m) or rise_m <= 0 or not math.isfinite(unit_scale) or unit_scale <= 0:
        raise ValueError("invalid stair rise or unit scale")
    children = []
    for rel in getattr(stair, "IsDecomposedBy", ()) or ():
        if rel.is_a("IfcRelAggregates"):
            children.extend(rel.RelatedObjects)
    flights = [e for e in children if e.is_a("IfcStairFlight")]
    if len(flights) != 1:
        raise ValueError("expected exactly one explicit stair flight")
    flight = flights[0]
    risers = getattr(flight, "NumberOfRisers", None)
    if risers is None:  # IFC2X3 spelling
        risers = getattr(flight, "NumberOfRiser", None)
    treads = getattr(flight, "NumberOfTreads", None)
    if type(risers) is not int or type(treads) is not int or not 1 <= risers <= 256 or treads not in (risers - 1, risers) or treads < 1:
        raise ValueError("invalid stair riser or tread count")
    dims = []
    for key in ("RiserHeight", "TreadLength"):
        value = getattr(flight, key, None)
        if type(value) not in (int, float):
            raise ValueError("missing stair flight dimension")
        value *= unit_scale
        if not math.isfinite(value) or not 0 < value <= 2:
            raise ValueError("invalid stair flight dimension")
        dims.append(value)
    if abs(risers * dims[0] - rise_m) > 0.01:
        raise ValueError("stair flight rise differs from storey rise")
    return {"source": "ifc-stair-flight-attributes", "risers": risers, "treads": treads,
            "riserHeightM": dims[0], "treadLengthM": dims[1]}
