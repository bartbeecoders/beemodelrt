# Parts of each kind of surface in an assembly, in inches, by OpenCASCADE (pip install cadquery-ocp):
#   python step.py out.step; zstd -19 --no-check out.step; then its base64 in src/stepping.rt
# It prints the volume and the middle of each in mm, which are the truth there.
import math, sys
from OCP.gp import *
from OCP.BRepPrimAPI import *
from OCP.BRepAlgoAPI import *
from OCP.BRepBuilderAPI import *
from OCP.BRepFilletAPI import *
from OCP.BRepGProp import BRepGProp
from OCP.GProp import GProp_GProps
from OCP.GeomAPI import GeomAPI_PointsToBSpline
from OCP.OCP.collections import Array1_gp_Pnt
from OCP.Interface import Interface_Static
from OCP.Quantity import Quantity_Color, Quantity_TOC_sRGB
from OCP.STEPCAFControl import STEPCAFControl_Writer
from OCP.STEPControl import STEPControl_AsIs, STEPControl_Controller
from OCP.TCollection import TCollection_ExtendedString as X
from OCP.TDataStd import TDataStd_Name
from OCP.TDocStd import TDocStd_Document
from OCP.TopLoc import TopLoc_Location
from OCP.XCAFDoc import *
Z = gp_Dir(0, 0, 1)
cylinder = lambda x, y, z, r, h, d=Z: BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(x, y, z), d), r, h).Shape()
cut = lambda a, b: BRepAlgoAPI_Cut(a, b).Shape()
plate = cut(cut(BRepPrimAPI_MakeBox(gp_Pnt(-20, -10, 0), 40, 20, 5).Shape(), cylinder(-10, 0, -1, 4, 9)), cylinder(10, 0, 2, 6, 9))
points = Array1_gp_Pnt(1, 5)
for i, (r, z) in enumerate([(6, 0), (10, 5), (7, 11), (4, 15), (6, 20)]): points.SetValue(i + 1, gp_Pnt(r, 0, z))
line = lambda a, b: BRepBuilderAPI_MakeEdge(gp_Pnt(*a), gp_Pnt(*b)).Edge()
wire = BRepBuilderAPI_MakeWire(line((0, 0, 0), (6, 0, 0)), BRepBuilderAPI_MakeEdge(GeomAPI_PointsToBSpline(points).Curve()).Edge(), line((6, 0, 20), (0, 0, 20)), line((0, 0, 20), (0, 0, 0))).Wire()
parts = [
    ("Plate", plate, (.8, .2, .1)),
    ("Ball", BRepPrimAPI_MakeSphere(7).Shape(), (.1, .5, .9)),
    ("Ring", BRepPrimAPI_MakeTorus(10, 3).Shape(), (.1, .7, .2)),
    ("Cone", BRepPrimAPI_MakeCone(8, 0, 12).Shape(), (.9, .8, .1)),
    ("Vase \u00e9\u4e2d", BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(wire).Face(), gp_Ax1(gp_Pnt(0, 0, 0), Z)).Shape(), (.5, .5, .5)),
    ("Bowl", cut(cut(BRepPrimAPI_MakeSphere(9).Shape(), BRepPrimAPI_MakeSphere(7).Shape()), BRepPrimAPI_MakeBox(gp_Pnt(-20, -20, 0), 40, 40, 40).Shape()), (.4, .2, .6)),
    ("Pipes", cut(cylinder(0, 0, 0, 6, 30), cylinder(-10, 0, 15, 4, 20, gp_Dir(1, 0, 0))), (.3, .3, .3)),
]
document = TDocStd_Document(X("doc"))
shapes, colors = XCAFDoc_DocumentTool.ShapeTool_s(document.Main()), XCAFDoc_DocumentTool.ColorTool_s(document.Main())
def named(label, name): TDataStd_Name.Set_s(label, X(name, True)); return label
top, sub = named(shapes.NewShape(), "All"), named(shapes.NewShape(), "Round things")
def put(into, label, name, x, turn=0.0):
    t = gp_Trsf(); t.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), turn); t.SetTranslationPart(gp_Vec(x, 0, 0))
    named(shapes.AddComponent(into, label, TopLoc_Location(t)), name)
for i, (name, shape, color) in enumerate(parts):
    label = named(shapes.AddShape(shape, False), name)
    colors.SetColor(label, Quantity_Color(*color, Quantity_TOC_sRGB), XCAFDoc_ColorSurf)
    put(sub if name in ("Ball", "Ring") else top, label, name, 40.0 * i, 0.5 if name == "Cone" else 0.0)
    if name == "Plate": put(top, label, name, -60.0, math.pi / 2)
    g = GProp_GProps(); BRepGProp.VolumeProperties_s(shape, g, 1e-9); c = g.CentreOfMass(); print((name, round(g.Mass(), 4), [round(c.X(), 4), round(c.Y(), 4), round(c.Z(), 4)]))
put(top, sub, "Round things", 0.0)
shapes.UpdateAssemblies()
STEPControl_Controller.Init_s(); Interface_Static.SetCVal_s("write.step.unit", "INCH")
w = STEPCAFControl_Writer(); w.SetNameMode(True); w.SetColorMode(True); w.Transfer(document, STEPControl_AsIs); w.Write(sys.argv[1])
