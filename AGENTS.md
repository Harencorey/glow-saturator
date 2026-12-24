# Glow (Norka DSP): rules for every AI working on this repo

JUCE 8 / C++17 plug-in (AU, VST3, Standalone). All audio code is in `plugin/Source/GlowDSP.h` and the headers it includes;
`plugin/README.md` explains the design. Read it before changing sound.

## Working here
- One AI edits a branch at a time. Work on a branch and open a pull request. **Never push to `main` without Corey's OK: every push
  to `main` publishes a public installer** and replaces the "latest" download.
- Don't decompile or disassemble other companies' plug-ins, and don't copy their code, artwork or names. Published specs and
  Corey's own measurements are fine.
- Say what you measured and what you're guessing. Corey's ears decide on sound.

## Build and test (Linux or Mac)
    cd plugin && cmake -B build-linux -DCMAKE_BUILD_TYPE=Release -DGLOW_BUILD_TOOLS=ON && cmake --build build-linux && cd ..
    python3 measure/test_voices.py <GlowRender from the previous release>   # old circuits must null exactly
    python3 measure/test_dynamics.py; python3 measure/test_spectral.py; python3 measure/test_keep_lows.py; python3 measure/test_types.py; python3 measure/test_strips.py; python3 measure/test_coherence.py; python3 measure/test_switching.py; python3 measure/test_delta.py
    python3 measure/test_compat.py <GlowSession from the previous release>  # old sessions null exactly, saving again changes nothing
    python3 measure/test_hosts.py                                           # sample rates, buffer sizes, sidechain layouts, solo, bypass
    plugin/build-linux/GlowProcTest_artefacts/Release/GlowProcTest          # sessions, presets, sidechain, EQ window

(The Python tests expect the folder `/tmp/claude-0/ph` to exist, and numpy, scipy and soundfile.)

## Code Review Rules
- Anything on the audio thread must not allocate, lock, do file or UI work, or log.
- Old sessions must sound the same: never rename or remove a parameter ID or change its range. A new circuit goes behind a new
  parameter, and `upgradeLegacyValues` must give older sessions the old behaviour.
- Parameters added after v0.1.33 use version hint 2 (`kNewHint`), or higher for later releases. The added pre-sat EQ bands use 3. Never change the hint of a
  released parameter: Audio Units sort by it, and Logic automation follows that order.
- Dry and Wet must stay phase-locked and latency must never change while playing. Flag filters added to only one path
  (the spectral suppressor in `Spectral.h` is the one measured, deliberate exception).
