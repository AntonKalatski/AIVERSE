"""Synthetic attribute-interface checks, not real IFC parsing."""
import unittest
from types import SimpleNamespace
from ifc_extract import index_space_boundaries, vertical_kind, vertical_space_ids

class Entity:
    def __init__(self,n,kind,**kw):
        self.n=n;self.kind=kind;self.GlobalId=str(n).zfill(22)
        self.__dict__.update(kw)
    def id(self):return self.n
    def is_a(self,kind=None):return self.kind if kind is None else self.kind==kind

def rel(e,s,physical="PHYSICAL",internal="INTERNAL"):
    return SimpleNamespace(RelatedBuildingElement=e,RelatingSpace=s,
                           PhysicalOrVirtualBoundary=physical,InternalOrExternalBoundary=internal)

class Vertical(unittest.TestCase):
    def setUp(self):
        self.a,self.b,self.c=[Entity(i,"IfcSpace") for i in (1,2,3)]
        self.stair=Entity(4,"IfcStair")
        self.lift=Entity(5,"IfcTransportElement",PredefinedType="ELEVATOR")
        self.spaces={self.a.GlobalId:"L1",self.b.GlobalId:"L2",self.c.GlobalId:"L3"}
        self.storeys={f"L{i}":dict(id=f"L{i}",building="B",elevation=z) for i,z in [(1,0),(2,3.3),(3,7.8)]}
    def pair(self,e,rows):
        return vertical_space_ids(index_space_boundaries(rows),e,self.spaces,self.storeys)
    def test_stair_order_and_duplicates(self):
        self.assertEqual(self.pair(self.stair,[rel(self.stair,self.b),rel(self.stair,self.a),rel(self.stair,self.a)]),
                         [self.a.GlobalId,self.b.GlobalId])
    def test_lift_skip_level_and_legacy_type(self):
        self.assertEqual(self.pair(self.lift,[rel(self.lift,self.c),rel(self.lift,self.a)]),
                         [self.a.GlobalId,self.c.GlobalId])
        self.assertEqual(vertical_kind(Entity(6,"IfcTransportElement",OperationType="ELEVATOR")),"lift")
        self.assertIsNone(vertical_kind(Entity(7,"IfcTransportElement",PredefinedType="ESCALATOR")))
    def test_reject_incomplete_nonconsecutive_and_virtual(self):
        for rows in ([],[rel(self.stair,self.a)], [rel(self.stair,self.a),rel(self.stair,self.c)],
                     [rel(self.stair,self.a),rel(self.stair,self.b,"VIRTUAL")]):
            with self.assertRaises(ValueError):self.pair(self.stair,rows)
    def test_reject_cross_building_and_duplicate_storey(self):
        rows=[rel(self.lift,self.a),rel(self.lift,self.b)]
        self.storeys["L2"]["building"]="C"
        with self.assertRaises(ValueError):self.pair(self.lift,rows)
        self.storeys["L2"]["building"]="B";self.spaces[self.b.GlobalId]="L1"
        with self.assertRaises(ValueError):self.pair(self.lift,rows)

if __name__=="__main__":unittest.main()
