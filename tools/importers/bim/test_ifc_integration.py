"""Optional real IfcOpenShell acceptance; run only with the approved pinned dependency."""
import tempfile
from pathlib import Path
import unittest

from ifc_extract import VERSION, extract

class IfcIntegration(unittest.TestCase):
    def test_roundtrip(self):
        import ifcopenshell
        import ifcopenshell.util.placement as placement
        import ifcopenshell.util.unit as unit
        import numpy as np
        self.assertEqual(ifcopenshell.version, VERSION)
        f = ifcopenshell.file(schema="IFC4")
        def obj(kind, **kwargs):
            return f.create_entity(kind, **kwargs)
        def gid():
            return ifcopenshell.guid.new()
        def local(parent=None, xyz=(0.,0.,0.)):
            return obj("IfcLocalPlacement", PlacementRelTo=parent, RelativePlacement=obj("IfcAxis2Placement3D", Location=obj("IfcCartesianPoint",Coordinates=xyz)))
        def aggregate(parent, child):
            return obj("IfcRelAggregates", GlobalId=gid(), RelatingObject=parent, RelatedObjects=[child])
        metre=obj("IfcSIUnit", UnitType="LENGTHUNIT", Prefix="MILLI", Name="METRE")
        context=obj("IfcGeometricRepresentationContext", ContextType="Model", CoordinateSpaceDimension=3, Precision=0.01,
                    WorldCoordinateSystem=obj("IfcAxis2Placement3D",Location=obj("IfcCartesianPoint",Coordinates=(0.,0.,0.))))
        project=obj("IfcProject", GlobalId=gid(), Name="Synthetic project", UnitsInContext=obj("IfcUnitAssignment",Units=[metre]), RepresentationContexts=[context])
        building=obj("IfcBuilding",GlobalId=gid(),Name="Synthetic building", ObjectPlacement=local(xyz=(10000.,20000.,0.)), CompositionType="ELEMENT")
        aggregate(project,building)
        storey=obj("IfcBuildingStorey",GlobalId=gid(),Name="Ground",ObjectPlacement=local(building.ObjectPlacement),CompositionType="ELEMENT")
        aggregate(building,storey)
        def shape(w,d,h):
            profile=obj("IfcRectangleProfileDef",ProfileType="AREA",XDim=w,YDim=d)
            solid=obj("IfcExtrudedAreaSolid",SweptArea=profile,Position=obj("IfcAxis2Placement3D",Location=obj("IfcCartesianPoint",Coordinates=(0.,0.,0.))),
                      ExtrudedDirection=obj("IfcDirection",DirectionRatios=(0.,0.,1.)),Depth=h)
            return obj("IfcProductDefinitionShape",Representations=[obj("IfcShapeRepresentation",ContextOfItems=context,RepresentationIdentifier="Body",RepresentationType="SweptSolid",Items=[solid])])
        spaces=[]
        for y in (2000.,6000.):
            s=obj("IfcSpace",GlobalId=gid(),Name="Space",ObjectPlacement=local(storey.ObjectPlacement,(2000.,y,0.)),CompositionType="ELEMENT",Representation=shape(4000.,4000.,3000.))
            aggregate(storey,s);spaces.append(s)
        opening=obj("IfcOpeningElement",GlobalId=gid(),ObjectPlacement=local(storey.ObjectPlacement,(1500.,4000.,0.)),Representation=shape(1000.,200.,2000.))
        door=obj("IfcDoor",GlobalId=gid(),Name="Door",ObjectPlacement=local(storey.ObjectPlacement,(1500.,4000.,0.)),OverallHeight=2000.,OverallWidth=1000.)
        obj("IfcRelFillsElement",GlobalId=gid(),RelatingOpeningElement=opening,RelatedBuildingElement=door)
        obj("IfcRelContainedInSpatialStructure",GlobalId=gid(),RelatingStructure=storey,RelatedElements=[door])
        upper=obj("IfcBuildingStorey",GlobalId=gid(),Name="Upper",
                  ObjectPlacement=local(building.ObjectPlacement,(0.,0.,3300.)),CompositionType="ELEMENT")
        aggregate(building,upper)
        upper_spaces=[]
        for y in (2000.,6000.):
            space=obj("IfcSpace",GlobalId=gid(),Name="Upper landing",
                      ObjectPlacement=local(upper.ObjectPlacement,(2000.,y,0.)),
                      CompositionType="ELEMENT",Representation=shape(4000.,4000.,3000.))
            aggregate(upper,space);upper_spaces.append(space)
        stair=obj("IfcStair",GlobalId=gid(),Name="Synthetic stair")
        lift=obj("IfcTransportElement",GlobalId=gid(),Name="Synthetic lift",PredefinedType="ELEVATOR")
        for element,lower,above in ((stair,spaces[0],upper_spaces[0]),(lift,spaces[1],upper_spaces[1])):
            for space in (above,lower):
                obj("IfcRelSpaceBoundary",GlobalId=gid(),RelatingSpace=space,RelatedBuildingElement=element,
                    PhysicalOrVirtualBoundary="PHYSICAL",InternalOrExternalBoundary="INTERNAL")
        with tempfile.TemporaryDirectory() as tmp:
            path=Path(tmp)/"synthetic.ifc"
            f.write(str(path))
            parsed=ifcopenshell.open(str(path))
            data=extract(parsed,placement,unit.calculate_unit_scale(parsed),np)
        self.assertFalse(data["diagnostics"],data["diagnostics"])
        self.assertEqual(len(data["spaces"]),4)
        vertical={row["id"]:row for row in data["verticalConnectors"]}
        self.assertEqual(len(vertical),2)
        self.assertEqual(vertical[stair.GlobalId]["kind"],"stairs")
        self.assertEqual(vertical[stair.GlobalId]["spaceIds"],[spaces[0].GlobalId,upper_spaces[0].GlobalId])
        self.assertEqual(vertical[lift.GlobalId]["kind"],"lift")
        self.assertEqual(vertical[lift.GlobalId]["spaceIds"],[spaces[1].GlobalId,upper_spaces[1].GlobalId])
        first=next(s for s in data["spaces"] if s["id"]==spaces[0].GlobalId)
        self.assertEqual(first["bounds"],[10.,20.,14.,24.,0.,3.])
        self.assertEqual(data["doors"][0]["id"],door.GlobalId)
        self.assertEqual(data["doors"][0]["openingId"],opening.GlobalId)
        np.testing.assert_allclose(data["doors"][0]["bounds"],[11.,23.9,12.,24.1,0.,2.])

if __name__=="__main__":
    unittest.main()
