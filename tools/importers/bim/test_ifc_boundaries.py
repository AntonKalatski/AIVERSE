"""Pure boundary-relation tests, no installed IfcOpenShell required."""
from types import SimpleNamespace
import unittest
from ifc_extract import index_space_boundaries, door_space_ids

class Entity:
    def __init__(self,n,kind):
        self.n=n
        self.kind=kind
        self.GlobalId=str(n).zfill(22)
    def id(self): return self.n
    def is_a(self,kind=None): return self.kind if kind is None else self.kind==kind

def rel(e,s,physical="PHYSICAL",internal="INTERNAL"):
    return SimpleNamespace(RelatedBuildingElement=e,RelatingSpace=s,
                           PhysicalOrVirtualBoundary=physical,InternalOrExternalBoundary=internal)

class Boundaries(unittest.TestCase):
    def setUp(self):
        self.d=Entity(1,"IfcDoor");self.o=Entity(2,"IfcOpeningElement")
        self.a=Entity(3,"IfcSpace");self.b=Entity(4,"IfcSpace")
    def pair(self,relations):
        return door_space_ids(index_space_boundaries(relations),self.d,self.o)
    def test_explicit_and_duplicate(self):
        rows=[rel(self.d,self.b),rel(self.o,self.a),rel(self.d,self.a)]
        self.assertEqual(self.pair(rows),[self.a.GlobalId,self.b.GlobalId])
        self.assertEqual(self.pair(list(reversed(rows))),self.pair(rows))
    def test_no_inference(self):
        wall=Entity(9,"IfcWall")
        self.assertIsNone(self.pair([rel(wall,self.a),rel(wall,self.b)]))
        self.assertIsNone(self.pair([]))
    def test_reject_ambiguous_or_unsupported(self):
        for rows in ([rel(self.d,self.a)], [rel(self.d,self.a),rel(self.d,self.b),rel(self.o,Entity(5,"IfcSpace"))],
                     [rel(self.d,self.a),rel(self.o,self.b,"VIRTUAL")],
                     [rel(self.d,self.a),rel(self.o,self.b,internal="EXTERNAL")],
                     [rel(self.d,self.a),rel(self.o,None)]):
            with self.assertRaises(ValueError): self.pair(rows)

if __name__=="__main__":unittest.main()
