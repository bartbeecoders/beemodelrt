# Makes src/looking.rt: how Blender develops pictures, and what modifiers do only in them.
#   blender -b --factory-startup -P look.py -- OUT.blend
#   python3 look.py src/looking.rt OUT.blend
import sys, os
a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
if '--' in sys.argv:
    import bpy
    bpy.ops.wm.read_factory_settings(use_empty=True)
    S = bpy.context.scene
    v = S.view_settings
    v.view_transform = 'Filmic'
    v.look = 'High Contrast'
    v.exposure, v.gamma = 0.5, 1.25
    v.use_curve_mapping = True
    m = v.curve_mapping
    m.curves[3].points.new(0.5, 0.65)
    p = m.curves[0].points.new(0.25, 0.125); p.handle_type = 'VECTOR'
    m.black_level, m.white_level = (0.125, 0, 0), (1, 0.75, 1)
    m.extend = 'HORIZONTAL'
    m.update()
    d = bpy.data.meshes.new('Tri'); d.from_pydata([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [], [(0, 1, 2)])
    o = bpy.data.objects.new('Tri', d); S.collection.objects.link(o)
    for levels, render, view, drawn in ((1, 3, True, True), (2, 2, True, True), (4, 1, True, False), (0, 2, False, True)):
        k = o.modifiers.new('S', 'SUBSURF'); k.levels, k.render_levels, k.show_viewport, k.show_render = levels, render, view, drawn
    # One for each thing that rays can miss, and a copy of a collection that hides it too.
    inner = bpy.data.collections.new('Inner')
    for n, k in (('Light', 'diffuse'), ('Mirrors', 'glossy'), ('Glass', 'transmission')):
        o = bpy.data.objects.new(n, d); S.collection.objects.link(o); setattr(o, 'visible_' + k, False)
    o = bpy.data.objects.new('In', d); inner.objects.link(o); o.visible_glossy = False
    o = bpy.data.objects.new('Copy', None); S.collection.objects.link(o); o.instance_type = 'COLLECTION'; o.instance_collection = inner; o.visible_diffuse = o.visible_shadow = False
    bpy.ops.wm.save_as_mainfile(filepath=a[0], compress=False)
else:
    d = os.path.dirname(os.path.abspath(__file__))
    text = open(os.path.join(d, 'move.py')).read()
    names = {}
    exec(text[text.index('import sys, struct'):text.index('def scene')] + text[text.index('def packed'):text.index('def pack(')], names)
    open(a[0], 'w').write('//! Made by samples/look.py: how Blender 5.3 develops pictures.\npub const NEW: &[&str] = &[\n%s];\n' % names['packed'](a[1]))
