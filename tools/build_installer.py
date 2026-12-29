"""Build Overlord-Setup.exe, one installer for both games.

  python tools/build_installer.py --mw2 <client.zip> --mw1 <MWR-VR client.zip> [--output <exe>]

The packages are embedded unchanged: MW2 from tools/package_client.py, MW1 from
MWR-VR's tools/build_installer.py. Either may be left out; the window then offers
only the other game. Needs only the C# compiler that is part of Windows (or mcs).
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
CSC = Path(r"C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe")
SOURCE = ROOT / "tools/installer/Setup.cs"
REFERENCES = ["System.dll", "System.Core.dll", "System.Drawing.dll", "System.Windows.Forms.dll",
              "System.IO.Compression.dll", "System.IO.Compression.FileSystem.dll"]
# A file only that game's package has, so the two cannot be swapped.
MARKERS = {"mw2": "h2-mod/", "mw1": "overlord-mwr/"}


def check_package(game: str, package: Path) -> str:
    """Return the version recorded in the package, after checking it is this game's."""
    with zipfile.ZipFile(package) as archive:
        names = archive.namelist()
        if damaged := archive.testzip():
            raise ValueError(f"{package}: damaged entry {damaged}")
        if "overlord.exe" not in names or not any(name.startswith(MARKERS[game]) for name in names):
            raise ValueError(f"{package} is not a {game} client package")
        if len({name.lower() for name in names}) != len(names):
            raise ValueError(f"{package}: names differ only by case")
        for name in names:
            path = PurePosixPath(name)
            if "\\" in name or ":" in name or path.is_absolute() or ".." in path.parts:
                raise ValueError(f"{package}: unsafe path {name}")
        if "version.json" in names:
            return json.loads(archive.read("version.json"))["name"]
    return package.stem.removeprefix("MWR-VR-")


def compile_setup(output: Path, resources: dict[str, Path]) -> None:
    compiler = [str(CSC)] if CSC.is_file() else [shutil.which("mcs") or ""]
    if not compiler[0]:
        raise FileNotFoundError("No C# compiler (.NET Framework 4.x csc or mcs)")
    subprocess.run([*compiler, "/nologo", "/codepage:65001", "/target:winexe", "/optimize+", "/platform:anycpu", f"/out:{output}",
                    f"/win32icon:{ROOT / 'assets/icon/Icon.ico'}",
                    *([f"/win32manifest:{ROOT / 'tools/installer/setup.manifest'}"] if CSC.is_file() else []),
                    *(f"/reference:{name}" for name in REFERENCES),
                    *(f"/resource:{path},{name}" for name, path in resources.items()), str(SOURCE)], check=True)


def build(output: Path, packages: dict[str, Path], revision: str = "") -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="overlord-setup-") as directory:
        work = Path(directory)
        uninstaller = work / "uninstall.exe"
        compile_setup(uninstaller, {})  # The same program without payloads.
        resources = {"uninstall.exe": uninstaller}
        for game, package in packages.items():
            version = work / f"{game}.version"
            name = check_package(game, package)
            version.write_text(f"{name} ({revision[:7]})" if revision else name, encoding="utf-8")
            resources[f"{game}.zip"] = package.resolve()
            resources[version.name] = version
        compile_setup(output.resolve(), resources)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--mw2", type=Path)
    parser.add_argument("--mw1", type=Path)
    parser.add_argument("--revision", default="", help="Commit shown after both versions")
    parser.add_argument("--output", type=Path, default=ROOT / "output/setup/Overlord-Setup.exe")
    args = parser.parse_args()
    packages = {game: path for game, path in (("mw2", args.mw2), ("mw1", args.mw1)) if path}
    if not packages:
        parser.error("give --mw2, --mw1 or both")
    try:
        build(args.output, packages, args.revision)
    except (OSError, ValueError, KeyError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Setup failed: {error}\n")
    print(f"Created {args.output} ({args.output.stat().st_size // 1024} KB) for {', '.join(packages)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
