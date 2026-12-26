# Makes src/falling.rt: things with rigid bodies, as Blender saves them.
#   blender -b --factory-startup -P fall.py -- OUT.blend
#   python3 fall.py src/falling.rt OUT.blend
import sys, os
a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
if '--' in sys.argv:
    import bpy
    S = bpy.context.scene
    for o in list(S.objects): bpy.data.objects.remove(o)
    S.gravity = (0, 0, -1.62)
    def body(name, kind, shape, at, **more):
        bpy.ops.mesh.primitive_cube_add(size=1, location=at)
        o = bpy.context.object; o.name = name
        bpy.ops.rigidbody.object_add(type=kind)
        o.rigid_body.collision_shape = shape
        for k, v in more.items(): setattr(o.rigid_body, k, v)
    body('Floor', 'PASSIVE', 'MESH', (0, 0, -0.5), friction=0.9, restitution=0.25)
    body('Box', 'ACTIVE', 'BOX', (0, 0, 3), mass=5, linear_damping=0.2, angular_damping=0.3)
    body('Ball', 'ACTIVE', 'SPHERE', (2, 0, 3), restitution=1)
    body('Led', 'ACTIVE', 'CONVEX_HULL', (4, 0, 3), kinematic=True)
    body('Off', 'ACTIVE', 'CONVEX_HULL', (6, 0, 3), enabled=False)
    body('Meshy', 'ACTIVE', 'MESH', (8, 0, 3))
    body('Whole', 'ACTIVE', 'COMPOUND', (12, 0, 3))
    whole = bpy.context.object
    body('Part', 'ACTIVE', 'BOX', (12, 0, 2)); bpy.context.object.parent = whole; bpy.context.object.matrix_parent_inverse = whole.matrix_world.inverted()
    def switch(name, x, *keys):
        body(name, 'ACTIVE', 'BOX', (x, 0, 3)); b = bpy.context.object.rigid_body
        for f, on in keys: b.kinematic = on; b.keyframe_insert('kinematic', frame=f)
    switch('Late', 14, (1, True), (20, True), (21, False))
    switch('Again', 16, (1, True), (10, False), (15, True), (30, False))
    switch('Kept', 18, (1, False), (10, True))
    bpy.ops.mesh.primitive_cube_add(size=1, location=(10, 0, 0)); bpy.context.object.name = 'Plain'
    bpy.ops.wm.save_as_mainfile(filepath=a[0], compress=False)
else:
    d = os.path.dirname(os.path.abspath(__file__))
    text = open(os.path.join(d, 'move.py')).read()
    names = {}
    exec(text[text.index('import sys, struct'):text.index('def scene')] + text[text.index('def packed'):text.index('def pack(')], names)
    open(a[0], 'w').write('//! Made by samples/fall.py: things with rigid bodies, as Blender 5.3 saves them.\npub const NEW: &[&str] = &[\n%s];\n' % names['packed'](a[1]))
