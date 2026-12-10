import math
import random
import unittest
from orthogonal_mesh import slab_colliders, stair_colliders, slab_mesh, stair_mesh, _compound


def inside(p,b):
    return all(a < x < z for x,a,z in zip(p,b['minM'],b['maxM']))


def mesh_volume(mesh):
    vertices=mesh['positionsM']
    return sum(a[0]*(b[1]*c[2]-b[2]*c[1])+a[1]*(b[2]*c[0]-b[0]*c[2])+a[2]*(b[0]*c[1]-b[1]*c[0]) for a,b,c in ([vertices[i] for i in t] for t in mesh['triangles']))/6


class Compound(unittest.TestCase):
    def audit(self,c,m):
        self.assertEqual(c['originM'],m['originM'])
        self.assertEqual(c['kind'],'static-box-compound')
        boxes=c['boxes']
        self.assertAlmostEqual(sum(math.prod(z-a for a,z in zip(b['minM'],b['maxM'])) for b in boxes),mesh_volume(m),places=7)
        for i,b in enumerate(boxes):
            for q in boxes[i+1:]:
                self.assertFalse(all(min(z,w)>max(a,d) for a,z,d,w in zip(b['minM'],b['maxM'],q['minM'],q['maxM'])))
    def test_slab(self):
        s=[100,200,110,210,3,3.3];holes=[[101,202,104,205,2,4],[106,206,108,208,3,3.3]]
        c=slab_colliders(s,holes,complete=True);self.audit(c,slab_mesh(s,holes,complete=True))
        self.assertEqual(c,slab_colliders(s,holes[::-1],complete=True))
        self.assertLess(len(c['boxes']),25)
        rng=random.Random(27)
        for _ in range(2000):
            x,y=rng.uniform(0,10),rng.uniform(0,10)
            solid=not any(o[0]-100<x<o[2]-100 and o[1]-200<y<o[3]-200 for o in holes)
            self.assertEqual(sum(inside((x,y,.15),b) for b in c['boxes']),int(solid))
        self.assertEqual(len(slab_colliders(s,[],complete=True)['boxes']),1)
    def test_stair(self):
        p=[[0,0,0],[0,0,1],[1,0,1],[1,0,2],[2,0,2],[2,0,0]]
        for profile,e in ((p,[0,2,0]),([[y,-x,z] for x,y,z in p],[-2,0,0])):
            c=stair_colliders(profile,e);self.audit(c,stair_mesh(profile,e))
            self.assertEqual(len(c['boxes']),2)
            self.assertEqual(c,stair_colliders(profile[::-1],e))
        c=stair_colliders(p,[0,2,0]);self.assertFalse(any(inside((.5,1,1.5),b) for b in c['boxes']))
        self.assertTrue(any(inside((1.5,1,1.5),b) for b in c['boxes']))
    def test_invalid(self):
        s=[0,0,10,10,0,1];o=[1,1,3,3,-1,2]
        with self.assertRaises(ValueError):slab_colliders(s,[o])
        for holes in ([o,o],[o,[3,1,4,3,-1,2]],[[0,1,3,3,-1,2]],[[1,1,3,3,.1,2]]):
            with self.assertRaises(ValueError):slab_colliders(s,holes,complete=True)
        with self.assertRaises(ValueError):stair_colliders([[0,0,0],[0,0,1],[1,0,1],[1,0,0]],[0,1,.1])
    def test_budget_and_nonfinite(self):
        filled={(i,j) for i in range(100) for j in range(100) if (i+j)%2==0}
        with self.assertRaises(ValueError):_compound(list(range(101)),list(range(101)),[0,1],(0,1,2),filled)
        with self.assertRaises(ValueError):slab_colliders([-1e308,0,1e308,1,0,1],[],complete=True)


if __name__=='__main__':unittest.main()
