# Makes src/holding.rt: joints between rigid bodies, as Blender saves them.
#   blender -b --factory-startup -P hold.py -- OUT.blend
#   python3 hold.py src/holding.rt OUT.blend
import sys, os, math
a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
if '--' in sys.argv:
    import bpy
    S = bpy.context.scene
    for o in list(S.objects): bpy.data.objects.remove(o)
    S.render.fps = 25
    def body(name, kind, at):
        bpy.ops.mesh.primitive_cube_add(size=0.5, location=at)
        o = bpy.context.object; o.name = name
        bpy.ops.rigidbody.object_add(type=kind); o.rigid_body.collision_shape = 'BOX'
        return o
    def joint(name, kind, one, two, at, turn=(0, 0, 0), on=None, **more):
        if on is None:
            bpy.ops.object.empty_add(location=at, rotation=turn)
            on = bpy.context.object; on.name = name
        with bpy.context.temp_override(object=on, active_object=on, selected_objects=[on]): bpy.ops.rigidbody.constraint_add(type=kind)
        c = on.rigid_body_constraint; c.object1, c.object2 = one, two
        for k, v in more.items(): setattr(c, k, v)
    post, door, car, box = body('Post', 'PASSIVE', (0, 0, 0)), body('Door', 'ACTIVE', (1, 0, 0)), body('Car', 'ACTIVE', (0, 3, 0)), body('Box', 'ACTIVE', (0, 6, 0))
    side = (0, -math.pi / 2, 0)
    joint('Hinge', 'HINGE', door, post, (0.5, 0, 0), use_limit_ang_z=True, limit_ang_z_lower=math.radians(-20), limit_ang_z_upper=math.radians(60), disable_collisions=False)
    joint('Turner', 'MOTOR', post, door, (0.5, 0, 0), side, use_motor_ang=True, motor_ang_target_velocity=math.pi, motor_ang_max_impulse=7)
    joint('Rail', 'SLIDER', post, car, (0, 3, 0), use_limit_lin_x=True, limit_lin_x_lower=-0.25, limit_lin_x_upper=0.75)
    joint('Pusher', 'MOTOR', post, car, (0, 3, 0), use_motor_lin=True, motor_lin_target_velocity=2, motor_lin_max_impulse=9)
    joint('', 'FIXED', box, car, None, on=box, use_breaking=True, breaking_threshold=0.5)
    joint('Point', 'POINT', box, post, (0, 5, 0))
    joint('Off', 'POINT', box, post, (0, 5, 0), enabled=False)
    joint('Alone', 'POINT', box, None, (0, 5, 0))
    joint('General', 'GENERIC_SPRING', box, post, (0, 5, 0))
    joint('Lost', 'MOTOR', box, post, (0, 5, 0), use_motor_ang=True)
    bpy.ops.wm.save_as_mainfile(filepath=a[0], compress=False)
else:
    d = os.path.dirname(os.path.abspath(__file__))
    text = open(os.path.join(d, 'move.py')).read()
    names = {}
    exec(text[text.index('import sys, struct'):text.index('def scene')] + text[text.index('def packed'):text.index('def pack(')], names)
    open(a[0], 'w').write('//! Made by samples/hold.py: joints between rigid bodies, as Blender 5.3 saves them.\npub const NEW: &[&str] = &[\n%s];\n' % names['packed'](a[1]))
