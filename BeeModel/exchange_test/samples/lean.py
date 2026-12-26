# Makes src/leaning.rt: normals that were set by hand, and where Blender has each corner look.
#   blender -b --factory-startup -P lean.py -- OUT.blend
#   python3 lean.py src/leaning.rt OUT.blend
import sys, os, json
a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
if '--' in sys.argv:
    import bpy, bmesh, math, random
    bpy.ops.wm.read_factory_settings(use_empty=True)
    random.seed(5)
    def add(name, make, change=None, looks=None):
        b = bmesh.new(); make(b); m = bpy.data.meshes.new(name); b.to_mesh(m); b.free()
        for p in m.polygons: p.use_smooth = True
        if change: change(m)
        if looks: m.normals_split_custom_set([looks(m, l) for l in m.loops])
        bpy.context.scene.collection.objects.link(bpy.data.objects.new(name, m))
    def off(m, l): n = m.corner_normals[l.index].vector; return [n[i] + random.uniform(-0.6, 0.6) for i in range(3)]
    ball = lambda b: bmesh.ops.create_uvsphere(b, u_segments=8, v_segments=5, radius=1)
    cube = lambda b: bmesh.ops.create_cube(b, size=2)
    grid = lambda b: bmesh.ops.create_grid(b, x_segments=3, y_segments=3, size=1)
    # At each point all corners the same, all the way around.
    each = {}
    def one(m, l):
        if (m.name, l.vertex_index) not in each: each[m.name, l.vertex_index] = off(m, l)
        return each[m.name, l.vertex_index]
    add('Round', ball, None, one)
    # Each corner on its own: Blender makes the edges between them sharp.
    add('Each', ball, None, off)
    def some(m):
        for e in m.edges:
            if e.index % 3 == 0: e.use_edge_sharp = True
        m.polygons[2].use_smooth = False
    add('Sharp', cube, some, off)
    add('Far', cube, None, lambda m, l: [-x for x in m.corner_normals[l.index].vector])
    def flat(m):
        for p in m.polygons: p.use_smooth = False
    add('Flat', cube, flat, off)
    add('Open', grid, None, one)
    # The two numbers put down as they are: what a fan makes of ones that differ.
    def raw(m):
        t = m.attributes.new('custom_normal', 'INT16_2D', 'CORNER')
        for d in t.data: d.value = (random.randint(-32767, 32767), random.randint(-32767, 32767))
    add('Raw', ball, raw)
    add('Nothing', cube, lambda m: m.attributes.new('custom_normal', 'INT16_2D', 'CORNER'))
    for name, domain in (('Free corners', 'CORNER'), ('Free points', 'POINT'), ('Free faces', 'FACE')):
        def free(m):
            t = m.attributes.new('custom_normal', 'FLOAT_VECTOR', domain)
            for i, d in enumerate(t.data): v = [random.uniform(-1, 1) for _ in range(3)]; k = math.sqrt(sum(x * x for x in v)); d.vector = [x / k for x in v]
        add(name, cube, free)
    bpy.ops.wm.save_as_mainfile(filepath=a[0], compress=False)
    bpy.ops.wm.open_mainfile(filepath=a[0])
    json.dump([[o.name, [list(n.vector) for n in o.data.corner_normals]] for o in bpy.context.scene.objects], open(a[0] + '.json', 'w'))
else:
    d = os.path.dirname(os.path.abspath(__file__))
    text = open(os.path.join(d, 'move.py')).read()
    names = {}
    exec(text[text.index('import sys, struct'):text.index('def scene')] + text[text.index('def packed'):text.index('def pack(')], names)
    t = '//! Made by samples/lean.py: normals set by hand in Blender 5.3, and where it has the corners look.\npub const NEW: &[&str] = &[\n%s];\n' % names['packed'](a[1])
    t += '/// Of each mesh: its corners.\npub const TRUTH: &[(&str, &[[f32; 3]])] = &[\n' + ''.join('    ("%s", &[%s]),\n' % (n, ', '.join('[%s]' % ', '.join('%.4f' % (x + 0.0) for x in v) for v in l)) for n, l in json.load(open(a[1] + '.json'))) + '];\n'
    open(a[0], 'w').write(t)
