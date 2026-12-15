# Native interoperability analysis of THX v3.2.6.0

This work uses the catalog DLL and the `generic-config-fallback-V3` schema 2 profile in the [provenance record](sources.json). The analysis addresses the exported renderer independently of APO activation. The offsets and internal calls below apply to this DLL's SHA-256 only. Ghidra 12.2 headless analysis produced the disassembly, recursive call graph, and decompiler cross-references. Its ARM64 Linux decompiler was built from the source bundled with the official release. [Ghidra 12.2](https://github.com/NationalSecurityAgency/ghidra/releases/tag/Ghidra_12.2_build)

## Win64 ABI and initialization

```cpp
void thx::Spatial::process(const float* const* input, float* const* output);
```

`process` is at RVA `0x228210`. It takes `this` in `RCX`, the input plane table in `RDX`, and the output plane table in `R8`. `frameSize()` and `samplingRate()` read the first processing node at node offsets `0x08` and `0x10`. Each plane holds one full block. Frame size `512` and rate `48000` are proven constructor arguments in the vendor's internal initialization probe at `0x29ea0`. The constructor accepts `44100` or `48000` and validates stereo output.

| `Spatial` offset | Recovered field |
| --- | --- |
| `0x00`, `0x08`, `0x10` | Begin, end, and capacity pointers for the vector of owned processing nodes |
| `0x18`, `0x19` | Listening-mode byte and upmix flag |
| `0x20`, `0x28` | Borrowed input and output emitter configurations |
| `0x30` | Borrowed `Room` |
| `0x38` | 32-bit output orientation. Zero retains plane order. Nonzero reverses the two output planes. |

Two vendor callers allocate `0x40` bytes before calling the constructor. The path overload at `0x214420` reads bytes from an input file or selects the built-in asset for an empty path, then delegates to `0x214870`. The byte overload accepts listening mode, frame size, input and output `EmitterConfiguration*`, sample rate, upmix flag, asset bytes and count, `Room&`, and `EngineSpecific&`. It initializes shared spatial, crosstalk, and width state, and can select embedded data when the asset count is zero. The VSImpl2019 constructor reads `thx_spatial.conf.json` and looks up `HRTFOverride` and `HRTFCachingEnabled`. The global configuration path is set through `Spatial::setConfigurationPath` at `0x229f20`. Initialization helpers at `0x222ea0`, `0x2227f0`, and `0x224aa0` handle spatial, crosstalk, and width tuning. The latter two resolve the profile relative to that path. The destructor at `0x21def0` destroys the owned nodes and their vector. `shutdown` at `0x22a890` tears down shared state.

The vendor probe constructs `EngineSpecific` via `0x20a480`, looks up room `0` through the exported `Room::getInstance`, and uses the internal CICP table lookup at `0x3b81c0`. CICP `2` is stereo. The probe uses CICP `12` for input and CICP `2` for output in mode `11`. It destroys the `EngineSpecific` temporary via `0x20a600`. Direct calls into `Spatial::process` occur at `0x3e573c`, `0x3e5870`, and `0x3f15a3`. This identifies a testable class ABI without a COM property store or USB device in the argument list. The caller-level entitlement and the complete Nommo endpoint signal path still require verification.

## Processing graph and DSP

The `process` direct-flow trace contains 236 functions, 821 internal call or tail-jump edges, 99 import edges, and 19 unresolved edges. Adding the constructor, lifecycle, concrete stage roots, and vendor callers gives 1,603 functions and 275 unresolved edges. These counts include C++ runtime and diagnostics. They measure statically reachable instructions, including branches that the generic profile might never take. The [graph auditor](../analysis/graph_audit.py) lists every unresolved site and imported symbol in the generated traces.

| `process` call RVAs | Recovered dispatch |
| --- | --- |
| `0x22826a`, `0x2287b7`, `0x228802` | Emitter virtual slot `+0x08`. The `CICP` and base emitter vtables resolve to `0x3ba4a0`, which returns the channel vector at emitter offset `0x20`. Each descriptor is 32 bytes. Other subclasses require separate validation. |
| `0x228724` | Node virtual slot `+0x08`. Vendor constructors and MSVC RTTI resolve the candidates below. The node's block counter at `+0x28` increments before dispatch. |

The graph uses planar float32 PCM, 24-byte vector descriptors with begin/end/capacity, and persistent per-node state. Stages create temporary vectors. The top-level function copies the final stereo planes using the device-orientation map. Head rotation has a separate setter that dispatches at node vtable slot `+0x10`. Windows heap calls, C++ stream logging, locale, synchronization and file access are reachable through the surrounding library. The three direct renderer callers and the filter arithmetic provide evidence for isolating the core from the APO. Service independence and initialization behavior require loaded-DLL tests. A native real-time backend will need to allocate its stage buffers before rendering.

| Listening mode value | Resolved graph construction |
| --- | --- |
| `10` | Crosstalk v9 via adapter `0x2281c0` and processing body `0x23cb80`. The constructor can select its own passthrough node when tuning is unavailable. |
| `11` | VSImpl2019 via constructor `0x218f90` and processing body `0x2289f0`. Its constructor can create `Upmix2p0_5p1` and initializes HRTF-related state. |
| `12` | Crosstalk v11 via adapter `0x2281b0` and processing body `0x23c440`. A fallback branch exists when tuning is unavailable. |
| `13` | Width expansion via adapter `0x2281d0` and processing body `0x241020`. |
| `14`, `15` | Width expansion followed by v11 or v9 crosstalk, respectively, when the corresponding crosstalk configuration is available. |

**Width expansion.** The processing path converts both input planes to double. It phase-filters each low-pass result with its respective branch. It then forms the sum and difference of the high-pass results and runs each through two independent three-section phase branches. It adds the scaled phase sum and difference on the left and scaled phase sum minus difference on the right, then adds the corresponding low-pass result. The constructor copies the configured banks and initializes four phase-processing objects at `0x80`, `0xc0`, `0x100`, and `0x140`, with attenuation magnitude at `0x180` and rate at `0x188`. Its phase constructor at `0x23f130` requires 48 kHz. The section routine at `0x3ba8e0` uses direct form II with double precision and two feedback delays. The section wrapper also handles gain and bypass or threshold checks. The native port reads the generic LPF and HPF coefficients and the two locally sourced phase banks. PCM accuracy is measured below.

**Crosstalk.** Both modes derive attenuation in float32 before promoting to double and round delay seconds times sample rate to an integer delay `D`. The v9 forward path applies one `filter1` cascade and delays by `D`. The v11 path applies the attenuation and `filter1` cascade twice, delays by `2D`, and negates the forward term. Both add the direct input and the opposite channel's prior feedback to the forward term. They compute feedback from the double-precision output using the attenuation, one `filter1` cascade, a `D - 1` delay, and a sign inversion. The delay and section states initialize at zero. The constructor also clones `filter2` into separate slots. The observed v9, v11 and shared feedback processing paths consume the `filter1` slots. The generic v9 `filter1` contains two sections and the v11 entry contains one.

**VSImpl2019.** The constructor loads embedded or overridden HRTF data and caches parsed objects. Renderer initialization goes through `0x247cb0` and `0x243a20`. Per-block dispatch through `0x2481a0` marshals pose and per-emitter parameters for up to 32 input slots and calls `0x245240`. That routine updates per-source state with `0x260010` and `0x25e820`, calls `0x25c4d0` with the selected source and filter state, and accumulates the rendered blocks into stereo.

The [header inspector](../analysis/inspect_hrtf.py) identifies the embedded `TFBCwdz1` container at `0x61c9e0`. It is 1,112,697 bytes with entries for 44.1 and 48 kHz. The original asset loader at `0x247ec0` returned 836 directional entries and 256 taps for each rate. Its inner parser at `0x259da0` recognizes the `HRTFwdz2` payload after unpacking. The inspection code reports directory metadata. The original DLL supplied the parsed dimensions through its normal loader.

The binary includes FFTW 3.3.8 single-precision planner strings. Plans created by `0x261a80` use `2 × block_frames` interleaved complex bins and forward and inverse signs `-1` and `+1`. `0x260010` reads from a circular input buffer and writes forward transforms into a spectrum history. `0x25c4d0` accumulates spectra with a conjugated complex product at `0x24b930`, runs inverse transforms, and selects the second half of the result with `1/N` scaling. It also interpolates between rendered filter states. The cached branch’s interpolation, source geometry, filter selection and history initialization are covered by the PCM probes. The uncached delay path remains open. FFTW's commercial and GPL licensing options are distinct. [FFTW complex DFT conventions](https://www.fftw.org/doc/Complex-DFTs.html) · [FFTW licensing FAQ](https://www.fftw.org/faq/section1.html)

The initialized VSImpl2019 node stores its renderer at node offset `0x38`. In the generic CICP 12 run, the renderer's block and rate fields at `0x0c` and `0x10` reported `512` and `48000`. Its source state table at `0x30` held a first source with a 16-entry history field at offset `0x24` and one active cached filter partition at `0x28`. The aggregate source at renderer offset `0x50` uses the separate room path and reported a history depth of 376. Differential tests now cover the complete cached path, including the original room cache's scheduling. Room partition preparation still runs in the original DLL during local asset export. [Direct-source tests](vsimpl-direct.md) · [Cached renderer](vsimpl-cached.md)

The vendor emitter tables returned `L R C LFE Ls Rs` for CICP 6 and `L R C LFE Ls Rs Lsr Rsr` for CICP 12. The original reference launcher reorders the two surround pairs when converting a WAVE `0x63f` stream to CICP 12. Apple's `AudioUnit_7_1` layout already uses the recovered THX order. Mode 11 produced stereo captures from both the 5.1 and 7.1 fixtures. The 7.1 capture contains 432,000 frames. A second 7.1 capture set the original quaternion at block 90 and matched the first capture through the pose change. The first PCM difference occurred at frame 71,680, in the block containing the next impulse. [Microsoft WAVE channel masks](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/channel-mask) · [Apple Audio Unit 7.1 channel order](https://developer.apple.com/documentation/coreaudiotypes/kaudiochannellayouttag_audiounit_7_1)

**Profile inventory.** Width expansion contains two LPF and two HPF sections. The generic headphone and speaker chains also contain DC removal, EQ and dynamics, including 31-band FastEqualizer definitions and a 31-by-61 matrix. The speaker chain contains two `SpkPrePro` sections. The active stage order and values for stages outside the recovered core remain unverified. The portable interface accepts the original JSON as bytes plus named assets and optional USB identifiers. The profile's numeric tables and built-in HRTF assets stay in the vendor files. A Nommo-specific profile can use the same interface when available.

## Native code and measured results

The [C++20 section](../native/biquad.cpp) implements the direct-form-II recurrence with explicit operation order and a two-lane ARM64 NEON path. The [Unicorn test](../analysis/biquad_reference.py) runs the unmodified original section at `0x3ba8e0` and compares filter output and both feedback delays. All 9,216 stereo frames across nine section pairs matched bit for bit on Linux ARM64.

The [native width expansion](../native/width_expansion.cpp) and [native crosstalk stages](../native/crosstalk.cpp) reproduced all three original speaker-mode captures for silence, per-channel impulses, and level-and-state probes. This covered 336,000 stereo frames per mode at 48 kHz and 512 frames per call. The original and native WAV files were byte-identical for modes 13, 14, and 15. [Capture hashes](native-parity.json) identify the validated WAV files. The checked-in source contains no shipped coefficient tables. [Local tuning preparation](../analysis/width_reference.py) reads the original JSON and the phase tables at version-specific RVAs `0x5307c0` and `0x530850`. The [native factory](../native/speaker_profile.hpp) accepts the prepared `speaker-tuning` asset through `ProfileSource`. Its render path uses C++ and NEON across independent filter lanes.

The [native VSImpl2019 spectrum operation](../native/spectrum.cpp) matched `0x24b930` bit for bit in 30 cases using the original SSE2 instructions as the reference. This verifies the complex accumulation operation used inside convolution. A separate probe executed the unmodified DLL's 1,024-bin forward and inverse FFT plans. Linux ARM64 FFTW differed from that capture by at most `3.815e-6` in either direction. The [Accelerate adapter](../native/accelerate_dft.cpp) uses the corresponding unnormalized complex transform contract and preallocates split-complex buffers. Its numerical comparison against the original plans awaits a Mac. [Apple complex DFT normalization](https://developer.apple.com/library/archive/documentation/Performance/Conceptual/vDSP_Programming_Guide/USingDFTFunctions/USingDFTFunctions.html)

The [fixed-block bridge](../native/render_bridge.hpp) feeds an initialized `SpatialCore` at its configured block size and buffers one engine block of latency. It preallocates buffers and propagates render failures. The [Core Audio entry point](../native/core_audio.cpp) checks noninterleaved float32 plane sizes and forwards an `AudioBufferList`. The verified speaker modes can supply the core behind that bridge. In an `AUAudioUnit`, allocate the pull buffers and bridge in `allocateRenderResources`, disable in-place rendering, and call the bridge from `internalRenderBlock` after pulling input. Report the bridge's latency plus any measured engine latency. The bridge has been built and regression-tested on Linux ARM64. The Apple-specific code still needs a macOS SDK build, AUv3 packaging, and host validation. [Apple AUAudioUnit](https://developer.apple.com/documentation/audiotoolbox/auaudiounit) · [Apple AUInternalRenderBlock](https://developer.apple.com/documentation/audiotoolbox/auinternalrenderblock)

## Reproducing the analysis and PCM tests

The first headless run imports and analyzes the DLL. The later run traces both lifecycle and recovered concrete stage targets. Use a JDK and the decompiler executable appropriate for the analysis host. The graph and decompiler output stay in the local `artifacts/` directory.

```sh
mkdir -p artifacts/ghidra/project
"$GHIDRA_HOME/support/analyzeHeadless" artifacts/ghidra/project V326 \
  -import artifacts/extracted/catalog-326/THXOutAPO-SSE2-v3.dll

"$GHIDRA_HOME/support/analyzeHeadless" artifacts/ghidra/project V326 \
  -process THXOutAPO-SSE2-v3.dll -noanalysis -scriptPath analysis \
  -postScript TraceSpatial.java artifacts/ghidra/native-trace \
    0x228210 0x214420 0x214870 0x21def0 0x2270e0 0x2270f0 0x29d90 0x29db0 \
    0x29e30 0x229f10 0x229f20 0x22a6b0 0x22a720 0x22a840 0x22a890 0x29e40 \
    0x2281b0 0x2281c0 0x2281d0 0x218f90 0x2227f0 0x224aa0 0x3ba4a0 \
    0x225b70 0x225c60 0x225cc0 0x23c440 0x23cb80 0x2289f0 0x23f5d0 0x240d00 \
    0x2281e0 0x29ea0 0x3e48d0 0x3f0410 0x3e4cc0 0x3f0870 0x22d4f0 0x22d990 0x222ea0 \
    0x243a20 0x245240 0x247cb0 0x2481a0 0x23edb0 0x23f130 0x242400 \
    0x22b910 0x22be20 0x22c8c0 0x22cee0 0x235500 0x23ea40

python3 analysis/graph_audit.py artifacts/ghidra/native-trace/call-graph.json \
  > artifacts/ghidra/unresolved-and-imports.json

cmake -S . -B artifacts/native-build -DCMAKE_BUILD_TYPE=Release
cmake --build artifacts/native-build
ctest --test-dir artifacts/native-build --output-on-failure

profile=artifacts/extracted/catalog-326-config/thx_spatial.conf.json
dll=artifacts/extracted/catalog-326/THXOutAPO-SSE2-v3.dll
python3 analysis/pcm_reference.py fixtures "$profile" artifacts/stereo-probes --channels 2
# Run these against the local library with pefile and unicorn installed.
python3 analysis/biquad_reference.py "$dll" "$profile" artifacts/native-build/biquad_probe
python3 analysis/spectrum_reference.py "$dll" artifacts/native-build/spectrum_probe
python3 analysis/inspect_hrtf.py "$dll"
```

The PCM harness writes 48 kHz IEEE float WAV probes and records the profile's SHA-256. It checks channel masks and frame counts and measures peak and RMS differences per channel. The fixture format was verified with `ffprobe`. The comparator accepted identical captures and rejected an injected sample error. The [Win64 executable](../analysis/windows_reference.c) uses normal DLL loading and genuine emitter and room lookup. Its [Python launcher](../analysis/windows_reference.py) checks the DLL hash, maps the WAV format to CICP 2, 6, or 12, and exchanges PCM through temporary files. The executable calls the constructor and exported process, zero-pads the final fixed block, and returns the same number of stereo frames. For mode 11 it can call the original quaternion setter at a specified block. Use one fresh process per profile, mode and capture.

The reference used Debian Wine 8.0, Box64 0.4.5 at `4a7c358a76b7cd5996f7d3597dc1b7f48ad38ec7`, and a MinGW-w64 x64 build of the reference executable on Linux ARM64. The DLL loader and file traces confirmed that Wine loaded the original vendor PE and opened the supplied generic JSON. The test exercised modes 11, 13, 14 and 15 without APO registration, a THX service, or device hardware. Wine's compatibility environment supplied its own standard dependencies, including `zlib1.dll` from the Debian MinGW package. The native C++ renders ran outside Wine.

```powershell
$profile = 'artifacts/extracted/catalog-326-config/thx_spatial.conf.json'
$dll = 'artifacts/extracted/catalog-326/THXOutAPO-SSE2-v3.dll'
cl /O2 /Fe:thx-reference.exe analysis/windows_reference.c
py analysis/windows_reference.py thx-reference.exe $dll $profile channel-impulses.wav thx-reference.wav --mode 13 --block 512
```

```sh
# Use Python with pefile installed. Choose the same mode and block as the reference capture.
python3 analysis/width_reference.py artifacts/native-build/width_probe "$dll" "$profile" \
  channel-impulses.wav native.wav --mode 13 --block 512 \
  --tuning-output artifacts/mode13-speaker-tuning.bin
python3 analysis/pcm_reference.py compare "$profile" thx-reference.wav native.wav --absolute 0 --rms 0
```

The local `artifacts/native-probes/vsimpl2019-complex-dft-reference.bin` holds three arrays of 2,048 little-endian float32 values. They contain the complex input, the original forward bins, and the original inverse bins. When built with the macOS SDK, `accelerate_dft_probe` accepts this artifact and an explicit peak error tolerance for comparison.

## Unresolved behavior and acceptance

The full graph's unresolved addresses are in the generated audit, including the process loop's emitter and stage sites, the VSImpl2019 emitter getter calls at `0x228d1f` and `0x229b10`, and the indirect FFTW plan dispatch at `0x261a7a`. The emitter calls use the recovered slot `+0x08`. The native cached mode 11 path covers the generic original room, direct routing and pose changes. Arbitrary room preparation, live room correction, the uncached path, upmix and 44.1 kHz remain open. Hardware is unnecessary for generic offline comparison. Device-specific playback requires validation on a Mac with the Nommo profile.

Completion requires matching full-block PCM from the original engine under the same profile, mode, assets and state initialization, followed by macOS validation with the Nommo profile. Wine and Unicorn are reference tools only. The ordinary vendor loader and any applicable entitlement checks stay in place. The repository contains ABI observations and independently written interoperability code. Translation and distribution of additional proprietary processing or shipped assets depend on the applicable authorization and law. [Razer end-user license](https://www.razer.com/legal/razer-end-user-license-agreement) · [Copyright Act, section 30.61](https://laws-lois.justice.gc.ca/eng/acts/C-42/section-30.61.html?wbdisable=true)
