import unittest
from ifc_stair_voids import fits, stair_void_candidates

G=dict(lowerEdgeM=[[0,0,0],[0,1,0]],upperEdgeM=[[3,0,3],[3,1,3]],profileM=[[0,0,0],[0,0,1],[1,0,1],[1,0,2],[2,0,2],[2,0,3],[3,0,3],[3,0,0]])
S=dict(id='s',kind='stairs',spaceIds=['a','b'],stairGeometry=G)
V=dict(id='v',slabId='p',storey='upper',slabBounds=[-1,-1,5,3,2.7,3],bounds=[1.9,-.1,3,1.1,2.6,3.1])
L={'a':'lower','b':'upper'}

class Candidates(unittest.TestCase):
    def test_fit(self):
        self.assertTrue(fits(S,V,'upper'))
        self.assertEqual(stair_void_candidates([S],[V],L),[dict(connectorId='s',openingId='v',source='geometric-candidate')])
    def test_reject(self):
        for v in ({**V,'storey':'lower'},{**V,'bounds':[2.1,-.1,3,1.1,2.6,3.1]},{**V,'bounds':[1.9,-.1,3.1,1.1,2.6,3.1]},{**V,'bounds':[1.9,.1,3,1.1,2.6,3.1]},{**V,'slabBounds':[-1,-1,5,3,2.7,3.2]}):
            self.assertFalse(fits(S,v,'upper'))
    def test_ambiguity(self):
        self.assertEqual(stair_void_candidates([S],[V,{**V,'id':'w','slabId':'q'}],L),[])
        self.assertEqual(stair_void_candidates([S,{**S,'id':'t'}],[V],L),[])
        self.assertEqual(stair_void_candidates([S],[V,{**V,'id':'w'}],L),[])
    def test_reverse(self):
        def flip(p):return [p[1],-p[0],p[2]]
        s={**S,'stairGeometry':{k:[flip(p) for p in v] for k,v in G.items()}}
        v={**V,'bounds':[-.1,-3,1.1,-1.9,2.6,3.1]}
        self.assertTrue(fits(s,v,'upper'))

if __name__=='__main__':unittest.main()
