import math
import unittest
from collections import Counter
from oriented_box_mesh import box_mesh,box_relation,part_box,landing_edge_contact,cross,dot


def box(c=(0,0,0),h=(1,.2,.3),angle=0):
    x,y=math.cos(angle),math.sin(angle)
    return dict(centerM=list(c),halfExtentsM=list(h),axes=[[x,0,y],[0,1,0],[-y,0,x]])


class Geometry(unittest.TestCase):
    def test_mesh(self):
        b=box((1000,2000,3000),angle=math.pi/4);m=box_mesh(b)
        self.assertEqual(m['originM'],b['centerM']);self.assertEqual(len(m['positionsM']),8)
        self.assertEqual(len(m['triangles']),12);self.assertEqual(m,box_mesh(b))
        edges=Counter();volume=0
        for t,n,uv in zip(m['triangles'],m['faceNormals'],m['cornerUvM']):
            a,b,c=(m['positionsM'][i] for i in t)
            self.assertGreater(dot(cross([y-x for x,y in zip(a,b)],[y-x for x,y in zip(a,c)]),n),0)
            self.assertAlmostEqual(dot(n,n),1);self.assertEqual(len(uv),3)
            volume+=dot(a,cross(b,c))/6;edges.update(zip(t,t[1:]+t[:1]))
        self.assertAlmostEqual(volume,8*1*.2*.3)
        self.assertTrue(all(v==1 and edges[b,a]==1 for (a,b),v in edges.items()))
    def test_sat(self):
        a=box(h=(1,1,1));self.assertEqual(box_relation(a,box((2,0,0),(1,1,1)))['relation'],'near-contact')
        self.assertEqual(box_relation(a,box((2.002,0,0),(1,1,1)))['relation'],'separated')
        self.assertEqual(box_relation(a,box((1.9,0,0),(1,1,1)))['relation'],'overlap')
        q=box((0,0,0),angle=math.pi/4);r=box((0,0,2.0),angle=-math.pi/4)
        self.assertEqual(box_relation(q,r)['relation'],'separated')
        self.assertAlmostEqual(box_relation(q,r)['maxProjectedGapM'],box_relation(r,q)['maxProjectedGapM'])
    def test_obb_not_aabb(self):
        a=box(h=(2,.1,.1),angle=math.pi/4);b=box((0,0,.5),(2,.1,.1),math.pi/4)
        self.assertEqual(box_relation(a,b)['relation'],'separated')
    def test_reject(self):
        for b in ({**box(),'axes':[[-1,0,0],[0,1,0],[0,0,1]]},{**box(),'halfExtentsM':[0,1,1]},{**box(),'centerM':[0,0,float('nan')]}):
            with self.assertRaises(ValueError):box_mesh(b)
        with self.assertRaises(ValueError):part_box(dict(kind='landing',source='ifc-aggregate-oriented-box',orientedBox=box()))
    def test_landing(self):
        b=[2,-.2,4,1.2,2.8,3];e=[[2,0,3],[2,1,3]];f=[[0,0,0],[0,1,0]]
        self.assertTrue(landing_edge_contact(b,e,f));self.assertTrue(landing_edge_contact(b,e[::-1],f[::-1]))
        for q in ([2.1,-.2,4,1.2,2.8,3],[2,-.2,4,.8,2.8,3],[2,-.2,4,1.2,2.8,3.1]):self.assertFalse(landing_edge_contact(q,e,f))
        self.assertFalse(landing_edge_contact([0,-.2,2,1.2,2.8,3],e,f))
        self.assertFalse(landing_edge_contact(b,e,[[0,0,0],[0,.8,0]]))


if __name__=='__main__':unittest.main()
