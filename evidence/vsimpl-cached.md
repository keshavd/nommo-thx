# THX mode 11 cached renderer

The native renderer reproduces the `thx::Spatial::process` mode 11 path for the catalog v3.2.6.0 engine, `generic-config-fallback-V3`, and `Room::getInstance(0)`. The measured profile uses 48 kHz, 512-frame blocks, a stereo output, and either stereo, 5.1, or 7.1 input. It initializes with upmix disabled and the built-in HRTF. [Original DLL and profile provenance](sources.json) · [Native class and initialization analysis](native-spatial.md)

## Processing and state

| Original function or field | Recovered behavior |
| --- | --- |
| `0x2481a0`, node `+0x4c` | Read the CICP emitter table and marshal gain and XYZ position per source. The room input is the sum of the input planes weighted by these gains in channel order. |
| `0x22a720`, `0x245240` | Convert quaternion to the original yaw and pitch values, then apply the listener transform to each emitter. The quaternion entry point uses yaw in the first and third angle slots. Direct filter selection updates on the next processing block. |
| `0x25e820`, room state `+0x200` and `+0x288` | Read the prepared room spectra and active lag mask. The generic profile uses 72 partitions at lags 71 through 0 in a 376-entry ring of input spectra. Compute the newest spectrum from the previous and current weighted mono blocks. |
| `0x25c4d0`, `0x24b930` | Visit the active lags oldest first and multiply each history spectrum by the conjugate of its prepared filter. Sum in float32. Invert the complex transform, scale by `1/1024`, and read the latter 512 samples. The real lane is left and the negated imaginary lane is right. Both room gains are one for this profile. |
| `0x245240` | Start the stereo output with the room block. Add the direct-source HRTF output in channel order with the original emitter gains. |

In a 12-block room trace with a pose change at block five, the prepared spectra were stable and the live correction left the accumulated spectrum unchanged. Replaying the partition order against the captured input spectra reproduced the original room spectrum and room PCM byte for byte with the original transform. The [native engine](../native/vsimpl.cpp) uses the same scheduling and the project's ARM64 NEON complex multiplication. It prepares direct filter spectra from the original taps and allocates transforms and history before rendering. [Direct-source analysis](vsimpl-direct.md)

The [Win64 asset exporter](../analysis/windows_hrtf_reference.c) starts the original DLL through its class API and reads the resulting room cache, geometry, and gains. Arbitrary-room filter generation at `0x24d540`, the live correction path through `0x248cb0` and `0x248370`, uncached processing, upmix, and 44.1 kHz remain open. The exporter checks the original runtime flags and requires the live correction to leave the spectrum unchanged on its check block. The native renderer operates entirely on locally prepared assets. Keep the DLL, vendor profile, and prepared tables in local storage.

## Original DLL versus native ARM64

The reference used the original Windows DLL under Wine. The candidate rendered outside Wine on Linux ARM64. Peak and RMS errors are the larger value of the two output channels. Comparisons preserve the original frame alignment and output length.

| Input and pose | Stereo output frames | Peak absolute error | RMS error |
| --- | ---: | ---: | ---: |
| Stereo impulses, fixed pose | 144,000 | `7.45e-9` | `8.23e-11` |
| 5.1 impulses, fixed pose | 336,000 | `1.58e-8` | `7.90e-11` |
| 7.1 impulses, fixed pose | 432,000 | `7.92e-9` | `6.90e-11` |
| 7.1 impulses, 45-degree Z-axis rotation at block 90 | 432,000 | `1.49e-8` | `6.70e-11` |
| Stereo level-and-state, mixed-axis quaternion at block 25 | 144,000 | `1.49e-7` | `1.17e-8` |
| Concurrent 7.1 noise, mixed-axis quaternion at block 25 | 160,027 | `4.47e-8` | `6.89e-9` |

The concurrent probe uses independent seeded noise in each channel, a silent tail, and a partial final block. The mixed-axis quaternion is `(0.1, 0.2, 0.3, 0.9273618495495703)` in XYZW order.

## Reproduce with local assets

Use the original v3.2.6.0 DLL verified by `analysis/inspect_hrtf.py` and the generic JSON identified in the provenance record. With the checked DLL and JSON, run the asset exporter on Windows, supplying the directory containing `thx_spatial.conf.json`. The optional Wine setup in the [reference procedure](native-spatial.md) can run the original executable for comparison.

```powershell
cl /O2 /Fe:thx-windows-hrtf-reference.exe analysis/windows_hrtf_reference.c
New-Item -ItemType Directory -Force artifacts/vsimpl-profile
.\thx-windows-hrtf-reference.exe $dll $profileDirectory artifacts/vsimpl-profile/directions.bin artifacts/vsimpl-profile/filters.bin artifacts/vsimpl-profile/direct.bin
foreach ($cicp in 2, 6, 12) {
    .\thx-windows-hrtf-reference.exe $dll $profileDirectory "artifacts/vsimpl-profile/room-$cicp.bin" $cicp
}
```

Copy the resulting files to the same local directory on the native test host. Prepare the CICP 12 impulse fixture and capture it through the [original Win64 launcher](../analysis/windows_reference.py) with `--mode 11 --pose-block 90 --quaternion 0 0 .3826834323650898 .9238795325112867`. Then compare the captures.

```sh
cmake -S . -B artifacts/native-build -DCMAKE_BUILD_TYPE=Release
cmake --build artifacts/native-build --target hrtf_probe
python3 analysis/pcm_reference.py fixtures "$profile" artifacts/probes-7-1 --channels 8
python3 analysis/vsimpl_reference.py artifacts/native-build/hrtf_probe artifacts/vsimpl-profile \
  artifacts/probes-7-1/channel-impulses.wav native-7-1.wav \
  --pose-block 90 --quaternion 0 0 .3826834323650898 .9238795325112867
python3 analysis/pcm_reference.py compare "$profile" original-7-1.wav native-7-1.wav \
  --absolute 2e-7 --rms 2e-8
```

The [macOS factory](../native/vsimpl_accelerate.hpp) owns the forward and inverse Accelerate transform plans and returns a `SpatialCore` for the [Core Audio bridge](../native/core_audio.hpp). Supply the three named assets in `ProfileSource` in the layout used by the native probe. Select the CICP channel order and supply noninterleaved float32 planes. The macOS SDK build, Accelerate parity test, Audio Unit component packaging, host playback, and Nommo-specific profile remain to be verified.
