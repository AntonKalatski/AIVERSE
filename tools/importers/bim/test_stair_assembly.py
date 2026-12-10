import copy
import math
import unittest
import orthogonal_mesh as orthogonal
import oriented_box_mesh as oriented
from stair_assembly import assemble


def fixture():
    c,s=3/math.sqrt(13),2/math.sqrt(13)
    def part(key,kind,bounds,**links):
        return dict(id=key,kind=kind,connectorId='stair',source='ifc-aggregate-rectangular-solid',bounds=bounds,**links)
    return dict(schema=1,format='aiverse-stair-assembly-fixture',synthetic=True,
        flight=dict(id='flight',connectorId='stair',lowerLandingId='lower',upperLandingId='upper',profileM=[[0,0,0],[0,0,.2],[.3,0,.2],[.3,0,.4],[.6,0,.4],[.6,0,0]],extrusionM=[0,1,0]),
        parts=[part('lower','landing',[-.5,0,0,1,-.15,0]),part('upper','landing',[.6,0,1.1,1,.25,.4]),
               dict(id='rail',kind='handrail',connectorId='stair',flightId='flight',source='ifc-aggregate-oriented-box',orientedBox=dict(centerM=[.3,.05,1.15],axes=[[c,0,s],[0,1,0],[-s,0,c]],halfExtentsM=[.4,.04,.04])),
               part('post-a','post',[.11,.01,.19,.09,.2,1.05],flightId='flight',railId='rail'),
               part('post-b','post',[.41,.01,.49,.09,.4,1.25],flightId='flight',railId='rail')],
        slabs=[dict(id='floor',bounds=[-1,-1,2,2,.25,.4],openings=[[-.1,-.1,1.1,1.1,.2,.5]],complete=True)])


class Assembly(unittest.TestCase):
    def run_assembly(self,d):return assemble(d,orthogonal,oriented)
    def test_complete_fixture(self):
        d=fixture();out=self.run_assembly(d)
        self.assertEqual(len(out['meshes']),7);self.assertEqual(len(out['resources']),7)
        self.assertEqual(out['terminalEdgesM'],[[[0,0,0],[0,1,0]],[[.6,0,.4],[.6,1,.4]]])
        self.assertEqual(len(out['postRailChecks']),2)
        self.assertTrue(all(x['relation']!='separated' for x in out['postRailChecks']))
        d['parts'].reverse();self.assertEqual(out,self.run_assembly(d))
    def test_invalid_ownership_and_inventory(self):
        for edit in (lambda d:d.update(synthetic=False),lambda d:d['parts'].pop(0),lambda d:d['parts'][3].update(railId='missing'),lambda d:d['slabs'][0].update(complete=False),lambda d:d['parts'][2].update(flightId='other')):
            d=fixture();edit(d)
            with self.assertRaises(ValueError):self.run_assembly(d)
    def test_geometry_rejection(self):
        for edit in (lambda d:d['parts'][1]['bounds'].__setitem__(0,.7),lambda d:d['parts'][3].update(bounds=[.11,.01,.19,.09,.5,.7]),lambda d:d['slabs'][0].update(openings=[])):
            d=fixture();edit(d)
            with self.assertRaises(ValueError):self.run_assembly(d)
    def test_negative_run(self):
        d=copy.deepcopy(fixture())
        d['flight']['profileM']=[[-x,y,z] for x,y,z in d['flight']['profileM']]
        for r in d['parts']:
            if 'bounds' in r:
                x,y,X,Y,z,Z=r['bounds'];r['bounds']=[-X,y,-x,Y,z,Z]
            else:
                b=r['orientedBox'];b['centerM'][0]*=-1
                b['axes']=[[x,-y,-z] for x,y,z in b['axes']]
        s=d['slabs'][0];s['bounds']=[-2,-1,1,2,.25,.4];s['openings']=[[-1.1,-.1,.1,1.1,.2,.5]]
        self.assertEqual(self.run_assembly(d)['terminalEdgesM'][1][0],[-.6,0,.4])


if __name__=='__main__':unittest.main()
