import unittest
import orthogonal_mesh as kernel
import lift_shaft as shaft
import lift_cabin as cabin
from lift_doors import assemble_doors,pose_at_stop
from test_lift_cabin import fixture as cabin_fixture


def fixture():
    d=cabin_fixture()
    for stop in d['shaft']['stops']:
        stop['opening']['bounds'][0:3:2]=[.65,1.35]
    d['cabin']['openings'][0]['bounds'][0:3:2]=[.65,1.35]
    doors=[]
    for oid,stop,z,n0,n1 in [('c-opening',None,0,.21,.25),('opening-0','stop-0',0,-.3,-.25),('opening-1','stop-1',3,-.3,-.25)]:
        doors.append(dict(id='door-'+oid,openingId=oid,stopId=stop,leaves=[
            dict(id=oid+'-left',closedBounds=[.65,n0,1,n1,z,z+2.1],slideM=-.35),
            dict(id=oid+'-right',closedBounds=[1,n0,1.35,n1,z,z+2.1],slideM=.35)]))
    return dict(schema=1,format='aiverse-lift-doors-fixture',synthetic=True,completeDoors=True,lift=d,doors=doors)


class Doors(unittest.TestCase):
    def assemble(self,d):return assemble_doors(d,cabin,shaft,kernel)
    def test_geometry_and_order(self):
        d=fixture();out=self.assemble(d)
        self.assertEqual(len(out['meshes']),16);self.assertEqual(len(out['leaves']),6);self.assertEqual(len(out['movingIds']),8)
        d['doors'].reverse();d['doors'][0]['leaves'].reverse();self.assertEqual(out,self.assemble(d))
        for leaf in out['leaves']:
            self.assertEqual(len(out['resources'][leaf['id']]),1)
    def test_synchronized_poses(self):
        out=self.assemble(fixture());closed=pose_at_stop(out,'stop-0',0);opened=pose_at_stop(out,'stop-1',1)
        def origins(o):return {k:m['originM'] for k,_,m in o['meshes']}
        a,b=origins(closed),origins(opened)
        self.assertAlmostEqual(b['c-opening-left'][0]-a['c-opening-left'][0],-.35)
        self.assertAlmostEqual(b['c-opening-left'][2]-a['c-opening-left'][2],3)
        self.assertAlmostEqual(b['opening-1-right'][0]-a['opening-1-right'][0],.35)
        self.assertEqual(b['opening-0-left'],a['opening-0-left'])
        self.assertEqual(b['c-floor'][2]-a['c-floor'][2],3)
        self.assertEqual(b['s'],a['s']);self.assertEqual(origins(out),a)
        mid=origins(pose_at_stop(out,'stop-1',.5));self.assertAlmostEqual(mid['c-opening-left'][0]-a['c-opening-left'][0],-.175)
    def test_reject_incomplete_and_bad_geometry(self):
        for edit in (lambda d:d.update(completeDoors=False),lambda d:d['doors'].pop(),lambda d:d['doors'][0].update(stopId='stop-0'),lambda d:d['doors'][0]['leaves'][0].update(slideM=-.1),lambda d:d['doors'][0]['leaves'][0].update(slideM=-.7),lambda d:d['doors'][0]['leaves'][0]['closedBounds'].__setitem__(2,.9),lambda d:d['doors'][0]['leaves'][0]['closedBounds'].__setitem__(1,.15),lambda d:d['doors'][0]['leaves'][0].update(id='c-floor')):
            d=fixture();edit(d)
            with self.assertRaises(ValueError):self.assemble(d)
    def test_different_entrance_sides(self):
        d=fixture();s=d['lift']['shaft']['stops'][1]
        s['opening'].update(wallId='e',bounds=[2,.65,2.2,1.35,3,5.1]);s['landingBounds']=[2.2,.2,5,1.8,3,5.6]
        d['lift']['cabin']['openings'].append(dict(id='c-east-opening',wallId='c-east',bounds=[1.8,.65,1.9,1.35,0,2.1]))
        def east_door(oid,stop,z,x0,x1):
            return dict(id='door-'+oid,openingId=oid,stopId=stop,leaves=[
                dict(id=oid+'-left',closedBounds=[x0,.65,x1,1,z,z+2.1],slideM=-.35),
                dict(id=oid+'-right',closedBounds=[x0,1,x1,1.35,z,z+2.1],slideM=.35)])
        d['doors'][2]=east_door('opening-1','stop-1',3,2.25,2.3)
        d['doors'].append(east_door('c-east-opening',None,0,1.75,1.79))
        out=self.assemble(d);opened=pose_at_stop(out,'stop-1',1)
        a={k:m['originM'] for k,_,m in out['meshes']};b={k:m['originM'] for k,_,m in opened['meshes']}
        self.assertAlmostEqual(b['c-east-opening-left'][1]-a['c-east-opening-left'][1],-.35)
        self.assertEqual(b['c-opening-left'][:2],a['c-opening-left'][:2])
        self.assertAlmostEqual(b['c-opening-left'][2]-a['c-opening-left'][2],3)
    def test_open_passage(self):
        out=self.assemble(fixture())
        def hit(o,key,p):
            m=next(m for k,_,m in o['meshes'] if k==key)
            return any(all(abs(x-origin-c)<h for x,origin,c,h in zip(p,m['originM'],b['centerM'],b['halfExtentsM'])) for b in o['resources'][key])
        closed=pose_at_stop(out,'stop-0',0);opened=pose_at_stop(out,'stop-0',1)
        self.assertTrue(hit(closed,'c-opening-left',[.8,.23,1]))
        self.assertFalse(any(hit(opened,k,[.8,.23,1]) for k in ('c-opening-left','c-opening-right')))
        self.assertTrue(hit(opened,'c-opening-left',[.4,.23,1]))
    def test_invalid_pose(self):
        out=self.assemble(fixture())
        for stop,f in [('missing',0),('stop-0',-1),('stop-0',1.1),('stop-0',float('nan'))]:
            with self.assertRaises(ValueError):pose_at_stop(out,stop,f)


if __name__=='__main__':unittest.main()
