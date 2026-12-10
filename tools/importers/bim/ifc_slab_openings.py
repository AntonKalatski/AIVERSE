"""Rectangular through-void evidence; no mesh mutation or structural claim."""
import math

TOL = 1e-6


def through_void(slab, opening):
    for b in (slab, opening):
        if len(b) != 6 or not all(math.isfinite(x) for x in b) or not all(b[j]-b[i] > TOL for i,j in ((0,2),(1,3),(4,5))):
            raise ValueError('invalid slab or opening bounds')
    if not (slab[0]+TOL < opening[0] < opening[2] < slab[2]-TOL and
            slab[1]+TOL < opening[1] < opening[3] < slab[3]-TOL and
            opening[4] <= slab[4]+TOL and opening[5] >= slab[5]-TOL):
        raise ValueError('not an interior through-opening')
    return list(opening)


def slab_openings(relations, prism, ancestor, guid, storeys, occupied_ids):
    if len(relations) > 65536:
        raise ValueError('IFC void relation budget')
    by_opening = {}
    for rel in relations:
        opening = rel.RelatedOpeningElement
        by_opening.setdefault(opening.id(), []).append(rel)
    rows, diagnostics = [], []
    for group in by_opening.values():
        rel = group[0]
        slab, opening = rel.RelatingBuildingElement, rel.RelatedOpeningElement
        if not any(r.RelatingBuildingElement.is_a('IfcSlab') for r in group):
            continue
        try:
            ident = guid(opening)
            if len(group) != 1 or not slab.is_a('IfcSlab') or getattr(slab,'PredefinedType',None) not in ('FLOOR','LANDING'):
                raise ValueError('ambiguous or unsupported slab void')
            if opening.is_a() != 'IfcOpeningElement' or getattr(opening,'PredefinedType',None) not in (None,'OPENING') or getattr(opening,'HasFillings',()):
                raise ValueError('unsupported filled opening or recess')
            sid, level = guid(slab), guid(ancestor(slab,'IfcBuildingStorey'))
            if ident == sid or ident in occupied_ids or sid in occupied_ids or level not in storeys:
                raise ValueError('invalid slab/opening identity or storey')
            sb = prism(slab)
            bounds = through_void(sb, prism(opening))
            rows.append(dict(id=ident,slabId=sid,storey=level,slabBounds=sb,bounds=bounds))
        except Exception as exc:
            diagnostics.append(dict(id=guid(opening),type='IfcOpeningElement',reason=str(exc) if isinstance(exc,ValueError) else 'unsupported slab representation'))
    counts = {}
    slab_ids = {r['slabId'] for r in rows}
    for r in rows:
        counts[r['id']] = counts.get(r['id'],0)+1
    result = []
    for r in sorted(rows,key=lambda x:x['id']):
        if counts[r['id']] != 1 or r['id'] in slab_ids:
            diagnostics.append(dict(id=r['id'],type='IfcOpeningElement',reason='duplicate slab/opening identity'))
        else:
            result.append(r)
    return result, sorted(diagnostics,key=lambda x:(x['id'],x['reason']))
