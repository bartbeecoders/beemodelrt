# Makes blender.blend, for ./run.sh blender: materials as people make them in Blender, with groups, curves and mixed shaders.
#   blender -b --factory-startup -P BeeModel/app/blender.py -- BeeModel/app/pictures/blender.blend
import bpy, math, sys

S = bpy.context.scene
for o in list(S.collection.all_objects): bpy.data.objects.remove(o)

class M:
    def __init__(self, name):
        self.m = bpy.data.materials.new(name)
        self.m.use_nodes = True
        self.t = self.m.node_tree
        self.p = next(n for n in self.t.nodes if n.type == "BSDF_PRINCIPLED")
        self.o = next(n for n in self.t.nodes if n.type == "OUTPUT_MATERIAL")
        self.p.location, self.o.location = (0, 0), (320, 0)
        self.c = self.node("TexCoord", -1500, 0)
    def node(self, kind, x, y, **more):
        n = self.t.nodes.new("ShaderNode" + kind)
        n.location = (x, y)
        for k, v in more.items():
            k = k.replace("_", " ") if k[0].isupper() else k
            if k in n.inputs: n.inputs[k].default_value = v
            else: setattr(n, k, v)
        return n
    def link(self, a, b): self.t.links.new(a, b)
    def ramp(self, x, y, *stops):
        n = self.node("ValToRGB", x, y)
        r = n.color_ramp
        while len(r.elements) < len(stops): r.elements.new(0.5)
        for e, (p, c) in zip(r.elements, stops): e.position, e.color = p, (*c, 1)
        return n
    def mix(self, x, y, way, f=1.0):
        n = self.node("Mix", x, y, data_type="RGBA")
        n.blend_type = way
        n.inputs[0].default_value = f
        return n

def wood():
    m = M("Wood")
    p = m.node("Mapping", -1300, 0, Scale=(1, 6, 1))
    w = m.node("TexWave", -1080, 0, Scale=0.9, Distortion=6.0, Detail=3.0)
    r = m.ramp(-840, 0, (0.0, (0.16, 0.06, 0.02)), (0.6, (0.42, 0.2, 0.08)), (1.0, (0.55, 0.3, 0.13)))
    c = m.node("RGBCurve", -540, 60)
    c.mapping.curves[3].points.new(0.35, 0.25); c.mapping.curves[3].points.new(0.7, 0.8); c.mapping.update()
    b = m.node("Bump", -300, -300, Strength=0.4, Distance=0.02)
    m.link(m.c.outputs["Object"], p.inputs[0]); m.link(p.outputs[0], w.inputs["Vector"]); m.link(w.outputs[1], r.inputs[0])
    m.link(r.outputs[0], c.inputs["Color"]); m.link(c.outputs[0], m.p.inputs["Base Color"])
    m.link(w.outputs[1], b.inputs["Height"]); m.link(b.outputs[0], m.p.inputs["Normal"])
    m.p.inputs["Roughness"].default_value = 0.35
    return m.m

def worn():
    # Paint that is gone in places: two shaders, and noise that says which.
    m = M("Worn paint")
    n = m.node("TexNoise", -1080, 200, Scale=3.0, Detail=8.0, Roughness=0.65)
    r = m.ramp(-840, 200, (0.52, (0, 0, 0)), (0.56, (1, 1, 1)))
    paint = m.node("BsdfDiffuse", -300, 60, Color=(0.02, 0.2, 0.32, 1))
    metal = m.node("BsdfGlossy", -300, -120, Color=(0.75, 0.7, 0.62, 1), Roughness=0.35)
    x = m.node("MixShader", 60, 100)
    b = m.node("Bump", -560, -240, Strength=0.6, Distance=0.03, invert=True)
    m.t.nodes.remove(m.p)
    m.link(m.c.outputs["Object"], n.inputs["Vector"]); m.link(n.outputs[0], r.inputs[0]); m.link(r.outputs[0], x.inputs[0]); m.link(r.outputs[0], b.inputs["Height"])
    m.link(b.outputs[0], paint.inputs["Normal"]); m.link(b.outputs[0], metal.inputs["Normal"])
    m.link(paint.outputs[0], x.inputs[1]); m.link(metal.outputs[0], x.inputs[2]); m.link(x.outputs[0], m.o.inputs[0])
    return m.m

def tiles():
    # A group: tiles whose size and colour are set from outside.
    g = bpy.data.node_groups.new("Tiles", "ShaderNodeTree")
    for n, k, v in (("Vector", "NodeSocketVector", None), ("Tint", "NodeSocketColor", (0.1, 0.35, 0.3, 1)), ("Size", "NodeSocketFloat", 4.0)):
        s = g.interface.new_socket(n, in_out="INPUT", socket_type=k)
        if v: s.default_value = v
    for n, k in (("Color", "NodeSocketColor"), ("Height", "NodeSocketFloat")): g.interface.new_socket(n, in_out="OUTPUT", socket_type=k)
    i, o = g.nodes.new("NodeGroupInput"), g.nodes.new("NodeGroupOutput")
    b, h = g.nodes.new("ShaderNodeTexBrick"), g.nodes.new("ShaderNodeHueSaturation")
    i.location, h.location, b.location, o.location = (-600, 0), (-400, 120), (-150, 0), (150, 0)
    b.offset = 0.0; b.inputs["Brick Width"].default_value = b.inputs["Row Height"].default_value = 0.5
    b.inputs["Mortar"].default_value = (0.7, 0.68, 0.62, 1); b.inputs["Mortar Size"].default_value = 0.025
    h.inputs["Value"].default_value = 1.7
    L = g.links.new
    L(i.outputs[0], b.inputs["Vector"]); L(i.outputs[1], b.inputs["Color1"]); L(i.outputs[1], h.inputs["Color"]); L(h.outputs[0], b.inputs["Color2"]); L(i.outputs[2], b.inputs["Scale"]); L(b.outputs[0], o.inputs[0]); L(b.outputs[1], o.inputs[1])
    m = M("Tiles")
    n = m.node("Group", -760, 0, node_tree=g)
    b = m.node("Bump", -300, -260, Strength=0.8, Distance=0.02, invert=True)
    f = m.node("MapRange", -300, 0)
    f.inputs["To Min"].default_value, f.inputs["To Max"].default_value = 0.12, 0.8
    m.link(m.c.outputs["UV"], n.inputs[0]); m.link(n.outputs[0], m.p.inputs["Base Color"]); m.link(n.outputs[1], b.inputs["Height"]); m.link(b.outputs[0], m.p.inputs["Normal"])
    m.link(n.outputs[1], f.inputs[0]); m.link(f.outputs[0], m.p.inputs["Roughness"])
    return m.m

def leather():
    m = M("Leather")
    v = m.node("TexVoronoi", -900, -160, Scale=14.0, feature="DISTANCE_TO_EDGE")
    n = m.node("TexNoise", -900, 200, Scale=2.5, Detail=4.0)
    r = m.ramp(-620, 200, (0.35, (0.10, 0.025, 0.012)), (0.7, (0.3, 0.09, 0.04)))
    k = m.node("Math", -620, -160, operation="MINIMUM")
    k.inputs[1].default_value = 0.12
    b = m.node("Bump", -300, -260, Strength=0.7, Distance=0.05)
    m.link(m.c.outputs["Object"], v.inputs["Vector"]); m.link(m.c.outputs["Object"], n.inputs["Vector"]); m.link(n.outputs[0], r.inputs[0]); m.link(r.outputs[0], m.p.inputs["Base Color"])
    m.link(v.outputs[0], k.inputs[0]); m.link(k.outputs[0], b.inputs["Height"]); m.link(b.outputs[0], m.p.inputs["Normal"])
    m.p.inputs["Roughness"].default_value = 0.45
    return m.m

def marble():
    m = M("Marble")
    n = m.node("TexNoise", -1300, -200, Scale=1.6, Detail=9.0, Roughness=0.6)
    a = m.node("VectorMath", -1080, 0, operation="MULTIPLY_ADD")
    a.inputs[1].default_value = (1.4, 1.4, 1.4)
    w = m.node("TexWave", -860, 0, Scale=0.5, wave_type="BANDS", bands_direction="DIAGONAL")
    r = m.ramp(-620, 0, (0.0, (0.05, 0.06, 0.07)), (0.12, (0.45, 0.46, 0.48)), (0.45, (0.85, 0.84, 0.82)))
    m.link(m.c.outputs["Object"], n.inputs["Vector"]); m.link(n.outputs[1], a.inputs[0]); m.link(m.c.outputs["Object"], a.inputs[2]); m.link(a.outputs[0], w.inputs["Vector"])
    m.link(w.outputs[1], r.inputs[0]); m.link(r.outputs[0], m.p.inputs["Base Color"])
    m.p.inputs["Roughness"].default_value = 0.15; m.p.inputs["Coat Weight"].default_value = 0.6
    return m.m

def candy():
    m = M("Candy")
    s = m.node("SeparateXYZ", -1080, 0)
    a = m.node("Math", -860, 0, operation="ARCTAN2")
    k = m.node("Math", -640, 0, operation="MULTIPLY_ADD")
    k.inputs[1].default_value = 6 / math.tau; 
    z = m.node("Math", -860, -200, operation="MULTIPLY"); z.inputs[1].default_value = 2.5
    f = m.node("Math", -420, 0, operation="PINGPONG"); f.inputs[1].default_value = 0.5
    g = m.node("Math", -200, 200, operation="GREATER_THAN"); g.inputs[1].default_value = 0.25
    x = m.mix(-200, 0, "MIX")
    x.inputs[6].default_value, x.inputs[7].default_value = (0.8, 0.02, 0.05, 1), (0.9, 0.88, 0.85, 1)
    m.link(m.c.outputs["Object"], s.inputs[0]); m.link(s.outputs[0], a.inputs[0]); m.link(s.outputs[1], a.inputs[1]); m.link(a.outputs[0], k.inputs[0]); m.link(s.outputs[2], z.inputs[0]); m.link(z.outputs[0], k.inputs[2])
    m.link(k.outputs[0], f.inputs[0]); m.link(f.outputs[0], g.inputs[0]); m.link(g.outputs[0], x.inputs[0]); m.link(x.outputs[2], m.p.inputs["Base Color"])
    m.p.inputs["Roughness"].default_value = 0.1; m.p.inputs["Coat Weight"].default_value = 1.0
    return m.m

for i, (make, ball) in enumerate(((wood, False), (worn, True), (tiles, False), (leather, True), (marble, True), (candy, True))):
    at = ((i % 3 - 1) * 2.4, (i // 3) * -2.6, 0.9)
    if ball: bpy.ops.mesh.primitive_uv_sphere_add(radius=0.9, location=at, segments=64, ring_count=32); bpy.ops.object.shade_smooth()
    else: bpy.ops.mesh.primitive_cube_add(size=1.6, location=(at[0], at[1], 0.8), rotation=(0, 0, 0.6))
    o = bpy.context.object
    m = make()
    o.name = m.name
    o.data.materials.append(m)
bpy.ops.mesh.primitive_plane_add(size=30)
f = bpy.data.materials.new("Floor"); f.use_nodes = True
p = next(n for n in f.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
p.inputs["Base Color"].default_value, p.inputs["Roughness"].default_value = (0.32, 0.31, 0.3, 1), 0.7
bpy.context.object.name = "Floor"; bpy.context.object.data.materials.append(f)
def lamp(kind, at, power, size, turn):
    l = bpy.data.lights.new(kind.title(), kind); l.energy = power
    if kind == "AREA": l.size = size
    o = bpy.data.objects.new("Light", l); o.location, o.rotation_euler = at, turn; S.collection.objects.link(o)
lamp("AREA", (-4, -6, 6), 700, 3, (0.75, 0, -0.55)); lamp("AREA", (6, -2, 4), 250, 2, (0.6, 0.9, 0))
c = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera")); S.collection.objects.link(c); S.camera = c
c.location, c.rotation_euler, c.data.lens = (0, -11.5, 5.6), (1.13, 0, 0), 45
w = bpy.data.worlds.new("World"); S.world = w; w.use_nodes = True
b = next(n for n in w.node_tree.nodes if n.type == "BACKGROUND"); b.inputs[0].default_value, b.inputs[1].default_value = (0.6, 0.7, 0.85, 1), 0.5
S.render.engine = "CYCLES"; S.cycles.samples = 128; S.render.resolution_x, S.render.resolution_y = 1280, 720
bpy.context.preferences.filepaths.save_version = 0
bpy.ops.wm.save_as_mainfile(filepath=sys.argv[-1], compress=True)
