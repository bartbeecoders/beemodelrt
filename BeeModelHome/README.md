# BeeModelHome: the BeeModel website

The site at **https://beemodel.hideterms.com**: what BeeModel in Rattle does today, a tour with
screenshots, renders, how to build it, the license, and a releases page with an Atom feed.
Plain HTML, CSS and a little JavaScript, put together by one Python script.

```
BeeModelHome/
  src/            page templates (index.html, releases.html, partials/), CSS, JS, logo
  site/           the built site (committed: the image needs nothing else)
  tools/
    capture.py    screenshots, renders and the film, made by BeeModel itself without a window
    build.py      site/: pages, numbers counted from the sources, releases, web-sized pictures
  media/          what capture.py made (git-ignored)
  Dockerfile      nginx (unprivileged, :8080) with site/
  nginx.conf      caching, CSP, /healthz
  deploy/k3s/     namespace, deployment, NodePort service 32111, kustomization
  scripts/deploy-k3s.sh
```

It moved here from the repository of the Zig edition, which still has the older pages in its history.

## Updating

Build BeeModel first (`./run.sh`), since `build.py` asks the program for its list of commands. Then:

```
python3 BeeModelHome/tools/capture.py              # new pictures (or some: capture.py cad mill)
python3 BeeModelHome/tools/build.py                # everything into site/ (--no-media: pages only)
./BeeModelHome/scripts/deploy-k3s.sh all           # site, image, push, deploy
```

The text in `src/index.html` is written by hand: change it when a step adds something. The pictures come from the
demo scenes in `BeeModel/app/*.txt`. They need a Vulkan GPU, Pillow and ffmpeg.

Releases: there is none yet, so the pages show how to build from source. Once the repository has a `CHANGELOG.md`
(`## [x.y.z] - yyyy-mm-dd` entries) and a GitHub release with files, `build.py` and the page pick them up.

Preview: `./BeeModelHome/scripts/deploy-k3s.sh build`, then `run` (http://localhost:8110), or serve `site/` with any
static file server. Add `?static` to the URL to show every section at once.

## Hosting

`deploy-k3s.sh` builds the image with podman, pushes it to
`beecodersregistry.azurecr.io/beemodel-home:<version>-<sha>` (and `:latest`), and applies `deploy/k3s` on the VPS over
ssh: namespace `beemodel-home`, NodePort **32111**, with the `acr-secret` pull secret copied from another namespace if it
isn't there. The version is that of the app. Log in once with `podman login beecodersregistry.azurecr.io`, or set
`REGISTRY_USER` and `REGISTRY_PASSWORD`.

The Cloudflare Tunnel sends https://beemodel.hideterms.com to `http://localhost:32111` (`deploy-k3s.sh tunnel` prints the rule).
