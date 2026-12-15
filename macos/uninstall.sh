#!/bin/bash
set -euo pipefail

if [[ $EUID -eq 0 || $# -ne 0 ]]; then
    printf '%s\n' 'Run without sudo from the account using Nommo THX. The removal step requests administrator access.' >&2
    exit 1
fi

app_id=io.github.keshavd.nommo-thx
binary='/Applications/Nommo THX.app/Contents/MacOS/Nommo THX'

# Let a running instance restore the former default and release its audio route.
for pid in $(/usr/bin/pgrep -U "$UID" -f "^$binary$" || true); do
    /bin/kill -TERM "$pid" || true
done
for attempt in {1..50}; do
    if ! /usr/bin/pgrep -U "$UID" -f "^$binary$" >/dev/null; then break; fi
    /bin/sleep 0.1
done
if /usr/bin/pgrep -U "$UID" -f "^$binary$" >/dev/null; then
    printf '%s\n' 'Quit Nommo THX before removing it.' >&2
    exit 1
fi

if [[ -x "$binary" ]]; then
    "$binary" --unregister-login-item
fi
/usr/bin/defaults delete "$app_id" 2>/dev/null || true
/usr/bin/sudo /bin/rm -rf -- '/Applications/Nommo THX.app' \
    '/Library/Audio/Plug-Ins/Components/NommoTHX.component' \
    '/Library/Audio/Plug-Ins/HAL/NommoTHXVirtualDevice.driver'
/usr/bin/sudo /usr/sbin/pkgutil --forget "$app_id.pkg"
printf '%s\n' 'Restart macOS to unload the virtual audio devices. Local THX profile assets are in your Application Support folder.'
