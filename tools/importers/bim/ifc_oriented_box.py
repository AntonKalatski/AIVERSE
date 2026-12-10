"""Exact rectangular extrusion in an arbitrary rigid world frame, in SI metres."""
import math

EPS = 1e-8


def oriented_box(entity, world, placement, np, unit_scale):
    rep = getattr(entity, 'Representation', None)
    bodies = [r for r in (rep.Representations if rep else ()) if r.RepresentationIdentifier == 'Body']
    if len(bodies) != 1 or len(bodies[0].Items) != 1:
        raise ValueError('expected one Body solid')
    solid = bodies[0].Items[0]
    if solid.is_a() != 'IfcExtrudedAreaSolid' or solid.SweptArea.is_a() != 'IfcRectangleProfileDef':
        raise ValueError('expected exact rectangular extrusion')
    profile = solid.SweptArea
    if profile.ProfileType != 'AREA' or not math.isfinite(unit_scale) or unit_scale <= 0:
        raise ValueError('invalid profile or unit')
    matrix = world(entity)
    if solid.Position:
        matrix = matrix @ placement.get_axis2placement(solid.Position)
    direction = np.asarray(solid.ExtrudedDirection.DirectionRatios, dtype=float)
    length = float(np.linalg.norm(direction))
    if direction.shape != (3,) or not math.isfinite(length) or length <= 0:
        raise ValueError('invalid extrusion direction')
    direction = direction / length
    if np.linalg.norm(direction[:2]) > EPS or abs(abs(direction[2])-1) > EPS:
        raise ValueError('oblique extrusion is not a rectangular box')
    if profile.Position:
        matrix = matrix @ placement.get_axis2placement(profile.Position)
    basis = matrix[:3,:3]
    if (matrix.shape != (4,4) or not np.isfinite(matrix).all() or
            not np.allclose(matrix[3], [0,0,0,1], atol=EPS, rtol=0) or
            not np.allclose(basis.T @ basis, np.eye(3), atol=EPS, rtol=0) or
            abs(float(np.linalg.det(basis))-1) > EPS):
        raise ValueError('nonrigid or reflected placement')
    dims = np.array([profile.XDim, profile.YDim, solid.Depth], dtype=float)*unit_scale
    if not np.isfinite(dims).all() or min(dims) <= 1e-6 or max(dims) > 10000:
        raise ValueError('invalid rectangular extrusion size')
    center = matrix[:3,3]*unit_scale + basis[:,2]*(dims[2]/2)*float(direction[2])
    if not np.isfinite(center).all() or max(abs(center)) > 1e8:
        raise ValueError('invalid oriented box center')
    return dict(centerM=center.tolist(), axes=basis.T.tolist(), halfExtentsM=(dims/2).tolist())
