"""Strict axis-aligned solid straight stair evidence, in world SI coordinates."""
import math

TOL = 0.001  # metres, geometry comparison only


def _near(a, b):
    return abs(a-b) <= TOL


def _match_ring(actual, expected):
    if len(actual) != len(expected):
        return False
    n = len(expected)
    for ring in (actual, actual[::-1]):
        for start in range(n):
            if all(all(_near(a,b) for a,b in zip(ring[(start+i)%n], p))
                   for i,p in enumerate(expected)):
                return True
    return False


def straight_stair_geometry(points, extrusion, dimensions, lower, upper):
    """Accept only an explicit closed stepped side profile extruded across width.

    This is not a clearance, collision, structural or slab-opening check.
    lower/upper are the explicitly associated space bounds [xmin,ymin,xmax,ymax,zmin,zmax].
    """
    n = dimensions['risers']
    h, d = dimensions['riserHeightM'], dimensions['treadLengthM']
    if (type(n) is not int or not 1 <= n <= 256 or dimensions['treads'] != n or
            not all(math.isfinite(v) and 2*TOL < v <= 2 for v in (h,d))):
        raise ValueError('unsupported straight stair counts/dimensions')
    if (len(points) != 2*n+3 or any(len(p)!=3 for p in points) or len(extrusion)!=3 or
            any(len(b)!=6 for b in (lower,upper)) or
            not all(math.isfinite(v) for p in [*points,extrusion,lower,upper] for v in p)):
        raise ValueError('invalid stair profile or landing bounds')
    if not all(_near(a,b) for a,b in zip(points[0],points[-1])):
        raise ValueError('open stair profile')
    for b in (lower,upper):
        if not (b[0]<b[2] and b[1]<b[3] and b[4]<b[5]):
            raise ValueError('invalid landing bounds')
    pts=points[:-1]
    for axis in (0,1):
        cross=1-axis
        w=extrusion[cross]
        if not TOL < abs(w) <= 50 or abs(extrusion[axis])>TOL or abs(extrusion[2])>TOL:
            continue
        c=pts[0][cross]
        if any(not _near(p[cross],c) for p in pts):
            continue
        for sign in (1,-1):
            start=min(p[axis]*sign for p in pts)*sign
            z=min(p[2] for p in pts)
            if not _near(z,lower[4]) or not _near(z+n*h,upper[4]):
                continue
            expected=[(0.,0.)]
            for i in range(n):
                expected.extend([(i*d,(i+1)*h),((i+1)*d,(i+1)*h)])
            expected.append((n*d,0.))
            ring=[((p[axis]-start)*sign,p[2]-z) for p in pts]
            if not _match_ring(ring,expected):
                continue
            end=start+sign*n*d
            def edge(a,b):
                p=[0.,0.,b];p[axis]=a;p[cross]=c
                q=p.copy();q[cross]+=w
                return [p,q]
            bottom,top=edge(start,z),edge(end,z+n*h)
            def contained(edge,b):
                return all(b[0]-TOL<=p[0]<=b[2]+TOL and b[1]-TOL<=p[1]<=b[3]+TOL for p in edge)
            if not contained(bottom,lower) or not contained(top,upper):
                continue
            # Retain actual world profile and actual extrusion, not a nominal mesh.
            return {'source':'ifc-stepped-profile-extrusion','profileM':[list(p) for p in pts],
                    'extrusionM':list(extrusion),'lowerEdgeM':bottom,'upperEdgeM':top,
                    'widthM':abs(w),'runM':n*d}
    raise ValueError('unsupported stair shape, orientation or landing alignment')


def extract_stair_geometry(stair, world, placement, np, unit_scale, dimensions, lower, upper):
    """Narrow IFC representation adapter; no fallback to AABB or nominal solid."""
    flights=[e for rel in (getattr(stair,'IsDecomposedBy',()) or ())
             if rel.is_a('IfcRelAggregates') for e in rel.RelatedObjects if e.is_a('IfcStairFlight')]
    if len(flights)!=1:
        raise ValueError('expected one stair flight')
    flight=flights[0]
    rep=getattr(flight,'Representation',None)
    bodies=[r for r in (rep.Representations if rep else ()) if r.RepresentationIdentifier=='Body']
    if len(bodies)!=1 or len(bodies[0].Items)!=1:
        raise ValueError('expected one flight Body solid')
    solid=bodies[0].Items[0]
    if solid.is_a()!='IfcExtrudedAreaSolid':
        raise ValueError('unsupported flight Body solid')
    profile=solid.SweptArea
    if profile.is_a()!='IfcArbitraryClosedProfileDef' or profile.ProfileType!='AREA' or profile.OuterCurve.is_a()!='IfcPolyline':
        raise ValueError('expected simple closed polyline flight profile')
    points=profile.OuterCurve.Points
    if len(points)>515:
        raise ValueError('flight profile budget')
    matrix=world(flight)
    if solid.Position:
        matrix=matrix @ placement.get_axis2placement(solid.Position)
    depth=float(solid.Depth)
    direction=np.asarray(solid.ExtrudedDirection.DirectionRatios,dtype=float)
    if direction.shape!=(3,) or not math.isfinite(depth) or depth<=0 or not math.isfinite(unit_scale) or unit_scale<=0:
        raise ValueError('invalid flight extrusion')
    length=float(np.linalg.norm(direction))
    if not math.isfinite(length) or length<=0:
        raise ValueError('invalid flight extrusion direction')
    extrusion=(matrix[:3,:3] @ (direction/length))*depth*unit_scale
    coords=[]
    for p in points:
        if len(p.Coordinates)!=2:
            raise ValueError('expected 2D profile coordinates')
        x,y=map(float,p.Coordinates)
        coords.append(((matrix @ np.array([x,y,0.,1.]))[:3]*unit_scale).tolist())
    return straight_stair_geometry(coords,extrusion.tolist(),dimensions,lower,upper)
