# KITNAP

**Steal the drum kit from any track.**

![KITNAP](docs/screenshot.png)

Drop a song into KITNAP and two AI models take the drums apart: the first pulls the drums out of the mix, the second splits them into kick, snare, toms, hi-hat and cymbals. Those become three pads (kick, snare, and the hi-hats and cymbals together; the toms are left out), with single hits cut straight out of the record: from their part, or, where no other drum plays, from the drum stem or the song itself, which keep the highs the split loses. Play the kit with MIDI, flip through variations, drag any sound straight into your DAW, or export the whole kit as WAVs.

Runs as VST3 (any DAW), AU (Logic, GarageBand) and as a standalone app.

## Using it

1. Put KITNAP on an instrument track. The first time, paste the licence key from your purchase email and press **Activate** (see [Licence keys](#licence-keys)).
2. Drop an audio file on the song card at the top, or click it to browse. WAV, AIFF, FLAC, MP3 and OGG all work.
3. Watch the drums get kidnapped: the waveform fills with colour while the AI separates the drums from the rest of the song, splits them into kick, snare, toms, hi-hat and cymbals, and cuts out the sounds. A full song takes a few minutes; the kit is saved with your project, so this only happens once.
4. Click a pad to hear it. Use ‹ › to flip through variations, for example when a track has two different snares, or on the cymbals pad its closed and open hi-hat, crash and ride. Each pad shows how many of the hits the AI heard sound like its current sound.
5. Drag a pad onto a track or into your sampler to get the WAV, or press **Export kit** for a folder with all of them. A pad let go over KITNAP itself does nothing, so a quick tap that turns into a drag never loads the pad as a new song.

When the kit is ready the song's waveform glows in a slowly flowing colour gradient, and a pad's tile lights up in it while its sound plays.

MIDI uses the General MIDI drum map, so any drum pattern plays it straight away:

| Pad      | Notes |
|----------|-------|
| Kick     | C1 (36), B0 (35) |
| Snare    | D1 (38), and 37, 39, 40 |
| Cymbals  | F#1 (42), and the hi-hats 44, 46 and cymbals 49, 51, 52, 53, 55, 57, 59 |

The whole kit (every variation, the hit map and the waveform) is saved inside your project, so reopening a session is instant and still works if you move or delete the source file.

## How it works

KITNAP only uses what the two models give it, and the song itself. Nothing is classified, filtered, averaged or generated afterwards.

0. **Pick the sections with drums.** A kit needs one clean hit of each sound, and drum sounds repeat, so the AI doesn't have to hear the whole song. A quick scan (no AI) measures how many sudden attacks every stretch of the song has; the song is divided into five parts, and from each the 12 seconds with the most drum hits are taken (a part far quieter in hits than the busiest, like an intro without drums, is skipped). That's at most a minute of audio, joined with half a second of silence between the sections, so a 4-minute song takes about a quarter of the time. The editor doesn't show which sections were picked: its scanner sweeps evenly through the whole song. Songs under 75 seconds are used whole.

1. **Separate the drums (AI).** ZFTurbo's 4-stem BS-RoFormer, a band-split transformer model, run with ONNX Runtime, removes everything that isn't drums. The song is processed in 4-second chunks that are cross-faded over half a second. (The model was trained on 11-second chunks, but its memory use grows with the square of the chunk length.)
2. **Split the kit (AI).** A second model, KITNAP's own (MDX23C, trained in `training/drumsplit`), splits the drum stem into kick, snare, toms, hi-hat and cymbals, in 6-second chunks that overlap by half and are cross-faded. These five parts make the three pads: whatever the model puts in the snare part ends up on the snare pad, and so on; the hi-hat and cymbals parts both go on the cymbals pad, and the toms part isn't used.
   The split leaves a faint copy of every drum in the other parts, and the snare's crack in the kick part (40 to 60 dB under the snare part) can be heard on the kick pad. So in the kick part, every small slice of the sound (46 ms and 21 Hz below 1 kHz, 12 ms and 86 Hz above) that is more than 15 dB under the snare part, over a third of an octave around it (the copy can come out as narrow peaks), is turned down, another 2 dB for every dB further under: the copy all but goes, while whatever the kick has at a level of its own stays. Only the snare part is compared with: against the hi-hat part too, a kick on the same beat as a hat would lose some of its click. The other parts are left as they are.
3. **Find the hits in each part.** Spectral-flux onset detection, then each hit is pinned to where its attack rises most above what was sounding just before. Whatever the split leaves of other drums in a part is far quieter than the part's own hits, so only hits within 30 dB of the part's loud ones count (and a part that is more than 35 dB below the loudest one, like the cymbals part of a song without cymbals, stays empty).
4. **Group the hits that sound alike.** Every hit gets a fingerprint: its level in 24 frequency bands over its first 80 ms, minus whatever was still ringing from before it, relative to its own loudest band. Hits are grouped step by step, always merging the two groups that are closest on average, until the closest two are clearly further apart than hits of the same drum usually are in that part (a programmed sample barely changes, a live drummer does). So in a song whose beat switches (Sicko Mode), each beat's kick and snare stays its own sound. Each group is a variation on the pad, the most frequent first. A sound that occurs only once (or in under 2% of the part's hits) is left out.
5. **Pick the cleanest hit and cut it out.** Per group, among the loud hits, the one with the most room to ring out before the part's next hit and the least of the previous hit underneath it, unless it dies away unlike the group's hits typically do: a roll or flam (a snare played three times in quick succession, say) stays loud and looks like a hit with plenty of room, so a hit that dies away like the typical one wins over it. It's cut straight out of the part, from 2 ms before the hit to where it has died away (45 dB down) or the next hit starts, with only a 2 ms fade-in and a 5 ms fade-out so it doesn't click. No level change. If its last 50 ms swell up again, that's the next hit's lead-in (the models smear every hit back in time by up to 46 ms), so it ends where it was quietest instead.
6. **Clean attacks from an earlier stage.** The split dulls a sound's highs even where nothing else plays (it hands part of a kick's click to the cymbals). So where no other part has a hit sounding (a hat over a kick is far quieter than the kick, but it's all you hear in the highs) and the other parts are 20 dB under it, the start of the sound is taken from an earlier stage, sample-aligned, and cross-faded into the part over 5 ms where the next other hit comes in:
   - from the **song itself** where that's nothing but drums there (what isn't in the drum stem is 30 dB under it): a drum loop's hits come out exactly as they are;
   - otherwise from the **drum stem**, for the first 60 ms only (the attack, where the highs are; its tail carries more of the song's music than the part does).
   Hits with such a clean attack are also preferred when picking. On a test loop (a kick with a beater click, hats in between) the kick lost 16 to 26 dB above 6 kHz before and comes out identical now; with bass and chords under it, its attack keeps all its highs.

### What to expect

- A sound that only occurs outside the picked sections (a crash only at the very start, say) isn't in the kit.
- How clean a pad sounds is down to the two models: what's left of other drums in a part (a hat under the snare, say) stays in its sound, and a drum the model puts in the wrong part ends up on the wrong pad.
- Each sound is a single hit from the song, so it carries what was playing at that moment in its part. When the next hit of the same part comes quickly (fast hats), the sound is that short.
- **On a Mac the AI can run on the GPU** (through Core ML, in 32-bit floats like on the CPU). The first time, KITNAP prepares each model for the GPU and times one chunk on the GPU and one on the CPU, then remembers which is faster on that Mac (in `~/Library/Caches/KITNAP`, together with the prepared models), so the first track takes a minute or two longer. If the GPU can't be used, KITNAP quietly runs everything on the CPU instead.
- On the CPU (Windows and Linux, or a Mac without Core ML) the AI steps take a few minutes for a full song: on 4 cores about 2.2 times the song's length to separate, plus about 1.1 times to split; faster with more cores. They run on one thread per performance core (Apple Silicon's efficiency cores would only hold the others up), and need about 3 GB of memory while separating.

> Sounds pulled from commercial songs are fine for practice and personal use, but clear samples before releasing music with them.

## Getting the plugin

Buyers and trial users get the installers from Polar, with their key: on the checkout's confirmation page and in their account (see [Licence keys](#licence-keys)). The builds themselves come from this repository's Actions and Releases:

- **Windows:** `KITNAP-x.y.z-Windows-Setup.exe` installs the VST3 plugin (into `C:\Program Files\Common Files\VST3`, where FL Studio, Ableton and other DAWs look) and the standalone app, plus the AI drum split model, and adds an uninstaller.
- **macOS:** `KITNAP-x.y.z-macOS.pkg` installs the VST3, the Audio Unit (Logic, GarageBand), the standalone app and the AI drum split model. Click *Customize* to choose.
- **Linux:** unpack `KITNAP-x.y.z-Linux.tar.gz` and run `./install.sh` (installs to `~/.vst3`, `~/.lv2`, `~/.local/bin` and `~/.config/KITNAP`).

Then rescan plugins in your DAW. In FL Studio: *Options → Manage plugins → Find installed plugins*, then add KITNAP from the Channel rack.

**Signing.** Every build signs the Mac installer with the Developer ID and has Apple notarize it, so it opens without a warning (the certificates and the notary key are in the repository's secrets: see [docs/mac-signing.md](docs/mac-signing.md)). The Windows installer isn't code-signed yet. Unsigned installers show a warning the first time:
- **Windows** (SmartScreen): click *More info → Run anyway*.
- **macOS:** if the installer is blocked, open *System Settings → Privacy & Security* and click *Open Anyway* (on older macOS, right-click the `.pkg` and choose *Open*).

Every push builds the Mac and Windows installers and plugins (Linux is switched off in `.github/workflows/build.yml` to save GitHub Actions minutes; uncomment it there to build its package too); they're under *Artifacts* on each run in the **Actions** tab (GitHub login required, kept for 90 days). Pushing a version tag (`git tag v0.2.0 && git push origin v0.2.0`) publishes a Release with the three installers attached. The repository is private, so its Releases are only for you: buyers get the installer from the website or Polar.

### The AI files

The models (`kitnap_drums_4stem.kitnap`, 236 MB, and `kitnap_drumsep5.kitnap`, 247 MB) and ONNX Runtime are installed once in a shared folder that the plugins and the app all use: `C:\ProgramData\KITNAP` on Windows, `/Library/Application Support/KITNAP` on macOS, `~/.config/KITNAP` on Linux. (A runtime inside the plugin, in `Contents/Resources` or `Resources/` next to the binary, is used first; self-built plugins have one there.) KITNAP loads the runtime only when needed and never links against it. The separation model is exported with its attention, normalisation and rotary embeddings written out as plain matrix and element-wise operations (the same math), which runs about a third faster on the CPU and lets Core ML take on the whole model. Both models are needed to make a kit: if a file is missing or can't load (e.g. on a very old macOS), loading a track shows why, and kits saved in a project still open and play.

**The models ship encrypted.** While building, `tools/kitnap_pack.cpp` encrypts each model with ChaCha20 into a `.kitnap` file, with a random key made for that build (kept in the build folder, never in the repository, and built into the plugin). KITNAP decrypts the models in memory when it loads them, so they can't simply be copied out of an install and used elsewhere; the decrypted model never touches the disk. A `.kitnap` file only opens with the plugin from the same build, so plugin and models are always installed together; a mismatch says so. A plain `.onnx` model (a self-built or newly trained one) still works when no `.kitnap` file is found. Like any protection that ships its key, it stops copying, not a determined reverse engineer.

The models:
- **Separation:** ZFTurbo's 4-stem BS-RoFormer (bass, drums, vocals, other), from his [Music-Source-Separation-Training](https://github.com/ZFTurbo/Music-Source-Separation-Training) releases (MIT, checksum verified), converted by `tools/export_drums.py`, drums only. Input and output `[1, 2, 1025, 401, 2]` (channel, bin, frame, real/imaginary; 2048-point FFT, hop 441).
- **Drum split:** KITNAP's own model (MDX23C, 62M parameters), trained with `training/drumsplit` only on material that may be used commercially (see [its README](training/drumsplit/README.md#data-and-licences)). It's downloaded as ONNX from this (private) repository's [`drumsplit-v2` release](https://github.com/TjerkieWisse/NewPlugin/releases/tag/drumsplit-v2) (the xlarge run at update 37926) (checksum verified); `training/drumsplit/export.py` makes it from a training run. Input `[1, 4, 1024, 512]` (2048-point FFT, hop 512), output `[1, 5, 4, 1024, 512]`: kick, snare, toms, hi-hat, cymbals.

**Licences and credits.** ZFTurbo's code and weights are MIT: KITNAP must include his copyright and licence notice. His model was trained on MUSDB18-HQ, whose licence is for non-commercial research; whether that affects a model trained on it is a question for a lawyer before selling. The drum split model's training data needs credit in KITNAP: the Groove MIDI Dataset (Google Magenta) and StemGMD (Politecnico di Milano), both CC BY 4.0.

## Licence keys

KITNAP is sold through [Polar](https://polar.sh), which emails each buyer a licence key. The key goes into KITNAP once per computer (**Activate**), and works on two computers. To move to another computer, deactivate it on the old one (**Licence → Deactivate this computer**), or in the buyer's Polar account, which lists their computers by name.

- Making a new kit needs an activated licence. Kits already saved in a project always open, play and export, activated or not.
- **Free trial:** a second Polar product, *KITNAP Trial* (free), gives a trial key that makes **3 kits**, fully usable (play, drag, export) and kept forever. KITNAP recognises a trial key by its usage limit in Polar and has Polar count each new kit before making it, so the count can't be reset on the computer (and making a trial kit needs the internet). The header shows how many are left; when they're used up, the licence panel asks for a bought key. A trial makes one kit at a time: a song dropped while a trial kit is being counted or made is ignored (it would stop that kit and waste it), and the song card says so (`KitnapScreenshot --trial-busy <song> <folder>` checks this). The website's trial page (`KITNAP_TRIAL_URL`) is where people get a trial key.
- KITNAP checks the key with Polar about once a day while online, and keeps working offline for 30 days after the last check. After that it asks to go online once (**Check now**). A key that's refunded or turned off in Polar, or a computer deactivated in the account, stops working at the next check.
- The activation is kept in `~/Library/Application Support/FortyVolts/KITNAP/licence.json` (Mac), `%LOCALAPPDATA%\FortyVolts\KITNAP\licence.json` (Windows) or `~/.config/FortyVolts/KITNAP/licence.json` (Linux), signed and tied to that computer: copied elsewhere or edited, it doesn't count.
- KITNAP talks to Polar's public licence API (`/v1/customer-portal/license-keys/activate`, `validate`, `deactivate`), which needs no secret, so nothing in the plugin is secret. Like any plugin's copy protection, a determined cracker can patch it out; this keeps honest people honest.

**Builds use FortyVolts' live Polar store** (the settings at the top of `CMakeLists.txt`), so they need a real key: a purchase (a 100% discount code makes a free one for testing) or a trial. For a test build against the **sandbox store** (pretend payments with the test card 4242 4242 4242 4242), configure with its settings:

```bash
cmake -S . -B build-sandbox -DKITNAP_POLAR_API=https://sandbox-api.polar.sh \
  -DKITNAP_POLAR_ORGANIZATION_ID=93492df4-98df-4443-9d19-0f12e9c44706 -DKITNAP_POLAR_BENEFIT_ID= -DKITNAP_POLAR_TRIAL_BENEFIT_ID= \
  -DKITNAP_BUY_URL=https://sandbox-api.polar.sh/v1/checkout-links/polar_cl_XLB7dCxip7oOCtrvBeixUavSc4UmI2pWgbo0R00mvXg/redirect \
  -DKITNAP_ACCOUNT_URL=https://sandbox.polar.sh/fortyvolts/portal
```

Without a store set, a build has no licence check. To set one up:

1. In Polar (try it first in the sandbox, [sandbox.polar.sh](https://sandbox.polar.sh), where payments are pretend), create the KITNAP product with a one-time price.
2. Give it a **License keys** benefit: prefix `KITNAP`, activation limit **2**, customers allowed to deactivate their own activations, no expiry and no usage limit.
   For the trial, a second product *KITNAP Trial* at a price of 0, with its own **License keys** benefit: prefix `KITNAP-TRIAL`, activation limit **1**, **usage limit 3**, no expiry, and a checkout link of its own for the website's trial page.
   Both products also get a **File Downloads** benefit, *KITNAP installers*, holding the Mac `.pkg` and the Windows `.exe`: buyers and trial users download them on the confirmation page and in their account, and the email links there. For a new version, upload the new installers to that benefit and disable the old ones (everyone with the benefit gets the new files). Polar scans uploads for malware and may hide unsigned installers, so upload signed ones.
3. Fill in the store details at the top of `CMakeLists.txt`, or pass them when configuring (`-DKITNAP_POLAR_ORGANIZATION_ID=...`):
   - `KITNAP_POLAR_ORGANIZATION_ID`: the organization ID from Polar's settings (required).
   - `KITNAP_POLAR_BENEFIT_ID`: the licence key benefit's ID (optional; then keys of the store's other products don't unlock KITNAP).
   - `KITNAP_BUY_URL`: where **Buy KITNAP** goes (the website, or the product's Polar checkout link).
   - `KITNAP_ACCOUNT_URL`: the buyers' customer portal (`https://polar.sh/<your-organization>/portal`), for **Find my key** and **Your computers**.
   - `KITNAP_POLAR_API`: `https://api.polar.sh`, or `https://sandbox-api.polar.sh` for a sandbox test build.
   - `KITNAP_POLAR_TRIAL_BENEFIT_ID`: optional, with the benefit ID above: the trial's licence key benefit.
   - `KITNAP_TRIAL_URL`: where **Try it free** goes (`https://fortyvolts.com/try`).
4. With a sandbox test purchase's key, `KitnapLicenceTest --live https://sandbox-api.polar.sh <organization-id> <key>` activates it on the real Polar, checks it and deactivates it again.

## Building it yourself

You need CMake 3.22+ and a C++17 compiler (Xcode on macOS, Visual Studio 2022 on Windows). JUCE is downloaded automatically.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

The plugins end up in `build/KITNAP_artefacts/Release/`. The build downloads ONNX Runtime 1.23.2 (from its GitHub release, or the identical build in Microsoft's NuGet package when that fails) and the models (checksums verified), copies the runtime into each plugin, and converts the separation model to ONNX, which needs Python with PyTorch (`pip install torch onnx onnxruntime numpy BS-RoFormer==0.4.1`); without it the build continues without it. The models land in `build/kitnap-ai/`: copy them into the shared folder above to use them with a self-built plugin. The repository is private, so the drum split model download needs a GitHub login: `export GH_TOKEN=$(gh auth token)` before configuring (GitHub Actions passes its own token). Pass `-DKITNAP_WITH_AI=OFF` to build without any AI, `-DKITNAP_WITH_DRUM_SPLIT=OFF` to skip downloading the split model, or `-DKITNAP_DRUMSEP_ONNX=<file>` to use another one (such as a newer training run's).

### Tests

`KitnapAnalyzerTest` builds five synthetic drum parts (two different kicks, a snare, a tom fill, hats and a crash, with a faint copy of the snare in the kick part like the bleed the split leaves), extracts the kit, and checks that every hit is found at the right place and nothing else, that each drum ends up on its own pad (two kicks as variations, the hats and the crash on the cymbals pad, hats first, and nothing of the tom fill), and that every sound is a hit of its part, unchanged apart from the fades. It also builds a 3-minute song with and without drums and checks the section picker only picks stretches with drums, from both of them, and checks the bleed cleanup: with a faint copy of the snare in the kick part, the copy comes out at least 20 dB quieter, the kicks themselves stay the same (the hats play on the same beats as most of them), and the other parts are untouched.

```bash
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest            # run the test
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest kit-out    # ...and write the extracted kit as WAVs
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --file-ai song.mp3 kit-out   # the plugin's pipeline (KITNAP_KEEP_BLEED=1: the snare's bleed left in the kick)
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --file-ai-full song.mp3 kit-out   # the same on the whole song
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --sections song.mp3          # which sections the AI would process
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --separate song.mp3 drums.wav   # write the AI drum stem
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --split drums.wav parts      # write its five parts (kick, snare, toms, hi-hat, cymbals)
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --file-parts parts kit-out   # only the last step, from those parts
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --hits parts                 # list the hits found in each part
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --write-mix beat.wav         # the synthetic drums with bass and chords, for trying the AI
./build/KitnapAnalyzerTest_artefacts/Release/KitnapAnalyzerTest --compare a.wav b.wav -40     # how far apart two stems are (fails above -40 dB)
```

`KitnapLicenceTest` runs the licence logic against a pretend Polar: activating and each way it can fail (unknown key, both places taken, refunded, offline, a key for another product, expired), a free trial (3 kits counted by Polar, used up, offline, a count set back by hand, a fresh install told otherwise by Polar), the stored licence (read back, copied to another computer, edited, another store), checking once a day, 30 days offline, the clock set back, a key turned off in Polar, and deactivating. With `--live <api> <organization-id> <key>` it does the real thing (see [Licence keys](#licence-keys)). On Linux, a build with a store set needs the libcurl headers (`sudo apt install libcurl4-openssl-dev`).

On a Mac, `KITNAP_CPU_ONLY=1` runs the models on the CPU, `KITNAP_FORCE_GPU=1` on the GPU (without timing which is faster), and `KITNAP_ORT_LOG=1` shows ONNX Runtime's details (such as how much of each model Core ML takes on). CI separates and splits a few seconds of the synthetic beat both ways and checks the results match (GitHub's Mac runners have no real GPU, so there Core ML is slow and KITNAP picks the CPU by itself).

On Linux, `-DKITNAP_BUILD_SCREENSHOT=ON` also builds `KitnapScreenshot`, which renders the UI to PNGs (run it under `xvfb-run`); `KitnapScreenshot --pad-drop <song> <folder>` checks that a pad dropped on KITNAP itself isn't loaded as a song.

## Project layout

```
Source/
  analysis/DrumAnalyzer.*   finds the hits in each part, groups them, cuts out the sounds
  separation/DrumSeparator.* AI drum separation and drum split (ONNX Runtime, loaded at run time)
  engine/KitSampler.*       the 3-pad sampler (MIDI, voice handling)
  licence/Licence.*         licence keys with Polar: activate, check, deactivate, the stored activation
  ui/                       the song card/drop zone, pad tiles, credits and licence panels, the FortyVolts theme
  PluginProcessor.*         loading, background analysis, saving with the project, export
  PluginEditor.*            the window
Resources/                  fonts (Michroma, Geist, Geist Mono; SIL Open Font License) and the FortyVolts logo
tests/                      analyzer test, licence test and screenshot tool
installer/                  Windows (Inno Setup), macOS (pkg) and Linux installers
cmake/KitnapAI.cmake        downloads ONNX Runtime + models, converts the separation model, bundles the runtime
tools/export_drums.py       converts ZFTurbo's 4-stem BS-RoFormer checkpoint to ONNX (drums only)
tools/export_drumsep.py     the drum split network (MDX23C) and its ONNX export, used by training/drumsplit
training/drumsplit/         trains KITNAP's own drum split model (see its README)
```

## License note

The credits and licences of everything KITNAP uses (the AI models and their training data, ONNX Runtime, the fonts) are in `Resources/Credits.txt`: the **Credits** button in the plugin shows them, and the installers put a copy, `KITNAP-Credits.txt`, next to the AI models, with ONNX Runtime's own third-party notices (`ONNXRuntime-ThirdPartyNotices.txt`). Keep it up to date when something is added.

KITNAP is built with [JUCE](https://juce.com). JUCE is dual-licensed: AGPLv3, or a commercial JUCE licence (including a free tier for small developers). Check the current terms at juce.com before selling KITNAP or releasing it closed-source.
