#!/bin/bash
# Makes a demo for the website's "Hear it" section: KITNAP's kit from a song, next to a preview of
# the song itself. Only use music you may publish (your own, or royalty-free).
#
# Usage: tools/make_web_demo.sh <song> <id> "<title>" ["<credit>"] [start-seconds] [preview-seconds]
#   e.g. tools/make_web_demo.sh ~/Music/my-track.wav my-track "My Track" "by FortyVolts" 30 20
#
# Needs a build (build/KitnapAnalyzerTest_artefacts) with the AI models, and ffmpeg. Writes
# website/demos/<id>/ (track.mp3 and the pads' sounds as WAV) and adds the demo to
# website/demos/demos.json (replacing one with the same id).
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
song="$1"; id="$2"; title="$3"; credit="${4:-}"; start="${5:-0}"; length="${6:-20}"
test="$here/build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest"
out="$here/website/demos/$id"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# The kit, exactly as the plugin makes it.
"$test" --file-ai "$song" "$work/kit" | grep -vE "^[0-9]+%$"

rm -rf "$out"
mkdir -p "$out"
# The pads' sounds: 16-bit WAV (MP3 would add a gap before each hit).
for wav in "$work"/kit/*.wav; do
    name="$(basename "$wav" .wav | tr '[:upper:]' '[:lower:]')"
    ffmpeg -loglevel error -y -i "$wav" -c:a pcm_s16le "$out/$name.wav"
done
# A preview of the song.
ffmpeg -loglevel error -y -ss "$start" -t "$length" -i "$song" -ac 2 -ar 44100 -b:a 160k \
       -af "afade=t=in:d=0.05,afade=t=out:st=$(echo "$length - 1.5" | bc):d=1.5" "$out/track.mp3"

python3 - "$here/website/demos/demos.json" "$id" "$title" "$credit" "$out" <<'EOF'
import json, os, sys
path, id, title, credit, folder = sys.argv[1:]
demos = json.load(open(path)) if os.path.exists(path) else []
pads = {}
for pad in ("kick", "snare", "cymbals"):
    files = sorted(f for f in os.listdir(folder) if f.startswith(pad + "_") and f.endswith(".wav"))
    files.sort(key=lambda f: int(f[len(pad) + 1:-4]))
    pads[pad] = [f"demos/{id}/{f}" for f in files]
demo = {"id": id, "title": title, "credit": credit, "track": f"demos/{id}/track.mp3", "pads": pads}
demos = [d for d in demos if d["id"] != id] + [demo]
json.dump(demos, open(path, "w"), indent=2)
print(f"{title}: " + ", ".join(f"{len(v)} {k}" for k, v in pads.items()))
EOF
