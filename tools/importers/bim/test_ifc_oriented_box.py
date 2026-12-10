import unittest
from types import SimpleNamespace as NS
import numpy as np
from ifc_oriented_box import oriented_box
from ifc_stair_parts import stair_parts, unique_stair_flights
from test_ifc_stair_parts import entity, rel


def solid_entity():
    profile=NS(is_a=lambda:'IfcRectangleProfileDef',ProfileType='AREA',XDim=100,YDim=200,Position=None)
    solid=NS(is_a=lambda:'IfcExtrudedAreaSolid',SweptArea=profile,Position=None,Depth=3000,ExtrudedDirection=NS(DirectionRatios=(0,0,2)))
    return NS(Representation=NS(Representations=[NS(RepresentationIdentifier='Body',Items=[solid])])),solid


class Geometry(unittest.TestCase):
    def test_sloped_world_si_and_negative_direction(self):
        e,s=solid_entity()
        angle=np.pi/4;c,t=np.cos(angle),np.sin(angle)
        matrix=np.array([[c,0,t,1000],[0,1,0,2000],[-t,0,c,3000],[0,0,0,1]])
        for sign in (1,-1):
            s.ExtrudedDirection.DirectionRatios=(0,0,2*sign)
            box=oriented_box(e,lambda _:matrix,None,np,.001)
            np.testing.assert_allclose(box['centerM'],np.array([1,2,3])+matrix[:3,2]*1.5*sign)
            np.testing.assert_allclose(box['axes'],matrix[:3,:3].T)
            np.testing.assert_allclose(box['halfExtentsM'],[.05,.1,1.5])
    def test_reject_skew_reflection_and_multiple_items(self):
        e,s=solid_entity();m=np.eye(4)
        for bad in (np.diag([-1,1,1,1]),np.diag([2,1,1,1])):
            with self.assertRaises(ValueError):oriented_box(e,lambda _:bad,None,np,1)
        s.ExtrudedDirection.DirectionRatios=(1,0,1)
        with self.assertRaises(ValueError):oriented_box(e,lambda _:m,None,np,1)
        s.ExtrudedDirection.DirectionRatios=(0,0,1)
        e.Representation.Representations[0].Items.append(s)
        with self.assertRaises(ValueError):oriented_box(e,lambda _:m,None,np,1)
    def test_owned_flight_rail_post_and_fallback(self):
        stair=entity(1,'IfcStair');flight=entity(2,'IfcStairFlight')
        rail=entity(3,'IfcRailing','HANDRAIL');post=entity(4,'IfcMember','POST')
        relations=[rel(rail,post),rel(stair,flight),rel(flight,rail)]
        guid=lambda e:e.GlobalId
        flights=unique_stair_flights(relations,{1:'1'},{'1'},guid)
        self.assertEqual(flights,{2:('1','2')})
        def prism(e):
            if e is rail:raise ValueError('tilted')
            return e.bounds
        box=dict(centerM=[0,0,0],axes=[[1,0,0],[0,1,0],[0,0,1]],halfExtentsM=[1,1,1])
        run=lambda rs,fs:stair_parts(rs,{1:'1'},set(),{'1','2'},prism,guid,lambda _:box,fs)
        rows,diag=run(relations,flights)
        self.assertEqual(diag,[]);self.assertEqual(rows[0]['orientedBox'],box)
        self.assertEqual(rows[0]['flightId'],'2');self.assertEqual(rows[1]['railId'],'3');self.assertEqual(rows[1]['flightId'],'2')
        self.assertEqual(run(relations+[rel(stair,rail)],flights)[0],[])
        self.assertEqual(unique_stair_flights(relations+[rel(stair,entity(5,'IfcStairFlight'))],{1:'1'},{'1'},guid),{})
        self.assertEqual(run(relations,{})[0],[])


if __name__=='__main__':unittest.main()
