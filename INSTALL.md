# Installing Kadesh XR

Kadesh XR is sideloaded: it is not in the Meta Horizon Store. You need

- a Meta Quest 3 and a USB-C cable to connect it to your computer,
- the Kadesh XR APK (`kadesh-xr-<version>.apk`, or build it yourself, see [README.md](README.md#building-from-source)),
- your own copy of **Homeworld Remastered Collection** on Steam. Kadesh XR uses three files
  of the classic 1999 game that come with it. They are never included with Kadesh XR.

The steps: 1. developer mode, 2. install the APK, 3. copy the game data, 4. play.

## 1. Enable developer mode (once)

1. Create or join a developer organization at <https://developers.meta.com/horizon/> with the
   Meta account the headset uses (any name works).
2. In the **Meta Horizon** app on your phone: Menu → Devices → your headset → Headset settings →
   Developer mode → on. Restart the headset.
3. Connect the headset to the computer by USB, put it on, and accept **Allow USB debugging**
   (tick "Always allow from this computer").

## 2. Install the APK

Either way works:

- **SideQuest** (Windows, macOS, Linux; <https://sidequestvr.com/setup-howto>): connect the
  headset, then drag the APK onto the SideQuest window, or use "Install APK file from folder".
- **adb** (Android platform-tools, <https://developer.android.com/tools/releases/platform-tools>):

  ```sh
  adb install -r kadesh-xr-0.1.0.apk
  ```

On the headset, Kadesh XR appears in the Library under **Unknown Sources**.

## 3. Copy the game data

Kadesh XR needs these three files from Homeworld Remastered Collection:

| File in the Steam folder | Name on the headset |
|---|---|
| `homeworld.big` | **`Homeworld.big`** (capital H: the headset's file system is case-sensitive) |
| `HW_Comp.vce` | `HW_Comp.vce` |
| `HW_Music.wxd` | `HW_Music.wxd` |

They are in the game's Steam folder, under `Homeworld1Classic\Data`. To open the Steam folder:
Steam → Library → right-click Homeworld Remastered Collection → Manage → **Browse local files**.
The default location on Windows is

```
C:\Program Files (x86)\Steam\steamapps\common\Homeworld\Homeworld1Classic\Data
```

(or `<your Steam library>\steamapps\common\Homeworld\Homeworld1Classic\Data` for other libraries).
On Linux with Steam/Proton it is `~/.local/share/Steam/steamapps/common/Homeworld/Homeworld1Classic/Data`.
Homeworld Remastered Collection is a Windows game: on a Mac, copy the three files from a
Windows PC (or a Windows/Linux Steam install) first.

The files go into this folder on the headset (about 230 MB in total):

```
/sdcard/Android/data/me.bowie.kadeshxr/files/
```

Install the APK (step 2) before copying the data.

### Windows: helper script

[`scripts/player/install-data.ps1`](scripts/player/install-data.ps1) finds the Steam folder
(all Steam libraries), copies the three files with adb under the right names and checks the sizes.

1. Download Android platform-tools and unzip it so that `platform-tools\adb.exe` sits next to
   the script (or have `adb` on your PATH).
2. Connect the headset and run in PowerShell:

   ```powershell
   powershell -ExecutionPolicy Bypass -File install-data.ps1
   # or, if the data is somewhere else:
   powershell -ExecutionPolicy Bypass -File install-data.ps1 -DataFolder "D:\Games\Steam\steamapps\common\Homeworld\Homeworld1Classic\Data"
   ```

### macOS and Linux: helper script

[`scripts/player/install-data.sh`](scripts/player/install-data.sh) does the same (needs `adb`
on your PATH: `brew install android-platform-tools` on macOS, the `android-tools`/`adb`
package on Linux):

```sh
chmod +x install-data.sh
./install-data.sh                                    # searches the usual Steam folders
./install-data.sh "/path/to/folder/with/the/files"   # e.g. copied from a Windows PC
```

### By hand

- **adb**, from the folder that contains the files:

  ```sh
  adb shell mkdir -p /sdcard/Android/data/me.bowie.kadeshxr/files
  adb push homeworld.big /sdcard/Android/data/me.bowie.kadeshxr/files/Homeworld.big
  adb push HW_Comp.vce  /sdcard/Android/data/me.bowie.kadeshxr/files/HW_Comp.vce
  adb push HW_Music.wxd /sdcard/Android/data/me.bowie.kadeshxr/files/HW_Music.wxd
  ```

- **File manager** (Windows Explorer, or Android File Transfer / OpenMTP on macOS): with the
  headset connected and "allow access to data" accepted in the headset, open
  `Quest 3 → Internal shared storage → Android → data → me.bowie.kadeshxr → files`, copy the
  three files there, and rename `homeworld.big` to `Homeworld.big`. If the
  `me.bowie.kadeshxr` folder is missing, start Kadesh XR once (it creates the folder and shows
  the missing-data message), then try again.
- **SideQuest**: its file browser can upload files to the same folder.

## 4. Play

Start Kadesh XR from Library → Unknown Sources. If a file is missing or misnamed, a window
in the headset lists which ones and where they go; fix it and choose **Check again**.

Controls: see [README.md](README.md#controls-summary) or, in the game, Options → CONTROLLER.
Long-press the ☰ button for the XR settings menu (world scale, eye resolution, left-handed mode).

## Updating and uninstalling

- To update, install the new APK over the old one (`adb install -r`, or SideQuest). The game
  data and saved games stay.
- **Uninstalling Kadesh XR deletes the game data and your saved games** from the headset
  (they live in the app's own folder). Copy `files/.homeworld/` off the headset first if you
  want to keep your saves (`adb pull /sdcard/Android/data/me.bowie.kadeshxr/files/.homeworld`).
  To put them back after reinstalling, first start a game and save once (so the game creates its
  `SavedGames` folders; adb cannot create them itself), then copy the saved games into the matching
  folder, e.g. `adb push "16 - Hiigara" "/sdcard/Android/data/me.bowie.kadeshxr/files/.homeworld/SavedGames/SinglePlayer/"`.
