"""Exercise both release archives in a private test process with a hidden DX11 surface."""
import ctypes as C
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import types
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def wait(test, timeout=10):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if test():
            return
        time.sleep(.02)
    raise AssertionError(f"timeout at line {test.__code__.co_firstlineno}")


def mock_game():
    class Widget:
        def __init__(self, name, children=()):
            self.name, self.kids = name, children

        def getName(self):
            return self.name

        def __repr__(self):
            return f"Widget({self.name!r})"

        def getChildren(self):
            return self.kids

        def getChildrenCount(self):
            return len(self.kids)

    scene = Widget("Scene", [Widget("Button")])
    callbacks = []
    for name in ("cc", "world", "game_kernel", "math3d", "common_tools", "common_tools.timer"):
        sys.modules[name] = types.ModuleType(name)
    sys.modules["cc"].Director = types.SimpleNamespace(
        getInstance=lambda: types.SimpleNamespace(getRunningScene=lambda: scene))
    sys.modules["common_tools"].timer = sys.modules["common_tools.timer"]
    sys.modules["common_tools"].timer.addRepeatTimer = lambda dt, cb: callbacks.append((dt, cb))
    return callbacks


def verify_core(core, pump):
    def query(action, **payload):
        core.nxe_submit(702, action, json.dumps(payload))
        pump()
        reply, = json.loads(core.nxe_poll())
        assert reply["id"] == 702 and reply["ok"] and reply["action"] == action, reply
        return reply["data"]

    root, = query("roots")["roots"]
    assert root["label"] == "[UI] Running Scene"
    child, = query("children", oid=root["oid"])["items"]
    assert "Button" in child["label"]
    assert query("inspect", oid=child["oid"])["type"] == "Widget"
    assert "Button" in query("eval", code="sel.getName()", guard=True)["output"]
    assert "42" in query("eval", code="6*7")["output"]
    assert query("eval", code="print('中文')")["stdout"].strip() == "中文"
    assert "Button" in query("watch", paths=["sel.name"])["watches"][0]["text"]
    print("PASS original roots / children / inspect / console / watch", flush=True)


def exercise_panels(engine, core, pump, data):
    # The fixture has a fixed 1280x720 client area. Drive the original
    # ImGui controls, without using the desktop's cursor or keyboard.
    def click(x, y, action):
        for state in (0, 1, -1):
            engine.mouse(x, y, state)
            assert engine.frame(None) > 10000
        pump()
        replies = [reply for reply in core._out_list if reply["action"] == action]
        assert replies and replies[0]["ok"], (action, core._out_list)
        assert engine.frame(data) > 10000
        assert not core._out_list
        return replies[0]["data"]

    assert "Button" in click(30, 208, "children")["items"][0]["label"]
    assert click(100, 236, "inspect")["type"] == "Widget"
    assert "Widget" in click(398, 514, "eval")["output"]
    print("PASS ImGui expand node / select child / execute console", flush=True)


def smoke(game, mode):
    callbacks = mock_game()
    log = game / "XMoonB/LogOutput.log"

    def logs():
        return log.read_text(encoding="utf8", errors="replace") if log.exists() else ""

    engine = C.CDLL(str(game / "neox_engine.dll"))
    engine.frame.argtypes = [C.c_void_p]
    result = engine.setup()
    assert result == 0, f"DX11 test device: {result:#x}"
    assert engine.frame(None) == 0
    loader = C.CDLL(str(game / "version.dll"))
    try:
        if mode == "worker":
            # The initial pending call expires before this interpreter resumes.
            time.sleep(.8)
        wait(lambda: loader.XMoonB_Status() == 1)
        if mode in ("disabled", "collision", "unmarked"):
            expected = {"disabled": "neoxexplorer  disabled", "collision": "duplicate module ID",
                        "unmarked": "ready 0/0"}[mode]
            assert expected in logs(), logs()
            assert not callbacks and engine.frame(None) == 0
            return
        assert "neoxexplorer 1.0.0 active" in logs()
        if mode == "worker":
            assert "starting on native worker" in logs()
        elif mode == "python":
            assert "starting on Python main thread" in logs()
        if mode == "off":
            assert "Python=off" in logs() and not callbacks
        else:
            wait(lambda: "nxe_submit / nxe_poll" in logs())
            assert len(callbacks) == 1 and callbacks[0][0] == .02
        assert engine.frame(None) >= 0
        if callbacks:
            core = sys.modules["__main__"]._xmb_nxe_core
            pump = callbacks[0][1]
            # The actual C++ view must have posted the initial roots request.
            assert core._in_queue.qsize() == 1
            pump()
            assert core._out_list[0]["action"] == "roots"
            assert core._out_list[0]["data"]["roots"][0]["label"] == "[UI] Running Scene"
        data = C.create_string_buffer(1280*720*4)
        counts = [engine.frame(data)]
        if callbacks:
            assert not core._out_list, "ImGui did not consume Python replies"
        if mode == "python":
            exercise_panels(engine, core, pump, data)
            (ROOT / "out/preview.rgba").write_bytes(data.raw)
        for key in (0x76, 0x76, 0x2D, 0x2D):  # F7, F7, Insert, Insert
            engine.key(key)
            counts.append(engine.frame(None))
        print(mode, "visible pixels", counts, flush=True)
        assert counts[1::2] == [0, 0] and min(counts[::2]) > 10000, counts
        assert engine.resize() == 0
        assert engine.frame(None) > 10000
        if callbacks:
            verify_core(core, pump)
    finally:
        loader.XMoonB_RequestStop()
        try:
            wait(lambda: loader.XMoonB_Status() in (-1, 2))
            assert loader.XMoonB_Status() == 2
            assert engine.frame(None) == 0
        finally:
            print(logs(), flush=True)
            engine.finish()


def verify(framework, core_path):
    sys.path.insert(0, str(ROOT))
    import build
    build.toolchain()
    build.original()
    dll = ROOT / "out/NeoxExplorer.dll"
    contents = dll.read_bytes()
    core = core_path.read_bytes()
    assert contents.count(core) == 1
    print("embedded core SHA-256", hashlib.sha256(core).hexdigest(), flush=True)
    with tempfile.TemporaryDirectory(prefix="host-", dir=ROOT / "out") as temp:
        game = Path(temp)
        root = game / "XMoonB"
        with zipfile.ZipFile(framework / "out/dist/XMoonB-NeoX-win-x64.zip") as package:
            assert not any("explorer" in n.lower() for n in package.namelist())
            package.extractall(game)
        with zipfile.ZipFile(ROOT / "out/NeoxExplorer-win-x64.zip") as package:
            assert package.read("plugin/NeoxExplorer.dll") == contents
            assert sum(n.endswith(".dll") for n in package.namelist()) == 1
            assert not any(n.endswith(".py") for n in package.namelist())
            package.extractall(root)
        subprocess.run(["g++", "-std=c++17", "-static", "-shared", ROOT / "tests/host.cpp",
                        "-ld3d11", "-ldxgi", "-o", game / "neox_engine.dll"], check=True)
        plugin = root / "plugin"
        (root / "config").mkdir(exist_ok=True)
        for mode in ("python", "worker", "off", "disabled", "collision", "unmarked"):
            print("Testing", mode, flush=True)
            settings = ("[NeoX]\nEnabled=1\nSettleMs=10\nTickMs=16\nTimeoutMs=10000\n"
                        f"PythonModule=python{sys.version_info.major}{sys.version_info.minor}.dll\n")
            if mode == "worker":
                settings += "Python=auto\nPendingMs=150\n"
            elif mode == "off":
                settings += "Python=off\n"
            else:
                settings += "Python=required\nReadyModules=sys\n"
            (root / "loader.ini").write_text(settings, encoding="ascii")
            (root / "config/disabled.txt").write_text(
                "neoxexplorer\n" if mode == "disabled" else "", encoding="ascii")
            if mode == "collision":
                shutil.copyfile(dll, plugin / "neoxexplorer.xmb.dll")
            if mode == "unmarked":
                (plugin / "neoxexplorer.xmb.dll").unlink()
                shutil.copyfile(game / "neox_engine.dll", plugin / dll.name)
            subprocess.run([sys.executable, "-B", Path(__file__).resolve(), "--test", game, mode],
                           cwd=game, check=True, timeout=35)
    print("PASS package separation, DX11 / F7 / Insert / resize / stop, Python, worker and discovery")


if __name__ == "__main__":
    if sys.argv[1] == "--test":
        smoke(Path(sys.argv[2]), sys.argv[3])
    else:
        import argparse
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("framework", type=Path)
        parser.add_argument("--core", type=Path, required=True)
        args = parser.parse_args()
        verify(args.framework.resolve(), args.core.resolve())
