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
  <img src="https://img.shields.io/badge/REPO-0.4.4.3-a6c8e8?style=flat-square" alt="REPO 0.4.4.3">
  <img src="https://img.shields.io/badge/type-native%20DLL-b8d3eb?style=flat-square" alt="Native DLL">
  <a href="https://github.com/CLANNAD-O/Nagisa/releases"><img src="https://img.shields.io/github/downloads/CLANNAD-O/Nagisa/total?style=flat-square&label=downloads&color=92bce2" alt="Downloads"></a>
</p>

<p align="center">
  A lightweight native companion for <strong>REPO</strong>,<br>
  made by <strong>CLANNAD-O</strong> for quiet experiments among friends.
</p>

---

## この町について · About

Some tools begin with a grand purpose. This one began with a small wish: make a
clean, standalone REPO mod that is easy to understand, easy to build, and easy
to carry with you.

Nagisa is a native x64 DLL with a DirectX 11 overlay and a compact C++ SDK for
communicating with the Unity runtime. It is maintained as an independent
project for learning, experimentation, and private single-player or host
sessions.

> The game may change, addresses may move, and features may stop working.
> Like a familiar town seen in another season, each update can make the view a
> little different.

## 小さな光 · Features

Each option is a small light in the menu. Use only the ones that make your
session more enjoyable.

| Area | Included |
| --- | --- |
| Health | God mode, heal to maximum |
| Movement | Infinite stamina and jumps, walk/sprint/crouch speed |
| Grabbing | Strength, range, and overload controls |
| Upgrades | Automatic or manual upgrade and medkit use |
| Entities | Enemy spawning, blindness, hold-time control, ESP |
| Players | ESP, chams, tumble, revive/kill, voice chat toggle |
| Vision | Enhanced vision, third person, FOV, dead-head charge |
| Flashlight | Intensity, angle, and crawling support |
| Valuables | ESP, chams, no damage, value controls |
| World | Collection-point activation, level skip, map filtering |
| Items | Item spawning, maximum battery, laser sight |
| Truck | ESP and teleport |

Features marked **host-only** in the menu require a host or single-player
session.

## はじまりの場所 · Download

The latest build is waiting on the
[Releases](https://github.com/CLANNAD-O/Nagisa/releases) page.

| Release | File | Compatible REPO version |
| --- | --- | --- |
| `v0.01` | `dwmapi.dll` | `0.4.4.3` |

## 坂道を歩く · Installation

1. Close REPO.
2. Download `dwmapi.dll` from the latest release.
3. Place it beside the REPO executable.
4. Start the game; the overlay will initialize automatically.
5. Use the configured menu hotkey to open or close the menu.

The DLL uses proxy loading through the `dwmapi.dll` filename. A clean game
installation is recommended. External loaders such as BepInEx or MelonLoader
may conflict with the hook system.

## 記憶のかけら · Configuration

The **Settings** tab contains the menu hotkey, language, and feature switches.
Your choices are saved to `haxsdk.ini` beside the game, ready for the next
session.

If you want to return to the beginning, close the game and remove
`dwmapi.dll` and `haxsdk.ini`.

## ものづくり · Building

### Requirements

- Windows 10 or later
- Visual Studio C++ tools with an x64 MSVC toolset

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
> Modifying an online game can affect other players and may violate game or
> platform rules. Prefer offline play or sessions where every participant has
> agreed. You are responsible for how you use this project and for any
> consequences.

Nagisa is not affiliated with, endorsed by, or supported by the developers of
REPO. Please do not use it to disrupt public games or someone else's
experience.

## 光の向こうへ · License

See [LICENSE.txt](LICENSE.txt) for the project license and third-party
component notices.

<p align="center">
  <sub>
    Even after the menu closes, the little light remains.<br>
    — CLANNAD-O
  </sub>
</p>
