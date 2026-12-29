"""End-to-end checks of the combined setup in throwaway game folders.

Compiles the real program with small stand-in packages, or checks a finished
Overlord-Setup.exe with --setup. Never touches the registry, desktop or a real game.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import build_installer  # noqa: E402

EXES = {"mw2": "MW2CR.exe", "mw1": "h1_sp64_ship.exe"}
# Things that share folders with the mod but are not ours to remove.
KEEP = {
    "mw2": ["MW2CR.exe", "h2-mod/zone/h2_mod_common.ff", "h2-mod/scripts/mine.gsc", "players2/h2-mod/config.cfg", "mods/gfl/mod.ff"],
    "mw1": ["h1_sp64_ship.exe", "overlord-mwr/profile/players2/config.cfg", "overlord-mwr/console.log", "mods/gfl/mod.ff"],
}


def run(exe: Path, *args: str) -> int:
    command = [str(exe), *args] if os.name == "nt" else ["mono", str(exe), *args]
    return subprocess.run(command, timeout=300).returncode


def package(path: Path, files: dict[str, str]) -> Path:
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, text in files.items():
            archive.writestr(name, text)
    return path


def tree(folder: Path) -> dict[str, bytes]:
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}


def new_game(folder: Path, game: str) -> dict[str, bytes]:
    for name in KEEP[game]:
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_text("theirs: " + name, encoding="utf-8")
    return tree(folder)


def without_setup(files: dict[str, bytes]) -> dict[str, bytes]:
    return {k: v for k, v in files.items() if k not in ("overlord-setup-manifest.txt", "Overlord-Uninstall.exe")}


def check_cycle(setup: Path, work: Path, game: str, expected: dict[str, bytes]) -> None:
    folder = work / f"{game} game folder"
    original = new_game(folder, game)
    log = work / "log.txt"
    options = ["/dir", str(folder), "/files-only", "/log", str(log)]
    assert run(setup, "/install", game, *options) == 0, log.read_text() if log.exists() else "install failed"
    assert without_setup(tree(folder)) == original | expected, "installed files differ from the package"
    assert run(setup, "/install", game, *options) == 0, "repair failed"
    assert without_setup(tree(folder)) == original | expected, "repair changed files"
    assert not (folder / "overlord-setup-staging").exists(), "staging folder left behind"
    # The installed uninstaller, as Windows' list of apps starts it.
    uninstaller = folder / "Overlord-Uninstall.exe"
    assert uninstaller.stat().st_size < 1 << 20, "uninstaller carries the packages"
    if os.name == "nt":
        assert run(uninstaller, "/uninstall", game, "/quiet", *options) == 0, "uninstall failed"
        for _ in range(60):
            if not uninstaller.exists():
                break
            time.sleep(0.5)
    else:
        assert run(setup, "/uninstall", game, "/quiet", *options) == 0, "uninstall failed"
    assert tree(folder) == original, "uninstall left or removed the wrong files"
    print(f"{game}: install, repair and uninstall keep everything else")


def check_finished(setup: Path, packages: dict[str, Path]) -> None:
    with tempfile.TemporaryDirectory(prefix="overlord-setup-test-") as directory:
        for game, path in packages.items():
            with zipfile.ZipFile(path) as archive:
                expected = {i.filename: archive.read(i) for i in archive.infolist() if not i.is_dir()}
            check_cycle(setup, Path(directory), game, expected)


def check_stand_ins() -> None:
    with tempfile.TemporaryDirectory(prefix="overlord-setup-test-") as directory:
        work = Path(directory)
        old = {"overlord.exe": "old", "h2-mod/scripts/killfeed_ducking.gsc": "old", "h2-mod/old/gone.lua": "old"}
        new = {"overlord.exe": "new", "h2-mod/scripts/killfeed_ducking.gsc": "new", "h2-mod/dxvk/dxgi.dll": "new"}
        mw1 = {"overlord.exe": "mw1", "overlord-mwr/dxvk/dxgi.dll": "mw1"}
        setups = {}
        for name, files in (("old", old), ("new", new)):
            setups[name] = work / f"{name}.exe"
            build_installer.build(setups[name], {"mw2": package(work / f"{name}.zip", files), "mw1": package(work / "MWR-VR-Test.zip", mw1)}, name)
        encoded = lambda files: {k: v.encode() for k, v in files.items()}
        check_cycle(setups["new"], work, "mw2", encoded(new))
        check_cycle(setups["new"], work, "mw1", encoded(mw1))

        # Update: files of the old version go, files of others stay.
        folder = work / "update"
        original = new_game(folder, "mw2")
        options = ["/dir", str(folder), "/files-only"]
        assert run(setups["old"], "/install", "mw2", *options) == 0 and run(setups["new"], "/install", "mw2", *options) == 0
        assert without_setup(tree(folder)) == original | encoded(new), "update left old files or removed others"
        assert not (folder / "h2-mod/old").exists(), "empty old folder left behind"
        assert "version: new (new)" in (folder / "overlord-setup-manifest.txt").read_text()

        # A manifest is data: it must not reach game files or leave the folder.
        outside = work / "outside.txt"
        outside.write_text("keep")
        manifest = folder / "overlord-setup-manifest.txt"
        good = manifest.read_text()
        for bad in ("../outside.txt", "MW2CR.exe", "players2/h2-mod/config.cfg", "mods/gfl/mod.ff", "/etc/x", "a/../../outside.txt"):
            manifest.write_text(good + bad + "\n")
            before = tree(folder)
            assert run(setups["new"], "/uninstall", "mw2", "/quiet", *options) == 1, f"accepted {bad}"
            assert tree(folder) == before and outside.exists(), f"{bad}: files removed before the check"

        # Wrong folder, wrong game, unsafe package.
        empty = work / "empty"
        empty.mkdir()
        assert run(setups["new"], "/install", "mw2", "/dir", str(empty), "/files-only") == 1 and not tree(empty)
        assert run(setups["new"], "/install", "mw1", *options) == 1, "installed MW1 into MW2"
        unsafe = work / "unsafe.exe"
        build_installer.build(unsafe, {"mw2": package(work / "unsafe.zip", new | {"players2/save": "x"})})
        fresh = work / "fresh"
        original = new_game(fresh, "mw2")
        assert run(unsafe, "/install", "mw2", "/dir", str(fresh), "/files-only") == 1
        assert tree(fresh) == original, "refused package changed the folder"
        for game, path in (("mw1", work / "new.zip"), ("mw2", work / "MWR-VR-Test.zip")):
            try:
                build_installer.check_package(game, path)
            except ValueError:
                continue
            raise AssertionError("swapped packages were accepted")
        print("update, damaged manifest and refused folders: ok")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--setup", type=Path)
    parser.add_argument("--mw2", type=Path)
    parser.add_argument("--mw1", type=Path)
    options = parser.parse_args()
    if options.setup:
        check_finished(options.setup.resolve(), {g: p for g, p in (("mw2", options.mw2), ("mw1", options.mw1)) if p})
    else:
        check_stand_ins()
