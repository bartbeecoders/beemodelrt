# Makes src/lining.rt: curves and a text as Blender saves them.
#   blender -b --factory-startup -P line.py -- LINES.blend
#   python3 line.py src/lining.rt LINES.blend
import sys, os
a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
if '--' in sys.argv:
    import bpy
    bpy.ops.wm.read_factory_settings(use_empty=True)
    D, s = bpy.data, bpy.context.scene
    def put(n, d, at): o = D.objects.new(n, d); s.collection.objects.link(o); o.location = at; return o
    c = D.curves.new('Pipe', 'CURVE'); c.dimensions = '3D'; c.bevel_depth = .1; c.bevel_resolution = 2; c.resolution_u = 8; p = c.splines.new('BEZIER'); p.bezier_points.add(2)
    for b, v in zip(p.bezier_points, [(0, 0, 0), (1, 0, .5), (1, 2, 0)]): b.co = v; b.handle_left_type = b.handle_right_type = 'AUTO'
    p.bezier_points[1].radius = 2; p.bezier_points[1].tilt = .5; put('Pipe', c, (0, 0, 0))
    c = D.curves.new('Plate', 'CURVE'); c.dimensions = '2D'; c.fill_mode = 'BOTH'; c.extrude = .2; c.bevel_depth = .05; c.offset = .02
    for r in (1, .4):
        p = c.splines.new('BEZIER'); p.bezier_points.add(3); p.use_cyclic_u = True
        for b, v in zip(p.bezier_points, [(r, 0, 0), (0, r, 0), (-r, 0, 0), (0, -r, 0)]): b.co = v; b.handle_left_type = b.handle_right_type = 'AUTO'
    put('Plate', c, (4, 0, 0))
    for n, k in (('Poly', 'POLY'), ('Nurbs', 'NURBS')):
        c = D.curves.new(n, 'CURVE'); c.dimensions = '3D'; p = c.splines.new(k); p.points.add(4)
        if k == 'NURBS': p.order_u = 4; p.use_cyclic_u = True
        for b, v in zip(p.points, [(0, 0, 0), (1, 0, 0), (1, 1, 1), (2, 1, 0), (3, 3, 0)]): b.co = (*v, 1)
        put(n, c, (0, 4, 0))
    t = D.curves.new('Words', 'FONT'); t.body = 'Hi\nBée'; t.align_x = 'CENTER'; t.size = 2; t.extrude = .1; t.space_line = 1.5; t.space_character = 1.1; put('Words', t, (0, -4, 0))
    bpy.context.view_layer.update()
    bpy.ops.wm.save_as_mainfile(filepath=a[0], compress=False)
else:
    d = os.path.dirname(os.path.abspath(__file__))
    text = open(os.path.join(d, 'move.py')).read()
    text = text.replace("b'AR')", "b'AR', b'CU', b'VF')")
    names = {}
    exec(text[text.index('import sys, struct'):text.index('def scene')] + text[text.index('def packed'):text.index('def pack(')], names)
    open(a[0], 'w').write('//! Made by samples/line.py: curves and a text, as Blender 5.3 saves them.\npub const NEW: &[&str] = &[\n%s];\n' % names['packed'](a[1]))
