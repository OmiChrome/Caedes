# Caedes

A small, fast launcher for KDE Plasma, written in [Blood](https://blood-lang.org). Say "KAI-days".

![Caedes, open on its first screen](docs/screenshot.png)

Press **Meta+Space** and type. Caedes finds and starts applications, switches windows and virtual desktops, opens files and System Settings pages, keeps a clipboard history, types emoji and snippets into the window you came from, does sums and converts units, and locks, suspends or shuts down. It is one program that draws its own panel: no web view, no garbage collector, no network use.

| Measured in a virtual machine, 200 applications | |
|---|---|
| Memory while hidden | 2.9 to 3.1 MB |
| Memory while open | 10.6 to 11.1 MB; emoji 14.0 |
| CPU while idle | 0 |
| From the command to the panel on screen, p95 | 10.9 ms |
| Installed size | 1.3 MB |

How each number was measured, and what it leaves out: [docs/FINDINGS.md](docs/FINDINGS.md).

**Status:** early. Everything is tested in a headless Plasma 6; nobody has run it on a real desktop yet.

| System | |
|---|---|
| Arch and Plasma 6 on Wayland | first in line: package, all features, every change tested |
| Other Linux with Plasma, Sway or Hyprland | AppImage. The panel opened on Ubuntu 24.04, Debian 13, Fedora and openSUSE Tumbleweed, in Sway |
| GNOME | does not work: it has no layer shell, which the panel needs |
| macOS | planned, after Linux. Not started |
| Windows | an experiment for later. Not started |

## Install
**Arch.** You need an Arch-based system with Plasma 6 on Wayland, on a processor with AVX2. Download `caedes-build` from the newest green run under the repository's Actions tab, unzip it, and run:
```sh
sudo pacman -U ./caedes-0.1.0-*-x86_64.pkg.tar.zst
```
```sh
systemctl --user restart caedes.service
```
A newer build has a higher number after `0.1.0-`. The second command also replaces a copy that is still running. It starts Caedes once. "Start when I log in" in its settings makes that permanent.

**Any other distribution.** From the same download take `Caedes-x86_64.AppImage`. It needs glibc 2.38 or newer, which Ubuntu 24.04 and Debian 13 have:
```sh
chmod +x Caedes-x86_64.AppImage
```
```sh
./Caedes-x86_64.AppImage serve &
```
```sh
./Caedes-x86_64.AppImage toggle
```
**From source.** `sudo tools/setup.sh` prepares Arch or Ubuntu and installs the newest Blood. `tools/package.sh` makes the Arch package (it needs Docker) and `tools/appimage.sh` the AppImage (on Ubuntu 24.04). Both write to `dist/`.

`sudo pacman -R caedes` removes it. Your settings and snippets stay in `~/.config/caedes`, the clipboard history in `~/.local/share/caedes`, and drawn icons and the list of your files in `~/.cache/caedes`.

## Use
| Key | |
|---|---|
| Meta+Space | open or close |
| Enter | do what the bottom bar says |
| Ctrl+K | all actions of the selected item; type to search them |
| Arrow keys, Ctrl+N and Ctrl+P | move |
| Tab | next filter, such as only images |
| Escape | clear, then back, then close |

`caedes clipboard`, `files`, `windows`, `emoji`, `snippets` and `settings` open one screen directly, so Plasma can give each its own shortcut. `caedes toggle` opens and closes the panel.

**Glass:** on Plasma 6.7 and newer with a graphics card, the desktop shows through the panel, blurred by KWin. Elsewhere the panel is solid. `glass = "off"`, `"subtle"` or `"clear"` under `[appearance]` in `~/.config/caedes/config.toml` chooses how much.

**Clipboard:** Caedes remembers what you copy for 30 days, on your disk only and readable by you only. Settings, General turns it off or changes the days. What a password manager marks as secret is never read.

## Test it in 10 minutes
These steps need a real desktop. **Save your work before step 7.**
1. **Shortcut.** Press Meta+Space, twice. If another program has it, Caedes says so: choose another key in Settings.
2. **Speed.** Open and close it 20 times, then type quickly. Nothing should lag, flicker or appear in the wrong place.
3. **Applications.** Start one. It should come up in front. Plain icons for a moment are normal the first time.
4. **Actions.** Ctrl+K on an application, make it a favourite, clear the search: it should be at the top.
5. **Tray.** Left click opens the panel, right click shows a menu.
6. **Calculator.** `12 ft in cm`, `18% of 2450`. Enter copies the answer.
7. **Power.** `lock`, then `suspend`, and only then `log out`, which asks first. Does the shortcut still work after each?
8. **Look.** Is the desktop behind the panel blurred, up to the round corners and not beyond? Can you read everything over a white window? Change the theme and size in Settings, Appearance. With a second screen, open the panel on each.
9. **Pasting.** Copy some texts and a picture. Open `clipboard` from a text editor, press Enter on one: it should appear there. The same in a terminal, and with an emoji.
10. **Files and windows.** Find a file by three letters of its name. Switch to another window. Type `display`: System Settings should open.
11. **Login.** Turn on "Start when I log in", log out and in, press the shortcut.
12. **Memory.** With the panel closed, now and again in the evening. It should be below 6 MB both times:
```sh
awk '/^(Pss|SwapPss):/{s+=$2} END{print s/1000 " MB"}' /proc/$(pgrep -x caedes)/smaps_rollup
```
If something goes wrong, `journalctl --user -u caedes.service -b` shows its messages. They never hold what you typed or copied.

## Credits
Caedes ports the behaviour of [Vicinae](https://github.com/vicinaehq/vicinae) by its contributors, and like it is under the [GPL-3.0](LICENSE). [NOTICE](NOTICE) lists the other work it uses: numen, Unicode's data, Blood's standard library and the Wayland protocols. It is not affiliated with Vicinae or Raycast.
