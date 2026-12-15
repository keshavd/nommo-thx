# VSImpl2019 cached HRTF direct source

The generic mode 11 profile at 48 kHz and a 512-frame block selects the cached frequency-domain branch for individual input sources. The branch has one filter partition and a 1,024-bin complex transform. The renderer also evaluates an aggregate room source. The offsets here refer to the [catalog v3.2.6.0 binary](sources.json).

## Recovered and verified

| Original function | Recovered behavior |
| --- | --- |
| `0x253ce0`, `0x24b070` | Convert listener-relative XYZ to the vendor azimuth and elevation convention. Locate the candidate cell on the 360-by-180 grid and select the smallest distance from its candidates. The loaded HRTF has six candidates per cell. The two azimuth components of the distance calculation use divisors of 180 and 180.8, respectively. Candidates are visited in stored order. |
| `0x25b130` | Prepare cached filter spectra. Each complex input holds the left ear in its real lane and the right ear in its imaginary lane. The filter taps are reversed within each partition. The first half of the transform input is zero. The second half contains that partition with zero padding if needed. |
| `0x260010`, `0x25e820` | Stage the source block and the previous block in the forward transform input and update direct-source state. |
| `0x25c4d0`, cached branch | Multiply the source spectrum by the conjugated filter spectrum, take the inverse transform, and emit the second half with `1/N` scaling. The right ear takes the negated imaginary lane. When a fade is active, evaluate the old and new filter spectra against the same input spectrum, then ramp the results with their respective gains. The initial block uses the new filter directly. |

The [native cached HRTF stage](../native/hrtf.cpp) owns the input overlap and previous filter state. It reuses the [NEON spectrum operation](../native/spectrum.cpp). A forward and inverse transform plan are injected when the source is created. The test uses single-precision FFTW on Linux and the project’s Accelerate adapter on macOS. FFTW is linked only into the Linux comparison executable. The source allocates its working storage before rendering and supports input aliasing one of the two separate output planes.

The [reference executable](../analysis/windows_hrtf_reference.c) constructs the original Spatial engine and reads the HRTF directory and cache through the initialized mode 11 object. It calls the original direct-source methods with controlled positions, signal blocks, gains and fade lengths. It uses the vendor asset loader and writes its fixtures to the local ignored `artifacts/` directory.

| Comparison on Linux ARM64 | Result |
| --- | --- |
| Direction queries against the DLL | 2,000 out of 2,000 matched, including the Cartesian axes and zero vector |
| Prepared spectra for all 836 original directions | Maximum absolute error `4.76837e-7` and RMS error `3.88446e-8` |
| Direct PCM across 24 blocks and 12,288 stereo frames | Maximum absolute error `5.96046e-8` and RMS error `6.88158e-9` |

The direct probes cover indexed position changes, gain changes, and fades of zero, one, partial and full blocks. The test executes the native direction selector, rebuilds all filter spectra from the original taps, and uses those native spectra for PCM rendering. macOS execution of the comparison remains unverified.

## Aggregate room path

The direct stage has one active partition for this profile. The aggregate room source uses `0x24d540` to prepare room-dependent filters and has a 376-slot spectrum history. Its branch uses `0x248cb0` and `0x248370` to evaluate reflected paths and accumulate delayed contributions. The room path’s per-block coefficient generation and history scheduling remain open.

In a 12-block CICP 12 run with noise only in the front-left lane and a pose change at block five, the original full stereo PCM was reconstructed byte for byte from the original aggregate room output plus the original direct-source contribution scaled by `0.7079457640647888` in float32. This describes that probe’s mixing and isolates the room branch for further testing. Applying a single room transfer inferred from block zero to the newest spectrum in subsequent blocks did not reproduce the aggregate result, including blocks before the pose change. A complete native mode 11 implementation still needs the room filter builder, its partition scheduling, and whole-mode pose and channel routing verification.

## Run the differential probe

Check the vendor DLL digest with `analysis/inspect_hrtf.py`. Build the Win64 executable for x64 with MSVC or MinGW and pass the directory that contains `thx_spatial.conf.json`. Run it on Windows or under the reference Wine setup. The recorded tests used the same unmodified DLL and generic profile described in the [original reference](native-spatial.md).

```powershell
cl /O2 /Fe:thx-windows-hrtf-reference.exe analysis/windows_hrtf_reference.c
.\thx-windows-hrtf-reference.exe $dll $profileDirectory directions.bin filters.bin direct.bin
```

```sh
cmake --build artifacts/native-build --target hrtf_probe
artifacts/native-build/hrtf_probe directions.bin filters.bin direct.bin 8e-7 1e-7
```

The local fixtures are in `artifacts/vsimpl-profile/`. The trailing arguments set the spectrum and PCM peak-error limits. The Linux test target is available when single-precision FFTW is installed. On macOS, it uses the Accelerate adapter and accepts the same original fixture files. The fixtures contain material prepared from the vendor HRTF asset and stay outside the repository's tracked files.
