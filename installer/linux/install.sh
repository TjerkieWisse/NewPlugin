#!/bin/bash
# Installs KITNAP for the current user: VST3 to ~/.vst3, LV2 to ~/.lv2, the app to ~/.local/bin, and
# the AI models and runtime (shared by all of them) to ~/.config/KITNAP.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"

mkdir -p ~/.vst3 ~/.lv2 ~/.local/share/kitnap ~/.local/bin
rm -rf ~/.vst3/KITNAP.vst3 ~/.lv2/KITNAP.lv2 ~/.local/share/kitnap/Standalone
cp -R "$here/VST3/KITNAP.vst3" ~/.vst3/
cp -R "$here/LV2/KITNAP.lv2" ~/.lv2/
cp -R "$here/Standalone" ~/.local/share/kitnap/
ln -sf ~/.local/share/kitnap/Standalone/KITNAP ~/.local/bin/kitnap
mkdir -p ~/.config/KITNAP
# Models older versions used (the last two unencrypted; this version ships them encrypted).
rm -f ~/.config/KITNAP/kitnap_drums.onnx ~/.config/KITNAP/kitnap_drumsep.onnx ~/.config/KITNAP/kitnap_drums_sw.onnx \
      ~/.config/KITNAP/kitnap_drums_4stem.onnx ~/.config/KITNAP/kitnap_drumsep5.onnx
for file in "$here"/kitnap_drums_4stem.kitnap "$here"/kitnap_drumsep5.kitnap "$here"/libonnxruntime.so.* \
            "$here"/KITNAP-Credits.txt "$here"/ONNXRuntime-ThirdPartyNotices.txt; do
    if [ -f "$file" ]; then cp "$file" ~/.config/KITNAP/; fi
done

echo "KITNAP installed. Rescan plugins in your DAW, or run 'kitnap' for the standalone app."
