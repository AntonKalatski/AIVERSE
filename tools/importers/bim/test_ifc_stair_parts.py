import unittest
from types import SimpleNamespace as NS
from ifc_stair_parts import stair_parts, valid_bounds


def entity(n,kind,ptype=None,**attrs):
    return NS(id=lambda:n,is_a=lambda k=None:kind if k is None else k==kind,
              GlobalId=str(n),PredefinedType=ptype,bounds=[0,0,2,1,3,3.2],**attrs)


def rel(parent,*children):
    return NS(RelatingObject=parent,RelatedObjects=children)


class Parts(unittest.TestCase):
    def setUp(self):
        self.stair=entity(1,'IfcStair')
        self.landing=entity(2,'IfcSlab','LANDING')
        self.rail=entity(3,'IfcRailing','HANDRAIL')
    def run_parts(self,relations,voids=(),occupied=()):
        return stair_parts(relations,{1:'1'},set(voids),set(occupied),lambda e:e.bounds,lambda e:e.GlobalId)
    def test_explicit_and_deterministic(self):
        guard=entity(4,'IfcRailing','GUARDRAIL')
        rows,diag=self.run_parts([rel(self.stair,guard,self.rail,self.landing)])
        self.assertEqual(diag,[])
        self.assertEqual([r['kind'] for r in rows],['landing','handrail','guardrail'])
        self.assertEqual(rows[0]['bounds'],self.landing.bounds)
        self.assertEqual(rows,self.run_parts([rel(self.stair,self.landing,self.rail,guard)])[0])
    def test_no_inferred_owner_and_ambiguous(self):
        other=entity(5,'IfcStair')
        self.assertEqual(self.run_parts([rel(other,self.rail)]),([],[]))
        self.assertEqual(self.run_parts([rel(self.stair,self.rail),rel(other,self.rail)])[0],[])
        self.assertEqual(self.run_parts([rel(self.stair,self.rail,self.rail)])[0],[])
    def test_reject_void_containment_and_unknown(self):
        self.assertEqual(self.run_parts([rel(self.stair,self.landing)],voids=[2])[0],[])
        self.rail.ContainedInStructure=[object()]
        self.assertEqual(self.run_parts([rel(self.stair,self.rail)])[0],[])
        unknown=entity(6,'IfcRailing','NOTDEFINED')
        self.assertEqual(self.run_parts([rel(self.stair,unknown)])[0],[])
    def test_identity_and_bounds(self):
        self.assertEqual(self.run_parts([rel(self.stair,self.rail)],occupied=['3'])[0],[])
        duplicate=entity(8,'IfcRailing','BALUSTRADE');duplicate.GlobalId='3'
        self.assertEqual(self.run_parts([rel(self.stair,self.rail,duplicate)])[0],[])
        self.rail.bounds=[0,0,2,1,3,float('nan')]
        self.assertEqual(self.run_parts([rel(self.stair,self.rail)])[0],[])
        self.assertFalse(valid_bounds([-1e308,0,1e308,1,0,1]))


if __name__=='__main__':unittest.main()
