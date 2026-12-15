#!/bin/bash
set -euo pipefail

app=$1
component=$2
driver=$3
apple_sdk=$4
aspl=$5
signing_identity=$6
output=$7
scripts=$(cd -- "$(dirname -- "$0")" && pwd)
stage=$(mktemp -d -t nommo-thx-pkg)
trap 'rm -rf -- "$stage"' EXIT

mkdir -p "$stage/Applications" "$stage/Library/Audio/Plug-Ins/Components" "$stage/Library/Audio/Plug-Ins/HAL"
app_destination="$stage/Applications/Nommo THX.app"
component_destination="$stage/Library/Audio/Plug-Ins/Components/NommoTHX.component"
driver_destination="$stage/Library/Audio/Plug-Ins/HAL/NommoTHXVirtualDevice.driver"
/usr/bin/ditto "$app" "$app_destination"
/usr/bin/ditto "$component" "$component_destination"
/usr/bin/ditto "$driver" "$driver_destination"

app_resources="$app_destination/Contents/Resources"
mkdir -p "$app_resources" "$component_destination/Contents/Resources" "$driver_destination/Contents/Resources"
/usr/bin/install -m 755 "$scripts/uninstall.sh" "$app_resources/uninstall.sh"
/usr/bin/install -m 644 "$apple_sdk/LICENSE.txt" "$component_destination/Contents/Resources/AudioUnitSDK-LICENSE.txt"
for license in LICENSE LICENSE.apple2012 LICENSE.apple2020; do
    /usr/bin/install -m 644 "$aspl/$license" "$driver_destination/Contents/Resources/libASPL-$license"
done

for bundle in "$app_destination" "$component_destination" "$driver_destination"; do
    if [[ "$signing_identity" == "-" ]]; then
        /usr/bin/codesign --force --sign - "$bundle"
    else
        /usr/bin/codesign --force --timestamp --options runtime --sign "$signing_identity" "$bundle"
    fi
    /usr/bin/codesign --verify --strict "$bundle"
done

# Build a fixed-location payload. Bundle-signing inputs never include vendor profiles.
set -- --root "$stage" --identifier io.github.keshavd.nommo-thx.pkg --version 0.1.0 \
    --install-location / --ownership recommended
if [[ -n "${NOMMO_INSTALLER_IDENTITY:-}" ]]; then
    set -- "$@" --sign "$NOMMO_INSTALLER_IDENTITY"
fi
/usr/bin/pkgbuild "$@" "$output"
test -s "$output"
/usr/sbin/pkgutil --payload-files "$output"
