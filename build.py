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
NOTICES = ("README.md", "CHANGELOG.md", "LICENSE", "THIRD-PARTY.txt", "COPYING.MinGW-w64-runtime.txt")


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
    # These four files now implement live updates. Exercise them in verify.py.
    changed = {"nxe_adapter.inl", "nxe_model.hpp", "nxe_tree.hpp", "nxe_view.inl"}
    verified = 0
    for line in lines:
        digest, name = line.split()
        if name in changed:
            continue
        data = (SRC / "overlay" / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit("Changed original Explorer file: " + name)
        verified += 1
    print(f"Verified {verified} unmodified original Explorer files", flush=True)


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


# Dependencies are installed before the modules that import them.
MODULES = ("host", "state", "values", "hierarchy", "inspector", "console",
           "watch", "expressions", "mcp", "dispatch")


def module_sources():
    paths = {"bootstrap": SRC / "bootstrap.py"}
    paths.update({name: SRC / "_xmb_nxe" / (name + ".py") for name in MODULES})
    sources = {}
    for name, path in paths.items():
        text = path.read_text(encoding="utf-8")
        compile(text, str(path.relative_to(ROOT)), "exec", dont_inherit=True)
        if ')NXEPY"' in text:
            raise ValueError("C++ raw string delimiter in " + str(path))
        sources[name] = text
    return sources


def write_modules(tmp, sources):
    with (tmp / "nxe_modules.inc").open("w", encoding="utf-8", newline="\n") as out:
        out.write('static constexpr char python_bootstrap[] = R"NXEPY('
                  + sources["bootstrap"] + ')NXEPY";\n')
        out.write('static constexpr struct { const char *name, *source; } python_modules[] = {\n')
        for name in MODULES:
            out.write('    {"' + name + '", R"NXEPY(' + sources[name] + ')NXEPY"},\n')
        out.write('};\n')


def check_modules(contents, sources):
    for name, text in sources.items():
        if contents.count(text.encode("utf-8")) != 1:
            raise RuntimeError("Embedded module mismatch: " + name)


def build(sdk, destination=OUT):
    if not (sdk / "xmoonb/mod.hpp").is_file():
        raise SystemExit("Pass --sdk <XMoonB>/sdk")
    sources = module_sources()
    toolchain()
    objects = vendor()
    includes = ["-I" + str(d) for d in (sdk, DEPS, IMGUI, MH / "include", SRC / "overlay")]
    destination.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination) as stage:
        tmp = Path(stage)
        write_modules(tmp, sources)
        subprocess.run(["windres", "-i", SRC / "plugin.rc", "-O", "coff", "-o", "version.o"],
                       cwd=tmp, check=True)
        dll = tmp / "NeoxExplorer.dll"
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", *FLAGS, *includes, "-I" + str(tmp),
                        SRC / "plugin.cpp", SRC / "mcp/server.cpp", "version.o", *objects, "-static", "-shared", "-s",
                        # MinGW derives its preferred DLL base from the output name.
                        # Keep the random staging path out of that calculation.
                        "-Wl,--no-insert-timestamp", *LIBS, "-lws2_32", "-lbcrypt", "-lcrypt32", "-o", dll.name], cwd=tmp, check=True)
        check_modules(dll.read_bytes(), sources)
        archive = tmp / "NeoxExplorer-win-x64.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(dll, "plugin/" + dll.name)
            for doc in ("preview-mcp.png", "mcp-script.png", "MCP.md", "DeepSeek.md"):
                z.write(ROOT / "docs" / doc, "NeoxExplorer/docs/" + doc)
            for file in NOTICES:
                z.write(ROOT / file, "NeoxExplorer/" + file)
        for path in (dll, archive):
            path.replace(destination / path.name)
            print("Built", destination / path.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, default=ROOT.parent / "XMoonB/sdk")
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()
    build(args.sdk.resolve(), args.out.resolve())
