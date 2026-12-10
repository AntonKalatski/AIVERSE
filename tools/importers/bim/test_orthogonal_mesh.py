import unittest
from collections import Counter
from orthogonal_mesh import slab_mesh, stair_mesh


def cross(a,b):
    return [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]]


def dot(a,b): return sum(x*y for x,y in zip(a,b))


class Mesh(unittest.TestCase):
    def audit(self,m,volume,material):
        p,t=m['positionsM'],m['triangles'];edges=Counter();v=0
        self.assertEqual(len(p),len({tuple(x) for x in p}))
        self.assertEqual(len(t),len(m['faceNormals']));self.assertEqual(len(t),len(m['cornerUvM']))
        self.assertEqual(m['materialSlots'],[material]*len(t))
        for tri,n,uv in zip(t,m['faceNormals'],m['cornerUvM']):
            a,b,c=(p[i] for i in tri)
            norm=cross([y-x for x,y in zip(a,b)],[y-x for x,y in zip(a,c)])
            self.assertGreater(dot(norm,n),0);self.assertEqual(dot(n,n),1)
            self.assertEqual(len(uv),3);self.assertTrue(all(len(x)==2 for x in uv))
            v+=dot(a,cross(b,c))/6
            edges.update(zip(tri,tri[1:]+tri[:1]))
        self.assertTrue(all(n==1 and edges[b,a]==1 for (a,b),n in edges.items()))
        self.assertAlmostEqual(v,volume,places=7)
    def test_slab(self):
        s=[100,200,110,210,3,3.3];holes=[[101,202,104,205,2,4],[106,206,108,208,3,3.3]]
        m=slab_mesh(s,holes,complete=True);self.audit(m,(100-9-4)*.3,'slab')
        self.assertEqual(m,slab_mesh(s,holes[::-1],complete=True));self.assertEqual(m['originM'],[100,200,3])
        self.audit(slab_mesh(s,[],complete=True),30,'slab')
        for tri,n in zip(m['triangles'],m['faceNormals']):
            if n[2]:
                c=[sum(m['positionsM'][i][a] for i in tri)/3 for a in (0,1)]
                self.assertFalse(any(o[0]-100<c[0]<o[2]-100 and o[1]-200<c[1]<o[3]-200 for o in holes))
    def test_reject_slab(self):
        s=[0,0,10,10,0,1];o=[1,1,3,3,-1,2]
        with self.assertRaises(ValueError):slab_mesh(s,[o])
        for holes in ([o,o],[o,[3,1,4,3,-1,2]],[[0,1,3,3,-1,2]],[[1,1,3,3,.1,2]]):
            with self.assertRaises(ValueError):slab_mesh(s,holes,complete=True)
    def test_stair(self):
        p=[[0,0,0],[0,0,1],[1,0,1],[1,0,2],[2,0,2],[2,0,0]]
        m=stair_mesh(p,[0,2,0]);self.audit(m,6,'stair')
        self.assertEqual(m,stair_mesh(p[::-1],[0,2,0]))
        self.audit(stair_mesh([[y,-x,z] for x,y,z in p],[-2,0,0]),6,'stair')
    def test_reject_stair(self):
        p=[[0,0,0],[0,0,1],[1,0,1],[1,0,2],[2,0,2],[2,0,0]]
        for q,e in ((p,[0,2,.1]),(p[:-1],[0,2,0]),(p[:2]+[p[3],p[2]]+p[4:],[0,2,0])):
            with self.assertRaises(ValueError):stair_mesh(q,e)

if __name__=='__main__':unittest.main()
