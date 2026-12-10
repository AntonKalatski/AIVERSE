import unittest
from types import SimpleNamespace as NS
from ifc_slab_openings import through_void, slab_openings

S=[0,0,10,10,3,3.3]
O=[1,2,4,5,2.9,3.4]

class Voids(unittest.TestCase):
    def test_through(self):
        self.assertEqual(through_void(S,O),O)
    def test_reject(self):
        for b in ([0,2,4,5,2.9,3.4],[1,2,4,5,3.1,3.4],[1,2,4,5,2.9,3.2],[1,2,4,5,3,3],[1,2,float('nan'),5,2.9,3.4]):
            with self.assertRaises(ValueError): through_void(S,b)
    def test_explicit_relations(self):
        def entity(n,kind,bounds,**attrs):
            return NS(id=lambda:n,is_a=lambda k=None:kind if k is None else k==kind,GlobalId=str(n),bounds=bounds,**attrs)
        slab=entity(1,'IfcSlab',S,PredefinedType='FLOOR')
        opening=entity(2,'IfcOpeningElement',O)
        rel=NS(RelatingBuildingElement=slab,RelatedOpeningElement=opening)
        run=lambda rs:slab_openings(rs,lambda e:e.bounds,lambda e,k:NS(GlobalId='L'),lambda e:e.GlobalId,{'L'},set())
        rows,diag=run([rel]);self.assertEqual(rows,[dict(id='2',slabId='1',storey='L',slabBounds=S,bounds=O)]);self.assertEqual(diag,[])
        self.assertEqual(run([rel,rel])[0],[])
        opening.HasFillings=[object()];self.assertEqual(run([rel])[0],[])
        opening.HasFillings=[];slab.PredefinedType='ROOF';self.assertEqual(run([rel])[0],[])

if __name__=='__main__':unittest.main()
