"""Test only freshly built packages in temporary, game-free hosts."""
from pathlib import Path
import ctypes as C
from ctypes import wintypes as W
import sys
import time
import os
import shutil
import zipfile
import tempfile
import subprocess

ROOT=Path(__file__).resolve().parents[1]

def wait(predicate, timeout=6):
    end=time.monotonic()+timeout
    while time.monotonic()<end:
        result=predicate()
        if result:
            return result
        time.sleep(.015)
    raise AssertionError("Timed out: "+str(predicate.__code__.co_firstlineno))

def smoke(game,mode):
    u=C.WinDLL("user32")
    def api(name, result,*args):
        f=getattr(u,name)
        f.argtypes=args
        f.restype=result
        return f
    find=api('FindWindowExW',W.HWND,W.HWND,W.HWND,W.LPCWSTR,W.LPCWSTR)
    pid=api('GetWindowThreadProcessId',W.DWORD,W.HWND,C.POINTER(W.DWORD))
    visible=api('IsWindowVisible',W.BOOL,W.HWND)
    control=api('GetDlgItem',W.HWND,W.HWND,C.c_int)
    post=api('PostMessageW',W.BOOL,W.HWND,W.UINT,W.WPARAM,W.LPARAM)
    send=api('SendMessageW',W.LPARAM,W.HWND,W.UINT,W.WPARAM,W.LPARAM)
    gettext=api("GetWindowTextW",C.c_int,W.HWND,W.LPWSTR,C.c_int)
    def own_window():
        win=None
        while True:
            win=find(None,win,"XMoonB.NeoxExplorer.Window",None)
            if not win:
                return None
            owner=W.DWORD()
            pid(win,C.byref(owner))
            if owner.value==os.getpid():
                return win
    def read_text(hwnd):
        buf=C.create_unicode_buffer(8192)
        gettext(hwnd,buf,len(buf))
        return buf.value
    root=game/'XMoonB'
    log=root/'LogOutput.log'
    def logs():
        return log.read_text(encoding='utf8',errors='replace') if log.exists() else ""
    engine=C.CDLL(str(game/"neox_engine.dll"))
    version=C.CDLL(str(game/"version.dll"))
    try:
        wait(lambda:version.XMoonB_Status()==1)
        if mode in ("disabled","collision","unmarked"):
            assert not own_window()
            if mode=="disabled": assert "[plugin] neoxexplorer  disabled" in logs()
            if mode=="collision": assert "duplicate module ID" in logs()
            if mode=="unmarked": assert "ready 0/0" in logs()
            return
        wait(lambda:"F7 ready" in logs())
        assert "[plugin] neoxexplorer 1.0.0 active" in logs()
        if mode=="python":
            assert "starting on Python main thread" in logs()
        win=wait(own_window)
        assert not visible(win)
        # Only send F7 messages to this test process's own tool window.
        def f7():
            assert post(win,0x100,0x76,1)
            assert post(win,0x101,0x76,0xc0000001)
        f7()
        wait(lambda:visible(win))
        wait(lambda:send(control(win,103),0x1105,0,0)==1)
        wait(lambda:send(control(win,108),0x1004,0,0)==4)
        assert 'neox' in read_text(control(win,119))
        assert post(win,0x111,105,0) # Modules
        wait(lambda:send(control(win,109),0x1004,0,0)==1)
        assert version.XMoonB_PostCommand(b"gameapi neox")
        wait(lambda:"get string engine" in read_text(control(win,110)))
        assert version.XMoonB_PostCommand(b"plugins.toggle neoxexplorer")
        wait(lambda:"disabled on next restart" in logs())
        assert (root/"config/disabled.txt").read_text().splitlines()==['neoxexplorer']
        assert version.XMoonB_PostCommand(b"plugins.toggle neoxexplorer")
        wait(lambda:"enabled on next restart" in logs())
        assert not (root/"config/disabled.txt").read_text().strip()
        f7()
        wait(lambda:not visible(win))
        f7()
        wait(lambda:visible(win))
        assert post(win,0x10,0,0)
        wait(lambda:not visible(win))
        assert version.XMoonB_PostCommand(b"explorer.toggle")
        wait(lambda:visible(win))
        wait(lambda:logs().count("F7 window shown")==3)
        assert engine
    finally:
        version.XMoonB_RequestStop()
        try:
            wait(lambda:version.XMoonB_Status() in (-1,2))
        finally:
            print(logs(),flush=True)
    wait(lambda:not own_window())
    assert "Explorer stopped" in logs()

def run(framework):
    sys.path.insert(0,str(framework))
    import modkit as mk
    source=ROOT/"out/NeoxExplorer.dll"
    with tempfile.TemporaryDirectory(prefix="explorer-test-",dir=ROOT/"out") as folder:
        base=Path(folder)
        game=base/"game"
        root=game/"XMoonB"
        with zipfile.ZipFile(framework/'out/dist/XMoonB-NeoX-win-x64.zip') as z:
            z.extractall(game)
        with zipfile.ZipFile(ROOT/'out/NeoxExplorer-win-x64.zip') as z:
            assert z.read("plugin/NeoxExplorer.dll")==source.read_bytes()
            assert sum(n.endswith(".dll") for n in z.namelist())==1
            z.extractall(root)
        plugin=root/"plugin"
        (root/"config").mkdir(exist_ok=True)
        engine=base/"mock.c"
        engine.write_text("__declspec(dllexport) int fixture(void){ return 1; }\n",encoding="ascii")
        mk.compile_sources([engine],game/"neox_engine.dll")
        for mode in ("native","python","disabled","collision","unmarked"):
            settings="[NeoX]\nEnabled=1\nSettleMs=10\nTickMs=16\nTimeoutMs=2000\n"
            if mode=="python":
                settings+=f"Python=required\nPythonModule=python{sys.version_info.major}{sys.version_info.minor}.dll\nReadyModules=sys\n"
            (root/"loader.ini").write_text(settings,encoding="ascii")
            (root/"config/disabled.txt").write_text("neoxexplorer\n" if mode=="disabled" else "",encoding="ascii")
            if mode=="collision":
                shutil.copy2(source,plugin/"neoxexplorer.xmb.dll")
            if mode=="unmarked":
                (plugin/"neoxexplorer.xmb.dll").unlink()
                (plugin/"NeoxExplorer.dll").unlink()
                shutil.copy2(game/"neox_engine.dll",plugin/"Helper.dll")
            try:
                subprocess.run([sys.executable,"-B",__file__,game,mode],timeout=25,check=True,cwd=base)
            except Exception:
                print((root/"LogOutput.log").read_text(encoding="utf8"))
                raise
            print("PASS",mode,flush=True)
        client=base/"client"
        (client/"plugin").mkdir(parents=True)
        shutil.copy2(source,client/"plugin")
        shutil.copy2(framework/"out"/mk.RUNTIME,client)
        move=base/"demo.move.cpp"
        move.write_text(mk.template_code("demo.move",True),encoding="utf8")
        mk.mod(move,client)
        subprocess.run([sys.executable,"-B",ROOT/"tests/commands.py",client,framework],
                       cwd=base,check=True,timeout=45)
        print("PASS shared game objects, commands and lifetime",flush=True)

if __name__=="__main__":
    if len(sys.argv)==3:
        smoke(Path(sys.argv[1]),sys.argv[2])
    else:
        run(Path(sys.argv[1]).resolve())
