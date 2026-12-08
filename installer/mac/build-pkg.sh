#!/bin/bash
# Builds the macOS installer: KITNAP-<version>-macOS.pkg with VST3, AU, the standalone app and the AI
# models as separate, optional parts. The AI runtime goes in once, with the models, instead of inside
# each plugin: all of them find it in the shared folder.
#
# Usage: installer/mac/build-pkg.sh <version> [artefacts-folder] [output-folder] [ai-folder]
#
# Signing, when the certificates are set up (see docs/mac-signing.md; CI sets these from its secrets):
#   KITNAP_SIGN_APP        "Developer ID Application: ..." signs the plugins, the app and the runtime
#   KITNAP_SIGN_INSTALLER  "Developer ID Installer: ..." signs the installer
#   KITNAP_NOTARY_KEY, KITNAP_NOTARY_KEY_ID, KITNAP_NOTARY_ISSUER
#                          an App Store Connect API key: Apple notarizes the installer, and the ticket
#                          is stapled to it, so Macs open it without a warning
# Without them, everything is built as before, unsigned (ad-hoc).
set -euo pipefail

version="$1"
artefacts="${2:-build/KITNAP_artefacts/Release}"
output="${3:-build/installer}"
ai="${4:-build/kitnap-ai}"
here="$(cd "$(dirname "$0")" && pwd)"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$output"

sign_app="${KITNAP_SIGN_APP:-}"
sign_installer="${KITNAP_SIGN_INSTALLER:-}"
pkg_sign=()
if [ -n "$sign_installer" ]; then pkg_sign=(--sign "$sign_installer" --timestamp); fi

# sign_code <path>: with the Developer ID, for distribution (hardened runtime, secure timestamp);
# without it, ad-hoc as the build left it.
sign_code() {
    if [ -n "$sign_app" ]; then
        codesign --force --timestamp --options runtime --sign "$sign_app" "$1"
    else
        codesign --force --sign - "$1"
    fi
}

# component <id> <bundle> <install location> [scripts folder]
component() {
    local id="$1" bundle="$2" location="$3" scripts="${4:-}"
    local root="$work/$id-root"
    mkdir -p "$root"
    cp -R "$bundle" "$root/"
    local copy="$root/$(basename "$bundle")"
    if [ -d "$copy/Contents/Resources" ]; then
        rm -f "$copy"/Contents/Resources/libonnxruntime*.dylib
        # Signed again without the runtime (signed for distribution when the certificates are set up).
        if [ -n "$sign_app" ] || [ -d "$copy/Contents/_CodeSignature" ]; then sign_code "$copy"; fi
    fi

    # Stop the installer from "relocating" the bundle to wherever an older copy happens to live.
    pkgbuild --analyze --root "$root" "$work/$id.plist"
    local i=0
    while plutil -extract "$i" xml1 -o /dev/null "$work/$id.plist" 2>/dev/null; do
        plutil -replace "$i.BundleIsRelocatable" -bool NO "$work/$id.plist"
        i=$((i + 1))
    done

    # A plain folder (the model) has no bundles to describe.
    local extra=()
    if [ "$i" -gt 0 ]; then extra+=(--component-plist "$work/$id.plist"); fi
    if [ -n "$scripts" ]; then extra+=(--scripts "$scripts"); fi
    pkgbuild --root "$root" \
             --identifier "com.kitnapaudio.kitnap.$id" --version "$version" \
             --install-location "$location" ${extra[@]+"${extra[@]}"} "$work/$id.pkg"
}

component vst3 "$artefacts/VST3/KITNAP.vst3" "/Library/Audio/Plug-Ins/VST3"
component au "$artefacts/AU/KITNAP.component" "/Library/Audio/Plug-Ins/Components" "$here/au-scripts"
component app "$artefacts/Standalone/KITNAP.app" "/Applications"

# The AI models and runtime are shared by the plugins and the app: /Library/Application Support/KITNAP.
mkdir -p "$work/model-files/KITNAP"
# The models go in encrypted (.kitnap, made while building): they only open in KITNAP.
cp "$ai/kitnap_drums_4stem.kitnap" "$ai/kitnap_drumsep5.kitnap" "$work/model-files/KITNAP/"
cp "$ai/KITNAP-Credits.txt" "$ai/ONNXRuntime-ThirdPartyNotices.txt" "$work/model-files/KITNAP/"
cp "$artefacts"/VST3/KITNAP.vst3/Contents/Resources/libonnxruntime*.dylib "$work/model-files/KITNAP/"
for lib in "$work"/model-files/KITNAP/libonnxruntime*.dylib; do sign_code "$lib"; done
component models "$work/model-files/KITNAP" "/Library/Application Support" "$here/models-scripts"

sed "s/@VERSION@/$version/g" "$here/distribution.xml" > "$work/distribution.xml"
pkg="$output/KITNAP-$version-macOS.pkg"
productbuild --distribution "$work/distribution.xml" --resources "$here/resources" \
             --package-path "$work" ${pkg_sign[@]+"${pkg_sign[@]}"} "$pkg"

# Apple's notarization: a check for malware on Apple's servers (usually a few minutes); its ticket is
# stapled to the installer so it opens without a warning, offline too.
if [ -n "$sign_installer" ] && [ -n "${KITNAP_NOTARY_KEY:-}" ]; then
    notary=(--key "$KITNAP_NOTARY_KEY" --key-id "$KITNAP_NOTARY_KEY_ID" --issuer "$KITNAP_NOTARY_ISSUER")
    result="$(xcrun notarytool submit "$pkg" "${notary[@]}" --wait --output-format json)"
    echo "$result"
    status="$(python3 -c 'import json, sys; print(json.load(sys.stdin).get("status", ""))' <<< "$result")"
    if [ "$status" != "Accepted" ]; then
        id="$(python3 -c 'import json, sys; print(json.load(sys.stdin).get("id", ""))' <<< "$result")"
        [ -n "$id" ] && xcrun notarytool log "$id" "${notary[@]}" || true
        echo "Notarization failed: $status" >&2
        exit 1
    fi
    xcrun stapler staple "$pkg"
    spctl --assess --type install -vv "$pkg"
    echo "Built $pkg (signed and notarized)"
elif [ -n "$sign_installer" ]; then
    echo "Built $pkg (signed, not notarized)"
else
    echo "Built $pkg (unsigned)"
fi
