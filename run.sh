#!/usr/bin/env bash
# Build and run. Needs Bazelisk as `bazel`, a bootstrapped Rattle at third_party/rattle, glslc,
# wayland-scanner, libxkbcommon and the Vulkan loader.
#
#   ./run.sh                 BeeModel
#   ./run.sh app FILE.bee    BeeModel, with a scene
#   ./run.sh chair           BeeModel, with a chair that was just modelled by keys and clicks (BeeModel/app/chair.txt)
#   ./run.sh tools           the same for the tools of step 7b: bevel, loop cut, proportional editing (BeeModel/app/tools.txt)
#   ./run.sh modifiers       the same with a mug, a bridge and more by the modifiers of step 8 (BeeModel/app/modifiers.txt)
#   ./run.sh render          BeeModel, with a table, a camera and lights: F12 makes a picture (BeeModel/app/render.txt)
#   ./run.sh materials       the same with a chair, a lamp and a cheese that each have several materials (BeeModel/app/materials.txt)
#   ./run.sh parents         the same with a lamp that bends at its joints and a cabinet with drawers (BeeModel/app/parents.txt)
#   ./run.sh uv              the same with a crate, a globe, a ring and a mug that are laid flat for a picture (BeeModel/app/uv.txt)
#   ./run.sh paint           the same with a ball, a mug and a block to paint on (BeeModel/app/paint.txt)
#   ./run.sh nodes           the same with things made of patterns, and the node editor (BeeModel/app/nodes.txt)
#   ./run.sh blender         the same with a file from Blender, whose materials are nodes (BeeModel/app/blender.txt)
#   ./run.sh animation       the same with a mill, a ball that bounces and a lamp that goes on, which move (BeeModel/app/animation.txt)
#   ./run.sh cuts            CAD parts that are cut from each other, to export as STEP (BeeModel/app/cuts.txt)
#   ./run.sh rounds          the same with the edges of the cuts rounded (BeeModel/app/rounds.txt)
#   ./run.sh step            a stand with bearings that comes from a STEP file (BeeModel/app/step.txt)
#   ./run.sh cad             four parts made of sketches with sizes and rounded edges, to change and to draw on (BeeModel/app/cad.txt)
#   ./run.sh sculpt          a ball of clay that has become a face, and one that is still a ball, to sculpt (BeeModel/app/sculpt.txt)
#   ./run.sh bones           a figure that walks and waves, and a worm, with bones in them (BeeModel/app/bones.txt)
#   ./run.sh weights         a figure with a backpack, whose bone weights were painted (BeeModel/app/weights.txt)
#   ./run.sh rig             skeletons that Blender made, with what they move (BeeModel/app/rig.txt)
#   ./run.sh looks           things that are round only in pictures, under an EXR sky, by a film with a look and a curve (BeeModel/app/looks.txt)
#   ./run.sh rays            glowing blocks that light, a mirror or glass misses (BeeModel/app/rays.txt)
#   ./run.sh normals         two blocks with rounded edges: as the shape says, and with normals set by hand (BeeModel/app/normals.txt)
#   ./run.sh cloth           a tablecloth, a curtain and a net: Space lets them fall (BeeModel/app/cloth.txt)
#   ./run.sh soft            jelly, rubber and a cushion with a weight on it (BeeModel/app/soft.txt)
#   ./run.sh wind            a flag, a fan, a whirl and a magnet: Space lets them blow and pull (BeeModel/app/wind.txt)
#   ./run.sh rain            rain on a roof, snow, sparks, leaves in a whirl and a fountain: Space lets them fly (BeeModel/app/rain.txt)
#   ./run.sh water           water that falls over in a tank, a tap over a bowl, and a block that falls in: Space lets it flow (BeeModel/app/water.txt)
#   ./run.sh float           a crate, a ball, a raft and a stone in a pool, and honey over a plate: Space lets it flow (BeeModel/app/float.txt)
#   ./run.sh break           a ball through a brick wall, a vase and a pane that fall, a stone that bursts: Space lets it go (BeeModel/app/break.txt)
#   ./run.sh parts           tables, cups and rings that fall with their dents, and a crane that lets go (BeeModel/app/parts.txt)
#   ./run.sh joints          a car over a hanging bridge, a door, a mill, a rope and springs: Space lets it all go (BeeModel/app/joints.txt)
#   ./run.sh physics         a wall, a ramp, dominoes and a heap: Space lets it all fall (BeeModel/app/physics.txt)
#   ./run.sh large           the same with 16,384 objects, for how fast it draws (BeeModel/app/large.txt)
#   ./run.sh widgets         BeeUi's widgets, without BeeModel
#   ./run.sh notes           a small app on BeeUi alone: search, keys, files and recovery
#   ./run.sh test            every test
#   ./run.sh rust            the proved crates with plain rustc, to keep that way out open
#   ./run.sh prove           prove every crate that has no foreign code
#   ./run.sh bench           how long changes to a mesh of a million triangles take
#   ./run.sh physbench       how long things take to fall, slide and collide, in nine cases (Docs/performance.html)
#   ./run.sh shot OUT.png    BeeModel without a window, drawn into a file
# Anything after the first word goes to the program, as in: ./run.sh app --do "click Add; click Torus; dump"
set -euo pipefail
from="$PWD"
cd "$(dirname "$0")"
if [[ ! -x third_party/rattle/rattle/build/rattle ]]; then
    echo "run.sh: third_party/rattle must lead to a Rattle checkout with rattle/build/rattle (see Docs/plan.html)" >&2
    exit 1
fi
# Builds share a group with a limit on its memory. Without it, systemd-oomd ends the whole terminal when memory runs short.
# BEE_BUILD_MEMORY=32G ./run.sh ... is another limit; BEE_BUILD_MEMORY=none is no group.
limited=()
if [[ "${BEE_BUILD_MEMORY:=24G}" != none ]]; then
    if systemctl --user set-property --runtime beebuild.slice MemoryMax="$BEE_BUILD_MEMORY" MemorySwapMax=4G 2>/dev/null; then
        limited=(systemd-run --user --scope --quiet --collect --slice=beebuild.slice --)
    else
        echo "run.sh: no systemd group to limit memory with, so this builds without a limit" >&2
    fi
fi
# Bazel's server does the work and stays: one that was started elsewhere has no limit, so it makes way for one that has.
server_outside() {
    local base pid
    base="$(readlink bazel-out)" && pid="$(cat "${base%%/execroot/*}/server/server.pid.txt" 2>/dev/null)" || return 1
    [[ -r "/proc/$pid/cgroup" ]] && grep -qa bazel "/proc/$pid/cmdline" && ! grep -q '/beebuild\.slice/' "/proc/$pid/cgroup"
}
bazel_in() { (cd "$1" && shift && { [[ ${#limited[@]} = 0 ]] || ! server_outside || bazel shutdown; } && "${limited[@]}" bazel "$@" --noshow_progress --show_result=0 --ui_event_filters=-info,-warning); }
what="${1:-app}"; shift || true
# BeeModel shows it beside its version, with a + if something was changed since.
BEEMODEL_COMMIT="$(git rev-parse --short HEAD 2>/dev/null || true)"
[[ -z "$(git status --porcelain -- BeeUi BeeModel 2>/dev/null)" ]] || BEEMODEL_COMMIT+="+"
export BEEMODEL_COMMIT
case "$what" in
    app) bazel_in BeeModel build //app:beemodel; bin="$PWD/BeeModel/bazel-bin/app/beemodel"; cd "$from"; exec "$bin" "$@" ;;
    chair|tools|large|modifiers|render|materials|parents|uv|paint|nodes|blender|animation|sculpt|cad|cuts|rounds|step|bones|weights|rig|physics|joints|parts|cloth|soft|wind|rain|water|float|break|looks|rays|normals) bazel_in BeeModel build //app:beemodel; bin="$PWD/BeeModel/bazel-bin/app/beemodel"
        tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
        script="$(grep -v '^#' BeeModel/app/$what.txt | tr '\n' ' ')"
        script="${script//PICTURES/$PWD/BeeModel/app/pictures}"; script="${script//PARTS/$PWD/BeeModel/app/parts}"
        "$bin" --size 1560x923 --do "${script} run file.save_as path=\"$tmp/$what.bee\"" "$@"
        # The brush is ready then.
        first=(); [[ $what != paint ]] || first=(--first "app.page name=Painting")
        [[ $what != nodes && $what != blender ]] || first=(--first "app.page name=Shading")
        [[ $what != cad && $what != cuts && $what != rounds && $what != step ]] || first=(--first "app.page name=CAD")
        [[ $what != sculpt ]] || first=(--first "app.page name=Sculpting")
        [[ $what != animation && $what != bones && $what != rig && $what != physics && $what != joints && $what != cloth && $what != soft && $what != wind && $what != rain && $what != water && $what != float && $what != break ]] || first=(--first "app.page name=Animation")
        "$bin" "${first[@]}" "$tmp/$what.bee" ;;
    widgets) bazel_in BeeUi build //examples/widgets; exec BeeUi/bazel-bin/examples/widgets/widgets "$@" ;;
    notes) bazel_in BeeUi build //examples/notes; bin="$PWD/BeeUi/bazel-bin/examples/notes/notes"; cd "$from"; exec "$bin" "$@" ;;
    test) bazel_in BeeUi test //calc:test //commands:test //mcp:test //text:test //ui:test //wire_test:test; bazel_in BeeModel test //files_test:test //exchange_test:test //physics:test //scene:test //render:test //ops:test ;;
    prove) bazel_in BeeUi build //calc:bee_calc //commands:bee_commands //mcp:bee_mcp //wire:bee_wire //text:bee_text //ui:bee_ui; bazel_in BeeModel build //files:bee_files //exchange:bee_exchange //physics:bee_physics //scene:bee_scene //render:bee_render //ops:bee_ops; echo "proved: bee_calc bee_commands bee_mcp bee_text bee_ui bee_physics bee_scene bee_render bee_ops, and bee_wire, bee_files and bee_exchange, which also never panic" ;;
    bench) bazel_in BeeModel build //bench; exec BeeModel/bazel-bin/bench/bench ;;
    physbench) bazel_in BeeModel build //physbench; exec BeeModel/bazel-bin/physbench/physbench "$@" ;;
    rust)
        tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT
        libs=()
        for c in BeeUi/calc BeeUi/wire BeeUi/wire_test BeeUi/commands BeeUi/mcp BeeUi/text BeeUi/ui BeeModel/files BeeModel/files_test BeeModel/exchange BeeModel/exchange_test BeeModel/physics BeeModel/scene BeeModel/render BeeModel/ops; do
            n="bee_$(basename "$c")"; mkdir "$tmp/$n"
            for f in "$c"/src/*.rt; do sed '/^#!\[\(dialect(Rust)\|never_panics\)\]$/d' "$f" > "$tmp/$n/$(basename "$f" .rt).rs"; done
            # What only Rattle has yet, in plain Rust.
            if [[ -d "$c/plain" ]]; then cp "$c"/plain/*.rs "$tmp/$n/"; fi
            rustc --edition 2024 -O -Awarnings --crate-type rlib --crate-name "$n" "$tmp/$n/lib.rs" "${libs[@]}" -o "$tmp/lib$n.rlib"
            rustc --edition 2024 -O -Awarnings --test --crate-name "$n" "$tmp/$n/lib.rs" "${libs[@]}" -L "$tmp" -o "$tmp/$n.test"
            r=0; "$tmp/$n.test" -q > "$tmp/$n.log" 2>&1 || r=$?
            echo "$n:$(grep 'test result' "$tmp/$n.log" || true)"
            if [[ $r != 0 ]]; then cat "$tmp/$n.log"; exit 1; fi
            libs+=(--extern "$n=$tmp/lib$n.rlib" -L "$tmp")
        done ;;
    shot)
        out="${1:-beemodel.png}"; shift || true
        tmp="$(mktemp --suffix=.ppm)"; trap 'rm -f "$tmp"' EXIT
        bazel_in BeeModel build //app:beemodel
        BeeModel/bazel-bin/app/beemodel --do "click Add; click Torus; shot $tmp" "$@"
        magick "$tmp" "$out" ;;
    *) sed -n '2,42p' "$0"; exit 2 ;;
esac
