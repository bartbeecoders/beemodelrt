# Makes src/samples.rt: one small scene as two versions of Blender save it, and where Blender says that everything is.
#   blender -b --factory-startup -P make.py -- scene OUT.blend      in each version
#   blender -b --factory-startup -P make.py -- links LINKS.blend B.blend      it has one thing from the other
#   blender -b --factory-startup -P make.py -- nets NETS.blend      in each version: materials made of nodes
#   python3 make.py pack src/samples.rt A.blend B.blend LINKS.blend NETS_A.blend NETS_B.blend
import sys, struct, base64, subprocess, os
def scene(out):
    import bpy
    from mathutils import Matrix
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s, D = bpy.context.scene, bpy.data
    def put(n, d, c=None, **k):
        o = D.objects.new(n, d); (c or s.collection).objects.link(o)
        for a, v in k.items(): setattr(o, a, v)
        return o
    def mat(n, **k):
        m = D.materials.new(n); m.use_nodes = True; b = [x for x in m.node_tree.nodes if x.type == 'BSDF_PRINCIPLED'][0]
        for a, v in k.items(): b.inputs[a.replace('_', ' ')].default_value = v
        return m, b
    cube = D.meshes.new('Box'); v = [(x, y, z) for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)]
    cube.from_pydata(v, [], [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)])
    red, _ = mat('Red', Base_Color=(.8, .1, .05, 1), Metallic=.25, Roughness=.4); blue, _ = mat('Blue', Base_Color=(.1, .2, .9, 1), Coat_Weight=.5, IOR=1.6)
    cube.materials.append(red); cube.materials.append(blue)
    for i, p in enumerate(cube.polygons): p.material_index = i % 2
    # A picture through a colour that nodes make, and varnish made of two shaders.
    im = D.images.new('Pic', 8, 4); im.pixels = [c for y in range(4) for x in range(8) for c in (x / 8, y / 4, .5, 1.)]; im.pack()
    var = D.materials.new('Varnish'); var.use_nodes = True; t = var.node_tree; t.nodes.clear(); N = lambda k: t.nodes.new('ShaderNode' + k)
    end, mix, a, b, tex, mul = N('OutputMaterial'), N('MixShader'), N('BsdfDiffuse'), N('BsdfAnisotropic'), N('TexImage'), N('Mix')
    tex.image = im; mul.data_type = 'RGBA'; mul.blend_type = 'MULTIPLY'; col = [i for i in mul.inputs if i.type == 'RGBA']; mul.inputs[0].default_value = 1; col[1].default_value = (1, .5, .25, 1)
    t.links.new(tex.outputs[0], col[0]); t.links.new([o for o in mul.outputs if o.type == 'RGBA'][0], a.inputs[0]); mix.inputs[0].default_value = .05; b.inputs['Roughness'].default_value = .2
    t.links.new(a.outputs[0], mix.inputs[1]); t.links.new(b.outputs[0], mix.inputs[2]); t.links.new(mix.outputs[0], end.inputs[0])
    plane = D.meshes.new('Sheet'); plane.from_pydata([(0, 0, 0), (2, 0, 0), (2, 1, 0), (0, 1, 0)], [], [(0, 1, 2, 3)]); uv = plane.uv_layers.new(name='UV')
    for i, q in enumerate(((0, 0), (1, 0), (1, .5), (0, .5))): uv.data[i].uv = q
    plane.materials.append(var); plane.polygons[0].use_smooth = True
    g = D.collections.new('Things'); s.collection.children.link(g)
    p = put('Parent', None, g, location=(1, 2, 3), rotation_euler=(.3, .2, .1), scale=(2, 2, 2))
    c = put('Child', cube, g, location=(0, 0, 2), rotation_euler=(0, 0, .5)); c.parent = p; c.matrix_parent_inverse = Matrix.Translation((.5, 0, 0))
    m = c.modifiers.new('Mirror', 'MIRROR'); m.use_axis = (False, True, False); m.merge_threshold = .01
    m = c.modifiers.new('Bevel', 'BEVEL'); m.width = .1; m.segments = 3; m.show_viewport = False
    put('Sheet', plane, g, location=(-3, 0, 0), rotation_mode='QUATERNION', rotation_quaternion=(.5, .5, .5, .5))
    f = put('Follower', plane, g, location=(5, 5, 5)); k = f.constraints.new('COPY_LOCATION'); k.target = c; k = f.constraints.new('DAMPED_TRACK'); k.target = p; k.track_axis = 'TRACK_Z'
    f.visible_camera = False; f.visible_shadow = False
    h = put('Hidden', cube, g, location=(9, 0, 0)); h.hide_render = True
    inner = D.collections.new('Inner'); inner.instance_offset = (1, 0, 0); put('In', plane, inner, location=(2, 0, 0))
    e = put('Copy', None, location=(0, 0, 4), scale=(1, 3, 1)); e.instance_type = 'COLLECTION'; e.instance_collection = inner
    l = D.lights.new('Lamp', 'SPOT'); l.energy = 120; l.color = (1, .5, .25); l.spot_size = 1; l.spot_blend = .3; l.shadow_soft_size = .2; put('Lamp', l, location=(0, -4, 4))
    cam = D.cameras.new('Cam'); cam.lens = 85; s.camera = put('Cam', cam, location=(7, -7, 5), rotation_euler=(1.1, 0, .8))
    s.render.resolution_x = 640; s.render.resolution_y = 480
    w = D.worlds.new('World'); w.use_nodes = True; q = [x for x in w.node_tree.nodes if x.type == 'BACKGROUND'][0]; q.inputs[0].default_value = (.1, .2, .3, 1); q.inputs[1].default_value = 2; s.world = w
    bpy.context.view_layer.update()
    with open(out + '.txt', 'w') as t:
        for i in bpy.context.evaluated_depsgraph_get().object_instances:
            o = i.object.original
            if o.type in ('MESH', 'LIGHT', 'CAMERA') and i.show_self: t.write('("%s", %d, [%s]),\n' % (o.name, len(o.data.vertices) if o.type == 'MESH' else 0, ', '.join('%.5f' % x for c in i.matrix_world.transposed() for x in c)))
    bpy.ops.wm.save_as_mainfile(filepath=out, compress=False)
def links(out, other):
    import bpy
    bpy.ops.wm.read_factory_settings(use_empty=True)
    with bpy.data.libraries.load(other, link=True, relative=True) as (a, b): b.objects = ['Sheet']
    for o in b.objects: bpy.context.scene.collection.objects.link(o)
    bpy.ops.wm.save_as_mainfile(filepath=out, compress=False)
def nets(out):
    import bpy
    bpy.ops.wm.read_factory_settings(use_empty=True)
    D = bpy.data
    im = D.images.new('Leaf', 4, 4, alpha=True); im.pixels = [c for i in range(16) for c in (.2, .6, .1, float(i % 2))]; im.pack()
    class M:
        def __init__(self, name):
            self.m = D.materials.new(name); self.m.use_nodes = True; self.t = self.m.node_tree; self.t.nodes.clear()
            self.end, self.p = self.n('OutputMaterial'), self.n('BsdfPrincipled'); self.l(self.p, 0, self.end, 0)
            me = D.meshes.new(name); me.from_pydata([(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)], [], [(0, 1, 2, 3)]); me.uv_layers.new(name='UV'); me.materials.append(self.m)
            a = me.attributes.new('wear', 'FLOAT', 'POINT'); [setattr(d, 'value', .25) for d in a.data]
            bpy.context.scene.collection.objects.link(D.objects.new(name, me))
        def n(self, kind, **k):
            x = self.t.nodes.new('ShaderNode' + kind)
            for a, v in k.items(): setattr(x, a, v)
            return x
        def l(self, a, i, b, j): self.t.links.new(a.outputs[i], b.inputs[j])
    # Holes by a mix with nothing.
    m = M('Leaf'); q, e, x = m.n('TexImage', image=im), m.n('BsdfTransparent'), m.n('MixShader')
    m.l(q, 0, m.p, 'Base Color'); m.l(q, 1, x, 0); m.l(e, 0, x, 1); m.l(m.p, 0, x, 2); m.l(x, 0, m.end, 0)
    # A pattern in a group, whose size comes from outside; and a bump.
    g = D.node_groups.new('Spots', 'ShaderNodeTree'); s = g.interface.new_socket('Size', in_out='INPUT', socket_type='NodeSocketFloat'); s.default_value = 3; g.interface.new_socket('Much', in_out='OUTPUT', socket_type='NodeSocketFloat')
    i, o, k = g.nodes.new('NodeGroupInput'), g.nodes.new('NodeGroupOutput'), g.nodes.new('ShaderNodeTexNoise'); g.links.new(i.outputs[0], k.inputs['Scale']); g.links.new(k.outputs[0], o.inputs[0])
    m = M('Spots'); q, r, b = m.n('Group', node_tree=g), m.n('ValToRGB'), m.n('Bump'); q.inputs[0].default_value = 7
    m.l(q, 0, r, 0); m.l(r, 0, m.p, 'Base Color'); m.l(q, 0, b, 'Height'); m.l(b, 0, m.p, 'Normal'); m.p.inputs['Roughness'].default_value = .3
    # A mix that goes on beyond its colours, by what points have by a name.
    m = M('Beyond'); q, x, c = m.n('Attribute', attribute_name='wear'), m.n('Mix', data_type='FLOAT', clamp_factor=False), m.n('TexChecker')
    m.l(c, 1, x, 0); x.inputs[2].default_value, x.inputs[3].default_value = .1, .4; m.l(x, 0, m.p, 'Roughness'); m.l(q, 2, m.p, 'Metallic')
    # Layer on layer, thirty deep.
    m = M('Layers'); last = m.n('TexNoise'), 1
    for i in range(30): x = m.n('HueSaturation'); x.inputs[0].default_value = .51; m.t.links.new(last[0].outputs[last[1]], x.inputs['Color']); last = x, 0
    m.l(last[0], 0, m.p, 'Base Color')
    bpy.ops.wm.save_as_mainfile(filepath=out, compress=False)
def pack(to, files):
    text = '//! Made by samples/make.py: a small scene as Blender 4.2 and 5.3 save it, without what is only about its windows, and where Blender says that everything is.\n'
    for name, f in zip(('OLD', 'NEW', 'LINKS', 'NETS_OLD', 'NETS_NEW'), files):
        d = open(f, 'rb').read(); new = d[7:8] != b'-'; at = 17 if new else 12; out = [d[:at]]; keep = True
        while True:
            code = d[at:at + 4]
            n, head = (struct.unpack_from('<Q', d, at + 16)[0], 32) if new else (struct.unpack_from('<I', d, at + 4)[0], 24)
            if code != b'DATA': keep = code[:2] in (b'SC', b'OB', b'ME', b'MA', b'LA', b'CA', b'WO', b'GR', b'IM', b'NT', b'LI', b'ID') or code in (b'GLOB', b'DNA1', b'ENDB')
            if keep: out.append(d[at:at + head + n])
            at += head + n
            if code == b'ENDB': break
        z = subprocess.run(['zstd', '-19', '-c'], input=b''.join(out), stdout=subprocess.PIPE, check=True).stdout
        z = base64.b64encode(z).decode()
        text += 'pub const %s: &[&str] = &[\n%s];\n' % (name, ''.join('    "%s",\n' % z[i:i + 160] for i in range(0, len(z), 160)))
    text += '/// Each object that is seen: its name, how many points its mesh has, and its matrix by columns.\npub const TRUTH: &[(&str, usize, [f64; 16])] = &[\n    ' + open(files[0] + '.txt').read().strip().replace('\n', '\n    ') + '\n];\n'
    a, b = (sorted(open(f + '.txt').read().split('\n')) for f in files[:2]); assert a == b, 'the two versions differ'
    open(to, 'w').write(text)
a = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else sys.argv[1:]
scene(a[1]) if a[0] == 'scene' else nets(a[1]) if a[0] == 'nets' else links(a[1], a[2]) if a[0] == 'links' else pack(a[1], a[2:])
