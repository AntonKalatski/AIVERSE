"""Immutable millimetre layout for the existing building lift controller.

No timeline or controller state is authored here. The reference mesh is closed
and at its source datum; runtime poses are derived by the native owner.
"""
import math

MAX_MM = 100_000_000
MM_TOL = 1e-4  # mm: accommodate floating-point arithmetic, never round sub-mm geometry


def mm(x):
    value = x * 1000
    if not math.isfinite(value) or abs(value) > MAX_MM:
        raise ValueError('motion layout coordinate limit')
    result = round(value)
    if abs(value-result) > MM_TOL:
        raise ValueError('motion layout requires an exact millimetre grid')
    return result


def y_up_mm(p):
    return [mm(p[0]),mm(p[2]),mm(-p[1])]


def motion_layout(doc, doors, cabin, shaft, kernel):
    """Return reference meshes and a synthetic read-only pose binding layout."""
    if doc.get('format')!='aiverse-lift-doors-fixture' or doc.get('schema')!=1 or doc.get('synthetic') is not True:
        raise ValueError('expected explicitly synthetic door fixture')
    source=doc['lift']['shaft']
    if not isinstance(source['stops'],list) or not 2<=len(source['stops'])<=8:
        raise ValueError('existing lift controller supports 2..8 stops')
    out=doors.assemble_doors(doc,cabin,shaft,kernel)
    meshes=out['meshes'];anchor=[min(m['originM'][i] for _,_,m in meshes) for i in range(3)]
    lo,hi=shaft.bounds(source['cabinEnvelope']['bounds'])
    floor=out['referenceFloorM'];thickness=mm(floor-lo[2]);reference=mm(lo[2]-anchor[2])
    if thickness<=0:raise ValueError('invalid platform thickness')
    floors=[];masks={}
    for i,r in enumerate(out['alignments']):
        y=mm(lo[2]-anchor[2]+r['offsetM'])
        if floors and y<=floors[-1]['platformYmm']:raise ValueError('nonincreasing platform elevations')
        floors.append(dict(id=r['stopId'],platformYmm=y))
        for opening in (r['cabinOpeningId'],r['shaftOpeningId']):masks[opening]=masks.get(opening,0)|(1<<i)
    leaves={r['id']:r for r in out['leaves']};moving=set(out['movingIds']);nodes=[]
    for key,_,m in meshes:
        leaf=leaves.get(key)
        group=('cabin-door' if key in moving else 'landing-door') if leaf else ('cabin' if key in moving else 'shaft')
        closed=y_up_mm([x-y for x,y in zip(m['originM'],anchor)])
        slide=y_up_mm(leaf['slideM']) if leaf else [0,0,0]
        if leaf and not any(slide):raise ValueError('zero slide on millimetre grid')
        nodes.append(dict(id=key,group=group,closedMm=closed,slideMm=slide,stopMask=masks[leaf['openingId']] if leaf else 0))
    layout=dict(schema=1,format='aiverse-lift-motion-layout',synthetic=True,units='mm',axis='Y-up',sourceAnchorM=anchor,
                referencePlatformYmm=reference,floorThicknessMm=thickness,
                platformXZMm=[mm(lo[0]-anchor[0]),mm(anchor[1]-hi[1]),mm(hi[0]-anchor[0]),mm(anchor[1]-lo[1])],
                floors=floors,nodes=nodes)
    return meshes,layout


def collision_layout(doc, doors, cabin, shaft, kernel):
    """Same immutable closed pose, plus exact local Y-up axis-aligned boxes."""
    _, motion = motion_layout(doc, doors, cabin, shaft, kernel)
    out = doors.assemble_doors(doc, cabin, shaft, kernel)
    rows = []
    total = 0
    for node in motion['nodes']:
        key = node['id']
        boxes = []
        for box in out['resources'][key]:
            if box['axes'] != shaft.IDENTITY:
                raise ValueError('SpatialWorld lift collision requires axis-aligned boxes')
            c,h = box['centerM'],box['halfExtentsM']
            lo = y_up_mm([c[0]-h[0],c[1]+h[1],c[2]-h[2]])
            hi = y_up_mm([c[0]+h[0],c[1]-h[1],c[2]+h[2]])
            if any(a>=b for a,b in zip(lo,hi)):
                raise ValueError('degenerate collision box')
            boxes.append(lo+hi)
        total += len(boxes)
        if not boxes or total>4096:
            raise ValueError('collision layout box budget')
        rows.append(dict(id=key,boundsMm=boxes))
    return dict(schema=1,format='aiverse-lift-collision-layout',synthetic=True,motion=motion,boxes=rows)
