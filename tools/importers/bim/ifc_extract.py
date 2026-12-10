"""Optional offline IFC semantic extraction. No project mutation or mesh approximation."""
import argparse
import json
import math
from pathlib import Path
import re
from ifc_stair_dimensions import stair_dimensions
from ifc_stair_geometry import extract_stair_geometry
from ifc_slab_openings import slab_openings
from ifc_stair_voids import stair_void_candidates
from ifc_stair_parts import stair_parts, unique_stair_flights
from ifc_oriented_box import oriented_box

VERSION = "0.8.5"
MAX_BYTES = 64 * 1024 * 1024
MAX_OBJECTS = 8192
GUID = re.compile(r"[0-3][0-9A-Za-z_$]{21}\Z")
EPS = 1e-6  # metres, for axis alignment only


def guid(entity):
    value = getattr(entity, "GlobalId", None)
    if not isinstance(value, str) or not GUID.fullmatch(value):
        raise ValueError("invalid IFC GlobalID")
    return value


def name(entity):
    return str(getattr(entity, "Name", None) or entity.is_a())[:256]


def rectangle_bounds(points):
    """Four actual 3D profile corners, in metres; reject skew/rotation/tilt."""
    if len(points) != 4 or any(len(p) != 3 or not all(math.isfinite(x) for x in p) for p in points):
        raise ValueError("invalid rectangle points")
    lo = [min(p[i] for p in points) for i in range(3)]
    hi = [max(p[i] for p in points) for i in range(3)]
    if hi[2] - lo[2] > EPS or min(hi[i] - lo[i] for i in (0, 1)) <= EPS:
        raise ValueError("tilted or degenerate rectangle")
    corners = set()
    for p in points:
        key = []
        for i in (0, 1):
            if abs(p[i] - lo[i]) <= EPS:
                key.append(0)
            elif abs(p[i] - hi[i]) <= EPS:
                key.append(1)
            else:
                raise ValueError("not axis-aligned")
        corners.add(tuple(key))
    if len(corners) != 4:
        raise ValueError("not four distinct corners")
    return [lo[0], lo[1], hi[0], hi[1], lo[2]]


def ancestor(entity, kind):
    """Follow explicit spatial containment/aggregation only; reject ambiguity."""
    visited = set()
    while entity is not None:
        key = entity.id()
        if key in visited or len(visited) >= 64:
            raise ValueError("cyclic or excessive spatial ancestry")
        visited.add(key)
        if entity.is_a(kind):
            return entity
        parents = {}
        for rel in getattr(entity, "Decomposes", ()) or ():
            parent = getattr(rel, "RelatingObject", None)
            if parent is not None:
                parents[parent.id()] = parent
        for rel in getattr(entity, "ContainedInStructure", ()) or ():
            parent = rel.RelatingStructure
            parents[parent.id()] = parent
        if len(parents) > 1:
            raise ValueError("ambiguous spatial ancestry")
        entity = next(iter(parents.values()), None)
    raise ValueError("missing " + kind)


def index_space_boundaries(relations):
    """Only direct physical internal boundaries. Never infer from wall adjacency.

    Index all relations by related element, so a door with incomplete or
    contradictory records cannot fall back to a guessed pair.
    """
    result = {}
    if len(relations) > 65536:
        raise ValueError("IFC space boundary budget")
    for rel in relations:
        element = getattr(rel, "RelatedBuildingElement", None)
        if element is not None and (element.is_a("IfcDoor") or element.is_a("IfcOpeningElement") or vertical_kind(element) is not None):
            result.setdefault(element.id(), []).append(rel)
    return result


def door_space_ids(index, door, opening):
    relations = index.get(door.id(), []) + index.get(opening.id(), [])
    if not relations:
        return None
    ids = set()
    for rel in relations:
        space = getattr(rel, "RelatingSpace", None)
        if (space is None or not space.is_a("IfcSpace")
                or getattr(rel, "PhysicalOrVirtualBoundary", None) != "PHYSICAL"
                or getattr(rel, "InternalOrExternalBoundary", None) != "INTERNAL"):
            raise ValueError("unsupported door space boundary")
        ids.add(guid(space))
    if len(ids) != 2:
        raise ValueError("door requires two distinct explicit space boundaries")
    return sorted(ids)


def vertical_kind(element):
    if element.is_a("IfcStair"):
        return "stairs"
    if element.is_a("IfcTransportElement"):
        kind = getattr(element, "PredefinedType", None) or getattr(element, "OperationType", None)
        if kind == "ELEVATOR":
            return "lift"
    return None


def vertical_space_ids(index, element, spaces, storeys):
    """Direct explicit boundaries only; no spatial proximity or name heuristic.

    Boundary association is a topology candidate, not proof of traversability
    or lift capacity. All referenced spaces must be supported landing proxies.
    """
    kind = vertical_kind(element)
    if kind is None:
        raise ValueError("unsupported vertical transport type")
    ids = set()
    for rel in index.get(element.id(), []):
        space = getattr(rel, "RelatingSpace", None)
        if (space is None or not space.is_a("IfcSpace")
                or getattr(rel, "PhysicalOrVirtualBoundary", None) != "PHYSICAL"
                or getattr(rel, "InternalOrExternalBoundary", None) != "INTERNAL"):
            raise ValueError("unsupported vertical space boundary")
        ids.add(guid(space))
    if not 2 <= len(ids) <= 31:
        raise ValueError("vertical connector requires 2..31 explicit spaces")
    if any(ident not in spaces or spaces[ident] not in storeys for ident in ids):
        raise ValueError("unsupported vertical landing space or storey")
    levels = [storeys[spaces[ident]] for ident in ids]
    if len({s["building"] for s in levels}) != 1 or len({spaces[ident] for ident in ids}) != len(ids):
        raise ValueError("vertical connector requires one landing per level in one building")
    building = levels[0]["building"]
    ordered = sorted((s for s in storeys.values() if s["building"] == building),
                     key=lambda s: (s["elevation"],s["id"]))
    rank = {s["id"]:i for i,s in enumerate(ordered)}
    pair = sorted(ids,key=lambda ident:rank[spaces[ident]])
    if kind == "stairs" and any(rank[spaces[b]] != rank[spaces[a]]+1 for a,b in zip(pair,pair[1:])):
        raise ValueError("stair landings must serve consecutive storeys")
    return pair


def extract(model, placement, unit_scale, np):
    if not math.isfinite(unit_scale) or unit_scale <= 0:
        raise ValueError("invalid IFC length unit")
    schema = str(model.schema)
    if schema not in ("IFC2X3", "IFC4"):
        raise ValueError("unsupported IFC schema")
    buildings = model.by_type("IfcBuilding")
    storeys = model.by_type("IfcBuildingStorey")
    spaces = model.by_type("IfcSpace")
    doors = model.by_type("IfcDoor")
    connectors = model.by_type("IfcStair") + [e for e in model.by_type("IfcTransportElement") if vertical_kind(e)=="lift"]
    boundary_index = index_space_boundaries(model.by_type("IfcRelSpaceBoundary"))
    if len(buildings)+len(storeys)+len(spaces)+len(doors)+len(connectors) > MAX_OBJECTS:
        raise ValueError("IFC semantic object budget")
    ids = set()
    for e in buildings+storeys+spaces+doors+connectors:
        ident = guid(e)
        if ident in ids:
            raise ValueError("duplicate IFC GlobalID")
        ids.add(ident)

    def world(e):
        p = getattr(e, "ObjectPlacement", None)
        seen = set()
        while p is not None:
            if not p.is_a("IfcLocalPlacement") or p.id() in seen or len(seen) >= 64:
                raise ValueError("unsupported or cyclic placement")
            seen.add(p.id())
            p = p.PlacementRelTo
        if not seen:
            raise ValueError("missing object placement")
        return placement.get_local_placement(e.ObjectPlacement)

    def prism(e):
        rep = getattr(e, "Representation", None)
        bodies = [r for r in (rep.Representations if rep else ()) if r.RepresentationIdentifier == "Body"]
        if len(bodies) != 1 or len(bodies[0].Items) != 1:
            raise ValueError("expected one Body solid")
        solid = bodies[0].Items[0]
        if solid.is_a() != "IfcExtrudedAreaSolid" or not solid.SweptArea.is_a("IfcRectangleProfileDef"):
            raise ValueError("unsupported body: expected rectangular extrusion")
        profile = solid.SweptArea
        if profile.ProfileType != "AREA":
            raise ValueError("non-area profile")
        # A true rectangle, not a hollow/rounded subtype.
        if profile.is_a() != "IfcRectangleProfileDef":
            raise ValueError("unsupported rectangle subtype")
        matrix = world(e)
        if solid.Position:
            matrix = matrix @ placement.get_axis2placement(solid.Position)
        direction = matrix[:3, :3] @ np.asarray(solid.ExtrudedDirection.DirectionRatios, dtype=float)
        length = float(np.linalg.norm(direction))
        if not math.isfinite(length) or length <= 0 or np.linalg.norm(direction[:2])/length > EPS or direction[2] <= 0:
            raise ValueError("non-upright extrusion")
        if profile.Position:
            matrix = matrix @ placement.get_axis2placement(profile.Position)
        x, y = float(profile.XDim)/2, float(profile.YDim)/2
        height = float(solid.Depth)*unit_scale
        if min(x,y,height) <= 0 or not math.isfinite(height):
            raise ValueError("invalid extrusion dimensions")
        corners = [(matrix @ np.array([a,b,0.,1.]))[:3]*unit_scale for a,b in ((-x,-y),(-x,y),(x,-y),(x,y))]
        bounds = rectangle_bounds(corners)
        return bounds + [bounds[4]+height]

    diagnostics = []
    def reject(e, exc):
        diagnostics.append({"id":guid(e),"type":e.is_a(),"reason":str(exc) if isinstance(exc, ValueError) else "unsupported IFC representation or placement"})
    def ordered(seq):
        return sorted(seq,key=guid)
    out = {"schema":1,"format":"aiverse-bim","synthetic":True,"units":"m","ifcSchema":schema,
           "buildings":[],"storeys":[],"spaces":[],"doors":[],"verticalConnectors":[],"diagnostics":diagnostics}
    for b in ordered(buildings):
        out["buildings"].append({"id":guid(b),"name":name(b)})
    accepted = set()
    for s in ordered(storeys):
        try:
            b = ancestor(s,"IfcBuilding")
            z = float(world(s)[2,3])*unit_scale
            if not math.isfinite(z):
                raise ValueError("invalid storey elevation")
            out["storeys"].append({"id":guid(s),"building":guid(b),"name":name(s),"elevation":z})
            accepted.add(guid(s))
        except Exception as exc:
            reject(s,exc)
    for s in ordered(spaces):
        try:
            storey = guid(ancestor(s,"IfcBuildingStorey"))
            if storey not in accepted:
                raise ValueError("unsupported storey")
            out["spaces"].append({"id":guid(s),"storey":storey,"name":name(s),"bounds":prism(s)})
        except Exception as exc:
            reject(s,exc)
    supported_spaces = {s["id"]: s["storey"] for s in out["spaces"]}
    for d in ordered(doors):
        try:
            storey = guid(ancestor(d,"IfcBuildingStorey"))
            if storey not in accepted:
                raise ValueError("unsupported storey")
            fills = getattr(d,"FillsVoids",()) or ()
            if len(fills) != 1:
                raise ValueError("door requires one explicit opening")
            opening = fills[0].RelatingOpeningElement
            row = {"id":guid(d),"storey":storey,"name":name(d),"openingId":guid(opening),"bounds":prism(opening)}
            pair = door_space_ids(boundary_index,d,opening)
            if pair is not None:
                if any(supported_spaces.get(ident) != storey for ident in pair):
                    raise ValueError("door boundaries reference unsupported or different-storey spaces")
                row["spaceIds"] = pair
            out["doors"].append(row)
        except Exception as exc:
            reject(d,exc)
    storey_rows = {row["id"]:row for row in out["storeys"]}
    voids, void_diagnostics = slab_openings(model.by_type("IfcRelVoidsElement"), prism, ancestor, guid,
                                            storey_rows, ids | {d["openingId"] for d in out["doors"]})
    if len(voids) > 2048:
        raise ValueError("slab opening output budget")
    if voids:
        out["slabOpenings"] = voids
    diagnostics.extend(void_diagnostics)
    space_bounds = {row["id"]:row["bounds"] for row in out["spaces"]}
    # An IFC landing is never inferred from proximity. These are explicit
    # semantic associations; a host must still validate its own plan.
    claimed = {}
    candidates = []
    for element in ordered(connectors):
        try:
            pair = vertical_space_ids(boundary_index,element,supported_spaces,storey_rows)
            candidates.append((element,pair))
            for ident in pair:
                claimed[ident] = claimed.get(ident,0)+1
        except Exception as exc:
            reject(element,exc)
    for element,pair in candidates:
        if any(claimed[ident]!=1 for ident in pair):
            reject(element,ValueError("ambiguous shared vertical landing"))
            continue
        row = {"id":guid(element),"name":name(element),
               "kind":vertical_kind(element),"spaceIds":pair}
        if row["kind"] == "stairs" and len(pair) == 2:
            rise = storey_rows[supported_spaces[pair[1]]]["elevation"] - storey_rows[supported_spaces[pair[0]]]["elevation"]
            try:
                row["stairDimensions"] = stair_dimensions(element, rise, unit_scale)
            except ValueError:
                # Missing or inconsistent attributes are not evidence. Preserve
                # semantic topology and never substitute nominal dimensions.
                pass
        if "stairDimensions" in row:
            try:
                row["stairGeometry"] = extract_stair_geometry(
                    element, world, placement, np, unit_scale, row["stairDimensions"],
                    space_bounds[pair[0]], space_bounds[pair[1]])
            except Exception:
                # The candidate is retained, but unsupported Body geometry is
                # never replaced by a generated staircase.
                diagnostics.append({"id":guid(element),"type":element.is_a(),
                                    "reason":"unsupported or unverified straight stair Body geometry"})
        out["verticalConnectors"].append(row)
    accepted_stair_ids = {row["id"] for row in out["verticalConnectors"] if row["kind"] == "stairs"}
    stair_owners = {e.id():guid(e) for e in connectors if guid(e) in accepted_stair_ids}
    if stair_owners:
        aggregates = model.by_type("IfcRelAggregates")
        occupied = ids | {d["openingId"] for d in out["doors"]} | {v[k] for v in voids for k in ("id","slabId")}
        flights = unique_stair_flights(aggregates, stair_owners, occupied, guid)
        flight_by_stair = {owner:flight for owner,flight in flights.values()}
        for row in out["verticalConnectors"]:
            if row["id"] in flight_by_stair:
                row["stairFlightId"] = flight_by_stair[row["id"]]
        occupied |= set(flight_by_stair.values())
        parts, part_diagnostics = stair_parts(
            aggregates, stair_owners,
            {r.RelatingBuildingElement.id() for r in model.by_type("IfcRelVoidsElement")},
            occupied, prism, guid,
            lambda entity: oriented_box(entity, world, placement, np, unit_scale), flights)
        if parts:
            out["stairParts"] = parts
        diagnostics.extend(part_diagnostics)
    links = stair_void_candidates(out["verticalConnectors"], voids, supported_spaces)
    if links:
        out["stairVoidCandidates"] = links
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--synthetic",action="store_true",required=True,help="confirm fictional fixture only")
    args = parser.parse_args()
    if args.input.suffix.lower() != ".ifc" or args.input.stat().st_size > MAX_BYTES:
        parser.error("expected uncompressed IFC up to 64 MiB")
    try:
        import ifcopenshell
        import ifcopenshell.util.placement as placement
        import ifcopenshell.util.unit as unit
        import numpy as np
    except ImportError:
        parser.error("optional IfcOpenShell 0.8.5 and NumPy are required; see docs/bim-ifc.md")
    if ifcopenshell.version != VERSION:
        parser.error("expected IfcOpenShell " + VERSION)
    model = ifcopenshell.open(str(args.input))
    projects = model.by_type("IfcProject")
    if len(projects) != 1 or not projects[0].UnitsInContext or len([u for u in projects[0].UnitsInContext.Units if getattr(u,"UnitType",None)=="LENGTHUNIT"]) != 1:
        parser.error("expected exactly one explicit project length unit")
    result = extract(model,placement,unit.calculate_unit_scale(model),np)
    data = json.dumps(result,ensure_ascii=False,allow_nan=False,indent=2)+"\n"
    if len(data.encode()) > MAX_BYTES:
        parser.error("semantic output exceeds budget")
    with args.output.open("x",encoding="utf-8") as file:
        file.write(data)


if __name__ == "__main__":
    main()
