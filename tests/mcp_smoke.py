"""Exercise the real F7 controls, local MCP transport and engine timer."""
from concurrent.futures import ThreadPoolExecutor
import ctypes as C
import http.client
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def poll(test, pump=None, seconds=7):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if pump:
            pump()
        if test():
            return
        time.sleep(.01)
    raise AssertionError("MCP test timed out")


def test_token(root, port):
    # Test host only. Check the round trip without using the desktop clipboard.
    assert root.parent.parent.resolve() == (ROOT / "out").resolve() and root.parent.name.startswith("host-")
    cfg = (root / "config/mod.neoxexplorer.ini").read_text(encoding="ascii")
    values = dict(line.split("=", 1) for line in cfg.splitlines())
    assert int(values["mcp_port"]) == port

    class Blob(C.Structure):
        _fields_ = [("size", C.c_uint32), ("data", C.c_void_p)]

    encrypted = bytes.fromhex(values["mcp_key"])
    buf = C.create_string_buffer(encrypted)
    src, dst = Blob(len(encrypted), C.addressof(buf)), Blob()
    assert C.windll.crypt32.CryptUnprotectData(C.byref(src), None, None, None, None, 1, C.byref(dst))
    try:
        token = C.string_at(dst.data, dst.size).decode("ascii")
        assert len(token) == 64 and token not in cfg
        return token
    finally:
        C.windll.kernel32.LocalFree(C.c_void_p(dst.data))


def exercise(root, engine, core, pump, data, logs, mode):
    def frames():
        for _ in range(3):
            assert engine.frame(data) > 10000

    def click(x, y):
        for state in (0, 1, -1):
            engine.mouse(x, y, state)
            assert engine.frame(None) > 10000
        frames()

    def capture(name):
        frames()
        (ROOT / ("out/" + name + ".rgba")).write_bytes(data.raw)

    def set_port(number):
        click(492, 101)
        for ch in str(number):
            engine.character(ord(ch))
        frames()

    click(781, 16)
    capture("mcp-stopped")
    set_port(70000)
    click(613, 101)
    assert "MCP ready" not in logs()
    click(741, 99)
    with socket.socket() as reserved:
        reserved.bind(("127.0.0.1", 0))
        reserved.listen()
        port = reserved.getsockname()[1]
        set_port(port)
        capture("mcp-set")
        click(613, 101)
        poll(lambda: "busy or unavailable" in logs(), seconds=2)
        assert "MCP ready" not in logs()
        capture("mcp-busy")
    click(613, 101)
    poll(lambda: "MCP ready" in logs())
    assert f"http://127.0.0.1:{port}/mcp" in logs()
    token = test_token(root, port)
    capture("mcp-panel")
    original = core._console_env["sel"]
    scene = sys.modules["cc"].Director.getInstance().getRunningScene()
    widget = scene.kids[0]
    calls = []

    class Scene:
        @property
        def dangerous(self):
            calls.append("get")
            return 1

        def __dir__(self):
            calls.append("dir")
            return []

        def __repr__(self):
            calls.append("repr")
            return "!"

        def get_models(self):
            calls.append("models")
            return []

    active = Scene()
    active.name = "测试"
    active.api_token = "sample-redacted"
    world = sys.modules["world"]
    world.get_active_scene = lambda: active
    with ThreadPoolExecutor(max_workers=2) as reader:
        serial = 0
        session = {}

        def send_http(method, body, headers, timeout=7):
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=timeout)
            try:
                conn.request(method, "/mcp", body, headers)
                response = conn.getresponse()
                return response.status, response.getheader("Mcp-Session-Id"), response.read()
            finally:
                conn.close()

        def request(body=None, status=200, method="POST", extra=None, ticking=True):
            headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream",
                       "Authorization": "Bearer " + token, **session, **(extra or {})}
            future = reader.submit(send_http, method, body, headers)
            poll(future.done, pump if ticking else None)
            code, sid, result = future.result()
            assert status == code, (code, status, result[:160])
            if sid:
                session.update({"Mcp-Session-Id": sid, "Mcp-Protocol-Version": "2025-11-25"})
            return json.loads(result) if result else None

        def rpc(method, params=None, notify=False, ticking=True):
            nonlocal serial
            serial += 1
            msg = dict(jsonrpc="2.0", method=method, params=params or {})
            if not notify:
                msg["id"] = serial
            response = request(json.dumps(msg), 202 if notify else 200, ticking=ticking)
            if not notify:
                assert response["id"] == serial
            return response

        def tool(name, error=False, ticking=True, **args):
            msg = rpc("tools/call", {"name": "nxe_" + name, "arguments": args}, ticking=ticking)
            assert "result" in msg, msg
            result = msg["result"]
            data = json.loads(result["content"][0]["text"])
            assert data == result["structuredContent"] and result["isError"] == error, result
            return data

        def submit_console(code, timeout=7, **extra):
            nonlocal serial
            serial += 1
            body = json.dumps(dict(jsonrpc="2.0", id=serial, method="tools/call",
                                   params=dict(name="nxe_console_eval", arguments=dict(code=code, **extra))))
            headers = {"Content-Type": "application/json", "Authorization": "Bearer " + token, **session}
            return serial, reader.submit(send_http, "POST", body, headers, timeout)

        def collect_console(job, error=False):
            request_id, future = job
            poll(future.done, pump)
            status, _, payload = future.result()
            assert status == 200, status
            reply = json.loads(payload)
            result = reply["result"]
            assert reply["id"] == request_id and result["isError"] == error, reply
            return result["structuredContent"]

        request("{}", 401, extra={"Authorization": "Bearer invalid"})
        request("{}", 403, extra={"Origin": "http://example.invalid"})
        request("{}", 403, extra={"Host": "other.invalid"})
        request("{}", 400, extra={"Mcp-Protocol-Version": "invalid"})
        request("{}", 404, extra={"Mcp-Session-Id": "invalid"})
        request("x"*33000, 413)
        init = rpc("initialize", {"protocolVersion": "2025-11-25", "capabilities": {},
                                  "clientInfo": {"name": "test", "version": "1"}})
        assert init["result"]["serverInfo"]["version"] == "1.3.0"
        assert session and "error" in rpc("tools/list")
        rpc("notifications/initialized", notify=True)
        assert rpc("ping")["result"] == {}
        request(None, 405, "GET")
        tools = rpc("tools/list")["result"]["tools"]
        assert len(tools) == 9
        hints = next(item["annotations"] for item in tools if item["name"] == "nxe_console_eval")
        assert hints == dict(readOnlyHint=False, destructiveHint=True, openWorldHint=True)
        assert "error" in rpc("tools/call", {"name": "eval", "arguments": {"code": "1+1"}})
        status = tool("status")
        assert status["connected"] and not status["console"] and status["port"] == port, status
        assert status["consoleMode"] == "disabled"
        tool("console_eval", code="6*7", error=True)
        tool("console_history", error=True)
        tool("console_draft", code="a=1", error=True)
        print("PASS port entry, bind conflict and retry, HTTP auth, Host, Origin, session and size limits", flush=True)
        click(440, 201)
        capture("mcp-console")
        assert tool("status")["console"] and tool("status")["consoleMode"] == "partially_restricted"
        for extra in ({"permit": 1}, {"consoleMode": "unrestricted"}, {"approve": True}):
            tool("console_eval", code="nx_not_allowed=1", error=True, **extra)
        assert "nx_not_allowed" not in core._console_env
        click(812, 67)
        engine.key(0x76)
        assert engine.frame(None) == 0
        ui, obj = tool("roots")["roots"]
        assert ui["label"] == "[UI] Running Scene" and obj["label"] == "[3D] Active Scene"
        details = tool("inspect", ref=obj["ref"])
        assert "sample-redacted" not in str(details) and "测试" in str(details)
        assert not calls, calls
        ref = tool("children", ref=ui["ref"])["items"][0]["ref"]
        scene.kids.append(type(widget)("Next"))
        first = tool("children", ref=ui["ref"], limit=1)
        assert first["nextOffset"] == 1 and first["items"][0]["ref"] == ref
        tail = tool("children", ref=ui["ref"], offset=1, limit=1)
        assert tail["nextOffset"] is None and tail["items"][0]["label"] == "Next"
        scene.kids.pop()
        assert tool("search", ref=ui["ref"], query="button")["matches"][0]["ref"] == ref
        assert tool("inspect", ref=ref)["type"] == "Widget"
        assert tool("watch", ref=ref, fields=["name"])["changed"] == []
        widget.name = "新名字"
        watched = tool("watch", ref=ref, fields=["name"])
        assert watched["changed"] == ["name"] and "新名字" in watched["values"]["name"]
        widget.name = "Button"
        tool("children", ref=ui["ref"], offset=-1, error=True)
        tool("watch", ref=ref, fields=["__class__"], error=True)
        tool("inspect", ref=ref, code="sel", error=True)
        assert tool("console_eval", code="6 * 7")["output"] == "=> 42"
        assert tool("console_eval", code="print('中文', sel.name)", ref=ref)["stdout"] == "中文 Button\n"
        assert tool("console_eval", code="type(sel).__name__", ref=obj["ref"])["output"] == "=> 'Scene'"
        if mode == "worker":
            assert "Button" in tool("console_eval", code="sel.name")["output"]
        core._console_env["nx_demo"] = {"values": [4, 5, 6]}
        assert "3" in tool("console_eval", code="len(nx_demo['values'])")["output"]
        for cmd in ("sel.dangerous", "sel.__dict__", "1/0", "1**1000", "import os", "sel.get_models()", "sel.api_token"):
            tool("console_eval", ref=obj["ref"], code=cmd, error=True)
        assert tool("console_history", limit=1)["items"][0]["error"]
        assert core._console_env["sel"] is original
        active = Scene()
        tool("inspect", ref=obj["ref"], error=True)
        scene.kids.clear()
        tool("inspect", ref=ref, error=True)
        scene.kids.append(widget)
        assert not calls, calls
        del world.get_active_scene
        if mode == "python":
            result = tool("roots", error=True, ticking=False)
            assert "timed out" in result["error"], result
            assert tool("roots")["roots"][0]["ref"] == ui["ref"]
        draft = tool("console_draft", code="nx_manual = 40 + 2\nprint(nx_manual)")
        assert draft["queued"] and not draft["executed"]
        tool("console_draft", code="print(2)", error=True)
        engine.key(0x76)
        frames()
        click(781, 16)
        capture("mcp-draft")
        assert "nx_manual" not in core._console_env
        click(485, 436)  # open a new tab without running it
        click(812, 67)
        click(598, 488)
        capture("mcp-script")
        assert "nx_manual" not in core._console_env
        click(396, 516)  # manual execution in the regular F7 editor
        poll(lambda: core._console_env.get("nx_manual") == 42, pump, seconds=2)
        poll(lambda: not core._out_list, pump)
        frames()
        assert tool("console_history", limit=1)["items"][0]["error"]
        click(781, 16)
        click(490, 275)  # only this explicit action shares the manual result
        shared = tool("console_history", limit=1)["items"][0]
        assert shared["source"] == "Shared from F7" and shared["output"].strip() == "42", shared
        click(440, 201)
        tool("console_history", error=True)
        click(440, 201)
        assert not tool("console_history")["items"]
        print("PASS manual draft review / execute / explicit output sharing / revoke access", flush=True)
        click(473, 229)
        assert tool("status")["consoleMode"] == "fully_restricted"
        job = submit_console("6 * 7")
        # The waiting call must not occupy the engine or accept a second command.
        assert tool("roots")["roots"]
        assert "awaiting approval" in tool("console_eval", code="1", error=True)["error"]
        capture("mcp-review")
        assert not job[1].done()
        click(480, 462)
        assert "rejected" in collect_console(job, error=True)["error"]
        assert not tool("console_history")["items"]
        if mode == "python" and os.getenv("NXE_TEST_REVIEW_TIMEOUT") == "1":
            job = submit_console("nx_expired = True", timeout=55)
            poll(job[1].done, pump, seconds=52)
            assert "approval timed out" in collect_console(job, error=True)["error"]
            assert "nx_expired" not in core._console_env
            print("PASS 45-second review deadline without execution", flush=True)
        valid_ref = tool("children", ref=ui["ref"])["items"][0]["ref"]
        job = submit_console("nx_runs = globals().get('nx_runs', 0) + 1\rprint(sel.getName(), nx_runs)", ref=valid_ref)
        assert tool("roots")["roots"]
        capture("mcp-approval")
        assert "nx_runs" not in core._console_env
        click(596, 462)
        assert collect_console(job)["stdout"] == "Button 1\n"
        assert core._console_env["sel"] is original
        assert tool("console_history")["items"][0]["output"] == "Button 1\n"
        assert "\nprint" in tool("console_history")["items"][0]["source"]
        job = submit_console("nx_runs += 10")
        assert tool("roots")["roots"]
        rpc("notifications/cancelled", {"requestId": job[0]}, notify=True)
        assert "cancelled" in collect_console(job, error=True)["error"]
        job = submit_console("nx_runs += 10")
        assert tool("roots")["roots"]
        click(630, 229)
        assert "changed" in collect_console(job, error=True)["error"]
        assert core._console_env["nx_runs"] == 1 and not tool("console_history")["items"]
        print("PASS per-command approval, rejection, cancellation, concurrent reads, mode change and ref restore", flush=True)

        click(774, 229)
        capture("mcp-confirm")
        assert tool("status")["consoleMode"] == "partially_restricted"
        click(605, 296)
        capture("mcp-unrestricted")
        assert tool("status")["consoleMode"] == "unrestricted"
        assert tool("console_eval", code="nx_runs += 1\nprint(nx_runs)")["stdout"] == "2\n"
        assert tool("console_eval", code="sel.getName()", ref=valid_ref)["output"] == "=> 'Button'"
        assert "ZeroDivisionError" in tool("console_eval", code="1/0", ref=valid_ref, error=True)["error"]
        assert core._console_env["sel"] is original
        assert tool("console_eval", code="nx_runs" + " " * 700)["output"] == "=> 2"
        assert "truncated" in tool("console_eval", code="print('x' * 5000)")["stdout"]
        tool("console_eval", code="a" * 8193, error=True)
        tool("console_eval", code="nx_runs += 10", ref="dead-0", error=True)
        assert not tool("console_draft", code="nx_runs += 10")["executed"]
        # Hold the timer until access has been revoked and restored.
        job = submit_console("nx_runs += 10")
        poll(lambda: core._mcp_task is not None)
        click(440, 201)
        click(440, 201)
        assert "changed" in collect_console(job, error=True)["error"]
        assert tool("status")["consoleMode"] == "partially_restricted"
        tool("console_eval", code="nx_runs += 10", error=True)
        assert core._console_env["nx_runs"] == 2
        print("PASS unrestricted scripts, exceptions, draft-only, revocation and default reset", flush=True)
        request(None, 204, "DELETE")
        request("{}", 404)
        print("PASS live hierarchy, console opt-in, restricted expressions, readback, drafts, timeout and stale refs", flush=True)
    sdk = ROOT / "out/mcp-client-test"
    if mode == "python" and (sdk / "mcp").is_dir():
        with subprocess.Popen([sys.executable, "-B", Path(__file__).resolve(), sdk, str(port)],
                              stdin=subprocess.PIPE) as proc:
            proc.stdin.write(token.encode("ascii"))
            proc.stdin.close()
            poll(lambda: proc.poll() is not None, pump, seconds=20)
            assert proc.returncode == 0
    def reconnect():
        session.clear()
        rpc("initialize", {"protocolVersion": "2025-11-25", "capabilities": {},
                           "clientInfo": {"name": "test", "version": "1"}})
        rpc("notifications/initialized", notify=True)

    with ThreadPoolExecutor(max_workers=2) as reader:
        reconnect()
        click(473, 229)
        assert tool("status")["consoleMode"] == "fully_restricted"
        job = submit_console("nx_runs += 10")
        assert tool("roots")["roots"] and not job[1].done()
        click(613, 101)
        poll(lambda: "MCP off" in logs())
        poll(job[1].done, pump)
        assert core._console_env["nx_runs"] == 2
    with socket.socket() as probe:
        probe.settimeout(.25)
        assert probe.connect_ex(("127.0.0.1", port)) != 0
    click(613, 101)  # restart on the same port with the saved token
    poll(lambda: logs().count("MCP ready") == 2, pump, seconds=3)
    assert test_token(root, port) == token
    with ThreadPoolExecutor(max_workers=1) as reader:
        reconnect()
        assert tool("status")["consoleMode"] == "disabled"
        tool("console_eval", code="nx_runs += 10", error=True)
        assert core._console_env["nx_runs"] == 2
    click(613, 101)
    poll(lambda: logs().count("MCP off") == 2, pump)
    frames()
    click(440, 149)  # replace saved token on next start
    click(613, 101)
    poll(lambda: logs().count("MCP ready") == 3, pump, seconds=3)
    assert test_token(root, port) != token
    with ThreadPoolExecutor(max_workers=1) as reader:
        request("{}", 401)
    click(613, 101)
    poll(lambda: logs().count("MCP off") == 3, pump)
    assert token not in logs()
    print("PASS same-port restart / saved token / token rotation / shutdown", flush=True)
    click(813, 67)


if __name__ == "__main__":
    import asyncio
    import site
    sys.path.insert(0, sys.argv[1])
    site.addsitedir(sys.argv[1])
    import httpx
    from mcp import ClientSession
    from mcp.client.streamable_http import streamable_http_client

    async def test_sdk():
        url = "http://127.0.0.1:" + sys.argv[2] + "/mcp"
        headers = {"Authorization": "Bearer " + sys.stdin.read().strip()}
        async with httpx.AsyncClient(headers=headers, trust_env=False, timeout=7) as http:
            async with streamable_http_client(url, http_client=http) as (read, write, sid):
                async with ClientSession(read, write) as session:
                    info = await session.initialize()
                    assert sid() and info.serverInfo.version == "1.3.0"
                    assert len((await session.list_tools()).tools) == 9
                    status = await session.call_tool("nxe_status", {})
                    assert status.structuredContent["consoleMode"] == "partially_restricted"
                    roots = await session.call_tool("nxe_roots", {})
                    ref = json.loads(roots.content[0].text)["roots"][0]["ref"]
                    children = await session.call_tool("nxe_children", {"ref": ref})
                    assert not children.isError and "Button" in children.content[0].text
                    result = await session.call_tool("nxe_console_eval", {"code": "print(6*7)"})
                    assert not result.isError and result.structuredContent["stdout"] == "42\n"
                    print("PASS official Python MCP SDK / Streamable HTTP / list / roots / children / console", flush=True)

    asyncio.run(test_sdk())
