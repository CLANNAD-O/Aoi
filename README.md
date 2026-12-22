<h1 align="center">Nagisa</h1>

<p align="center">
  <strong>ひかりの欠片を、ひとつ。</strong><br>
  <sub>Beyond the quiet hillside, a small light waits to be found.</sub>
</p>

<p align="center">
  <a href="https://github.com/CLANNAD-O/Nagisa/releases/latest"><img src="https://img.shields.io/github/v/release/CLANNAD-O/Nagisa?style=flat-square&color=79a9dc" alt="Latest release"></a>
  <a href="https://github.com/CLANNAD-O/Nagisa/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/CLANNAD-O/Nagisa/build.yml?branch=master&style=flat-square&label=build&color=8db7df" alt="Build status"></a>
  <a href="https://github.com/CLANNAD-O/Nagisa/blob/master/LICENSE.txt"><img src="https://img.shields.io/github/license/CLANNAD-O/Nagisa?style=flat-square&color=a6c8e8" alt="License"></a>
  <br>
  <img src="https://img.shields.io/badge/C%2B%2B-23-79a9dc?style=flat-square" alt="C++23">
  <img src="https://img.shields.io/badge/platform-Windows%20x64-8db7df?style=flat-square" alt="Windows x64">
  <img src="https://img.shields.io/badge/target-Unity%20(Mono)-a6c8e8?style=flat-square" alt="Unity Mono">
  <img src="https://img.shields.io/badge/type-native%20DLL-b8d3eb?style=flat-square" alt="Native DLL">
  <a href="https://github.com/CLANNAD-O/Nagisa/releases"><img src="https://img.shields.io/github/downloads/CLANNAD-O/Nagisa/total?style=flat-square&label=downloads&color=92bce2" alt="Downloads"></a>
</p>

<p align="center">
  A clean, lightweight native DirectX 11 overlay skeleton for <strong>Unity (Mono)</strong> games,<br>
  made by <strong>CLANNAD-O</strong> as a minimal starting point for experiments and tools.
</p>

---

## この町について · About

Some tools begin with a grand purpose. This one began with a small wish: keep a
clean, standalone native DLL skeleton that is easy to understand, easy to build,
and easy to extend for your own Unity (Mono) projects.

Nagisa compiles to a single x64 proxy DLL (`dwmapi.dll`) with a custom DirectX 11
overlay, Win32 input/cursor interception, unified `SafetyHook` inline hooking,
and a compact C++ SDK for talking to the Unity (Mono) runtime. All game-specific
features and assets have been stripped out so the repository stays minimal and
focused.

## 小さな光 · What's Included

| Area | Included |
| --- | --- |
| Proxy Entry | `dwmapi.dll` export forwarding to the system library (`src/dllmain.cpp`) |
| Hooking | Unified `SafetyHookInline` setup for Win32, DXGI, and Unity hooks |
| Graphics | D3D11 `Present` / `ResizeBuffers` overlay pipeline (`src/hooks/graphics_hooks.cpp`) |
| Input | Cursor visibility/clip locking, message blocking, and clean config save on exit (`src/hooks/win_hooks.cpp`) |
| Unity Bridge | Mono runtime bootstrap & reflection SDK (`third_party/haxsdk/unity`) |
| Overlay UI | Custom dark-theme DX11/DirectWrite menu, widgets, fonts, cursors, and EN/RU localization |
| Settings | Console toggle, menu hotkey, language selector, background dim, persisted to `haxsdk.ini` |
| Extension Point | Empty `HookGameFuncs()` stub in `src/hooks/game_hooks.cpp` and clean tab registry in `src/overlay/menu/menu.cpp` |

## 構造 · Project Layout

```text
src/
├── cheat.h / cheat.cpp         Core lifecycle, config, logging, polling helpers
├── dllmain.cpp                 dwmapi.dll proxy exports & startup thread
├── hooks/
│   ├── game_hooks.cpp          Mono bootstrap & HookGameFuncs() extension point
│   ├── graphics_hooks.cpp      D3D11 Present / ResizeBuffers hooks (SafetyHook)
│   └── win_hooks.cpp           Input, cursor, window message & exit hooks
└── overlay/
    ├── overlay.h / overlay.cpp Hotkey toggle, dim layer & menu dispatch
    └── menu/
        ├── menu.h / menu.cpp   Window shell, fonts, cursors & tab registration
        ├── widgets.h / .cpp    Theme colors, panels, toggles, dropdowns, hotkeys
        ├── localization.h      EN / RU string dictionary
        └── tabs/
            ├── tabs.h
            └── settings_tab.cpp

resources/
├── cursors/                    Custom menu cursors
└── fonts/                      Embedded WOFF2 fonts & icon font

third_party/
├── haxsdk/                     DX11 GUI backend, utilities & Unity (Mono) SDK
└── safetyhook/                 SafetyHook + Zydis
```

## はじまりの場所 · Usage

1. Close the target Unity (Mono) game.
2. Place the built `dwmapi.dll` beside the game executable.
3. Start the game; the overlay will wait for the Unity runtime and initialize automatically.
4. Use the configured menu hotkey (default: `` ` `` / `VK_OEM_3`) to open or close the menu.

External loaders such as BepInEx or MelonLoader may conflict with the hook system.

## 記憶のかけら · Configuration

The **Settings** tab controls the menu hotkey, language, and background dimming.
Choices are saved to `haxsdk.ini` beside the DLL (along with `haxsdk_logs.txt` for diagnostics).

To uninstall, close the game and remove `dwmapi.dll`, `haxsdk.ini`, and `haxsdk_logs.txt`.

## ものづくり · Building

### Requirements

- Windows 10 or later
- Visual Studio C++ tools with an x64 MSVC toolset (`v143` or newer)

Build Release x64 from PowerShell:

```powershell
.\build.ps1 -Configuration Release -Platform x64
```

The finished DLL appears at:

```text
build\Release\bin\dwmapi.dll
```

Debug builds are available with `-Configuration Debug`.

## 約束 · Responsible use

> [!WARNING]
> Injecting into or hooking an online game may violate game or platform rules.
> Only use this skeleton with software you own, offline environments, or sessions
> where every participant has agreed. You are responsible for how you use this
> project and for any consequences.

Nagisa is maintained as an independent, game-agnostic overlay template. Please
do not use it to disrupt public games or someone else's experience.

## 光の向こうへ · License

See [LICENSE.txt](LICENSE.txt) for the project license and third-party
component notices.

<p align="center">
  <sub>
    Even after the menu closes, the little light remains.<br>
    — CLANNAD-O
  </sub>
</p>
