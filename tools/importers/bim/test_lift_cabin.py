import unittest
from collections import Counter
import orthogonal_mesh as kernel
import lift_shaft as shaft
from lift_cabin import assemble_cabin
from test_lift_shaft import fixture as shaft_fixture,dot,cross


def fixture():
    return dict(schema=1,format='aiverse-lift-cabin-fixture',synthetic=True,shaft=shaft_fixture(),
                cabin=dict(id='cabin',floorId='c-floor',roofId='c-roof',completeShell=True,completeOpenings=True,
                           clearBounds=[.2,.2,1.8,1.8,0,2.3],walls=[dict(id='c-'+side,side=side) for side in shaft.SIDES],
                           openings=[dict(id='c-opening',wallId='c-south',bounds=[.4,.1,1.6,.2,0,2.1])]))


class Cabin(unittest.TestCase):
    def assemble(self,d):return assemble_cabin(d,shaft,kernel)
    def test_shell_meshes_and_colliders(self):
        d=fixture();out=self.assemble(d)
        self.assertEqual(len(out['meshes']),10);self.assertEqual(len(out['movingIds']),6)
        for k,_,m in out['meshes']:
            if k not in out['movingIds']:continue
            edges=Counter();volume=0
            for t,n in zip(m['triangles'],m['faceNormals']):
                a,b,c=(m['positionsM'][i] for i in t)
                self.assertGreater(dot(cross([y-x for x,y in zip(a,b)],[y-x for x,y in zip(a,c)]),n),0)
                volume+=dot(a,cross(b,c))/6;edges.update(zip(t,t[1:]+t[:1]))
            self.assertTrue(all(v==1 and edges[b,a]==1 for (a,b),v in edges.items()))
            self.assertAlmostEqual(volume,sum(8*b['halfExtentsM'][0]*b['halfExtentsM'][1]*b['halfExtentsM'][2] for b in out['resources'][k]))
            if k=='c-south':
                def hit(p):return any(all(abs(x-o-c)<h for x,o,c,h in zip(p,m['originM'],b['centerM'],b['halfExtentsM'])) for b in out['resources'][k])
                self.assertFalse(hit([1,.15,.01]));self.assertFalse(hit([1,.15,1]));self.assertTrue(hit([1,.15,2.2]));self.assertTrue(hit([.3,.15,1]))
        d['cabin']['walls'].reverse();d['shaft']['stops'].reverse();self.assertEqual(out,self.assemble(d))
    def test_alignment_and_travel(self):
        out=self.assemble(fixture());self.assertEqual([x['offsetM'] for x in out['alignments']],[0,3])
        self.assertAlmostEqual(out['alignments'][0]['widthM'],1.2);self.assertAlmostEqual(out['alignments'][0]['heightM'],2.1)
        self.assertAlmostEqual(out['sideClearancesM']['east'],.1);self.assertEqual(out['cabinTravel']['servedFloorRangeM'],[0,3])
    def test_opposite_door(self):
        d=fixture();s=d['shaft']['stops'][1];s['opening'].update(wallId='e',bounds=[2,.4,2.2,1.6,3,5.1]);s['landingBounds']=[2.2,.2,5,1.8,3,5.6]
        d['cabin']['openings'].append(dict(id='c-opening-east',wallId='c-east',bounds=[1.8,.4,1.9,1.6,0,2.1]))
        self.assertEqual([x['side'] for x in self.assemble(d)['alignments']],['south','east'])
    def test_reject_invalid(self):
        for edit in (lambda d:d.update(synthetic=False),lambda d:d['cabin'].update(completeShell=False),lambda d:d['cabin']['openings'].clear(),lambda d:d['cabin']['openings'][0]['bounds'].__setitem__(0,.5),lambda d:d['cabin']['openings'][0]['bounds'].__setitem__(4,.1),lambda d:d['cabin'].update(floorId='w'),lambda d:d['cabin']['clearBounds'].__setitem__(0,.1),lambda d:d['shaft']['cabinEnvelope']['bounds'].__setitem__(0,0)):
            d=fixture();edit(d)
            with self.assertRaises(ValueError):self.assemble(d)


if __name__=='__main__':unittest.main()
