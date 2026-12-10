"""Explicit aggregate stair parts; rectangular solid evidence, not accessibility."""
from collections import defaultdict, Counter
import math

MAX_PARTS = 2048
EPS = 1e-6


def part_kind(entity):
    kind = getattr(entity, 'PredefinedType', None)
    if entity.is_a('IfcSlab') and kind == 'LANDING':
        return 'landing'
    if entity.is_a('IfcRailing'):
        return {'HANDRAIL': 'handrail', 'GUARDRAIL': 'guardrail', 'BALUSTRADE': 'balustrade'}.get(kind)
    return None


def valid_bounds(bounds):
    return (len(bounds) == 6 and all(math.isfinite(v) for v in bounds) and
            all(math.isfinite(bounds[j]-bounds[i]) and bounds[j]-bounds[i] > EPS
                for i,j in ((0,2),(1,3),(4,5))))


def unique_stair_flights(relations, accepted_stairs, occupied_ids, guid):
    """One direct flight of one accepted stair; no inferred ownership."""
    if len(relations) > 65536:
        raise ValueError('IFC aggregate relation budget')
    groups = defaultdict(list)
    edges = 0
    for rel in relations:
        for child in rel.RelatedObjects:
            edges += 1
            if edges > 65536:
                raise ValueError('IFC aggregate edge budget')
            if child.is_a('IfcStairFlight'):
                groups[child.id()].append((rel.RelatingObject,child))
    parent_counts = Counter(p.id() for group in groups.values() for p,_ in group if p.id() in accepted_stairs)
    id_counts = Counter(guid(group[0][1]) for group in groups.values())
    result = {}
    for key, group in groups.items():
        p,c = group[0]
        if (len(group) == 1 and p.id() in accepted_stairs and parent_counts[p.id()] == 1
                and p.is_a('IfcStair') and id_counts[guid(c)] == 1 and guid(c) not in occupied_ids):
            result[key] = (accepted_stairs[p.id()],guid(c))
    return result


def stair_parts(relations, accepted_stairs, void_hosts, occupied_ids, prism, guid, oriented=None, flights=None):
    """Only direct IfcRelAggregates ownership. No proximity or complete inventory claim."""
    if len(relations) > 65536:
        raise ValueError('IFC aggregate relation budget')
    flights = flights or {}
    members = defaultdict(list)
    edges = 0
    for rel in relations:
        parent = rel.RelatingObject
        for child in rel.RelatedObjects:
            edges += 1
            if edges > 65536:
                raise ValueError('IFC aggregate edge budget')
            if child.is_a('IfcRailing') or (child.is_a('IfcSlab') and part_kind(child) == 'landing') or (child.is_a('IfcMember') and getattr(child, 'PredefinedType', None) == 'POST'):
                members[child.id()].append((parent,child))
    relevant = [group for group in members.values() if any(p.id() in accepted_stairs or p.id() in flights for p,_ in group)]
    rail_ids = {child.id() for group in relevant for _,child in group if child.is_a('IfcRailing')}
    posts = [group for group in members.values() if group[0][1].is_a('IfcMember')
             and any(p.id() in rail_ids for p,_ in group)]
    relevant = [group for group in relevant if not group[0][1].is_a('IfcMember')]
    relevant += posts
    if len(relevant) > MAX_PARTS:
        raise ValueError('stair part budget')
    ids = Counter(guid(group[0][1]) for group in relevant)
    rows, diagnostics = [], []
    rails = {}
    for group in relevant:
        parent, child = group[0]
        ident = guid(child)
        try:
            is_post = child.is_a('IfcMember')
            flight_id = None
            if len(group) != 1:
                raise ValueError('ambiguous stair part ownership')
            if is_post:
                if parent.id() not in rails or not parent.is_a('IfcRailing'):
                    raise ValueError('post requires accepted directly aggregated rail')
                connector = rails[parent.id()]['connectorId']
                flight_id = rails[parent.id()].get('flightId')
            elif parent.id() in flights and parent.is_a('IfcStairFlight') and child.is_a('IfcRailing'):
                connector,flight_id = flights[parent.id()]
            else:
                if parent.id() not in accepted_stairs or not parent.is_a('IfcStair'):
                    raise ValueError('ambiguous stair part ownership')
                connector = accepted_stairs[parent.id()]
            if ids[ident] != 1 or ident in occupied_ids:
                raise ValueError('duplicate stair part identity')
            kind = 'post' if is_post else part_kind(child)
            if kind is None:
                raise ValueError('unsupported explicit railing type')
            if child.id() in void_hosts or getattr(child, 'HasOpenings', ()) or getattr(child, 'ContainedInStructure', ()):
                raise ValueError('part has openings or independent spatial containment')
            row = dict(id=ident, connectorId=connector, kind=kind)
            if flight_id:
                row['flightId'] = flight_id
            if is_post:
                row['railId'] = guid(parent)
            try:
                bounds = prism(child)
                if not valid_bounds(bounds):
                    raise ValueError('invalid rectangular part bounds')
                row.update(source='ifc-aggregate-rectangular-solid', bounds=list(bounds))
            except ValueError:
                if oriented is None or kind == 'landing':
                    raise
                row.update(source='ifc-aggregate-oriented-box', orientedBox=oriented(child))
            rows.append(row)
            if child.is_a('IfcRailing'):
                rails[child.id()] = row
        except Exception as exc:
            diagnostics.append(dict(id=ident, type=child.is_a(), reason=str(exc) if isinstance(exc, ValueError)
                                    else 'unsupported stair part representation'))
    return sorted(rows,key=lambda r:r['id']), sorted(diagnostics,key=lambda r:(r['id'],r['reason']))
