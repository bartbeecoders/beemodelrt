# Makes src/lighting.rt: small EXR pictures of every kind, as OpenEXR itself writes them, and the light that it reads from them.
#   python3 light.py src/lighting.rt        needs numpy and OpenImageIO
import sys, os, base64, tempfile, numpy as np, OpenImageIO as o
def packed(f):
    t = base64.b64encode(open(f, 'rb').read()).decode()
    return ''.join('    "%s",\n' % t[i:i + 160] for i in range(0, len(t), 160))
tmp = tempfile.mkdtemp()
def light(w, h, n):
    y, x = np.mgrid[0:h, 0:w]
    a = np.stack([(np.sin(x / 5 + k) * np.cos(y / 4 - k) + 1.2) * (1 + 20 * (x > 20)) for k in range(n)], -1).astype(np.float32)
    # Noise in a corner, so that not all is smooth.
    a[:9, :11] *= np.random.default_rng(5).random((9, 11, n), np.float32) + 0.1
    return a
def spec(w, h, chans, kind, pack, tile=0, down=False):
    s = o.ImageSpec(w, h, len(chans), o.HALF if kind == 'half' else o.FLOAT)
    s.channelnames = chans
    if kind == 'mixed': s.channelformats = tuple(o.TypeDesc('uint' if c in ('A', 'L.Depth.Z') else ('half', 'float')[k % 2]) for k, c in enumerate(chans))
    s.attribute('compression', pack)
    if tile: s.tile_width = s.tile_height = tile
    if down: s.attribute('openexr:lineOrder', 'decreasingY')
    s.x, s.y, s.full_width = -3, 7, w + 9
    return s
RGB, RGBA = ('R', 'G', 'B'), ('R', 'G', 'B', 'A')
LAYERS = ('L.AO.R', 'L.AO.G', 'L.AO.B', 'L.Combined.R', 'L.Combined.G', 'L.Combined.B', 'L.Depth.Z')
kinds = [('none', RGB, 'half', 0, True), ('rle', RGBA, 'mixed', 0, False), ('zips', ('Y',), 'float', 0, False), ('zip', LAYERS, 'half', 16, False), ('zip', RGBA, 'mixed', 0, True), ('piz', RGBA, 'half', 0, False),
    ('piz', LAYERS, 'mixed', 0, False), ('piz', RGB, 'float', 24, False), ('pxr24', RGBA, 'mixed', 0, False), ('b44', RGBA, 'mixed', 0, False), ('b44a', RGB, 'half', 0, False), ('dwaa', RGBA, 'half', 0, False), ('dwaa', LAYERS, 'mixed', 0, False),
    ('dwaa', ('Y',), 'float', 16, False), ('dwab', RGB, 'float', 0, False)]
def seen(f, part, chans):
    i = o.ImageInput.open(f); i.seek_subimage(part, 0); s = i.spec()
    a = np.asarray(i.read_image(part, 0, 0, s.nchannels, o.FLOAT)).reshape(s.height, s.width, -1)
    l = '' if 'R' in chans else 'L.Combined.' if len(chans) > 4 else None
    n = list(s.channelnames)
    # Every 7th pixel is enough to tell.
    return (a[..., [n.index(l + c) for c in 'RGB']] if l is not None else a[..., [0, 0, 0]]).reshape(-1, 3)[::7]
out = '//! Made by samples/light.py: small EXR pictures of every kind, and what OpenEXR reads from them.\n'
rows = []
def add(name, f, part, chans, w, h):
    g = f + '.f32'; seen(f, part, chans).astype('<f4').tofile(g)
    rows.append('    ("%s", %d, %d, &[\n%s], &[\n%s]),\n' % (name, w, h, packed(f), packed(g)))
for (pack, chans, kind, tile, down) in kinds:
    f = os.path.join(tmp, '%s%d.exr' % (pack, len(rows))); w, h = 45, 38
    i = o.ImageOutput.create(f); assert i.open(f, spec(w, h, chans, kind, pack, tile, down)), i.geterror()
    assert i.write_image(light(w, h, len(chans))); i.close()
    add('%s %s %d channels%s' % (pack, kind, len(chans), ', tiles' if tile else ''), f, 0, chans, w, h)
# Several parts, of which the second has the colours.
f = os.path.join(tmp, 'parts.exr'); s = [spec(45, 38, ('Z',), 'half', 'zip'), spec(45, 38, RGB, 'half', 'piz')]
for k, n in enumerate(('depth', 'picture')): s[k].attribute('oiio:subimagename', n)
i = o.ImageOutput.create(f); assert i.open(f, tuple(s)); i.write_image(light(45, 38, 1)); assert i.open(f, s[1], 'AppendSubimage'); i.write_image(light(45, 38, 3)); i.close()
add('several parts', f, 1, RGB, 45, 38)
open(sys.argv[1], 'w').write(out + '/// What it is, how large, the file, and the light of every 7th pixel as floats.\npub const ALL: &[(&str, u32, u32, &[&str], &[&str])] = &[\n%s];\n' % ''.join(rows))
