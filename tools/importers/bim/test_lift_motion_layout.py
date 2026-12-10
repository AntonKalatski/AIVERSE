import unittest
import lift_cabin as cabin
import lift_doors as doors
import lift_shaft as shaft
import orthogonal_mesh as kernel
from lift_motion_layout import motion_layout, collision_layout
from test_lift_doors import fixture


class MotionLayout(unittest.TestCase):
    def build(self,d):return motion_layout(d,doors,cabin,shaft,kernel)
    def test_exact_poses(self):
        d=fixture();meshes,l=self.build(d);out=doors.assemble_doors(d,cabin,shaft,kernel)
        self.assertEqual(len(meshes),16);self.assertEqual(len(l['nodes']),16)
        self.assertEqual(l['referencePlatformYmm'],900);self.assertEqual(l['floorThicknessMm'],100)
        self.assertEqual([x['platformYmm'] for x in l['floors']],[900,3900])
        for i,stop in enumerate(l['floors']):
            for f in (0,.25,.5,1):
                actual={k:m['originM'] for k,_,m in doors.pose_at_stop(out,stop['id'],f)['meshes']}
                for n in l['nodes']:
                    p=n['closedMm'][:]
                    if n['group'] in ('cabin','cabin-door'):p[1]+=stop['platformYmm']-l['referencePlatformYmm']
                    if n['stopMask']&(1<<i):p=[x+f*s for x,s in zip(p,n['slideMm'])]
                    a=[x-y for x,y in zip(actual[n['id']],l['sourceAnchorM'])]
                    for v,w in zip(p,[a[0]*1000,a[2]*1000,-a[1]*1000]):self.assertAlmostEqual(v,w,places=7)
    def test_deterministic(self):
        d=fixture();a=self.build(d)
        d['doors'].reverse();d['lift']['shaft']['stops'].reverse();d['lift']['cabin']['walls'].reverse()
        self.assertEqual(a,self.build(d))
    def test_reject_sub_mm_and_controller_limits(self):
        d=fixture();d['doors'][0]['leaves'][0]['closedBounds'][1]=.2103
        d['doors'][0]['leaves'][1]['closedBounds'][1]=.2103
        with self.assertRaisesRegex(ValueError,'millimetre'):self.build(d)
        d=fixture();d['lift']['shaft']['stops']*=5
        with self.assertRaisesRegex(ValueError,'2..8'):self.build(d)
        d=fixture();d['synthetic']=False
        with self.assertRaises(ValueError):self.build(d)

    def test_collision_layout(self):
        d=fixture()
        out=doors.assemble_doors(d,cabin,shaft,kernel)
        c=collision_layout(d,doors,cabin,shaft,kernel)
        self.assertEqual(c['motion'],self.build(d)[1])
        self.assertEqual(len(c['boxes']),16)
        for row in c['boxes']:
            boxes=out['resources'][row['id']]
            self.assertEqual(len(row['boundsMm']),len(boxes))
            for b,source in zip(row['boundsMm'],boxes):
                self.assertEqual([(b[i+3]-b[i])/1000 for i in range(3)],
                                 [round(2*source['halfExtentsM'][i],9) for i in (0,2,1)])
        d['doors'].reverse()
        self.assertEqual(c,collision_layout(d,doors,cabin,shaft,kernel))

if __name__=='__main__':unittest.main()
