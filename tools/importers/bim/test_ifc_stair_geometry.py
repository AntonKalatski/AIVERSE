import unittest
from ifc_stair_geometry import straight_stair_geometry

D=dict(risers=3,treads=3,riserHeightM=.2,treadLengthM=.3)
P=[(0,0,0),(0,0,.2),(.3,0,.2),(.3,0,.4),(.6,0,.4),(.6,0,.6),(.9,0,.6),(.9,0,0),(0,0,0)]
LOW=[-1,-1,.1,2,0,2]
HIGH=[.8,-1,2,2,.6,3]

class Geometry(unittest.TestCase):
    def test_explicit_world_profile(self):
        g=straight_stair_geometry(P,(0,1.2,0),D,LOW,HIGH)
        self.assertAlmostEqual(g['widthM'],1.2)
        self.assertAlmostEqual(g['runM'],.9)
        self.assertEqual(g['profileM'],[list(p) for p in P[:-1]])
        self.assertAlmostEqual(g['upperEdgeM'][1][0],.9)
    def test_reversed_winding_and_axis(self):
        p=[(-y,-x,z) for x,y,z in reversed(P)]
        low=[-2,-.1,1,1,0,2];high=[-2,-2,1,-.8,.6,3]
        g=straight_stair_geometry(p,(-1.2,0,0),D,low,high)
        self.assertAlmostEqual(g['upperEdgeM'][0][1],-.9)
    def test_reject_shape(self):
        for p in (P[:-1], P[:3]+[(.3,0,.5)]+P[4:], P[:2]+[P[3],P[2]]+P[4:]):
            with self.assertRaises(ValueError):straight_stair_geometry(p,(0,1.2,0),D,LOW,HIGH)
    def test_reject_width_landing_and_counts(self):
        for e,l,u,d in (((0,3,0),LOW,HIGH,D),((0,1.2,.1),LOW,HIGH,D),((0,1.2,0),LOW,[.8,-1,2,2,.7,3],D),((0,1.2,0),LOW,HIGH,{**D,'treads':2})):
            with self.assertRaises(ValueError):straight_stair_geometry(P,e,d,l,u)


class Adapter(unittest.TestCase):
    def test_explicit_solid_millimetres_and_placement(self):
        import numpy as np
        from types import SimpleNamespace as NS
        from ifc_stair_geometry import extract_stair_geometry
        def entity(kind,**attrs):
            return NS(is_a=lambda k=None: kind if k is None else k==kind,**attrs)
        curve=entity('IfcPolyline',Points=[NS(Coordinates=(x*1000,z*1000)) for x,y,z in P])
        profile=entity('IfcArbitraryClosedProfileDef',ProfileType='AREA',OuterCurve=curve)
        solid=entity('IfcExtrudedAreaSolid',SweptArea=profile,Position=None,Depth=1200,ExtrudedDirection=NS(DirectionRatios=(0,0,-2)))
        body=NS(RepresentationIdentifier='Body',Items=[solid])
        flight=entity('IfcStairFlight',Representation=NS(Representations=[body]))
        stair=NS(IsDecomposedBy=[entity('IfcRelAggregates',RelatedObjects=[flight])])
        matrix=np.array([[1.,0.,0.,0.],[0.,0.,-1.,0.],[0.,1.,0.,0.],[0.,0.,0.,1.]])
        args=(stair,lambda e:matrix,None,np,.001,D,LOW,HIGH)
        g=extract_stair_geometry(*args)
        self.assertAlmostEqual(g['widthM'],1.2)
        self.assertAlmostEqual(g['upperEdgeM'][1][2],.6)
        body.Items=[solid,solid]
        with self.assertRaises(ValueError):extract_stair_geometry(*args)

if __name__=="__main__":unittest.main()
