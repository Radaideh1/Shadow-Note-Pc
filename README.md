# SHIORI for PC

SHIORI is a notebook app for handwriting, typed text, PDFs and pictures, in the style of OneNote.
This repository is the **Windows and Linux** version. It is also the **sync server**: your PC keeps the notes,
and your iPad connects to it. There is no SHIORI account and no company cloud.

> The app was called **Shadow Note** before. The program file is still `ShadowNote.exe`, and your notes stay in the same folder.

**Two apps, two repositories**

| App | Where |
|---|---|
| PC app and sync server | this repository |
| iPad app | [Radaideh1/shadow-note-ipad](https://github.com/Radaideh1/shadow-note-ipad), with its own installation guide |

You can use the PC app alone. The iPad is optional.

**On this page:** [Features](#features) · [Install on Windows](#install-on-windows) · [Install on Linux](#install-on-linux) ·
[Connect your iPad](#connect-your-ipad) · [Troubleshooting](#troubleshooting) · [Your notes and backups](#your-notes-and-backups) ·
[Update](#update-to-a-newer-version) · [Build from source](#build-from-source)

## Features

- **Organised like real notebooks:** bags, groups, books, sections and pages.
- **Handwriting:** pressure-sensitive pens, highlighters, eraser, lasso, shapes and a ruler.
- **Typing:** English and Arabic in the same box, tables, LaTeX formulas, to-do lists, and pictures between the lines.
- **Clean pasting:** answers copied from ChatGPT keep their headings, tables and formulas.
- **Code:** coloured as in Visual Studio Code, with a button that copies it (`Ctrl+Shift+K`).
- **PDFs:** open one, write on it, select and copy its text, then print it or save it as a new PDF.
- **Small window:** keep another part of the page in sight while you write (`Ctrl+Shift+M`).
- **OneNote import:** open `.one` files with their ink, text, tables and pictures.
- **Paper:** ruled, grid or dotted, in several colours, with optional A4 guides.
- **25 themes**, 18 of them with pictures.
- **Also:** split view, search in all books (`Ctrl+F`), full screen (`F11`), a recycle bin, older versions of a page and daily backups.

## Install on Windows

**[Download SHIORI for Windows](https://github.com/Radaideh1/Shadow-Note-Pc/releases/latest/download/ShadowNote-windows.zip)**
(ZIP file, about 33 MB, for 64-bit Windows 10 or 11)

You do not need a GitHub account, Visual Studio, Qt or any other developer tool.

> **Do not use the green Code button.** *Code › Download ZIP* gives you the source code, not the app.

1. Click the download link above.
2. Right-click the ZIP file, choose **Extract All**, and extract it to a place you will keep, such as your `Documents` folder.
   Do not run the app from inside the ZIP file.
3. Open the extracted **ShadowNote** folder and double-click **ShadowNote.exe**. Keep all the other files next to it, because
   the app needs them.

Windows may show *"Windows protected your PC"*, because the app is not signed with a paid certificate. If you downloaded it from
this page, click **More info › Run anyway**.

The app is now ready to use. To sync an iPad, continue with [Connect your iPad](#connect-your-ipad).

## Install on Linux

**[Download SHIORI for Linux](https://github.com/Radaideh1/Shadow-Note-Pc/releases/latest/download/ShadowNote-x86_64.AppImage)**
(AppImage, about 42 MB, 64-bit)

Run these commands in the folder where you downloaded it:

```sh
chmod +x ShadowNote-x86_64.AppImage
./ShadowNote-x86_64.AppImage
```

The app is built and tested on Ubuntu 22.04.

## Connect your iPad

First install the iPad app by following the guide in the [iPad repository](https://github.com/Radaideh1/shadow-note-ipad).
Then connect it to your PC with the steps below.

### Step 1: Check the server on your PC

There is nothing extra to install or start. **The server runs whenever SHIORI is open.**

1. In SHIORI on the PC, click the **cloud** button at the top. This opens **Settings › Sync server**.
2. Check that it says **Running on port 8787**.
3. Note the **pairing code**, the large number in the form `123456-654321`. Each PC has its own code. Keep it private, because
   anyone who has it and can reach your PC can read your notes.
4. Tick these two options so that the iPad can always reach the PC:
   - **Keep running in the tray when the window is closed**
   - **Start with Windows (in the tray)**

### Step 2: Get the address of your PC

Choose one way.

#### Option A: Tailscale (recommended, works at home and away)

[Tailscale](https://tailscale.com/download) is a separate app that makes a private network between your own devices.

1. Install Tailscale on the **PC** and on the **iPad**.
2. Sign in to the **same Tailscale account** on both, and make sure both show as connected.
3. On the PC, open PowerShell from the Start menu and run:

   ```powershell
   tailscale serve --bg 8787
   ```

4. The first time, it may show a link and ask you to turn on HTTPS or Serve. Open the link, allow it, and run the command again.
5. It prints an address like `https://my-pc.tail1234.ts.net`. That is the address for the iPad.

You only do this once. To see the address again, run `tailscale serve status`.

#### Option B: The same Wi-Fi only

1. Connect the PC and the iPad to the same Wi-Fi.
2. In **Settings › Sync server** on the PC, find **On this network**. It shows an address like `ws://192.168.1.20:8787`.
   If there are several, use the one that belongs to your Wi-Fi. It often starts with `192.168.`
3. If Windows Firewall asks about SHIORI, allow it on **Private networks**.

This address does not work away from home, and your router may change it later. If it does not connect, use Option A.

### Step 3: Enter them on the iPad

1. Open the iPad app and open **Settings** (the gear).
2. Under **Your server**, fill in the two fields:

   | Field | What to type |
   |---|---|
   | Address | The whole address from step 2, including `https://` or `ws://` |
   | Pairing code | The code from step 1, including the dash |

3. Tap **Connect**. If the iPad asks to find devices on your local network, tap **Allow**.

**It works when** the cloud on the iPad turns green, and **Connected devices** on the PC shows a name that starts with `ipad-`.

From now on, syncing is automatic. If the PC is off, keep writing: the iPad saves your notes and sends them when it can reach the PC again.

> Avoid changing the same page on both devices while they are not connected. The page is synced as a whole, so only the newest version is kept.

## Troubleshooting

| Problem | What to do |
|---|---|
| There is no `ShadowNote.exe` in the folder | You probably downloaded the source code. Use the download link in [Install on Windows](#install-on-windows) instead. |
| Windows says a DLL file is missing | Extract the whole ZIP file, and keep every file next to `ShadowNote.exe`. |
| The window closed but the app is still running | It is in the tray, near the clock. To close it fully, right-click its icon and choose **Quit (stops syncing)**. |
| *Port 8787 is busy* | Another program uses that port. Close it, then press **Apply** in **Settings › Sync server**. You can also choose another port, and use that number in the address and in the Tailscale command. |
| `tailscale` is not recognised | Install Tailscale, then close PowerShell and open it again. |
| *Wrong pairing code* on the iPad | Type the code again with the dash. If you pressed **Make a new code** on the PC, every device needs the new one. |
| *Server not reachable* on the iPad | Check that the PC is on and awake, and that SHIORI is running. For Tailscale, check that it is connected on both devices. For Wi-Fi, check that both are on the same network and that the firewall allows SHIORI. |

**To find where the problem is,** open the address in Safari on the iPad. For a Wi-Fi address, type `http://` instead of `ws://`.

- If you see **"SHIORI sync server is running"**, the connection is fine. Check the address and the code in the iPad app.
- If the page does not open, the iPad cannot reach the PC. Check Tailscale, the Wi-Fi or the firewall.

## Your notes and backups

- Your notes are in `Documents\Shadow Note\shadow-data`. Every page is its own file. **Settings › Storage** opens the folder and
  lets you choose another one.
- A backup is made every day in the `backups` folder inside it. The last 7 are kept, then one a week for a month and one a month
  for 3 months. The daily backups are on the same disk, so use **Settings › Storage › Export backup…** now and then to save a copy somewhere else.
- **If a page changed on two devices at once**, the newest copy is shown and the other is kept: right-click the page ›
  **Older versions…** to look at it and bring it back. The same window can look for the page in the daily backups.
- **If a file is damaged** (a crash, a bad disk), it is moved to the `damaged` folder and the page is taken from the last daily
  backup by itself. **Settings › Storage** tells what was found.
- The notes are separate from the program, so deleting or replacing the program folder does not delete them.

## Update to a newer version

1. Right-click the SHIORI icon in the tray and choose **Quit (stops syncing)**.
2. Download the newest version with the link in [Install on Windows](#install-on-windows). Every version is on the
   [Releases page](https://github.com/Radaideh1/Shadow-Note-Pc/releases).
3. Extract it over the old program folder and replace the files.
4. Open `ShadowNote.exe`. Your notes and pairing code stay the same.

## Build from source

This part is for developers only. The app is written in C++ with Qt 6.

**Windows.** You need:

- Visual Studio 2022 with the C++ tools
- Qt 6.8.3 (`msvc2022_64`) with the `qtwebsockets` and `qtpdf` modules
- [qpdf 12](https://github.com/qpdf/qpdf/releases): extract the `msvc64` ZIP file into `C:\qpdf`

```powershell
.\build.ps1 -Deploy
```

The result is `dist\ShadowNote.exe`. If Qt or qpdf is somewhere else, add `-Qt <folder>` or `-Qpdf <folder>`.

**Linux.** You need Qt 6.8.3 with the same modules, and `libqpdf-dev`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64
cmake --build build --parallel
```

**Tests** (Windows). Add the `bin` folder of Qt to `PATH` first.

```powershell
node tests\sync_test.mjs build\Release\snserve.exe
.\build\Release\ui_test.exe
.\build\Release\text_test.exe
.\build\Release\onenote_test.exe
.\build\Release\picture_test.exe
.\build\Release\tools_test.exe
.\build\Release\look_test.exe
```

**Command line:** `ShadowNote [--tray] [--data <folder>] [file.pdf | file.one]`

**Publishing a version:** push a tag such as `v1.0.1`. GitHub builds and tests both programs, then puts them on the Releases page.

**More documents:** [data format and sync protocol](docs/FORMAT.md) · [plan and known gaps](docs/PLAN.md)

### Moving from the old Node server

1. Stop `shadow-sync.js` and make a copy of its `shadow-data` folder.
2. In **Settings › Storage › Use another folder…**, choose `server/shadow-data`.
3. Quit SHIORI from the tray and open it again. The notes and the pairing code stay the same.

## Fonts

IBM Plex Sans Arabic, Noto Naskh Arabic and JetBrains Mono are included under the OFL licence (see `resources/fonts`).
Any TTF or OTF file in a `fonts` folder next to the program is loaded too.
