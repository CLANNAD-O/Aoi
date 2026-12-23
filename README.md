<h1 align="center">Aoi</h1>

<p align="center">
  <strong>蒼のひとひらを、静かに。</strong><br>
  <sub>A quiet blue layer floating gently above the frame.</sub>
</p>

<p align="center">
  <a href="LICENSE.txt"><img src="https://img.shields.io/badge/license-MIT-a6c8e8?style=flat-square" alt="License"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-23-79a9dc?style=flat-square" alt="C++23">
  <img src="https://img.shields.io/badge/platform-Windows%20x64-8db7df?style=flat-square" alt="Windows x64">
  <img src="https://img.shields.io/badge/target-Unity%20(Mono%20%2F%20IL2CPP)-a6c8e8?style=flat-square" alt="Unity Mono / IL2CPP">
  <img src="https://img.shields.io/badge/type-native%20DLL-b8d3eb?style=flat-square" alt="Native DLL">
</p>

<p align="center">
  A clean, lightweight native DirectX 11 / DirectX 12 overlay skeleton for <strong>Unity (Mono / IL2CPP)</strong> games,<br>
  made by <strong>CLANNAD-O</strong> as a minimal starting point for experiments and tools.
</p>

---

## About

Aoi compiles to a single x64 proxy DLL (`dwmapi.dll`) with a custom DirectX 11 / DirectX 12
overlay (auto-detected at runtime), Win32 input/cursor interception, unified `SafetyHook`
inline hooking (fetched via CMake `FetchContent`), and a compact internal C++ SDK that
automatically adapts at runtime to both **Mono** and **IL2CPP** Unity runtimes.
All game-specific features and assets have been stripped out so the repository
stays minimal and focused.

## What's Included

| Area | Included |
| --- | --- |
| Proxy Entry | Configurable proxy DLL export forwarding (`dwmapi.dll` / `version.dll` / `winhttp.dll`) (`src/dllmain.cpp`, `src/proxy_exports.h`) |
| Hooking | Centralized `Aoi::Hooks` manager built on upstream `SafetyHook` (`src/hooks/hook_manager.*`) |
| Graphics | Auto-detected DX11 & DX12 `Present` / `Present1` / `ResizeBuffers` overlay pipeline with multi-swapchain isolation (`src/hooks/graphics_hooks.*`) |
| Input | Cursor visibility/clip locking, Win32 / RawInput / XInput blocking, and clean config save on exit (`src/hooks/input_hooks.*`) |
| Unity Bridge | Runtime auto-detected Mono & IL2CPP bootstrap and reflection SDK (`src/sdk/unity`) |
| Overlay UI | Custom dark-theme DX11/DX12 + DirectWrite menu with CJK system font fallback, cursors, and EN / 简体中文 / RU localization |
| Settings | Menu hotkey, language selector, background dim, live debug console toggle, and config reload/save (`aoi.ini`) |
| Extension Point | Empty `InstallGameHooks()` stub in `src/hooks/game_hooks.cpp` and clean tab registry in `src/overlay/menu/menu.cpp` |

## Project Layout

```text
CMakeLists.txt                  CMake build & FetchContent (SafetyHook + Zydis)
Aoi.rc                          Version info, embedded fonts & cursor resources
src/
├── app.h / app.cpp             Lifecycle orchestrator, config & logging
├── dllmain.cpp                 dwmapi.dll proxy exports & startup thread
├── hooks/
│   ├── hook_manager.h / .cpp   Centralized SafetyHookInline install/disable registry
│   ├── game_hooks.h / .cpp     Mono / IL2CPP bootstrap & InstallGameHooks() extension point
│   ├── graphics_hooks.h / .cpp DX11 / DX12 Present, Present1, ResizeBuffers & Queue hooks
│   └── input_hooks.h / .cpp    Input, cursor, window message & exit hooks
├── overlay/
│   ├── overlay.h / .cpp        Hotkey toggle, dim layer, fonts & menu dispatch
│   └── menu/
│       ├── menu.h / .cpp       Window shell, resources & tab registration
│       ├── widgets.h / .cpp    Theme colors, panels, toggles, dropdowns, hotkeys
│       ├── localization.h      EN / 简体中文 / RU string dictionary
│       └── tabs/
│           ├── tabs.h
│           └── settings_tab.cpp
└── sdk/                        Internal DX11/DX12 GUI, core utilities & Unity (Mono / IL2CPP) SDK

resources/
├── cursors/                    Custom menu cursors
└── fonts/                      Embedded WOFF2 fonts & icon font
```

## Usage

1. Close the target Unity (Mono or IL2CPP) game.
2. Place the built `dwmapi.dll` beside the game executable.
3. Start the game; Aoi will detect the Unity backend and initialize automatically.
4. Use the configured menu hotkey (default: `` ` `` / `VK_OEM_3`) to open or close the menu.

External loaders such as BepInEx or MelonLoader may conflict with the hook system.

## Configuration

The **Settings** tab controls the menu hotkey, language (English / 简体中文 / Русский), and background dimming.
Choices are saved to `aoi.ini` beside the DLL (along with `aoi.log` for diagnostics).

To uninstall, close the game and remove `dwmapi.dll`, `aoi.ini`, and `aoi.log`.

## Building

### Requirements

- Windows 10 or later
- CMake 3.24+ and Git (for fetching `SafetyHook` / `Zydis` on first configure)
- Visual Studio C++ tools with an x64 MSVC toolset (`v143` or newer)

Build Release x64 from PowerShell (default proxy: `dwmapi.dll`; also supports `version` and `winhttp`):

```powershell
.\build.ps1 -Configuration Release -Platform x64
.\build.ps1 -Configuration Release -Platform x64 -ProxyDll version
.\build.ps1 -Configuration Release -Platform x64 -ProxyDll winhttp
```

Or invoke CMake directly:

```powershell
cmake -S . -B build/cmake -A x64 -DAOI_PROXY_DLL=dwmapi
cmake --build build/cmake --config Release --target Aoi --parallel
```

The finished DLL appears at:

```text
build\Release\bin\<proxy>.dll   # dwmapi.dll (default), version.dll, or winhttp.dll
```

Debug builds are available with `-Configuration Debug`.

## Extending Aoi

To build a feature on top of this skeleton:

1. **Add localization keys** in `src/overlay/menu/localization.h` inside `AOI_LOC_LIST(X)`.
2. **Add persisted settings** to `Aoi::App::Settings` (`src/app.h`) and register them with `Aoi::IniAddEntry(...)` in `SetupConfig()` (`src/app.cpp`).
3. **Add a menu tab**: implement `DrawMyTab()` under `src/overlay/menu/tabs/`, declare it in `tabs.h`, add the `.cpp` to `CMakeLists.txt`, and append an entry to `g_Tabs` in `src/overlay/menu/menu.cpp`.
4. **Add Unity hooks**: resolve target methods through `Aoi::Unity` and register them with `Aoi::Hooks::Install(...)` inside `Aoi::GameHooks::InstallGameHooks()` (`src/hooks/game_hooks.cpp`).

## Responsible Use

> [!WARNING]
> Injecting into or hooking an online game may violate game or platform rules.
> Only use this skeleton with software you own, offline environments, or sessions
> where every participant has agreed. You are responsible for how you use this
> project and for any consequences.

Aoi is maintained as an independent, game-agnostic overlay template. Please
do not use it to disrupt public games or someone else's experience.

## License

See [LICENSE.txt](LICENSE.txt) for the project license and third-party
component notices.
