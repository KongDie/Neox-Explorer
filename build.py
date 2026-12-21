"""Build the original DX11 overlay as one x64 XMoonB plugin using w64devkit."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parent
OUT = ROOT / "out"
SRC = ROOT / "src"
DEPS = ROOT / "third_party"
IMGUI = DEPS / "imgui"
MH = DEPS / "minhook"
FLAGS = ["-m64", "-O2", "-DNOMINMAX", "-DNDEBUG", "-fno-ident"]
LIBS = ["-ld3d11", "-ld3dcompiler", "-ldxgi", "-ldwmapi", "-lgdi32", "-luser32", "-limm32"]
NOTICES = ("README.md", "LICENSE", "THIRD-PARTY.txt", "COPYING.MinGW-w64-runtime.txt")


def toolchain():
    if os.name != "nt":
        raise SystemExit("Use Windows x64 and w64devkit")
    if not shutil.which("g++"):
        kit = ROOT.parent.parent / "w64devkit/bin"
        if (kit / "g++.exe").is_file():
            os.environ["PATH"] = str(kit) + os.pathsep + os.environ["PATH"]
    if not all(shutil.which(t) for t in ("gcc", "g++", "windres")):
        raise SystemExit("Add w64devkit/bin to PATH")


def original():
    lines = (ROOT / "tests/original.sha256").read_text(encoding="ascii").splitlines()
    for line in lines:
        digest, name = line.split()
        data = (SRC / "overlay" / name).read_bytes()
        if name == "nxe_view.inl":
            # Only the displayed version differs from the archived UI.
            current = b'ImGui::TextDisabled("1.0");'
            if data.count(current) != 1:
                raise SystemExit("Incorrect panel version")
            data = data.replace(current, b'ImGui::TextDisabled("1.2");')
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit("Changed original Explorer file: " + name)
    print(f"Verified {len(lines)} original NeoX Explorer files", flush=True)


def vendor():
    sources = sorted(IMGUI.glob("*.cpp")) + sorted((MH / "src").glob("*.c")) + [MH / "src/hde/hde64.c"]
    stamp = hashlib.sha256()
    stamp.update(subprocess.check_output(["g++", "--version"]))
    stamp.update(repr(FLAGS).encode())
    for path in sorted(DEPS.rglob("*")):
        if path.is_file():
            stamp.update(path.relative_to(DEPS).as_posix().encode())
            stamp.update(path.read_bytes())
    cache = OUT / ("obj-" + stamp.hexdigest()[:16])
    cache.mkdir(parents=True, exist_ok=True)

    def compile_one(path):
        obj = cache / (path.stem + ".o")
        if not obj.is_file():
            compiler = ["gcc"] if path.suffix == ".c" else ["g++", "-std=c++17"]
            with tempfile.TemporaryDirectory(dir=cache) as work:
                subprocess.run(compiler + FLAGS + ["-c", path, "-o", "temp.o"], cwd=work, check=True)
                (Path(work) / "temp.o").replace(obj)
        return obj

    with ThreadPoolExecutor(max_workers=3) as pool:
        return list(pool.map(compile_one, sources))


def build(sdk, core):
    if not (sdk / "xmoonb/mod.hpp").is_file():
        raise SystemExit("Pass --sdk <XMoonB>/sdk")
    if not core.is_file() or core.name != "neox_explorer_core.py":
        raise SystemExit("Pass --core <private-directory>/neox_explorer_core.py")
    if core.is_relative_to(ROOT):
        raise SystemExit("Keep the standalone Python core outside the public repository")
    toolchain()
    objects = vendor()
    includes = ["-I" + str(d) for d in (sdk, DEPS, IMGUI, MH / "include", SRC / "overlay")]
    with tempfile.TemporaryDirectory(dir=OUT) as stage:
        tmp = Path(stage)
        subprocess.run(["windres", "-I", core.parent, "-i", SRC / "plugin.rc", "-O", "coff", "-o", "version.o"],
                       cwd=tmp, check=True)
        dll = tmp / "NeoxExplorer.dll"
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", *FLAGS, *includes,
                        SRC / "plugin.cpp", "version.o", *objects, "-static", "-shared", "-s",
                        # MinGW derives its preferred DLL base from the output name.
                        # Keep the random staging path out of that calculation.
                        "-Wl,--no-insert-timestamp", *LIBS, "-o", dll.name], cwd=tmp, check=True)
        if dll.read_bytes().count(core.read_bytes()) != 1:
            raise RuntimeError("Embedded core differs from the supplied file")
        archive = tmp / "NeoxExplorer-win-x64.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(dll, "plugin/" + dll.name)
            z.write(ROOT / "docs/preview.png", "NeoxExplorer/docs/preview.png")
            for file in NOTICES:
                z.write(ROOT / file, "NeoxExplorer/" + file)
        for path in (dll, archive):
            path.replace(OUT / path.name)
            print("Built", OUT / path.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, default=ROOT.parent / "XMoonB/sdk")
    parser.add_argument("--core", type=Path, required=True, help="Path to the separately supplied original script")
    args = parser.parse_args()
    build(args.sdk.resolve(), args.core.resolve())
