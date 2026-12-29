# Combined setup

`Overlord-Setup.exe` installs the VR client for Modern Warfare 2 Campaign Remastered
and Modern Warfare Remastered. It is one file; each game is installed separately and
either can be left out. It needs only the .NET Framework that is part of Windows 10/11.

1. Close the game and run the setup.
2. Check the folder it found, or choose the one with the game's executable.
3. Select **Install**. A newer setup shows **Update**, the same one **Repair**.

An existing copy extracted by hand is replaced and managed from then on. The mod is
also listed in Windows' installed apps, where it can be removed.

The program is not signed, so Windows SmartScreen may ask before the first start.

## What it changes

- It writes `overlord-setup-manifest.txt` with the files it installed. Update and
  uninstall remove only those. `h2-mod`, `overlord-mwr` and `mods` also hold base
  data, profiles and other mods, so a folder is only removed when it is empty.
- Saves, settings and logs always stay.
- Modern Warfare 2 needs the base H2-Mod files, such as `h2_mod_common.ff`. They are
  not part of this setup. It says so if they are missing.

## Command line

```text
Overlord-Setup.exe /install <mw2|mw1> [/dir <folder>] [/files-only] [/log <file>]
Overlord-Setup.exe /uninstall <mw2|mw1> /quiet [/dir <folder>] [/files-only] [/log <file>]
Overlord-Setup.exe /list <file>
```

`/files-only` skips the shortcuts and the Windows app entry. `/list` writes the game
folders it found.

## Building

`tools/build_installer.py --mw2 <client.zip> --mw1 <MWR-VR client.zip>` embeds the two
unchanged RelWithDebInfo packages. The `Build` workflow does this in its *Combined setup*
job and uploads `Overlord-Setup-<commit>`. `tests/vr/test_installer.py` installs, repairs,
updates and removes both in temporary folders and checks that other files stay.
