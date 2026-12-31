"""Exercise both release archives in a private test process with a hidden DX11 surface."""
import ctypes as C
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import types
import zipfile
import mcp_smoke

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


def verify_timer_startup(install, modules):
    callbacks = mock_game()
    timer = sys.modules["common_tools.timer"]
    backend = None

    def add_repeat_timer(dt, callback):
        return backend.callback(dt, callback)

    def rolled_back():
        return not any(k == "_xmb_nxe" or k.startswith("_xmb_nxe.") for k in sys.modules)

    timer.addRepeatTimer = add_repeat_timer
    startup = install(modules)
    assert next(startup) == "timer_pending"
    package = sys.modules["_xmb_nxe"]
    assert not package._ready and not callbacks
    assert next(startup) == "timer_pending" and sys.modules["_xmb_nxe"] is package
    startup.close()
    assert rolled_back() and not callbacks

    # A different registration error must keep its traceback and stop retrying.
    startup = install(modules)
    assert next(startup) == "timer_pending"
    backend = object()
    try:
        next(startup)
    except AttributeError as exc:
        assert "'object' object has no attribute 'callback'" in str(exc)
    else:
        raise AssertionError("unexpected timer error was ignored")
    assert rolled_back() and not callbacks

    # Some hosts finish loading by publishing a new module instead of filling
    # in the original callback provider. Keep the console binding in sync.
    backend = None
    startup = install(modules)
    assert next(startup) == "timer_pending"
    replacement = types.ModuleType("common_tools.timer")
    replacement.addRepeatTimer = lambda dt, cb: callbacks.append((dt, cb))
    sys.modules["common_tools"].timer = sys.modules["common_tools.timer"] = replacement
    assert next(startup, None) is None
    package = sys.modules["_xmb_nxe"]
    assert package._ready and package.state.env["timer"] is replacement
    assert next(install(modules), None) is None
    assert callbacks == [(.02, package.dispatch._pump)]
    print("PASS waiting for timer / cancel / unrelated error / replaced timer module", flush=True)


def verify_handlers(pkg, pump):
    def query(action, **payload):
        pkg.dispatch.nxe_submit(702, action, json.dumps(payload))
        pump()
        reply, = json.loads(pkg.dispatch.nxe_poll())
        assert reply["id"] == 702 and reply["ok"] and reply["action"] == action, reply
        return reply["data"]

    root, = query("roots")["roots"]
    assert root["label"] == "[UI] Running Scene"
    child, = query("children", oid=root["oid"])["items"]
    assert "Button" in child["label"]
    assert query("inspect", oid=child["oid"])["type"] == "Widget"
    match, = query("search", scope="ui", query="Button")["results"]
    assert match["oid"] == child["oid"]
    sys.modules["math3d"].vector = lambda *xyz: xyz
    assert query("set", oid=child["oid"], op="m3d_pos", val=[1, 2, 3])["ok"]
    assert pkg.state.env["sel"].position == (1., 2., 3.)
    assert "Button" in query("eval", code="sel.getName()", guard=True)["output"]
    assert "42" in query("eval", code="6*7")["output"]
    assert query("eval", code="print('中文')")["stdout"].strip() == "中文"
    assert "Button" in query("watch", paths=["sel.name"])["watches"][0]["text"]
    print("PASS original roots / children / inspect / console / watch", flush=True)

    # Drive the packaged backend directly after shutdown, without frame pacing.
    scene = sys.modules["cc"].Director.getInstance().getRunningScene()
    Widget = type(scene)
    root, = query("roots")["roots"]
    branch = {"oid": root["oid"], "offset": 0}
    for index in range(1000):
        scene.kids[:] = [Widget(str(index))]
        page, = query("sync", branches=[branch])["pages"]
        assert page["items"][0]["label"].startswith(str(index) + " ")
        assert len(pkg.state.objects) == len(pkg.state.object_ids) == 2
    scene.kids[:] = [Widget(str(i)) for i in range(2001)]
    update = query("sync", branches=[branch])
    assert update["oversized"] == [root["oid"]] and not update["pages"]
    last = query("children", oid=root["oid"], offset=2000)
    assert last["total"] == 2001 and len(last["items"]) == 1 and last["offset"] == 2000
    scene.kids[:] = [Widget("Left", [Widget("Moving")]), Widget("Right", [])]
    page, = query("sync", branches=[branch])["pages"]
    pair = [{"oid": row["oid"]} for row in page["items"]]
    moving, = query("children", **pair[0])["items"]
    query("inspect", oid=moving["oid"])
    scene.kids[1].kids.append(scene.kids[0].kids.pop())
    moved = query("sync", branches=pair)
    assert moved["pages"][1]["items"][0]["oid"] == moving["oid"]
    assert pkg.state.env["sel"] is scene.kids[1].kids[0]
    print("PASS 1000 replacements / large branch fallback / move between parents", flush=True)


def receive(engine, pkg, pump, history, action, start, data=None):
    # Both the framework callback and engine timer are asynchronous.
    # Observe completed engine requests without racing nxe_poll for replies.
    end = time.monotonic() + 3
    while time.monotonic() < end:
        pump()
        assert engine.frame(data) > 10000
        matches = [r for name, r in history[start:] if name == action]
        if matches and not pkg.dispatch._out_list:
            assert engine.frame(data) > 10000
            return matches[-1]
        time.sleep(.015)
    raise AssertionError((action, [name for name, row in history[start:]], pkg.dispatch._in_queue.qsize()))


def exercise_panels(engine, pkg, pump, data, history):
    # The fixture has a fixed 1280x720 client area. Drive the original
    # ImGui controls, without using the desktop's cursor or keyboard.
    def click(x, y, action=None):
        start = len(history)
        for state in (0, 1, -1):
            engine.mouse(x, y, state)
            assert engine.frame(None) > 10000
        if action:
            return receive(engine, pkg, pump, history, action, start, data)

    def live():
        return receive(engine, pkg, pump, history, "sync", len(history), data)

    assert "Button" in click(30, 208, "children")["items"][0]["label"]
    inspected = click(100, 236, "inspect")
    assert inspected["type"] == "Widget"
    assert "Widget" in click(398, 514, "eval")["output"]
    (ROOT / "out/preview.rgba").write_bytes(data.raw)
    print("PASS ImGui expand node / select child / execute console", flush=True)

    scene = sys.modules["cc"].Director.getInstance().getRunningScene()
    button = scene.kids[0]
    button.name = "Renamed"
    scene.kids.insert(0, type(button)("Added"))
    update = live()
    page, = update["pages"]
    assert page["total"] == 2
    assert page["items"][1]["oid"] == inspected["oid"]
    assert "Renamed" in page["items"][1]["label"]
    assert update["scalars"]["name"] == repr("Renamed")
    assert pkg.state.env["sel"] is button
    # Click the newly inserted first row. Its identity has changed.
    assert click(100, 236, "inspect")["oid"] == page["items"][0]["oid"]
    assert pkg.state.env["sel"] is scene.kids[0]
    start = len(history)
    click(100, 264)
    click(100, 236)
    wait(lambda: pkg.dispatch._in_queue.qsize() >= 2, 3)
    final = receive(engine, pkg, pump, history, "inspect", start, data)
    assert final["oid"] == page["items"][0]["oid"]
    assert pkg.state.env["sel"] is scene.kids[0]
    print("PASS quick selection changes before the next engine tick", flush=True)
    del scene.kids[0]
    update = live()
    assert page["items"][0]["oid"] in update["retired"]
    assert pkg.state.env["sel"] is None
    assert update["pages"][0]["total"] == 1
    button.name = "Button"
    click(30, 208)  # collapse Running Scene
    print("PASS Live insert, rename, select new row, delete, stale selection", flush=True)

    calls = []

    class Scene:
        def __repr__(self):
            calls.append("repr")
            return "blocked"

        def __dir__(self):
            calls.append("dir")
            return ["heavy"]

        @property
        def heavy(self):
            calls.append("property")
            return 1

        def getDescription(self):
            calls.append("getter")
            return "blocked"

        def get_models(self):
            calls.append("models")
            return []

    active = Scene()
    active.title = "Preview"
    world = sys.modules["world"]
    world.get_active_scene = lambda: active
    world.get_scene_list = lambda: [active]
    update = live()
    assert not update["pages"], "collapsed branch was refreshed"
    assert update["roots"][1]["label"] == "[3D] Active Scene"
    detail = click(100, 236, "inspect")
    assert detail["type"] == "Scene", detail
    assert pkg.state.env["sel"] is active
    assert any(row["name"] == "heavy" and not row["editable"] for row in detail["attrs"])
    assert any(row["name"] == "get_models" for row in detail["methods"])
    assert not calls, calls
    (ROOT / "out/active-scene.rgba").write_bytes(data.raw)
    current_id = detail["oid"]
    active = Scene()
    changed = live()
    assert current_id in changed["retired"] and pkg.state.env["sel"] is None
    assert changed["roots"][1]["oid"] != current_id
    assert not calls
    del world.get_active_scene, world.get_scene_list
    live()
    print("PASS ImGui Active Scene click / descriptors skipped / scene replacement", flush=True)

    # Panel hidden: no new automatic hierarchy requests.
    engine.key(0x76)
    assert engine.frame(None) == 0
    time.sleep(.6)
    assert engine.frame(None) == 0
    assert pkg.dispatch._in_queue.empty()
    engine.key(0x76)
    assert engine.frame(None) > 10000
    live()
    print("PASS hidden overlay pauses automatic refresh", flush=True)


def smoke(game, mode):
    callbacks = mock_game()
    if mode in ("worker", "timer_stop"):
        attempts = []
        backend = None
        timer = sys.modules["common_tools.timer"]
        register = timer.addRepeatTimer

        def delayed_timer(dt, callback):
            attempts.append((time.monotonic(), callback))
            return backend.callback(dt, callback)

        timer.addRepeatTimer = delayed_timer
    if mode == "worker":
        del sys.modules["game_kernel"]
    root = game / "XMoonB"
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
        assert "neoxexplorer 1.3.1 active" in logs()
        if mode == "worker":
            assert "starting on native worker" in logs()
        elif mode == "python":
            assert "starting on Python main thread" in logs()
        if mode in ("worker", "timer_stop"):
            wait(lambda: "Waiting for common_tools.timer" in logs())
            assert not callbacks and not sys.modules["_xmb_nxe"]._ready
            assert "nxe_submit / nxe_poll" not in logs()
            assert engine.frame(None) > 10000
            if mode == "timer_stop":
                return
            wait(lambda: len(attempts) >= 2)
            assert attempts[1][0] - attempts[0][0] >= .4
            backend = types.SimpleNamespace(callback=register)
        if mode == "off":
            assert "Python=off" in logs() and not callbacks
        else:
            wait(lambda: "nxe_submit / nxe_poll" in logs())
            assert len(callbacks) == 1 and callbacks[0][0] == .02
        assert engine.frame(None) >= 0
        if callbacks:
            pkg = sys.modules["_xmb_nxe"]
            assert pkg._ready and not hasattr(sys.modules["__main__"], "_xmb_nxe_core")
            assert not hasattr(sys.modules["__main__"], "_xmb_nxe_startup")
            assert callbacks[0][1] is pkg.dispatch._pump
            if mode == "worker":
                assert logs().count("Waiting for common_tools.timer") == 1
                assert "Traceback" not in logs() and len(attempts) == 3
                assert all(cb is pkg.dispatch._pump for _, cb in attempts)
                assert pkg.state.env["GK"] is None and "game_kernel" not in sys.modules
                print("PASS delayed timer / same pump / one registration", flush=True)
            pump = callbacks[0][1]
            history = []
            for name, handler in list(pkg.dispatch._HANDLERS.items()):
                def record(payload, fn=handler, action=name):
                    result = fn(payload)
                    history.append((action, result))
                    return result
                pkg.dispatch._HANDLERS[name] = record
            startup = receive(engine, pkg, pump, history, "roots", 0)
            assert startup["roots"][0]["label"] == "[UI] Running Scene"
        data = C.create_string_buffer(1280*720*4)
        counts = [engine.frame(data)]
        if mode == "python":
            exercise_panels(engine, pkg, pump, data, history)
        if mode == "worker":
            for x, y, action in ((30, 208, "children"), (100, 236, "inspect")):
                start = len(history)
                for mouse in (0, 1, -1):
                    engine.mouse(x, y, mouse)
                    assert engine.frame(None) > 10000
                receive(engine, pkg, pump, history, action, start, data)
            assert pkg.state.env["sel"].name == "Button"
        if mode in ("python","worker"):
            assert "MCP ready" not in logs()
            mcp_smoke.exercise(root, engine, pkg, pump, data, logs, mode)
        for key in (0x76, 0x76, 0x2D, 0x2D):  # F7, F7, Insert, Insert
            engine.key(key)
            counts.append(engine.frame(None))
        print(mode, "visible pixels", counts, flush=True)
        assert counts[1::2] == [0, 0] and min(counts[::2]) > 10000, counts
        assert engine.resize() == 0
        assert engine.frame(None) > 10000
    finally:
        loader.XMoonB_RequestStop()
        try:
            wait(lambda: loader.XMoonB_Status() in (-1, 2))
            assert loader.XMoonB_Status() == 2
            assert engine.frame(None) == 0
            if mode == "timer_stop":
                assert not callbacks and "_xmb_nxe" not in sys.modules
                assert not hasattr(sys.modules["__main__"], "_xmb_nxe_startup")
                print("PASS stop while waiting for callback provider", flush=True)
        finally:
            print(logs(), flush=True)
            engine.finish()
    if callbacks:
        pump()
        pkg.dispatch.nxe_poll()
        verify_handlers(pkg, pump)
        if mode == "worker":
            # Some hosts publish their managers only after scene startup.
            kernel = sys.modules["game_kernel"] = types.ModuleType("game_kernel")
            kernel.g_ui_mgr = object()
            pkg.dispatch.nxe_submit(703, "roots", "{}")
            pump()
            reply, = json.loads(pkg.dispatch.nxe_poll())
            assert reply["ok"] and pkg.state.env["GK"] is kernel
            assert "[Core] UIManager" in [row["label"] for row in reply["data"]["roots"]]
            pkg.state.env["GK"] = None
            pump()
            assert pkg.state.env["GK"] is None
            print("PASS absent and late game_kernel", flush=True)


def verify_modules(build, dll, contents):
    sources = build.module_sources()
    assert set(build.MODULES) == {p.stem for p in (build.SRC / "_xmb_nxe").glob("*.py")}
    build.check_modules(contents, sources)
    assert b"neox_explorer_core.py" not in contents
    kernel = C.WinDLL("kernel32")
    load = kernel.LoadLibraryExW
    load.argtypes = [C.c_wchar_p, C.c_void_p, C.c_ulong]
    load.restype = C.c_void_p
    find = kernel.FindResourceW
    find.argtypes = [C.c_void_p, C.c_void_p, C.c_void_p]
    find.restype = C.c_void_p
    handle = load(str(dll), None, 0x22)  # Inspect PE resources without running DllMain.
    assert handle
    try:
        assert find(handle, C.c_wchar_p("XMOONB_ABI2"), 10)
        assert not find(handle, 101, 10)
    finally:
        kernel.FreeLibrary(C.c_void_p(handle))

    # A broken module must leave no partial package or scheduled callback.
    namespace = {}
    exec(sources["bootstrap"], namespace)
    install = namespace["_xmb_nxe_install"]
    try:
        next(install([("first", "flag = True"), ("broken", "raise ValueError('broken')")]))
    except ValueError as exc:
        assert str(exc) == "broken"
    else:
        raise AssertionError("failed module import was ignored")
    assert not any(k == "_xmb_nxe" or k.startswith("_xmb_nxe.") for k in sys.modules)
    verify_timer_startup(install, [(name, sources[name]) for name in build.MODULES])
    print(f"PASS {len(build.MODULES)} modules, rollback and resource layout", flush=True)


def verify(framework, out):
    sys.path.insert(0, str(ROOT))
    import build
    build.toolchain()
    build.original()
    dll = out / "NeoxExplorer.dll"
    contents = dll.read_bytes()
    verify_modules(build, dll, contents)
    with tempfile.TemporaryDirectory(prefix="host-", dir=ROOT / "out") as temp:
        game = Path(temp)
        root = game / "XMoonB"
        with zipfile.ZipFile(framework / "out/dist/XMoonB-NeoX-win-x64.zip") as package:
            assert not any("explorer" in n.lower() for n in package.namelist())
            package.extractall(game)
        with zipfile.ZipFile(out / "NeoxExplorer-win-x64.zip") as package:
            assert package.read("plugin/NeoxExplorer.dll") == contents
            assert not any(n.endswith(".exe") for n in package.namelist())
            assert sum(n.endswith(".dll") for n in package.namelist()) == 1
            assert not any(n.endswith(".py") for n in package.namelist())
            package.extractall(root)
        subprocess.run(["g++", "-std=c++17", "-static", "-shared", ROOT / "tests/host.cpp",
                        "-ld3d11", "-ldxgi", "-o", game / "neox_engine.dll"], check=True)
        plugin = root / "plugin"
        (root / "config").mkdir(exist_ok=True)
        for mode in ("python", "worker", "timer_stop", "off", "disabled", "collision", "unmarked"):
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
            options = {"worker": "mcp=1\noverlay=0\n"}
            (root / "config/mod.neoxexplorer.ini").write_text(options.get(mode, ""), encoding="ascii")
            (root / "config/disabled.txt").write_text(
                "neoxexplorer\n" if mode == "disabled" else "", encoding="ascii")
            if mode == "collision":
                shutil.copyfile(dll, plugin / "neoxexplorer.xmb.dll")
            if mode == "unmarked":
                (plugin / "neoxexplorer.xmb.dll").unlink()
                shutil.copyfile(game / "neox_engine.dll", plugin / dll.name)
            subprocess.run([sys.executable, "-B", Path(__file__).resolve(), "--test", game, mode],
                           cwd=game, check=True, timeout=90)
    print("PASS package separation, DX11 / F7 / Insert / resize / stop, Python, worker and discovery")


if __name__ == "__main__":
    if sys.argv[1] == "--test":
        smoke(Path(sys.argv[2]), sys.argv[3])
    else:
        import argparse
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("framework", type=Path)
        parser.add_argument("--out", type=Path, default=ROOT / "out")
        args = parser.parse_args()
        verify(args.framework.resolve(), args.out.resolve())
