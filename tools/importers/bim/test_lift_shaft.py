import copy
import unittest
from collections import Counter
import orthogonal_mesh as kernel
from lift_shaft import assemble_shaft


def fixture():
    return dict(schema=1,format='aiverse-lift-shaft-fixture',synthetic=True,id='lift',buildingId='building',completeWalls=True,completeOpenings=True,
        shaftBounds=[0,0,2,2,-1,7],walls=[
            dict(id='w',side='west',bounds=[-.2,0,0,2,-1,7]),dict(id='e',side='east',bounds=[2,0,2.2,2,-1,7]),
            dict(id='s',side='south',bounds=[-.2,-.2,2.2,0,-1,7]),dict(id='n',side='north',bounds=[-.2,2,2.2,2.2,-1,7])],
        stops=[dict(id='stop-'+str(i),buildingId='building',spaceId='space-'+str(i),storeyId='storey-'+str(i),elevationM=z,
                    landingBounds=[.2,-3,1.8,-.2,z,z+2.6],opening=dict(id='opening-'+str(i),wallId='s',bounds=[.4,-.2,1.6,0,z,z+2.1])) for i,z in enumerate([0,3])],
        cabinEnvelope=dict(bounds=[.1,.1,1.9,1.9,-.1,2.4],floorM=0))


def dot(a,b):return sum(x*y for x,y in zip(a,b))
def cross(a,b):return [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]]


class Shaft(unittest.TestCase):
    def assemble(self,d):return assemble_shaft(d,kernel)
    def test_walls_openings_and_volume(self):
        d=fixture();out=self.assemble(d)
        self.assertEqual(len(out['meshes']),4)
        for key,_,m in out['meshes']:
            edges=Counter();volume=0
            for t,n in zip(m['triangles'],m['faceNormals']):
                a,b,c=(m['positionsM'][i] for i in t)
                self.assertGreater(dot(cross([y-x for x,y in zip(a,b)],[y-x for x,y in zip(a,c)]),n),0)
                volume+=dot(a,cross(b,c))/6;edges.update(zip(t,t[1:]+t[:1]))
            self.assertTrue(all(v==1 and edges[b,a]==1 for (a,b),v in edges.items()))
            b=next(w['bounds'] for w in d['walls'] if w['id']==key)
            expected=(b[2]-b[0])*(b[3]-b[1])*(b[5]-b[4])-(2*1.2*2.1*.2 if key=='s' else 0)
            self.assertAlmostEqual(volume,expected)
            boxes=out['resources'][key]
            self.assertAlmostEqual(sum(8*b['halfExtentsM'][0]*b['halfExtentsM'][1]*b['halfExtentsM'][2] for b in boxes),expected)
            if key=='s':
                def hit(p):return any(all(abs(x-o-c)<h for x,o,c,h in zip(p,m['originM'],b['centerM'],b['halfExtentsM'])) for b in boxes)
                self.assertFalse(hit([1,-.1,1]));self.assertFalse(hit([1,-.1,4]));self.assertTrue(hit([1,-.1,2.5]))
        d['walls'].reverse();d['stops'].reverse();self.assertEqual(out,self.assemble(d))
    def test_travel_only_from_explicit_envelope(self):
        d=fixture();out=self.assemble(d);self.assertEqual(out['cabinTravel']['servedFloorRangeM'],[0,3]);self.assertAlmostEqual(out['cabinTravel']['floorRangeM'][0],-.9);self.assertAlmostEqual(out['cabinTravel']['floorRangeM'][1],4.6)
        del d['cabinEnvelope'];self.assertIsNone(self.assemble(d)['cabinTravel'])
        d=fixture();d['cabinEnvelope']['bounds'][5]=5
        with self.assertRaises(ValueError):self.assemble(d)
    def test_inventory_and_identity(self):
        for edit in (lambda d:d.update(synthetic=False),lambda d:d.update(completeOpenings=False),lambda d:d['walls'].pop(),lambda d:d['stops'][1].update(spaceId=d['stops'][0]['spaceId']),lambda d:d['stops'][0].update(buildingId='other')):
            d=fixture();edit(d)
            with self.assertRaises(ValueError):self.assemble(d)
    def test_opening_geometry(self):
        for edit in (lambda d:d['walls'][0]['bounds'].__setitem__(1,.1),lambda d:d['stops'][0]['opening']['bounds'].__setitem__(1,-.1),lambda d:d['stops'][0]['opening']['bounds'].__setitem__(4,.1),lambda d:d['stops'][0]['landingBounds'].__setitem__(3,-.3),lambda d:d['stops'][1]['opening'].update(wallId='w')):
            d=fixture();edit(d)
            with self.assertRaises(ValueError):self.assemble(d)
    def test_opposite_wall(self):
        d=fixture();s=d['stops'][1];s['opening'].update(wallId='e',bounds=[2,.4,2.2,1.6,3,5.1]);s['landingBounds']=[2.2,.2,5,1.8,3,5.6]
        out=self.assemble(d);self.assertEqual(out['stops'][1]['wallId'],'e')
        self.assertAlmostEqual(out['stops'][1]['widthM'],1.2)


if __name__=='__main__':unittest.main()
