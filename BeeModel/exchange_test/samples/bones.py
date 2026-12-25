# Makes ../../ops/src/bending.rt: skeletons that bend meshes in every way that comes in, and where Blender has the points.
#   blender -b --factory-startup -P bones.py -- scene OUT.blend
#   python3 bones.py pack ../../ops/src/bending.rt OUT.blend
import sys, json, math
FRAMES = (1, 10, 23, 40)
def scene(out):
    import bpy, mathutils
    from mathutils import Euler, Vector
    S = bpy.context.scene; S.frame_start = 1; S.frame_end = 40; C = S.collection
    for o in list(S.objects): bpy.data.objects.remove(o)
    def rig(name, bones, at=(0, 0, 0), turn=(0, 0, 0), scale=(1, 1, 1)):
        a = bpy.data.armatures.new(name); o = bpy.data.objects.new(name, a); C.objects.link(o); o.location = at; o.rotation_euler = turn; o.scale = scale
        bpy.context.view_layer.objects.active = o; bpy.ops.object.mode_set(mode='EDIT')
        for n, up, h, t, roll in bones:
            b = a.edit_bones.new(n); b.head = h; b.tail = t; b.roll = roll
            if up: b.parent = a.edit_bones[up]
        bpy.ops.object.mode_set(mode='OBJECT'); return o
    def tube(name, high, at=(0, 0, 0), rings=9, sides=6, r=.3):
        v = [(r * math.cos(i * math.tau / sides), r * math.sin(i * math.tau / sides), high * k / (rings - 1)) for k in range(rings) for i in range(sides)]
        f = [(k * sides + i, k * sides + (i + 1) % sides, (k + 1) * sides + (i + 1) % sides, (k + 1) * sides + i) for k in range(rings - 1) for i in range(sides)]
        m = bpy.data.meshes.new(name); m.from_pydata(v, [], f); o = bpy.data.objects.new(name, m); C.objects.link(o); o.location = at; return o
    def bind(o, a, weights, parent=True):
        for n, f in weights.items():
            g = o.vertex_groups.new(name=n)
            for v in o.data.vertices:
                w = f(v.co)
                if w > 0: g.add([v.index], w, 'REPLACE')
        if parent: o.parent = a
        m = o.modifiers.new('Rig', 'ARMATURE'); m.object = a; return m
    def key(p, path, vals):
        for f, v in vals: setattr(p, path, v); p.keyframe_insert(path, frame=f)
    ramp = lambda a, b: lambda c: max(0, min(1, (c.z - a) / (b - a)))
    # Every way to write a turn, in a chain, on a skeleton that is moved, turned and larger itself.
    a = rig('Arm', [('Low', None, (0, 0, 0), (0, 0, 1), 0), ('Mid', 'Low', (0, 0, 1), (0, .1, 2), .4), ('Top', 'Mid', (0, .1, 2), (.2, 0, 3), -1), ('End', 'Top', (.2, 0, 3), (.2, 0, 3.6), 0)], (1, 2, .5), (.3, -.2, 1), (1.5, 1.5, 1.5))
    t = tube('Tube', 3.6)
    bind(t, a, {'Low': lambda c: 1 - ramp(.8, 1.2)(c), 'Mid': lambda c: ramp(.8, 1.2)(c) * (1 - ramp(1.8, 2.2)(c)), 'Nobody': lambda c: 1, 'Top': lambda c: ramp(1.8, 2.2)(c) * .5, 'End': ramp(2.8, 3.2)})
    P = a.pose.bones; P['Low'].rotation_mode = 'XYZ'; P['Mid'].rotation_mode = 'QUATERNION'; P['Top'].rotation_mode = 'ZXY'; P['End'].rotation_mode = 'AXIS_ANGLE'
    key(P['Low'], 'rotation_euler', [(1, (0, 0, 0)), (20, (.4, .2, -.3)), (40, (-.5, 0, .3))]); key(P['Low'], 'location', [(1, (0, 0, 0)), (40, (.2, .3, -.1))])
    key(P['Mid'], 'rotation_quaternion', [(1, (1, 0, 0, 0)), (15, Euler((.9, .4, 0)).to_quaternion()), (40, Euler((-.6, 0, .8)).to_quaternion())])
    key(P['Top'], 'rotation_euler', [(5, (0, .3, 0)), (30, (.8, .3, .9))]); key(P['Top'], 'scale', [(1, (1, 1, 1)), (30, (1.3, 1.3, 1.3))])
    key(P['End'], 'rotation_axis_angle', [(1, (0, 0, 1, 0)), (33, (1.2, 1, 1, 0))])
    # What hangs on a bone: at its end, and by how far it was moved; the second one moves itself too.
    for n, loose in (('Held', False), ('Loose', True)):
        o = tube(n, .5, (.1, .2, .1), 2); o.parent = a; o.parent_type = 'BONE'; o.parent_bone = 'Top' if not loose else 'Mid'; a.data.bones[o.parent_bone].use_relative_parent = loose
        if loose: key(o, 'location', [(1, (.1, .2, .1)), (30, (.6, .2, .1))])
        else: o.matrix_parent_inverse = mathutils.Matrix.Translation((0, -.3, .1))
    # Two roots, a mesh beside the skeleton that doesn't hang on it, points that no bone has, more than four bones on a point, and a mirror and a subdivision around it.
    b = rig('Pair', [('Leg.L', None, (.5, 0, 0), (.5, 0, 1), 0), ('Leg.R', None, (-.5, 0, 0), (-.5, 0, 1), 0)] + [('Extra%d' % i, None, (.5, i * .1, 1), (.5, i * .1, 2), 0) for i in range(4)], (6, 0, 0), (0, 0, .5))
    u = tube('Leg', 2, (6, 0, 0), 9); u.rotation_euler = (0, 0, .5); u.data.transform(mathutils.Matrix.Translation((.5, 0, 0)))
    w = {'Leg.L': lambda c: 1 if c.z < 1.1 and c.z > .2 else 0, 'Leg.R': lambda c: 0}
    for i in range(4): w['Extra%d' % i] = lambda c, i=i: .25 if c.z > 1.2 else 0
    m = u.modifiers.new('M', 'MIRROR'); bind(u, b, w, False); m = u.modifiers.new('S', 'SUBSURF'); m.levels = m.render_levels = 1
    key(b.pose.bones['Leg.L'], 'rotation_quaternion', [(1, (1, 0, 0, 0)), (40, Euler((.7, 0, .2)).to_quaternion())]); key(b.pose.bones['Leg.R'], 'location', [(1, (0, 0, 0)), (40, (0, .4, 0))])
    for i in range(4): key(b.pose.bones['Extra%d' % i], 'location', [(1, (0, 0, 0)), (40, (0, .3, 0))])
    # Bones that don't take all from the one before them, and one that a constraint turns: as they are in the file.
    c = rig('Odd', [('Base', None, (0, 0, 0), (0, 0, 1), 0), ('Stiff', 'Base', (0, 0, 1), (0, 0, 2), 0), ('Follow', 'Stiff', (0, 0, 2), (0, 0, 3), 0)], (-5, 0, 0))
    bind(tube('Odd tube', 3), c, {'Base': lambda c: 1 - ramp(.8, 1.2)(c), 'Stiff': lambda c: ramp(.8, 1.2)(c) * (1 - ramp(1.8, 2.2)(c)), 'Follow': ramp(1.8, 2.2)})
    c.data.bones['Stiff'].use_inherit_rotation = False; c.data.bones['Follow'].inherit_scale = 'NONE'
    c.pose.bones['Base'].rotation_mode = 'XYZ'; c.pose.bones['Base'].rotation_euler = (.5, .2, 0); c.pose.bones['Base'].scale = (1.2, 1.2, 1.2)
    k = c.pose.bones['Follow'].constraints.new('COPY_ROTATION'); k.target = c; k.subtarget = 'Base'
    # At rest, whatever its bones say.
    d = rig('Still', [('One', None, (0, 0, 0), (0, 1, 0), 0)], (-8, 0, 0)); bind(tube('Still tube', 2), d, {'One': lambda c: 1}); d.data.pose_position = 'REST'; d.pose.bones['One'].location = (1, 1, 1)
    # What a critic found. Bones that are joined to the one before them aren't moved by their keys, and each takes another part of the size of that one.
    def chain(name, x, sizes='FULL', turns=True, joined=False, across=False, mode='XYZ'):
        r = rig(name, [('A', None, (0, 0, 0), (0, 0, 1), 0), ('B', 'A', (0, 0, 1), (0, 0, 2), .3)], (x, 6, 0)); b = r.data.bones['B']; b.inherit_scale = sizes; b.use_inherit_rotation = turns; b.use_local_location = not across
        if joined: bpy.context.view_layer.objects.active = r; bpy.ops.object.mode_set(mode='EDIT'); r.data.edit_bones['B'].use_connect = True; bpy.ops.object.mode_set(mode='OBJECT')
        for p in r.pose.bones: p.rotation_mode = mode
        key(r.pose.bones['A'], 'rotation_euler', [(1, (0, 0, 0)), (40, (.8, .3, .2))]); key(r.pose.bones['B'], 'rotation_euler', [(1, (0, 0, 0)), (20, (.5, 0, .4)), (40, (-.3, .2, 0))])
        key(r.pose.bones['B'], 'location', [(1, (0, 0, 0)), (40, (.4, .2, .1))]); key(r.pose.bones['A'], 'scale', [(1, (1, 1, 1)), (40, (1.6, 1.6, 1.6))]); return r
    two = {'A': lambda c: 1 - ramp(.8, 1.2)(c), 'B': ramp(.8, 1.2)}
    joined = chain('Joined', -8, joined=True); bind(tube('Joined tube', 2), joined, two)
    for i, s in enumerate(('FIX_SHEAR', 'ALIGNED', 'AVERAGE', 'NONE', 'NONE_LEGACY')): bind(tube('Size %d' % i, 2), chain('Sizes %d' % i, -6 + i, s), two); bind(tube('Free %d' % i, 2), chain('Frees %d' % i, 0 + i, s, False), two)
    bind(tube('Across tube', 2), chain('Across', 6, across=True), two)
    # Nothing in them for bones, or not to be used: they stay.
    bind(tube('No groups', 2), joined, {}); bind(tube('Empty groups', 2), joined, {'A': lambda c: 0}); bind(tube('Not used', 2), joined, two).use_vertex_groups = False
    # A modifier that is off, for another skeleton, comes first; and one that hangs on it as deformed and has the modifier is bent twice.
    o = tube('Off first', 2); m = o.modifiers.new('Off', 'ARMATURE'); m.object = b; m.show_viewport = m.show_render = False; bind(o, joined, two)
    o = tube('Twice', 2); bind(o, joined, two); o.parent_type = 'ARMATURE'
    # A mirror goes by names, or leaves the weights as they are.
    for n, on, names in (('Same bones', False, 'Leg.L Leg.R'), ('One name', True, 'Leg.L'), ('Both names', True, 'Leg.L Leg.R')):
        o = tube(n, 2); o.data.transform(mathutils.Matrix.Translation((.5, 0, 0))); m = o.modifiers.new('M', 'MIRROR'); m.use_mirror_vertex_groups = on; bind(o, b, {k: (lambda c, k=k: 1 if k == 'Leg.L' and c.z < 1.1 else 0) for k in names.split()})
    # What follows a bone by a constraint.
    for n, kind in (('Copies', 'COPY_TRANSFORMS'), ('Places', 'COPY_LOCATION'), ('Looks', 'DAMPED_TRACK'), ('Child', 'CHILD_OF')):
        o = tube(n, .4, (3, 8, 0), 2); k = o.constraints.new(kind); k.target = joined; k.subtarget = 'B'
    # As large as nothing when the file is saved.
    z = rig('Pops', [('A', None, (0, 0, 0), (0, 0, 1), 0), ('B', 'A', (0, 0, 1), (0, 0, 2), 0)], (8, 6, 0)); bind(tube('Pop', 2), z, two); key(z.pose.bones['B'], 'scale', [(1, (1, 1, 1)), (23, (0, 0, 0)), (40, (1.4, 1, 1))])
    S.frame_set(23)
    bpy.ops.wm.save_as_mainfile(filepath=out, compress=False)
    r = []
    for f in FRAMES:
        S.frame_set(f); D = bpy.context.evaluated_depsgraph_get()
        for o in sorted(S.objects, key=lambda o: o.name):
            if o.type != 'MESH': continue
            e = o.evaluated_get(D); m = e.to_mesh(); v = [e.matrix_world @ x.co for x in m.vertices]
            r.append([f, o.name, len(v), [[round(x, 5) for x in p] for p in v[::max(1, len(v) // 9)]]])
    json.dump(r, open(out + '.json', 'w'))
def pack(to, files):
    import os; sys.argv = ['move.py', 'none']; here = {}; exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'move.py')).read().split('\na = sys.argv')[0], here)
    text = '//! Made by samples/bones.py: skeletons, as Blender 5.3 saves them, and where Blender has some of the points that they move.\n'
    text += 'pub const FILE: &[&str] = &[\n%s];\n' % here['packed'](files[0])
    b = json.load(open(files[0] + '.json'))
    text += '/// The frame, the name, how many points it has, and some of them.\npub const TRUTH: &[(f32, &str, usize, &[[f32; 3]])] = &[\n' + ''.join('    (%d.0, "%s", %d, &[%s]),\n' % (f, n, c, ', '.join('[%.5f, %.5f, %.5f]' % tuple(p) for p in v)) for f, n, c, v in b) + '];\n'
    open(to, 'w').write(text)
if __name__ == '__main__':
    a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
    scene(a[1]) if a[0] == 'scene' else pack(a[1], a[2:])
