#!/usr/bin/env bash
# Puts BeeModel on the bar of Omarchy, and among the apps. Run it again to put a newer build there.
#
#   ./omarchy-install.sh                    build it, install it, and add the button at the right of the bar
#   ./omarchy-install.sh --section left     the button at the left: left, center or right
#   ./omarchy-install.sh --no-build         with the program as it was built last
#   ./omarchy-install.sh --uninstall        takes all of that away; your scenes and settings stay
#
# The Zig version stays as it is: this one is called beemodel-rt.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

id=bart.beemodel
data="${XDG_DATA_HOME:-$HOME/.local/share}"
plugin="$HOME/.config/omarchy/plugins/$id"
program="$HOME/.local/lib/beemodel-rt/beemodel"
start="$HOME/.local/bin/beemodel-rt"
entry="$data/applications/beemodel-rt.desktop"
icon="$data/icons/hicolor/scalable/apps/beemodel-rt.svg"
mark=".by-omarchy-install"

say() { printf '==> %s\n' "$*"; }
fail() { printf 'omarchy-install.sh: %s\n' "$*" >&2; exit 1; }
usage() { sed -n '2,9p' omarchy-install.sh | sed 's/^# \{0,1\}//'; }

section="" build=1 remove=0
while (($#)); do
    case "$1" in
        --section) shift; section="${1:-}"; [[ $section =~ ^(left|center|right)$ ]] || fail "--section needs left, center or right" ;;
        --no-build) build=0 ;;
        --uninstall) remove=1 ;;
        -h|--help) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
    shift
done

for need in omarchy omarchy-shell jq; do command -v "$need" >/dev/null || fail "$need isn't there: this is for Omarchy"; done
# A reload of all plugins takes longer than the shell usually gets.
export OMARCHY_SHELL_IPC_TIMEOUT="${OMARCHY_SHELL_IPC_TIMEOUT:-15s}"
# Of our plugin: "known" or "enabled".
plugin_is() { omarchy plugin list --json 2>/dev/null | jq -e --arg id "$id" --arg what "$1" 'any(.[]; .id == $id and ($what == "known" or .enabled))' >/dev/null; }
refresh_apps() { if command -v update-desktop-database >/dev/null; then update-desktop-database "$data/applications" >/dev/null 2>&1 || true; fi; }
# Only what this script made is replaced or removed.
if [[ -L $plugin || -e $plugin ]] && [[ -L $plugin || ! -f $plugin/$mark ]]; then fail "$plugin is there, but not from this script: move it away first"; fi

if ((remove)); then
    if plugin_is enabled; then say "Taking the button off the bar"; omarchy plugin disable "$id"; fi
    rm -rf "$plugin"
    rm -f "$start" "$entry" "$icon" "$program"
    rmdir "$(dirname "$program")" 2>/dev/null || true
    refresh_apps
    omarchy-shell shell rescanPlugins >/dev/null 2>&1 || true
    say "BeeModel is off the bar"
    exit 0
fi

built=BeeModel/bazel-bin/app/beemodel
if ((build)); then
    [[ -x third_party/rattle/rattle/build/rattle ]] || fail "third_party/rattle must lead to a Rattle checkout with rattle/build/rattle (see Docs/plan.html)"
    say "Building"
    (cd BeeModel && bazel build //app:beemodel --noshow_progress --show_result=0 --ui_event_filters=-info,-warning)
fi
[[ -x $built ]] || fail "it isn't built yet: run this without --no-build"
omarchy plugin validate "$PWD/omarchy" >/dev/null || fail "Omarchy doesn't take the plugin in omarchy/"

say "Installing the program"
# Beside the old one and then in its place, as that may be running.
install -Dm755 "$built" "$program.new"
mv -f "$program.new" "$program"
commit="$(git rev-parse --short HEAD 2>/dev/null || true)"
if [[ -n $commit && -n "$(git status --porcelain -- BeeUi BeeModel 2>/dev/null)" ]]; then commit+="+"; fi
mkdir -p "$(dirname "$start")" "$(dirname "$entry")"
printf '#!/bin/sh\n# By omarchy-install.sh. The commit is shown beside the version.\nBEEMODEL_COMMIT="%s" exec "%s" "$@"\n' "$commit" "$program" > "$start"
chmod 755 "$start"
install -Dm644 omarchy/beemodel-rt.svg "$icon"
cat > "$entry" <<END
[Desktop Entry]
Type=Application
Name=BeeModel (Rattle)
Comment=3D modelling and rendering
Exec="$start" %f
Icon=beemodel-rt
Terminal=false
Categories=Graphics;3DGraphics;
Keywords=3d;model;render;bee;blender;
StartupWMClass=BeeModel
END
refresh_apps

say "Adding the button"
mkdir -p "$plugin"
touch "$plugin/$mark"
install -m644 omarchy/manifest.json omarchy/Widget.qml "$plugin/"
install -m755 omarchy/open.sh "$plugin/"
omarchy-shell shell rescanPlugins >/dev/null || fail "Omarchy's shell doesn't answer: try omarchy restart shell, and then this again"
for _ in $(seq 60); do if plugin_is known; then break; fi; sleep 0.25; done
plugin_is known || fail "Omarchy's shell didn't find the plugin: try omarchy restart shell, and then this again"
if ! plugin_is enabled; then omarchy plugin enable "$id" --section "${section:-right}"
elif [[ -n $section ]]; then omarchy bar move "$id" --section "$section"; fi
say "BeeModel is on the bar: a click starts it, or goes to its window"
