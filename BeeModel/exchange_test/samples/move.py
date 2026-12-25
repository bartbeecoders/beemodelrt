# Makes src/moving.rt: one scene in which things move in every way, as two versions of Blender save it, and where Blender has them.
#   blender -b --factory-startup -P move.py -- scene OUT.blend      in each version
#   python3 move.py pack src/moving.rt A.blend B.blend
import sys, struct, base64, subprocess, json, math
FRAMES = (1, 7, 17, 31, 44, 49, 60)
def scene(out):
    import bpy, mathutils
    S=bpy.context.scene; S.frame_start=1; S.frame_end=60; S.render.fps=30
    C=S.collection
    def cube(n,at=(0,0,0),parent=None):
        bpy.ops.mesh.primitive_cube_add(size=1,location=at); o=bpy.context.object; o.name=n
        if parent: o.parent=parent
        return o
    def curves(d):
        a=d.animation_data.action
        if hasattr(a,'fcurves') : return list(a.fcurves)
        from bpy_extras import anim_utils
        return list(anim_utils.action_get_channelbag_for_slot(a,d.animation_data.action_slot).fcurves)
    def key(o,path,vals,**k):
        for f,v in vals:
            ob,attr=(o,path)
            setattr(ob,attr,v); ob.keyframe_insert(attr,frame=f,**k)
    a=cube('Plain'); key(a,'location',[(1,(0,0,0)),(20,(3,1,2)),(45,(-1,4,0.5))]); key(a,'rotation_euler',[(1,(0,0,0)),(40,(1,2,7))]); key(a,'scale',[(5,(1,1,1)),(30,(2,.5,1))])
    b=cube('Cycle',(5,0,0)); key(b,'location',[(1,(5,0,0)),(11,(6,0,1))])
    for c in curves(b): m=c.modifiers.new('CYCLES'); m.mode_after=('REPEAT','REPEAT_OFFSET','MIRROR')[c.array_index]
    q=cube('Quat',(0,5,0)); q.rotation_mode='QUATERNION'
    for f,e in ((1,(0,0,0)),(20,(0.5,1.4,2)),(50,(3,1,-2))): q.rotation_quaternion=mathutils.Euler(e).to_quaternion(); q.keyframe_insert('rotation_quaternion',frame=f)
    z=cube('Order',(0,8,0)); z.rotation_mode='ZYX'; key(z,'rotation_euler',[(1,(0,0,0)),(40,(1,1.2,3))])
    p=bpy.data.objects.new('Boss',None); C.objects.link(p); key(p,'rotation_euler',[(1,(0,0,0)),(60,(0,0,6.28))]); key(p,'location',[(1,(0,0,0)),(60,(0,0,5))])
    k=cube('Child',(2,0,0),p); key(k,'location',[(10,(2,0,0)),(40,(3,0,0))])
    e=cube('Ease',(-5,0,0))
    kinds=['SINE','QUAD','CUBIC','QUART','QUINT','EXPO','CIRC','BACK','BOUNCE','ELASTIC','LINEAR','CONSTANT']
    for i,n in enumerate(kinds+['CUBIC']): e.location.x=i%2*3-5; e.location.y=i; e.keyframe_insert('location',frame=1+i*5)
    for c in curves(e):
        for i,n in enumerate(kinds): c.keyframe_points[i].interpolation=n; c.keyframe_points[i].easing=('AUTO','EASE_IN','EASE_OUT','EASE_IN_OUT')[i%4]
    t=cube('Track',(0,-5,0)); g=t.constraints.new('TRACK_TO') ; g.target=a; g.track_axis='TRACK_X'; g.up_axis='UP_Z'
    l=cube('Copy',(1,-8,0)); g=l.constraints.new('COPY_LOCATION'); g.target=a; g.use_offset=True
    lt=bpy.data.lights.new('L','POINT'); lo=bpy.data.objects.new('Lamp',lt); C.objects.link(lo); lo.parent=p; key(lo,'location',[(1,(1,1,1)),(30,(2,2,2))]); key(lt,'energy',[(1,0),(30,500)]); key(lt,'color',[(1,(1,1,1)),(30,(1,.2,.1))])
    cm=bpy.data.cameras.new('C'); co=bpy.data.objects.new('Cam',cm); C.objects.link(co); co.location=(0,-20,5); key(co,'rotation_euler',[(1,(1.3,0,0)),(60,(1.3,0,0.5))]); key(cm,'lens',[(1,35),(60,80)])
    h=cube('Hide',(9,9,0)); h.hide_render=False; h.keyframe_insert('hide_render',frame=1); h.hide_render=True; h.keyframe_insert('hide_render',frame=30)
    m=bpy.data.materials.new('Hot'); m.use_nodes=True; a.data.materials.append(m)
    s=m.node_tree.nodes['Principled BSDF'].inputs
    for f,v in ((1,0.1),(40,0.9)): s['Roughness'].default_value=v; s['Roughness'].keyframe_insert('default_value',frame=f); s['Base Color'].default_value=(v,0.2,0.1,1); s['Base Color'].keyframe_insert('default_value',frame=f)
    h2=cube('Steep',(12,0,0)); key(h2,'location',[(1,(12,0,0)),(20,(12,0,5)),(40,(12,0,0))])
    for c in curves(h2):
        for kp in c.keyframe_points: kp.handle_left_type=kp.handle_right_type='FREE'; kp.handle_right=(kp.co[0]+14,kp.co[1]+3); kp.handle_left=(kp.co[0]-12,kp.co[1]-2)
    S.frame_set(17)
    bpy.ops.wm.save_as_mainfile(filepath=out,compress=False)
    r = []
    for f in FRAMES:
        S.frame_set(f); D = bpy.context.evaluated_depsgraph_get()
        for o in sorted(S.objects, key=lambda o: o.name): r.append([f, o.name, [round(x, 5) for c in o.evaluated_get(D).matrix_world.transposed() for x in c]])
    json.dump(r, open(out + '.json', 'w'))
def packed(f):
    """What is in a file, without what is only about its windows, as lines of base 64."""
    d = open(f, 'rb').read(); new = d[7:8] != b'-'; at = 17 if new else 12; out = [d[:at]]; keep = True
    while True:
        code = d[at:at + 4]
        n, head = (struct.unpack_from('<Q', d, at + 16)[0], 32) if new else (struct.unpack_from('<I', d, at + 4)[0], 24)
        if code != b'DATA': keep = code[:2] in (b'SC', b'OB', b'ME', b'MA', b'LA', b'CA', b'GR', b'NT', b'AC', b'AR') or code in (b'GLOB', b'DNA1', b'ENDB')
        if keep: out.append(d[at:at + head + n])
        at += head + n
        if code == b'ENDB': break
    z = base64.b64encode(subprocess.run(['zstd', '-19', '-c'], input=b''.join(out), stdout=subprocess.PIPE, check=True).stdout).decode()
    return ''.join('    "%s",\n' % z[i:i + 160] for i in range(0, len(z), 160))
def pack(to, files):
    text = '//! Made by samples/move.py: things that move, as Blender 4.2 and 5.3 save them, and where Blender has them at some frames.\n'
    for name, f in zip(('OLD', 'NEW'), files):
        text += 'pub const %s: &[&str] = &[\n%s];\n' % (name, packed(f))
    a, b = (json.load(open(f + '.json')) for f in files)
    assert all(p[:2] == q[:2] and max(abs(x - y) for x, y in zip(p[2], q[2])) < 1e-3 for p, q in zip(a, b)), 'the two versions differ'
    text += '/// The frame, the name, and its matrix by columns.\npub const TRUTH: &[(f32, &str, [f64; 16])] = &[\n' + ''.join('    (%d.0, "%s", [%s]),\n' % (f, n, ', '.join('%.5f' % x for x in m)) for f, n, m in b) + '];\n'
    open(to, 'w').write(text)
a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
scene(a[1]) if a[0] == 'scene' else pack(a[1], a[2:])
