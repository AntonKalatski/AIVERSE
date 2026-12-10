"""Synthetic surface-mounted centre-opening lift doors; offline geometry only."""
import math


def assemble_doors(doc, cabin, shaft, kernel):
    if doc.get('schema') != 1 or doc.get('format') != 'aiverse-lift-doors-fixture' or doc.get('synthetic') is not True or doc.get('completeDoors') is not True:
        raise ValueError('complete explicitly synthetic door fixture required')
    source=doc['lift'];out=cabin.assemble_cabin(source,shaft,kernel)
    s,c=source['shaft'],source['cabin'];eps=shaft.EPS
    fixed={k:(m['originM'],out['resources'][k]) for k,_,m in out['meshes']}
    moving=set(out['movingIds'])
    ids={s['id'],s['buildingId'],c['id'],*fixed}
    apertures={}
    cw={r['id']:r['side'] for r in c['walls']};sw={r['id']:r['side'] for r in s['walls']}
    for r in c['openings']:
        apertures[r['id']]=(r,cw[r['wallId']],None,c['clearBounds'])
        ids.add(r['id'])
    for r in s['stops']:
        a=r['opening'];apertures[a['id']]=(a,sw[a['wallId']],r['id'],r['landingBounds'])
        ids.update((r['id'],r['spaceId'],r['storeyId'],a['id']))
    doors=shaft._index(doc['doors'],35)
    if len(doors)!=len(apertures) or {r['openingId'] for r in doors.values()}!=set(apertures):
        raise ValueError('one explicit door per cabin and landing aperture required')
    def reserve(key):
        key=shaft.ident(key)
        if key in ids:raise ValueError('duplicate door or leaf ID')
        ids.add(key);return key
    def overlap(a,b,c,d):
        return all(min(y,v)-max(x,u)>eps for x,y,u,v in zip(a,b,c,d))
    meshes=list(out['meshes']);resources=dict(out['resources']);leaves=[];sweeps=[]
    total_boxes=sum(map(len,resources.values()));total_triangles=sum(len(m['triangles']) for _,_,m in meshes)
    for did,r in sorted(doors.items()):
        reserve(did);opening,side,stop,space=apertures[r['openingId']]
        if r.get('stopId')!=stop:raise ValueError('door owner does not match aperture')
        lo,hi=shaft.bounds(opening['bounds']);a,b=shaft.bounds(space)
        n,sign=shaft.SIDES[side];u=1-n
        # Cabin leaves mount on the interior face; landing leaves on the exterior.
        # The entire sweep must stay in the explicitly supplied clear space.
        pair=shaft._index(r['leaves'],2)
        if len(pair)!=2:raise ValueError('two explicit sliding leaves required')
        data=[]
        for lid,l in pair.items():
            reserve(lid);p,q=shaft.bounds(l['closedBounds']);delta=shaft._number(l['slideM'])
            if abs(delta)<=eps:raise ValueError('nonzero leaf stroke required')
            if stop is None:
                on_face=p[n]>=hi[n]-eps if sign<0 else q[n]<=lo[n]+eps
            else:
                on_face=q[n]<=lo[n]+eps if sign<0 else p[n]>=hi[n]-eps
            if not on_face or any(abs(x-y)>eps for x,y in ((p[2],lo[2]),(q[2],hi[2]))):
                raise ValueError('leaf plane or height does not match aperture')
            sp,sq=p[:],q[:];sp[u]+=min(0,delta);sq[u]+=max(0,delta)
            if any(x<v-eps or y>w+eps for x,y,v,w in zip(sp,sq,a,b)):
                raise ValueError('door sweep leaves explicit clear space')
            for k,(origin,boxes) in fixed.items():
                for box in boxes:
                    low=[o+x-h for o,x,h in zip(origin,box['centerM'],box['halfExtentsM'])]
                    high=[o+x+h for o,x,h in zip(origin,box['centerM'],box['halfExtentsM'])]
                    if overlap(sp,sq,low,high):raise ValueError('door sweep intersects shell')
            for x,y in sweeps:
                if overlap(sp,sq,x,y):raise ValueError('door sweeps overlap')
            sweeps.append((sp,sq));data.append((lid,p,q,delta))
        data.sort(key=lambda t:(t[1][u],t[0]))
        left,right=data
        _,p,q,dl=left;_,x,y,dr=right
        if (any(abs(v-w)>eps for v,w in ((p[u],lo[u]),(q[u],x[u]),(y[u],hi[u]),(p[n],x[n]),(q[n],y[n]))) or
                dl>=0 or dr<=0 or q[u]+dl>lo[u]+eps or x[u]+dr<hi[u]-eps):
            raise ValueError('closed leaves must cover aperture and open outside it')
        for lid,p,q,delta in data:
            sb=cabin._bounds(p,q);m=kernel.slab_mesh(sb,[],complete=True)
            boxes=cabin._boxes(kernel.slab_colliders(sb,[],complete=True),shaft)
            total_boxes+=len(boxes);total_triangles+=len(m['triangles'])
            if total_boxes>shaft.MAX_BOXES or total_triangles>shaft.MAX_TRIANGLES:raise ValueError('door geometry budget')
            meshes.append((lid,'slab',m));resources[lid]=boxes
            slide=[0.,0.,0.];slide[u]=delta
            leaves.append(dict(id=lid,doorId=did,openingId=r['openingId'],stopId=stop,side=side,slideM=slide))
            if stop is None:moving.add(lid)
    return dict(out,meshes=sorted(meshes,key=lambda m:m[0]),resources=resources,movingIds=sorted(moving),
                leaves=sorted(leaves,key=lambda r:r['id']))


def pose_at_stop(out, stop_id, fraction):
    """Static preview at an explicit served stop, not runtime interlock logic."""
    if type(fraction) not in (int,float) or not math.isfinite(fraction) or not 0<=fraction<=1:
        raise ValueError('invalid open fraction')
    stop=next((r for r in out['alignments'] if r['stopId']==stop_id),None)
    if stop is None:raise ValueError('unknown served stop')
    moving=set(out['movingIds']);leaves={r['id']:r for r in out['leaves']};meshes=[]
    for key,kind,m in out['meshes']:
        shift=[0.,0.,stop['offsetM'] if key in moving else 0.]
        leaf=leaves.get(key)
        if leaf and leaf['openingId'] in (stop['cabinOpeningId'],stop['shaftOpeningId']):
            shift=[a+fraction*b for a,b in zip(shift,leaf['slideM'])]
        meshes.append((key,kind,dict(m,originM=[a+b for a,b in zip(m['originM'],shift)])))
    return dict(out,meshes=meshes,activeStopId=stop_id,openFraction=fraction,floorM=stop['floorM'])
