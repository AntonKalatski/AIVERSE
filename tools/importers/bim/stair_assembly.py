"""Bounded synthetic single-flight assembly, using existing offline geometry kernels."""
import math

RAILS = {'handrail', 'guardrail', 'balustrade'}
MAX_TRIANGLES = 250000
MAX_BOXES = 8192
MAX_PAIRS = 250000


def _index(rows, limit):
    if not isinstance(rows, list) or len(rows) > limit:
        raise ValueError('assembly row budget')
    out = {}
    for r in rows:
        key = r['id']
        if not isinstance(key, str) or not 1 <= len(key) <= 96 or key in out:
            raise ValueError('invalid or duplicate assembly ID')
        out[key] = r
    return out


def terminal_edges(profile, extrusion):
    """Call only after exact stepped-ring validation by stair_mesh."""
    cross = 0 if extrusion[0] else 1
    axis = 1-cross
    ends = [min(p[axis] for p in profile), max(p[axis] for p in profile)]
    tops = [max(p[2] for p in profile if p[axis] == x) for x in ends]
    high = int(tops[1] > tops[0])
    c = profile[0][cross]
    def edge(x, z):
        a = [0.,0.,z]; a[axis] = x; a[cross] = c
        b = a[:]; b[cross] += extrusion[cross]
        return [a,b]
    return edge(ends[1-high],min(p[2] for p in profile)),edge(ends[high],tops[high])


def _compound_boxes(compound):
    origin = compound['originM']
    for b in compound['boxes']:
        h = [(z-a)/2 for a,z in zip(b['minM'],b['maxM'])]
        yield dict(centerM=[o+a+x for o,a,x in zip(origin,b['minM'],h)],
                   axes=[[1,0,0],[0,1,0],[0,0,1]],halfExtentsM=h)


def assemble(doc, orthogonal, oriented):
    if doc.get('schema') != 1 or doc.get('format') != 'aiverse-stair-assembly-fixture' or doc.get('synthetic') is not True:
        raise ValueError('expected explicitly synthetic assembly fixture')
    flight = doc['flight']; flight_id = next(iter(_index([flight],1)))
    parts, slabs = _index(doc['parts'],256), _index(doc['slabs'],16)
    connector = flight['connectorId']
    if not isinstance(connector,str) or not 1<=len(connector)<=96 or connector in parts or connector in slabs or connector==flight_id:
        raise ValueError('invalid connector identity')
    if not slabs or flight_id in parts or flight_id in slabs or set(parts)&set(slabs):
        raise ValueError('assembly identity or slab inventory')
    if any(r.get('connectorId')!=connector for r in parts.values()):
        raise ValueError('part belongs to different connector')
    landings = {k for k,r in parts.items() if r['kind']=='landing'}
    rails = {k for k,r in parts.items() if r['kind'] in RAILS}
    posts = {k for k,r in parts.items() if r['kind']=='post'}
    lower,upper = flight['lowerLandingId'],flight['upperLandingId']
    if lower==upper or landings!={lower,upper} or not rails or not posts or landings|rails|posts!=set(parts):
        raise ValueError('explicit two landings, rails and posts required')
    if any('flightId' in parts[k] or 'railId' in parts[k] for k in landings):
        raise ValueError('unexpected landing owner')
    if any(parts[k].get('flightId')!=flight_id for k in rails|posts) or any('railId' in parts[k] for k in rails):
        raise ValueError('explicit flight ownership required')
    if {parts[k].get('railId') for k in posts}!=rails:
        raise ValueError('each rail requires explicit posts and no orphan post')
    meshes,resources=[],{}
    triangles=boxes=0
    def add(key,kind,mesh,solids):
        nonlocal triangles,boxes
        triangles+=len(mesh['triangles']);boxes+=len(solids)
        if triangles>MAX_TRIANGLES or boxes>MAX_BOXES:
            raise ValueError('assembly geometry budget')
        for b in solids:oriented.rigid_box(b)
        meshes.append((key,kind,mesh));resources[key]=solids
    profile,extrusion=flight['profileM'],flight['extrusionM']
    add(flight_id,'stair',orthogonal.stair_mesh(profile,extrusion),list(_compound_boxes(orthogonal.stair_colliders(profile,extrusion))))
    a,b=terminal_edges(profile,extrusion)
    for k,e,f in ((lower,a,b),(upper,b,a)):
        if not oriented.landing_edge_contact(parts[k]['bounds'],e,f):raise ValueError('landing rim mismatch')
    for k,r in sorted(parts.items()):
        solid=oriented.part_box(r)
        add(k,'slab' if k in landings else 'stair',oriented.box_mesh(solid),[solid])
    for k,r in sorted(slabs.items()):
        if r.get('complete') is not True:raise ValueError('complete synthetic slab inventory required')
        add(k,'slab',orthogonal.slab_mesh(r['bounds'],r['openings'],complete=True),list(_compound_boxes(orthogonal.slab_colliders(r['bounds'],r['openings'],complete=True))))
    pairs=0
    def relation(x,y):
        nonlocal pairs
        pairs+=1
        if pairs>MAX_PAIRS:raise ValueError('assembly contact budget')
        return oriented.box_relation(x,y)['relation']
    supports=resources[flight_id]+resources[lower]+resources[upper]
    contacts=[]
    for k in sorted(posts):
        rail=parts[k]['railId'];solid=resources[k][0]
        contact=relation(solid,resources[rail][0])
        if contact=='separated' or not any(relation(solid,x)!='separated' for x in supports):
            raise ValueError('post lacks geometric rail or support contact')
        contacts.append(dict(postId=k,railId=rail,relation=contact))
    for k in sorted(slabs):
        for x in resources[k]:
            if any(relation(x,y)=='overlap' for y in supports):raise ValueError('slab intersects flight or landing')
    # Separate immutable resources: never weld overlapping rail/post pieces into one batch.
    return dict(meshes=sorted(meshes,key=lambda m:m[0]),resources=resources,
                terminalEdgesM=[a,b],postRailChecks=contacts)
