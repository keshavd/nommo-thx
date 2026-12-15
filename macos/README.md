# Nommo THX for Apple silicon

The package installs a menu bar app, a multichannel virtual Core Audio device, and an Audio Unit. The virtual outputs publish stereo, 5.1, and 7.1 at 48 kHz. The app taps the selected output, renders THX mode 11, and sends stereo PCM to the Nommo V2 X through Apple's USB audio driver. A private aggregate device uses the physical speakers as its clock and enables drift compensation on the tap. The app checks the USB vendor and product IDs `1532:055E` through IOKit. [Core Audio process taps](https://developer.apple.com/documentation/coreaudio/capturing-system-audio-with-core-audio-taps) · [Apple USB audio device identifiers](https://developer.apple.com/documentation/technotes/tn3190-usb-audio-device-design-considerations)

## Build and install

Build on Apple silicon with macOS 14.2 or later, Xcode, CMake, and Python 3. CMake builds against pinned versions of Apple's AudioUnitSDK and libASPL. The package includes the corresponding notices.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.2
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --build build --target nommo_pkg
```

The result is `build/NommoTHX-0.1.0-arm64.pkg`. By default the bundle code signatures are ad hoc and the package is unsigned for local testing. For a signed distribution build, set `-DNOMMO_CODESIGN_IDENTITY` to a Developer ID Application identity and export `NOMMO_INSTALLER_IDENTITY` with the Developer ID Installer identity before building the package. Notarization requires Apple Developer credentials. [Apple Developer ID](https://developer.apple.com/developer-id/)

Install the test package with macOS Installer or `sudo installer -pkg build/NommoTHX-0.1.0-arm64.pkg -target /`. Restart macOS to load the virtual audio driver. The package contains project code and the open-source dependencies' notices. Prepare the local THX assets before enabling playback.

## Prepare the generic profile locally

Use the original v3.2.6.0 x64 catalog DLL and generic JSON from the [provenance record](../evidence/sources.json). Build `thx_windows_hrtf_reference.exe` with the x64 Windows configuration, then run the asset preparation helper with that executable and the original files. On systems with a local Wine reference environment, add `--wine` with its launcher path.

```text
python analysis/prepare_generic_thx.py thx_windows_hrtf_reference.exe THXOutAPO-SSE2-v3.dll thx_spatial.conf.json prepared
```

Copy the files in `prepared` to `~/Library/Application Support/Nommo THX/` on your Mac. Open Nommo THX from Applications. Connect the speakers by USB, select an input layout in the menu bar, enable spatial audio, and grant macOS audio capture permission. The app selects the virtual output while enabled and restores the previous active outputs when disabled or quit. Enable Launch at login for background startup.

## Physical Mac acceptance

Use macOS Sound settings or Audio MIDI Setup to confirm the three virtual outputs and verify that system audio, a discrete 5.1 movie, and a discrete 7.1 source reach the physical USB speakers. Play each discrete channel and verify the channel order. Test toggling, changing the layout, disconnecting and reconnecting USB, permission denial and recovery, logout, and uninstall. The menu shows which active layout uses the generic THX profile. Validate the installed Audio Unit in a compatible host with `auval -v aufx NmTH Kshv` after local asset preparation. The automated Audio Unit test uses artificial impulse coefficients solely to exercise macOS loading and rendering in all three channel layouts.

The original Nommo-specific profile remains unavailable in the examined official downloads. Razer enables the device's THX feature through a normal Synapse installation on Windows. With the physical speakers attached to that installation, capture the endpoint effect properties, matching software component packages, and the original THX profile and presets. The software component identifier to record is `SWC\VEN_THX&PID_THXSCU_1532055E`. If present, preserve `C:\ProgramData\THX\usb\1532\055e` locally. Record the endpoint's active THX mode and a reference capture at matched levels. The generic profile results cover the catalog DSP and establish a benchmark for that device-specific validation. [Razer Nommo V2 X product documentation](https://www.razer.com/gaming-speakers/razer-nommo-v2-x) · [Reference capture procedure](../README.md)

## Uninstall

```sh
"/Applications/Nommo THX.app/Contents/Resources/uninstall.sh"
```

The command quits the app, removes its login item and settings, and requests administrator access to remove the installed payload. Restart macOS to unload the virtual audio devices. The locally prepared asset folder is user-managed.
