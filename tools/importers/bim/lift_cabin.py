"""Synthetic rectangular lift cabin shell and exact landing-aperture alignment."""


def _panel(lo, hi, hole, normal, kernel, shaft):
    """Use the shared occupied-grid boundary kernel, including a bottom notch."""
    axes = (1-normal, 2, normal)
    u,v,w = axes
    us = kernel._cuts([lo[u],hi[u]] + ([hole[0][u],hole[1][u]] if hole else []))
    vs = kernel._cuts([lo[v],hi[v]] + ([hole[0][v],hole[1][v]] if hole else []))
    ws = [lo[w],hi[w]]
    filled = {(i,j) for i in range(len(us)-1) for j in range(len(vs)-1)
              if not hole or not (hole[0][u]<=us[i] and us[i+1]<=hole[1][u] and
                                  hole[0][v]<=vs[j] and vs[j+1]<=hole[1][v])}
    mesh = kernel._surface(us,vs,ws,axes,filled,'slab')
    compound = kernel._compound(us,vs,ws,axes,filled)
    return mesh,_boxes(compound,shaft)


def _boxes(compound,shaft):
    result=[]
    for b in compound['boxes']:
        h=[(z-a)/2 for a,z in zip(b['minM'],b['maxM'])]
        result.append(dict(centerM=[a+x for a,x in zip(b['minM'],h)],halfExtentsM=h,
                           axes=[a[:] for a in shaft.IDENTITY]))
    return result


def _bounds(lo,hi):
    return [lo[0],lo[1],hi[0],hi[1],lo[2],hi[2]]


def assemble_cabin(doc,shaft,kernel):
    """Offline shell at the reference floor; not a certified travel/door system."""
    if doc.get('schema')!=1 or doc.get('format')!='aiverse-lift-cabin-fixture' or doc.get('synthetic') is not True:
        raise ValueError('expected explicitly synthetic cabin fixture')
    source,cabin=doc['shaft'],doc['cabin']
    out=shaft.assemble_shaft(source,kernel)
    if out['cabinTravel'] is None or cabin.get('completeShell') is not True or cabin.get('completeOpenings') is not True:
        raise ValueError('explicit cabin envelope and complete synthetic shell required')
    ids={source['id'],source['buildingId'],*out['resources']}
    for r in source['stops']:
        ids.update((r['id'],r['spaceId'],r['storeyId'],r['opening']['id']))
    def reserve(key):
        key=shaft.ident(key)
        if key in ids:raise ValueError('duplicate shaft/cabin identity')
        ids.add(key);return key
    cid=reserve(cabin['id']);floor_id=reserve(cabin['floorId']);roof_id=reserve(cabin['roofId'])
    outer_lo,outer_hi=shaft.bounds(source['cabinEnvelope']['bounds'])
    lo,hi=shaft.bounds(cabin['clearBounds']);slo,shi=shaft.bounds(source['shaftBounds'])
    eps=shaft.EPS;floor=source['cabinEnvelope']['floorM']
    if lo[2]!=floor or not all(a+eps<b<c<d-eps for a,b,c,d in zip(outer_lo,lo,hi,outer_hi)):
        raise ValueError('clear cabin must be strictly inside envelope with explicit floor datum')
    clearances={side:(outer_lo[n]-slo[n] if sign<0 else shi[n]-outer_hi[n]) for side,(n,sign) in shaft.SIDES.items()}
    if min(clearances.values())<=eps:raise ValueError('cabin touches shaft wall')
    walls=shaft._index(cabin['walls'],4)
    by_side={r['side']:k for k,r in walls.items()}
    if len(walls)!=4 or set(by_side)!=set(shaft.SIDES):raise ValueError('one explicit cabin wall per side')
    wall_bounds={}
    for k,r in walls.items():
        reserve(k);n,sign=shaft.SIDES[r['side']];u=1-n
        a,b=lo[:],hi[:]
        if n==1:a[u],b[u]=outer_lo[u],outer_hi[u]
        if sign<0:a[n],b[n]=outer_lo[n],lo[n]
        else:a[n],b[n]=hi[n],outer_hi[n]
        wall_bounds[k]=(a,b)
    openings=shaft._index(cabin['openings'],4);holes={};by_wall={}
    for k,r in openings.items():
        reserve(k);wid=r['wallId']
        if wid not in walls or wid in holes:raise ValueError('one aperture per explicit cabin wall')
        a,b=shaft.bounds(r['bounds']);wlo,whi=wall_bounds[wid]
        n,_=shaft.SIDES[walls[wid]['side']];u=1-n
        if ((a[n],b[n])!=(wlo[n],whi[n]) or not lo[u]+eps<a[u]<b[u]<hi[u]-eps or
                a[2]!=floor or not b[2]<hi[2]-eps):
            raise ValueError('cabin aperture must cross wall and start at finished floor')
        holes[wid]=(a,b);by_wall[wid]=k
    sides={r['id']:r['side'] for r in source['walls']};alignments=[];used=set()
    for stop in sorted(source['stops'],key=lambda r:(r['elevationM'],r['id'])):
        opening=stop['opening'];side=sides[opening['wallId']];wid=by_side[side]
        if wid not in holes:raise ValueError('served stop lacks cabin aperture on matching side')
        a,b=holes[wid];sa,sb=shaft.bounds(opening['bounds']);u=1-shaft.SIDES[side][0]
        dz=stop['elevationM']-floor
        # Narrow supported contract: equal tangent span and equal vertical span.
        # Do not silently accept partial overlap or infer bridge/sill geometry.
        if any(abs(x-y)>eps for x,y in ((a[u],sa[u]),(b[u],sb[u]),(a[2]+dz,sa[2]),(b[2]+dz,sb[2]))):
            raise ValueError('cabin and shaft apertures are not fully aligned')
        used.add(wid)
        alignments.append(dict(stopId=stop['id'],shaftOpeningId=opening['id'],cabinOpeningId=by_wall[wid],side=side,
                               floorM=stop['elevationM'],offsetM=dz,widthM=b[u]-a[u],heightM=b[2]-a[2],sideGapM=clearances[side]))
    if used!=set(holes):raise ValueError('cabin aperture has no served stop')
    meshes=list(out['meshes']);resources=dict(out['resources']);moving=[]
    total_triangles=sum(len(m['triangles']) for _,_,m in meshes);total_boxes=sum(map(len,resources.values()))
    def add(key,mesh,boxes):
        nonlocal total_triangles,total_boxes
        total_triangles+=len(mesh['triangles']);total_boxes+=len(boxes)
        if total_triangles>shaft.MAX_TRIANGLES or total_boxes>shaft.MAX_BOXES:raise ValueError('combined lift geometry budget')
        meshes.append((key,'slab',mesh));resources[key]=boxes;moving.append(key)
    for key,a,b in ((floor_id,outer_lo,[outer_hi[0],outer_hi[1],lo[2]]),
                    (roof_id,[outer_lo[0],outer_lo[1],hi[2]],outer_hi)):
        sb=_bounds(a,b)
        add(key,kernel.slab_mesh(sb,[],complete=True),_boxes(kernel.slab_colliders(sb,[],complete=True),shaft))
    for key,r in sorted(walls.items()):
        m,boxes=_panel(*wall_bounds[key],holes.get(key),shaft.SIDES[r['side']][0],kernel,shaft)
        add(key,m,boxes)
    return dict(meshes=sorted(meshes,key=lambda m:m[0]),resources=resources,movingIds=sorted(moving),
                cabinId=cid,referenceFloorM=floor,cabinTravel=out['cabinTravel'],sideClearancesM=clearances,alignments=alignments)
