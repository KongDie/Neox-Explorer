"""Build the standalone NeoX Explorer plugin with the XMoonB SDK and w64devkit."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

ROOT=Path(__file__).resolve().parent
OUT=ROOT/"out"

def build(sdk):
    if os.name!="nt" or not (sdk/"xmoonb/mod.hpp").is_file():
        raise SystemExit("Use Windows x64 and pass --sdk <XMoonB>/sdk")
    if not shutil.which("g++"):
        kit=ROOT.parent.parent/"w64devkit/bin"
        if (kit/"g++.exe").is_file():
            os.environ["PATH"]=str(kit)+os.pathsep+os.environ["PATH"]
    if not shutil.which("g++") or not shutil.which("windres"):
        raise SystemExit("Add w64devkit/bin to PATH")
    OUT.mkdir(exist_ok=True)
    src=ROOT/"src"
    with tempfile.TemporaryDirectory(dir=OUT) as stage:
        tmp=Path(stage)
        subprocess.run(["windres","-i",str(src/"plugin.rc"),"-O","coff","-o","version.o"],cwd=tmp,check=True)
        subprocess.run(["g++","-std=c++17","-m64","-Wall","-Wextra","-Wpedantic","-O2",
                        "-DUNICODE","-D_UNICODE","-DWIN32_LEAN_AND_MEAN","-DNOMINMAX",
                        "-I"+str(sdk),str(src/"plugin.cpp"),str(src/"window.cpp"),"version.o",
                        "-static","-shared","-s","-lcomctl32","-lgdi32","-luser32",
                        "-o","NeoxExplorer.dll"],cwd=tmp,check=True)
        dll=tmp/"NeoxExplorer.dll"
        archive=tmp/"NeoxExplorer-win-x64.zip"
        with zipfile.ZipFile(archive,"w",zipfile.ZIP_DEFLATED) as z:
            z.write(dll,"plugin/"+dll.name)
            for file in ("README.md","LICENSE","COPYING.MinGW-w64-runtime.txt"):
                z.write(ROOT/file,"NeoxExplorer/"+file)
        for p in (dll,archive):
            p.replace(OUT/p.name)
            print("Built",OUT/p.name)

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk",type=Path,default=ROOT.parent/"XMoonB/sdk")
    build(parser.parse_args().sdk.resolve())
