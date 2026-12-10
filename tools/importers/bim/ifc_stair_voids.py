"""Conservative geometric stair/void candidates; no semantic association or clearance claim."""
from collections import Counter, defaultdict

TOL = .001


def fits(stair, void, upper_storey):
    """Inputs are already validated stepped geometry and rectangular through voids."""
    if void['storey'] != upper_storey:
        return False
    g = stair['stairGeometry']
    lo, hi = g['lowerEdgeM'][0], g['upperEdgeM'][0]
    s, o = void['slabBounds'], void['bounds']
    if abs(s[5]-hi[2]) > TOL or s[4] <= lo[2]+TOL or s[4] >= hi[2]-TOL:
        return False
    axis = 0 if abs(hi[0]-lo[0]) > TOL else 1
    cross = 1-axis
    sign = 1 if hi[axis] > lo[axis] else -1
    # Include the entire horizontal projection of the solid at slab height,
    # conservatively expanding the lower height threshold by geometry tolerance.
    points = [p for p in g['profileM'] if p[2] >= s[4]-TOL]
    if not points:
        return False
    start = min(p[axis]*sign for p in points)*sign
    end = hi[axis]
    amin, amax = sorted((start,end))
    cmin, cmax = sorted(p[cross] for p in g['upperEdgeM'])
    # The upper terminal edge must meet the opening rim, not float in the void.
    rim = o[axis+2] if sign > 0 else o[axis]
    return (abs(end-rim) <= TOL and o[axis]-TOL <= amin and amax <= o[axis+2]+TOL
            and o[cross]-TOL <= cmin and cmax <= o[cross+2]+TOL)


def stair_void_candidates(stairs, voids, space_storeys):
    groups = defaultdict(list)
    for v in voids:
        groups[v['slabId']].append(v)
    valid = defaultdict(list)
    for group in groups.values():
        first = group[0]
        if any(v['storey'] != first['storey'] or v['slabBounds'] != first['slabBounds'] for v in group):
            continue
        if any(all(min(a['bounds'][i+2],b['bounds'][i+2])-max(a['bounds'][i],b['bounds'][i]) > 0 for i in (0,1))
               for j,a in enumerate(group) for b in group[j+1:]):
            continue
        valid[first['storey']].extend(group)
    pairs, claims = [], Counter()
    for stair in stairs:
        if stair['kind'] != 'stairs' or 'stairGeometry' not in stair or len(stair['spaceIds']) != 2:
            continue
        level = space_storeys[stair['spaceIds'][1]]
        hits = [v for v in valid[level] if fits(stair,v,level)]
        for v in hits:
            claims[v['id']] += 1
        if len(hits) == 1:
            pairs.append({'connectorId':stair['id'],'openingId':hits[0]['id'],'source':'geometric-candidate'})
    return sorted((p for p in pairs if claims[p['openingId']] == 1),key=lambda p:p['connectorId'])
