"""Offline rigid rectangular solids, local mesh and geometric pair queries (SI, Z-up)."""
import itertools
import math

EPS = 1e-8
CONTACT_TOL = .001


def vector(v):
    if not isinstance(v, (list, tuple)) or len(v) != 3 or not all(type(x) in (int,float) and math.isfinite(x) for x in v):
        raise ValueError('invalid vector')
    return tuple(v)


def dot(a,b):
    return sum(x*y for x,y in zip(a,b))


def cross(a,b):
    return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])


def rigid_box(box):
    c,h=vector(box['centerM']),vector(box['halfExtentsM'])
    if max(map(abs,c))>1e8 or not all(.5e-6<x<=5000 for x in h):
        raise ValueError('box extent or centre out of range')
    axes=tuple(vector(a) for a in box['axes'])
    if len(axes)!=3 or any(abs(dot(a,b)-(i==j))>EPS for i,a in enumerate(axes) for j,b in enumerate(axes)) or abs(dot(cross(*axes[:2]),axes[2])-1)>EPS:
        raise ValueError('expected right-handed orthonormal frame')
    return c,axes,h


def part_box(row):
    """Convert explicit rectangular evidence without inventing a bounding solid."""
    if row.get('source')=='ifc-aggregate-oriented-box' and 'bounds' not in row and row.get('kind')!='landing':
        box=row['orientedBox']
    elif row.get('source')=='ifc-aggregate-rectangular-solid' and 'orientedBox' not in row:
        b=row['bounds']
        if not isinstance(b,(tuple,list)) or len(b)!=6:
            raise ValueError('invalid rectangular bounds')
        lo,hi=vector([b[0],b[1],b[4]]),vector([b[2],b[3],b[5]])
        h=[(y-x)/2 for x,y in zip(lo,hi)]
        box=dict(centerM=[x+d for x,d in zip(lo,h)],axes=[[1,0,0],[0,1,0],[0,0,1]],halfExtentsM=h)
    else:
        raise ValueError('unsupported explicit part geometry')
    c,a,h=rigid_box(box)
    return dict(centerM=list(c),axes=[list(u) for u in a],halfExtentsM=list(h))


def box_mesh(box,material='stair'):
    c,a,h=rigid_box(box)
    signs=list(itertools.product((-1,1),repeat=3))
    positions=[[sum(s[i]*h[i]*a[i][k] for i in range(3)) for k in range(3)] for s in signs]
    triangles,normals,uv=[],[],[]
    for axis in range(3):
        u,v=(axis+1)%3,(axis+2)%3
        for side in (-1,1):
            ring=[]
            for x,y in ((-1,-1),(1,-1),(1,1),(-1,1)):
                s=[0,0,0];s[axis]=side;s[u]=x;s[v]=y
                ring.append(signs.index(tuple(s)))
            if side<0:ring.reverse()
            for t in ((ring[0],ring[1],ring[2]),(ring[0],ring[2],ring[3])):
                triangles.append(t);normals.append([side*x for x in a[axis]])
                uv.append([[(signs[i][u]+1)*h[u],(signs[i][v]+1)*h[v]] for i in t])
    return dict(originM=list(c),positionsM=positions,triangles=triangles,faceNormals=normals,cornerUvM=uv,materialSlots=[material]*12)


def box_relation(first,second):
    """15-axis SAT. Tolerance describes projected gaps, not Euclidean distance.

    'overlap' means every tested projection overlaps by >1 mm; 'near-contact'
    includes slight penetration or gaps within tolerance. Neither proves a joint.
    """
    c,a,h=rigid_box(first);d,b,k=rigid_box(second)
    delta=tuple(y-x for x,y in zip(c,d))
    gaps=[]
    for axis in (*a,*b,*(cross(u,v) for u in a for v in b)):
        length=math.sqrt(dot(axis,axis))
        if length<=1e-10:continue
        n=tuple(x/length for x in axis)
        gaps.append(abs(dot(delta,n))-sum(e*abs(dot(n,u)) for e,u in zip(h,a))-sum(e*abs(dot(n,u)) for e,u in zip(k,b)))
    gap=max(gaps)
    return dict(relation='separated' if gap>CONTACT_TOL else 'overlap' if gap<-CONTACT_TOL else 'near-contact',maxProjectedGapM=gap)


def landing_edge_contact(bounds,edge,other_edge):
    """Full terminal edge on an explicit upright landing rim, outside the flight run."""
    part_box(dict(kind='landing',source='ifc-aggregate-rectangular-solid',bounds=bounds))
    if len(edge)!=2 or len(other_edge)!=2:raise ValueError('expected two terminal edges')
    e,f=[vector(p) for p in edge],[vector(p) for p in other_edge]
    lo,hi=[bounds[0],bounds[1]],[bounds[2],bounds[3]]
    for axis in (0,1):
        u=1-axis
        at=e[0][axis];away=f[0][axis]-at
        if abs(e[1][axis]-at)>CONTACT_TOL or abs(f[1][axis]-f[0][axis])>CONTACT_TOL or abs(away)<=CONTACT_TOL:continue
        if abs(e[1][u]-e[0][u])<=CONTACT_TOL or abs(f[1][2]-f[0][2])>CONTACT_TOL:continue
        if abs(e[0][2]-f[0][2])<=CONTACT_TOL:continue
        if any(abs(x-y)>CONTACT_TOL for x,y in zip(sorted(p[u] for p in e),sorted(p[u] for p in f))):continue
        if not all(abs(p[2]-bounds[5])<=CONTACT_TOL and lo[u]-CONTACT_TOL<=p[u]<=hi[u]+CONTACT_TOL for p in e):continue
        if abs(at-(hi[axis] if away>0 else lo[axis]))<=CONTACT_TOL:return True
    return False
