# Findings

What was measured, learned and decided. Every number comes from a virtual machine with 4 processors, no graphics card and scale 1.2, not from a laptop. MB are 1,000 kB of Pss plus swap over every process (`tools/mem.sh`).

## Measurements

29 December 2026, Blood 0.0.26, all by `tools/ci.sh`, which fails above the limits.

| | Limit | Measured | Command |
|---|---|---|---|
| Hidden, just started, 200 applications / 8 | 6 MB | 2.9 / 2.4 MB | (a), `tools/mem.sh` |
| Hidden after 2,000 cycles through every screen | 6 MB | 3.1 MB | (a) |
| Open: every screen but emoji | 20 MB | 10.6 to 11.1 MB | (a) |
| Open: emoji, the highest | 20 MB | 14.0 MB | (a) |
| Growth from cycle 200 to cycle 2,000 | 0; fails above 1 MB | +0.13 MB | (a) |
| CPU over 10 s idle | 0 ticks | 0 | (a) |
| Request to panel on screen, p95 | 20 ms | 10.9 ms | (b) |
| Key to screen, p95 | 16 ms | 4.5 ms | (b) |
| Installed size | 10 MB | 1.23 MiB | `tools/package.sh` |
| Our code / tests, lines | 19,000 / 3,900 | 18,850 / 3,565 | `tools/lines.sh` |

(a) `tools/kwin.sh tools/soak.sh 2000 10`, with 200 applications, 500 files and 41 copies. (b) `tools/kwin.sh --shell tools/sway-session.sh tools/latency.sh`.

Two parts by themselves, measured on 26 December with throwaway programs (old, then new):
- Clipboard: filing a copy p50 0.30, 0.58 ms; opening the screen 0.49, 0.89 ms; search p95 1.69, 1.89 ms. Slower for a log that loses nothing when a write fails.
- File search, 100,000 files, one word: p50 1.0 to 1.5, now 0.9 to 1.3 ms; p95 for 3 to 8 letters 1.4 to 1.8, now 1.7 to 2.1 ms, most of it for misspelt words.

What these numbers leave out:
- **KWin does not paint without a graphics card.** Behaviour and memory are tested in KWin 6.8.4; time to screen comes from headless Sway, which paints in software and shows a frame at once when idle. A real screen adds up to 16.7 ms at 60 Hz. Key time starts when Caedes reads the key.
- Memory is measured with 200 made-up applications with real Breeze icons. Library pages that Plasma has loaded too are counted by share, so a real desktop should show less.
- Two copies of Caedes at once share pages, and each then looks up to 1.7 MB smaller. Measure with one.

Earlier, on 25 December 2026: 5,000 openings with 5 restarts of KWin grew 0.20 MB from the 500th on, and the idle hour after it took 0 CPU ticks (`tools/kwin.sh tools/soak.sh 5000 3600`, before the clipboard, files, windows, emoji and snippets).

### Vicinae 0.31.2, for comparison
Official release in the same KWin, no network, no extensions, 25 December 2026.
| | Qt's software drawing | Default drawing |
|---|---|---|
| Never opened | 162 MB | 287 MB |
| Open | 175 MB | 365 MB |
| Hidden after 50 openings | 171 MB | 365 MB |
| Hidden after 300 copies | 172 MB | 367 MB |

- Do not quote the second column: without a graphics card it loads a software renderer that a real desktop would not.
- 54 MB of it is its runtime for extensions. It does more than Caedes: extensions, AI, dictation. Say so in any comparison.
- It did not leak in this short test. It starts large.
- For a public claim, measure both on the same real laptop after the same hour of use.

## Decisions
**Memory**
- One process draws in software into shared memory. The same small panel took 170 MB with Blood's own `ui` package, 35 to 64 MB with Qt Quick, and 6 MB this way.
- Hidden means empty: pixels, previews and lists are freed on hiding. Heavy work (scanning files, drawing icons, decoding pictures) runs in a child that ends. Every cache has a limit in bytes beside it.
- On hiding, the pages of code and constants that opening touched are unmapped (`cae_idle`). Hidden memory after 2,000 cycles fell from 6.0 to 3.0 MB, and opening is as fast as before. What this gives back is file cache: the kernel keeps it while nobody needs the room, and could have taken it earlier only under pressure. The heap is about 0.6 MB either way.
- Nothing wakes the program while hidden except a real event. A lost D-Bus is looked for after 2, 4, 8, 16 and 32 s, then only when the panel opens.
- Icons and the file list are read with `pread`, not mapped: mapping 10 icons charged 0.7 MB, and a mapped file index its whole 15 MB.
- Fontconfig runs in a child that sends back file names. In the process it left 0.4 MB more behind.
- Two pixel buffers, the second made when something changes. With one, a compositor that holds on to it stops the panel from changing.

**Ready-made parts, tried 29 December 2026 with Blood 0.0.26**

Release builds on the same data, best of at least five runs. The rule: a package wins when it is correct and costs no more memory or time.

| Package | Ours | Theirs | Kept |
|---|---|---|---|
| `color`, contrast of two colours | 154 ns | 12 ns, same result; loading a theme 8 instead of 27 µs, program 4.5 kB smaller | ours, see below |
| `color`, mixing | 4.9 ns | 13.8 ns, and it mixes in linear light: other colours than the design | ours |
| `fuzzy` | finds 39 of 39; 11.8 MB | 22 of 39, no typing slips, no other alphabets; 13.7 MB; 5 times as fast on 400 names | ours |
| `toml` | 2.5 µs to read 295 bytes of settings; 0.42 MB | 1.4 µs for the package alone, 5.4 with the adapter that gives us line numbers; 0.62 MB; program 156 kB larger; correct | ours: less memory |
| `watch` | 2 watches, 0.35 MB | 302 watches for the same folders, 0.86 MB; gives no descriptor to wait for | ours |
| `image` | PNG of 12 megapixels: 19.9 MB, 306 ms | 82.5 MB, 96 ms; JPEG less exact | ours |
| `svg` | librsvg, in a worker that ends | 13 of 30 Breeze icons wrong; 3 of 30 with the stylesheet filled in | librsvg |

None is used. `color` won for contrast. Taken from the registry it needs a `package.lock` that names one exact Blood release, which we never pin, and a download where the cache is empty. Copied into `pkg/` it needs neither, but brings 1,130 lines in place of our 11, to save 19 µs when a theme is loaded. `fuzzy` was checked a second time with other names: ours found 34 of 34, theirs 13.

`std.sys.Clock.zone_offset` gives the same answers as our 5 lines of C but took up to 2.7 ms, and the main loop asks at every event. Not tried: `cbor` for the notes inside settings pages (about 85 lines of ours).

**The look, 29 December 2026**
- The panel grew from 770 x 480 to 880 x 580, 38 percent more pixels. Open it takes 1.7 MB more than before, hidden the same.
- KWin does the blurring, asked through `ext-background-effect-v1`. Where that is missing or says it can't blur, the panel is solid: see-through without blur can't be read.
- Contrast is worked out from the colours, over pure white and pure black behind the glass (`cae.theme.worst`), and a test holds every theme to 4.5. Light on Clear gives 4.2 at the 76 percent of the design, so it gets 79. Users' themes are treated the same.
- Dimming is off, as drawn. A clear surface still covers the screen while the panel is open, or a click on the bare desktop would not close it. It also tells how large the screen is: text and panel get no larger than fits, so 1920 x 1080 at scale 2 shows them at 86 percent.
- From two letters on, everything found stands in one list, best first. With one letter it stays sorted by kind.
- Differences from the pictures: applications keep their subtitle on Home; found letters are coloured in lists too; Processes, browser tabs and web search are missing until they are built; no soft shadow lies under the selected row and the menu; a picture from the clipboard fills the pane, because larger shows more.
- The last three answers of the calculator are kept in memory, never on the disk.

**Storage**
- Plain files, no SQLite. In the first trial the clipboard took 0.11 against 0.78 ms per copy, 7 against 17 ms per cold search, 0.7 against 1.1 MB while open. Files, 100,000 names: 0.4 against 2.4 MB a search, a quarter of the disk space, and SQLite finds no scattered letters.
- A settings file with a mistake is never written to. Changes keep comments; a list with comments inside is left to the user.
- The clipboard history is one log with a checksum for each record, and a file for each large item. It is on from the start, since an empty one is no use when it is needed. Deleted text is overwritten on the disk.

**Desktop**
- Shut down, restart and log out go through Plasma's session service, which asks programs to close. logind's own calls would skip that and lose work.
- Plasma lets one program take another's shortcut without a word. Caedes asks who has it, and asks the user.
- Windows are listed over a second Wayland connection that lives for one question, under 1 ms for 50 windows. A connection that stays is woken by every title change.
- Pasting waits for the panel to lose the focus and then 30 ms. Without the wait Qt lost 29 of 600 pastes; with it none of 300.
- A key held down only types and moves. It never starts, changes or confirms anything.
- Vicinae's themes can be used; its extension store, scripts and AI are left out on purpose.

**Simplifying, 26 December 2026**
- One TOML reader of 408 lines replaced a package of 14,700, and one matcher of 559 lines two others.
- The goal was 13,700 lines of code. Reached: 18,122. Going on would have cost features. By area, reached and wanted: panel, drawing, core and app 6,842 of 5,000 (about 1,850 are C for Wayland, the clipboard and fonts); applications, search, settings and themes 4,382 of 2,700 (icon themes, System Settings pages, theme colours, spelling out other alphabets); desktop 2,000 of 2,000; clipboard and files 3,254 of 2,500 (no loss at failed writes, a damaged index); calculator, emoji and snippets 1,644 of 1,500. CI fails above 19,000 and 3,900 of tests, the limits since 29 December.
- The calculator lost dates, hexadecimal numbers, compound rates and time spans in words.
- A clipboard history from an older build is not taken over.

## What we learned
**Blood**
- The version is not pinned: `tools/setup.sh` installs the newest one, and CI tries it every day. To upgrade, read `share/migrations/UPGRADE.md` in the new release, run its `blood rewrite` rules, then `blood check`. From 0.0.22 to 0.0.26 one line had to change: `IoKind` gained `NotPermitted`.
- With 0.0.26, 29 December 2026: every test passed, hidden memory 5.2 MB, installed 1.23 MiB instead of 1.42.
- `blood fmt` is not implemented yet, so formatting is by hand.
- `blood test` can pass while `main` does not compile: run `blood check` too. Fix the first error only; the later ones are often echoes.
- An entry `main` can't list an `extern service` in `needs`: provide it there and give the need to a second function. A layer can't provide one either, so a fake needs a plain service on top.
- `[T]` in an `extern service` passes a pointer and the number of elements, not bytes. A slice of structs needs `@repr(C)`.
- Slicing a text inside a character ends the program. Use `floor_char_boundary` or `std.text.matches_at`.
- Slices such as `s[0..n]` need `.clone()` to be kept. Closures can't be stored. `Map` is not safe with outside keys: use `std.SecureMap`.
- Filling a buffer byte by byte cost more than searching it. Fill once and reuse.
- Its crypto and TLS are unaudited and not used here.
- 2,000,000 mixed allocations stayed at 6.9 MB: the language itself does not grow.

**Tests**
- A waiting time that is also the assertion fails on a busy machine. `apps-start.sh` now lets the pretended systemd write down how long we waited for it, and waits up to 20 s for a program. Starved to 3 percent of a processor it passed before and after; with a program that takes 3 s to start, only the new one passes.
- `tools/distros.sh` opens the AppImage on Ubuntu 24.04, Debian 13, Fedora and openSUSE Tumbleweed, in Sway, and types into it.

**KDE Plasma 6**
- Asking headless KWin for a screenshot crashes it. `tools/test/shot.py` reads the panel's own pixels instead.
- KWin 6.7 and older offer the window list and fake input only to a program whose `.desktop` file names them and has an absolute `Exec`. 6.8 refuses only sandboxed programs.
- The window manager protocol can't be told to stop, and disconnecting does not free its objects: destroy each one.
- The bus daemon applies match rules to broadcasts only. A signal sent straight to us could be forged, so those are dropped.
- Settings pages have no keywords in their `.desktop` files; they stand in a CBOR note inside each plugin. A phone page opened on a desktop fails silently, so those are hidden.
- Password managers mark a copy with `x-kde-passwordManagerHint` among the format names, so it is known before anything is read.
- Breeze icons take their colour from a stylesheet that only `!important` overrides. Blood's SVG package draws many of them wrong, see above.

**Sway**
- Sway 1.9, which Ubuntu 24.04 has, never gives the keyboard to a panel that asks for it on demand: one could open Caedes there and not type. If no keyboard has come 150 ms after the panel went up, Caedes now asks for it exclusively, never in KWin. There a click elsewhere does not close the panel; Escape does.

**AppImage**
- Build it on Ubuntu 24.04. A build from Arch needs a newer glibc than other distributions have.
- Eight libraries go inside (libpng, libsystemd and what that one needs). FreeType, HarfBuzz, Fontconfig, xkbcommon and Wayland come from the system, so fonts and the display behave as they do for other programs.
- `sqrtf` in our C asked for glibc 2.43 when built on Arch, although it is one instruction. `__builtin_elementwise_sqrt` of clang is only that instruction.
- The program finds its libraries through its own rpath. `LD_LIBRARY_PATH` would be inherited by every application started from Caedes.

## Known problems
- Settings have the new colours but not the new layout, and no switch for the glass yet: it is set in the file.
- The AppImage has no "Start when I log in", no menu entry and no shortcut yet. KWin 6.7 and older will not let it list windows or paste, because no `.desktop` file names it.
- Files on another disk than the home folder are not found, and not remembered once opened: looking at a network folder that is offline would hold up the panel. A network folder mounted straight in the home folder still could.
- `cfgbackup` does not find `config-backup`: letters left out and a dash skipped do not go together.
- A random mix of a and b, megabytes of it, takes a clipboard search 10 to 20 ms.
- If power fails while a pin is written, that one item can be lost.
- Very large pictures have no preview: an interlaced PNG or a JPEG that needs more than 40 MB to decode.
- **Never tried:** a real desktop, a graphics card and with it the blur (KWin without one says it can't, so only the asking is tested), several screens, the real tray, a real power action, dbus-broker, KWin before 6.8, a real terminal for pasting.
- Right-to-left text is right by itself, but lines that mix directions are not reordered.
- Nine settings pages for hardware that may be missing (touchpad, Bluetooth and others) always show.
- `{cursor}` in a snippet is removed but does not move the cursor.
- `500-1000` counts as a sum. Whole numbers above 2^53 are rounded and shown as such.
- A password manager that copies through the desktop portal may not mark its copy.
