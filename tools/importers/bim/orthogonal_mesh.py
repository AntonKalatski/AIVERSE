"""Deterministic watertight orthogonal solid meshes in metres, offline only."""
import math
from collections import Counter

EPS = 1e-6
MAX_CELLS = 65536


def _vector(v, n):
    return len(v) == n and all(type(x) in (int, float) and math.isfinite(x) for x in v)


def _cuts(values):
    result = sorted(set(values))
    if len(result) < 2 or any(b-a <= EPS for a,b in zip(result,result[1:])):
        raise ValueError('degenerate grid interval')
    return result


def _surface(us, vs, ws, axes, filled, material):
    """Extrude occupied grid cells; shared indexed vertices and boundary faces only."""
    if (len(us)-1)*(len(vs)-1) > MAX_CELLS or not filled or ws[1]-ws[0] <= EPS:
        raise ValueError('mesh budget or empty solid')
    origin = [0.,0.,0.]
    for a, cuts in zip(axes,(us,vs,ws)):
        origin[a] = cuts[0]
    vertices, triangles, normals, uv, materials = [],[],[],[],[]
    lookup = {}
    flip = sum(axes[i]>axes[j] for i in range(3) for j in range(i+1,3)) % 2
    def vertex(k):
        if k not in lookup:
            p = [0.,0.,0.]
            for a,cuts,index in zip(axes,(us,vs,ws),k):
                p[a] = cuts[index]-origin[a]
            lookup[k] = len(vertices)
            vertices.append(p)
        return lookup[k]
    def face(corners, axis, sign):
        if flip:
            corners = corners[::-1]
        ids = [vertex(k) for k in corners]
        normal = [0,0,0]; normal[axes[axis]] = sign
        uv_axes = [a for a in range(3) if a != axes[axis]]
        for tri in ((ids[0],ids[1],ids[2]),(ids[0],ids[2],ids[3])):
            triangles.append(tri); normals.append(normal[:])
            uv.append([[vertices[i][a] for a in uv_axes] for i in tri])
            materials.append(material)
    for i,j in sorted(filled):
        a,b,c,d = (i,j,0),(i+1,j,0),(i+1,j+1,0),(i,j+1,0)
        A,B,C,D = (i,j,1),(i+1,j,1),(i+1,j+1,1),(i,j+1,1)
        face([d,c,b,a],2,-1); face([A,B,C,D],2,1)
        if (i-1,j) not in filled: face([a,A,D,d],0,-1)
        if (i+1,j) not in filled: face([b,c,C,B],0,1)
        if (i,j-1) not in filled: face([a,b,B,A],1,-1)
        if (i,j+1) not in filled: face([d,D,C,c],1,1)
    edges = Counter((a,b) for t in triangles for a,b in zip(t,t[1:]+t[:1]))
    if any(n != 1 or edges[b,a] != 1 for (a,b),n in edges.items()):
        raise ValueError('nonmanifold mesh boundary')
    return dict(originM=origin,positionsM=vertices,triangles=triangles,faceNormals=normals,cornerUvM=uv,materialSlots=materials)


def _slab_grid(slab, openings, *, complete=False):
    """Only a caller-declared complete rectangular slab/void set; not IFC certification."""
    if complete is not True or not _vector(slab,6) or len(openings)>128:
        raise ValueError('complete bounded slab inventory required')
    x0,y0,x1,y1,z0,z1 = slab
    if min(x1-x0,y1-y0,z1-z0)<=EPS:
        raise ValueError('degenerate slab')
    for i,o in enumerate(openings):
        if not _vector(o,6) or not (x0<o[0]<o[2]<x1 and y0<o[1]<o[3]<y1 and o[4]<=z0 and o[5]>=z1):
            raise ValueError('invalid through opening')
        for p in openings[:i]:
            if not (o[2]+EPS<p[0] or p[2]+EPS<o[0] or o[3]+EPS<p[1] or p[3]+EPS<o[1]):
                raise ValueError('touching or overlapping voids')
    us = _cuts([x0,x1]+[o[k] for o in openings for k in (0,2)])
    vs = _cuts([y0,y1]+[o[k] for o in openings for k in (1,3)])
    if (len(us)-1)*(len(vs)-1)>MAX_CELLS:
        raise ValueError('slab grid budget')
    filled = {(i,j) for i in range(len(us)-1) for j in range(len(vs)-1)
              if not any(o[0]<=us[i] and us[i+1]<=o[2] and o[1]<=vs[j] and vs[j+1]<=o[3] for o in openings)}
    return us,vs,[z0,z1],(0,1,2),filled


def _stair_grid(profile, extrusion):
    """Exact orthogonal, monotone stepped profile; reject rather than snap noisy input."""
    if not 4<=len(profile)<=514 or not all(_vector(p,3) for p in profile) or not _vector(extrusion,3):
        raise ValueError('invalid stair profile')
    cross = 0 if extrusion[0] else 1
    axis = 1-cross
    if extrusion[axis]!=0 or extrusion[2]!=0 or abs(extrusion[cross])<=EPS:
        raise ValueError('nonorthogonal stair extrusion')
    c = profile[0][cross]
    if any(p[cross]!=c for p in profile):
        raise ValueError('nonplanar stair profile')
    ring = [(p[axis],p[2]) for p in profile]
    us,vs = _cuts([p[0] for p in ring]),_cuts([p[1] for p in ring])
    n = len(us)-1
    if len(vs)!=n+1 or len(ring)!=2*n+2 or n>256:
        raise ValueError('unsupported stair topology')
    ascending = None
    for direction in (True,False):
        seq = us if direction else us[::-1]
        expected = [(seq[0],vs[0])]
        for i in range(n): expected.extend([(seq[i],vs[i+1]),(seq[i+1],vs[i+1])])
        expected.append((seq[-1],vs[0]))
        for r in (ring,ring[::-1]):
            if any(r[i:]+r[:i]==expected for i in range(len(r))): ascending = direction; break
        if ascending is not None: break
    if ascending is None:
        raise ValueError('unsupported stepped ring')
    filled = {(i,j) for i in range(n) for j in range(i+1 if ascending else n-i)}
    return us,vs,sorted((c,c+extrusion[cross])),(axis,2,cross),filled


MAX_BOXES = 4096


def _compound(us, vs, ws, axes, filled):
    """Partition occupied cells into disjoint rectangular runs, in local metres."""
    if not filled or (len(us)-1)*(len(vs)-1)>MAX_CELLS:
        raise ValueError('collider grid budget or empty solid')
    origin = [0.,0.,0.]
    for a,cuts in zip(axes,(us,vs,ws)):
        origin[a] = cuts[0]
        if not math.isfinite(cuts[-1]-cuts[0]):
            raise ValueError('nonfinite collider extent')
    # Merge identical contiguous runs along the first grid axis. No expansion,
    # no overlap of interiors, no dependence on hash-set iteration order.
    boxes,active = [],{}
    def finish(i0,i1,j0,j1):
        if len(boxes)>=MAX_BOXES:
            raise ValueError('compound collider box budget')
        low,high = [0.,0.,0.],[0.,0.,0.]
        for a,cuts,k,l in zip(axes,(us,vs,ws),(i0,j0,0),(i1,j1,1)):
            low[a],high[a] = cuts[k]-origin[a],cuts[l]-origin[a]
        if any(not math.isfinite(b-a) or b-a<=EPS for a,b in zip(low,high)):
            raise ValueError('invalid collider box extent')
        boxes.append({'minM':low,'maxM':high})
    for i in range(len(us)):
        runs = []
        if i<len(us)-1:
            j=0
            while j<len(vs)-1:
                if (i,j) not in filled:
                    j+=1
                    continue
                start=j
                while j<len(vs)-1 and (i,j) in filled:
                    j+=1
                runs.append((start,j))
        current=set(runs)
        for run in sorted(set(active)-current):
            finish(active.pop(run),i,*run)
        for run in runs:
            active.setdefault(run,i)
    boxes.sort(key=lambda b:(b['minM'],b['maxM']))
    return {'schema':1,'kind':'static-box-compound','units':'m','axis':'Z-up',
            'originM':origin,'boxes':boxes}


def slab_mesh(slab, openings, *, complete=False):
    return _surface(*_slab_grid(slab,openings,complete=complete),'slab')


def stair_mesh(profile, extrusion):
    return _surface(*_stair_grid(profile,extrusion),'stair')


def slab_colliders(slab, openings, *, complete=False):
    """Offline descriptor only; complete inventory must be independently established."""
    return _compound(*_slab_grid(slab,openings,complete=complete))


def stair_colliders(profile, extrusion):
    """Offline descriptor only; no physics-world registration or contact policy."""
    return _compound(*_stair_grid(profile,extrusion))
