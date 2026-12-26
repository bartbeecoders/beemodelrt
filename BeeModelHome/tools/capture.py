#!/usr/bin/env python3
"""The pictures and films of the website, made by BeeModel itself.

Each one is a headless run of the release (no window, no compositor): a scene
script of the app (BeeModel/app/*.txt, the same as ./run.sh cad and so on)
builds the scene, a few more commands arrange it, and the picture lands in
media/. Layout and preferences are fresh ones, so nothing of the person who
runs this shows, and nothing of theirs is changed.

  python3 BeeModelHome/tools/capture.py [--cpu] [name ...]

Needs a Vulkan GPU, Pillow, and ffmpeg for the film. --cpu renders on the
processor, for a GPU that doesn't follow rays.
"""
import os
import subprocess
import sys
import tempfile

HOME = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
ROOT = os.path.dirname(HOME)
APP = os.path.join(ROOT, 'BeeModel', 'app')
BIN = os.path.join(ROOT, 'BeeModel', 'bazel-bin', 'app', 'beemodel')
WIDGETS = os.path.join(ROOT, 'BeeUi', 'bazel-bin', 'examples', 'widgets', 'widgets')
MEDIA = os.path.join(HOME, 'media')
DEVICE = 'CPU' if '--cpu' in sys.argv else 'GPU'
ONLY = [a for a in sys.argv[1:] if not a.startswith('--')]

# The cameras of the demos stand close by: from here all of it is to be seen.
FALL = 'run object.set name=Camera at=11,-17,12 turn=62.5,0,33;'
JOINTS = 'run object.set name=Camera at=17,-27,15.5 turn=64.5,0,32;'
SKY = 'run file.sky path="PICTURES/evening.exr"; run object.set name=Sun turn=52,12,-35; run select.object name=Sun; run light.set power=2 size=3; run select.none;'
# name -> (scene script, commands after it)
SHOTS = {
    'modifiers': ('modifiers', 'run view.shading kind=Material; wait 2;'),
    'nodes': ('nodes', ''),
    'cad': ('cad', 'run app.page name=CAD; wait 5;'),
    'sculpt': ('sculpt', 'run app.page name=Sculpting; wait 5;'),
    'animation': ('animation', ''),
    'uv': ('uv', ''),
    'paint': ('paint', 'run app.page name=Painting; wait 5;'),
    'materials': ('materials', ''),
    'bones': ('bones', 'run time.go to=8; wait 2;'),
    'weights': ('weights', ''),
    'physics': ('physics', FALL + ' run time.go to=88; wait 5;'),
    'joints': ('joints', JOINTS + ' run time.go to=150; wait 8;'),
    'looks': ('looks', 'run app.page name=Rendering; wait 1; run render.start; wait 15;'),
}
RENDERS = {
    'table': ('render', 'run render.set width=1600 height=900 samples=512;'),
    'patterns': ('nodes', 'run render.set width=1600 height=900 samples=512;'),
    'chair': ('materials', 'run render.set width=1600 height=900 samples=512;'),
    'parts': ('cad', 'run object.add kind=Plane name=Floor at=4.5,0,0 size=60,60,1 color=0.32,0.34,0.38; '
              'run object.add kind=Area name=Key at=2,-6,9 turn=33,0,0; run light.set power=1400 size=5; '
              'run object.add kind=Camera at=5.1,-13.5,8.5 turn=60,0,0; run render.set width=1600 height=900 samples=512;'),
    'bridge': ('joints', JOINTS + SKY + ' run time.go to=150; wait 8; run render.set width=1600 height=900 samples=512;'),
    'evening': ('looks', 'run render.set width=1600 height=900 samples=512;'),
    'rays': ('rays', 'run render.set width=1600 height=900 samples=512;'),
}
FILMS = {
    'mill': ('animation', 'run object.set name=Camera at=0,-17,7.5 turn=68,0,0; run render.set width=960 height=540 samples=32;', 96),
    'fall': ('physics', FALL + SKY + ' run render.set width=960 height=540 samples=32;', 168),
}


def scene(name, more):
    with open(os.path.join(APP, name + '.txt')) as f:
        text = ' '.join(l.strip() for l in f if not l.startswith('#'))
    return (text + ' ' + more).replace('PICTURES', os.path.join(APP, 'pictures'))


def run(binary, script, size='1600x1000'):
    with tempfile.TemporaryDirectory(prefix='bee-site-') as d:
        r = subprocess.run([binary, '--layout', os.path.join(d, 'layout'), '--preferences', os.path.join(d, 'preferences'),
                            '--size', size, '--do', script], capture_output=True, text=True, timeout=1800, cwd=d,
                           env=dict(os.environ, BEEMODEL_COPIES=os.path.join(d, 'copies')))
    if r.returncode:
        sys.exit('%s failed (%d): %s' % (os.path.basename(binary), r.returncode, (r.stdout + r.stderr)[-800:]))
    return r.stdout + r.stderr


def picture(kind, name, binary, script, size='1600x1000'):
    from PIL import Image
    out = os.path.join(MEDIA, kind, name + '.png')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='bee-site-') as d:
        ppm = os.path.join(d, 'shot.ppm')
        log = run(binary, '%s shot %s' % (script, ppm), size)
        if not os.path.exists(ppm):
            sys.exit('%s: no picture: %s' % (name, log[-800:]))
        Image.open(ppm).convert('RGB').save(out)
    print('  ', kind, name, flush=True)


def wanted(name):
    return not ONLY or name in ONLY


def main():
    for name, (base, more) in SHOTS.items():
        if wanted(name):
            picture('shots', name, BIN, scene(base, more))
    if wanted('beeui'):
        picture('shots', 'beeui', WIDGETS, 'wait 3;', '1200x760')
    for kind, jobs in (('renders', RENDERS), ('video', FILMS)):
        os.makedirs(os.path.join(MEDIA, kind), exist_ok=True)
        for name, (base, more, *last) in jobs.items():
            if not wanted(name):
                continue
            out = os.path.join(MEDIA, kind, name + ('.png' if kind == 'renders' else '.mp4'))
            if os.path.exists(out):
                os.remove(out)
            make = ('run render.start device=%s; run render.save path="%s" replace=true;' if kind == 'renders'
                    else 'run render.film start=1 end=' + str(*last) + ' device=%s path="%s" replace=true;') % (DEVICE, out)
            log = run(BIN, scene(base, more + ' ' + make))
            if not os.path.exists(out):
                sys.exit('%s: no result: %s' % (name, log[-800:]))
            print('  ', kind, name, flush=True)


if __name__ == '__main__':
    main()
