"""Synthetic rectangular lift shaft; explicit walls, apertures and cabin envelope only."""
import math

EPS = 1e-6
SIDES = {'west': (0, -1), 'east': (0, 1), 'south': (1, -1), 'north': (1, 1)}
IDENTITY = [[1,0,0],[0,1,0],[0,0,1]]
MAX_BOXES = 4096
MAX_TRIANGLES = 250000


def ident(value):
    if not isinstance(value, str) or not 1 <= len(value) <= 96:
        raise ValueError('invalid fixture ID')
    return value


def bounds(value):
    if (not isinstance(value, (list, tuple)) or len(value) != 6 or
            not all(type(x) in (int,float) and math.isfinite(x) and abs(x) <= 1e8 for x in value)):
        raise ValueError('invalid bounds')
    lo, hi = [value[0],value[1],value[4]], [value[2],value[3],value[5]]
    if not all(EPS < b-a <= 10000 for a,b in zip(lo,hi)):
        raise ValueError('invalid bounds extent')
    return lo,hi


def _index(rows, limit):
    if not isinstance(rows,list) or len(rows)>limit:
        raise ValueError('fixture row budget')
    out = {}
    for r in rows:
        key = ident(r['id'])
        if key in out: raise ValueError('duplicate fixture ID')
        out[key] = r
    return out


def _number(x):
    if type(x) not in (int,float) or not math.isfinite(x) or abs(x)>1e8:
        raise ValueError('invalid elevation')
    return x


def _mesh_wall(lo,hi,openings,normal,kernel):
    # Map the slab kernel's XY face to tangent/Z, thickness to normal.
    axes = (1-normal,2,normal)
    def slab(a,b):
        u,v,w=axes
        return [a[u],a[v],b[u],b[v],a[w],b[w]]
    def permute(p):
        out=[0.,0.,0.]
        for a,x in zip(axes,p):out[a]=x
        return out
    sb=slab(lo,hi);holes=[slab(a,b) for a,b in openings]
    m=kernel.slab_mesh(sb,holes,complete=True)
    compound=kernel.slab_colliders(sb,holes,complete=True)
    for key in ('positionsM','faceNormals'):
        m[key]=[permute(p) for p in m[key]]
    m['originM']=permute(m['originM'])
    if sum(axes[i]>axes[j] for i in range(3) for j in range(i+1,3))%2:
        m['triangles']=[(t[0],t[2],t[1]) for t in m['triangles']]
        m['cornerUvM']=[[t[0],t[2],t[1]] for t in m['cornerUvM']]
    boxes=[]
    for b in compound['boxes']:
        a,z=permute(b['minM']),permute(b['maxM'])
        h=[(y-x)/2 for x,y in zip(a,z)]
        boxes.append(dict(centerM=[x+d for x,d in zip(a,h)],halfExtentsM=h,axes=[u[:] for u in IDENTITY]))
    return m,boxes


def assemble_shaft(doc,kernel):
    if doc.get('schema')!=1 or doc.get('format')!='aiverse-lift-shaft-fixture' or doc.get('synthetic') is not True:
        raise ValueError('expected explicitly synthetic shaft fixture')
    if doc.get('completeWalls') is not True or doc.get('completeOpenings') is not True:
        raise ValueError('complete synthetic wall and opening inventory required')
    lift,building=ident(doc['id']),ident(doc['buildingId'])
    slo,shi=bounds(doc['shaftBounds'])
    walls,stops=_index(doc['walls'],4),_index(doc['stops'],31)
    if len(walls)!=4 or not 2<=len(stops)<=31 or len({lift,building,*walls,*stops})!=2+len(walls)+len(stops):
        raise ValueError('shaft requires four walls and 2..31 distinct stops')
    by_side={r['side']:k for k,r in walls.items()}
    if set(by_side)!=set(SIDES):raise ValueError('one explicit wall per side')
    wb={k:bounds(r['bounds']) for k,r in walls.items()}
    # Four closed upright wall strips, no inferred thickness; X walls span
    # the clear shaft, Y walls span between the exterior X faces.
    west,east=wb[by_side['west']],wb[by_side['east']]
    for side,k in by_side.items():
        n,sign=SIDES[side];u=1-n;a,b=wb[k]
        span=(slo[u],shi[u]) if n==0 else (west[0][0],east[1][0])
        if (a[u],b[u])!=span or (a[2],b[2])!=(slo[2],shi[2]) or (b[n]!=slo[n] if sign<0 else a[n]!=shi[n]):
            raise ValueError('wall does not match explicit shaft ring')
    ids={lift,building,*walls,*stops};holes={k:[] for k in walls};floors=[]
    for key,r in stops.items():
        if r.get('buildingId')!=building:raise ValueError('stop belongs to different building')
        for name in ('spaceId','storeyId'):
            x=ident(r[name])
            if x in ids:raise ValueError('duplicate space or storey identity')
            ids.add(x)
        floor=_number(r['elevationM']);a,b=bounds(r['landingBounds'])
        opening=r['opening'];oid=ident(opening['id']);wid=opening['wallId']
        if oid in ids or wid not in walls:raise ValueError('invalid opening owner or ID')
        ids.add(oid)
        lo,hi=bounds(opening['bounds']);wlo,whi=wb[wid]
        n,sign=SIDES[walls[wid]['side']];u=1-n
        exterior=wlo[n] if sign<0 else whi[n]
        if ((lo[n],hi[n])!=(wlo[n],whi[n]) or not slo[u]+EPS<lo[u]<hi[u]<shi[u]-EPS or
                not slo[2]+EPS<lo[2]<hi[2]<shi[2]-EPS or abs(lo[2]-floor)>EPS or abs(a[2]-floor)>EPS or
                (b[n]!=exterior if sign<0 else a[n]!=exterior) or a[u]>lo[u] or b[u]<hi[u] or b[2]<hi[2]):
            raise ValueError('opening must cross entire wall at its explicit landing')
        holes[wid].append((lo,hi))
        floors.append(dict(id=key,spaceId=r['spaceId'],storeyId=r['storeyId'],elevationM=floor,openingId=oid,wallId=wid,
                           widthM=hi[u]-lo[u],heightM=hi[2]-lo[2]))
    floors.sort(key=lambda r:(r['elevationM'],r['id']))
    if any(b['elevationM']-a['elevationM']<=EPS for a,b in zip(floors,floors[1:])):
        raise ValueError('duplicate stop elevation')
    travel=None
    if 'cabinEnvelope' in doc:
        cabin=doc['cabinEnvelope'];a,b=bounds(cabin['bounds']);f=_number(cabin['floorM'])
        if not (a[2]<=f<=b[2] and all(slo[i]<=a[i]<b[i]<=shi[i] for i in range(3))):
            raise ValueError('explicit cabin envelope does not fit shaft')
        limits=[slo[2]+f-a[2],shi[2]+f-b[2]]
        if floors[0]['elevationM']<limits[0]-EPS or floors[-1]['elevationM']>limits[1]+EPS:
            raise ValueError('served floor outside cabin geometric travel range')
        travel=dict(floorRangeM=limits,servedFloorRangeM=[floors[0]['elevationM'],floors[-1]['elevationM']])
    meshes=[];resources={};total_boxes=total_triangles=0
    for k in sorted(walls):
        m,boxes=_mesh_wall(*wb[k],holes[k],SIDES[walls[k]['side']][0],kernel)
        total_boxes+=len(boxes);total_triangles+=len(m['triangles'])
        if total_boxes>MAX_BOXES or total_triangles>MAX_TRIANGLES:raise ValueError('shaft geometry budget')
        meshes.append((k,'slab',m));resources[k]=boxes
    return dict(meshes=meshes,resources=resources,stops=floors,shaftBounds=list(doc['shaftBounds']),cabinTravel=travel)
