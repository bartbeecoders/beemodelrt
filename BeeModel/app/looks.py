# Makes pictures/evening.exr, the sky of looks.txt: an evening with a low sun, far brighter than a screen can show.
#   python3 looks.py pictures/evening.exr        needs numpy and OpenImageIO
import sys, numpy as np, OpenImageIO as o
w, h = 1024, 512
y, x = np.mgrid[0:h, 0:w]
up, round_ = np.pi / 2 - (y + 0.5) / h * np.pi, (x + 0.5) / w * 2 * np.pi
d = np.stack([np.cos(up) * np.cos(round_), np.cos(up) * np.sin(round_), np.sin(up)], -1)
sun = np.array([np.cos(0.16) * np.cos(2.2), np.cos(0.16) * np.sin(2.2), np.sin(0.16)])
near = (d * sun).sum(-1)
t = np.clip(d[..., 2], 0, 1)[..., None] ** 0.45
sky = np.array([1.1, 0.5, 0.25]) * (1 - t) + np.array([0.06, 0.13, 0.34]) * t
sky += np.array([1.6, 0.7, 0.25]) * np.exp((near - 1) * 9)[..., None] + np.array([900, 520, 260]) * (near > np.cos(0.03))[..., None]
# Clouds: a few waves over each other, flat as seen from below.
u, v = d[..., 0] / (np.abs(d[..., 2]) + 0.12), d[..., 1] / (np.abs(d[..., 2]) + 0.12)
c = sum(np.sin(u * k * 1.3 + np.sin(v * k * 0.9 + k) * 1.7) * np.cos(v * k * 1.9 + np.sin(u * k)) / k for k in (1, 2.1, 4.3, 8.7))
c = np.clip(c * 0.9 - 0.25, 0, 1)[..., None] * np.clip(d[..., 2] * 6, 0, 1)[..., None]
sky = sky * (1 - 0.75 * c) + np.array([1.5, 0.62, 0.42]) * 0.75 * c
sky = np.where(d[..., 2:] < 0, np.array([0.16, 0.12, 0.1]) * (1 + d[..., 2:] * 0.6), sky).astype(np.float32)
s = o.ImageSpec(w, h, 3, o.HALF); s.attribute('compression', 'dwaa')
i = o.ImageOutput.create(sys.argv[1]); assert i.open(sys.argv[1], s); i.write_image(sky); i.close()
