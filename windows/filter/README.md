# PhoneCam DirectShow filter

The virtual camera "PhoneCam". A fork of [tshino/softcam](https://github.com/tshino/softcam)
(MIT, commit `a483180`, see `LICENSE-softcam`) with the DirectShow base classes in `baseclasses/`
from Microsoft's Windows-classic-samples (MIT), unchanged.

What changed from softcam:
- New CLSID and name "PhoneCam"; shared objects are named `PhoneCam/NamedMutex` and `PhoneCam/SharedMemory`.
- The camera exists whether or not the tray app runs. Without a live source it shows a built-in
  "PhoneCam - NO SOURCE" picture (drawn without GDI, so it also works in sandboxed processes).
  Frames older than 1 second count as "no source".
- Format: the tray app's configured size and fps (from shared memory) is offered first, then a few
  standard sizes; the filter scales (nearest neighbour, letterboxed) when the app picks another size.
  Default without the tray app: 1280x720 at 30 fps.
- A frame is delivered as soon as it arrives; the last one is repeated if the source is late.
- The shared objects get an open security descriptor (Everyone, app containers, low integrity) so
  sandboxed camera hosts can read them.
- The filter lets go of the shared memory when the sender closes or dies, so the tray app can restart.
- The softcam sender DLL exports are gone; the tray app links the sender code directly
  (`src/sender`, `src/shared`).
- Pixel helpers (flip/pad/letterbox, the no-source picture) live in `windows/core` and are unit tested.

Build (x64 and x86, no vcpkg needed):

    cmake -S windows/filter -B build/filter-x64 -A x64 && cmake --build build/filter-x64 --config Release
    cmake -S windows/filter -B build/filter-x86 -A Win32 && cmake --build build/filter-x86 --config Release

Install with `register.cmd` (asks for administrator rights), remove with `unregister.cmd`.
Do not copy code from GPL projects (OBS, akvirtualcamera, DroidCam).
