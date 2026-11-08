# libobs Integration Notes

This project uses `LibObsRecorderEngine` by default and dynamically loads OBS runtime APIs from an installed OBS distribution.

## Runtime setup

1. Locate OBS root (`BEAN_OBS_ROOT` or `C:\Program Files\obs-studio`).
2. Load `obs.dll` from `bin/64bit`.
3. Register/load plugin modules from:
   - `obs-plugins/64bit`
   - `data/obs-plugins/%module%`
4. Initialize core/video/audio:
   - `obs_startup`
   - `obs_reset_video`
   - `obs_reset_audio`
5. Build recording graph:
   - `game_capture` source
   - `wasapi_output_capture` source
   - scene + output channel assignment
   - `ffmpeg_muxer` output
   - `obs_x264` + `ffmpeg_aac` encoders

## CMake switch

- `BEAN_ENABLE_LIBOBS` (default **ON**) selects the recorder engine wired into the app:
  - **ON** → `LibObsRecorderEngine`
  - **OFF** → `MockRecorderEngine` (useful for CI hosts without OBS)
- Both engines are always compiled into `bean_core`. Unit tests construct `MockRecorderEngine` directly.
- Runtime dependency for the libobs path is an installed OBS distribution with compatible binaries/plugins.

## Safety behavior

If OBS runtime cannot be located/initialized, `LibObsRecorderEngine` returns clear status errors and recording does not start.

## Ownership and compatibility

The recording executor owns engine calls. `ObsRuntime.cpp` loads and checks the required exports, `ObsCapture.cpp` creates sources/composition, and `ObsOutput.cpp` handles encoders and output lifecycle. `ObsApi.h` isolates the dynamic API declarations; `ObsInternals` owns shared helpers and the existing ABI structures.

Compatibility is checked by required capabilities/exports and successful module initialization, rather than accepting an unverified version range. OBS distributions must include the matching plugins and muxer helper. No hardware/runtime version matrix is claimed by the headless tests; check the installed distribution with the manual smoke checklist when upgrading OBS.

Output stop signals carry errors into the orchestrator. The callback binds the exported `calldata_get_data` primitive: `calldata_get_int` is an inline helper in the [official OBS header](https://github.com/obsproject/obs-studio/blob/master/libobs/callback/calldata.h), rather than a DLL export. Signals are disconnected before output release. Capture and output remain owned until teardown/finalization completes.

Normal stop waits up to 10 seconds for the output stop signal before publishing completion. If that expires, Bean requests `obs_output_force_stop` and waits another 5 seconds. A timeout or nonzero stop code is reported as a backend failure, rather than a successful recording. These limits do not bound a hang inside an OBS API call itself.
