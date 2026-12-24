#!/usr/bin/env bash
# Goes to the window of BeeModel, or starts it. The Zig version's window is called "beemodel", so that one isn't taken for it.
set -euo pipefail
address=$(hyprctl clients -j | jq -r 'first(.[] | select(.class == "BeeModel") | .address) // empty')
if [[ -n $address ]]; then
    hyprctl dispatch "hl.dsp.focus({ window = \"address:$address\" })" >/dev/null 2>&1 || hyprctl dispatch focuswindow "address:$address"
else
    exec setsid uwsm-app -- "$HOME/.local/bin/beemodel-rt"
fi
