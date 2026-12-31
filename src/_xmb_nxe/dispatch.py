"""Route GUI and MCP work to the host timer without sharing reply queues."""
import json
import queue
import sys
import traceback

from .console import evaluate
from .inspector import inspect, set_property
from .state import env
from .watch import read_watches
from . import hierarchy, host, mcp


# A framework callback can submit or poll during a timer tick on the same thread.
_in_queue = getattr(queue, "SimpleQueue", queue.Queue)()
_out_list = []
try:
    import threading
    _out_lock = threading.RLock()
except Exception:
    _out_lock = None


_HANDLERS = {
    "sync": hierarchy.sync,
    "roots": hierarchy.roots,
    "children": hierarchy.list_children,
    "inspect": inspect,
    "set": set_property,
    "search": hierarchy.search,
    "eval": evaluate,
    "watch": read_watches,
}


def _pump():
    host.refresh_bindings(env)
    deferred = []
    for _ in range(30):
        try:
            req_id, action, payload_str, retried = _in_queue.get_nowait()
        except queue.Empty:
            break
        try:
            payload = json.loads(payload_str) if payload_str else {}
            fn = _HANDLERS.get(action)
            if fn is None:
                res = {"error": f"Unknown action: {action}"}
            else:
                res = fn(payload)
            # Retry a transient scene read once on a later timer tick. Never
            # replay mutations, console commands or obsolete hierarchy IDs.
            if (action == "children" and not retried and hierarchy.running_scene_oid is not None
                    and payload.get("oid") == hierarchy.running_scene_oid and "error" in res):
                deferred.append((req_id, action, payload_str, True))
                continue
            msg = {"id": req_id, "action": action, "ok": True, "data": res}
        except Exception:
            msg = {"id": req_id, "action": action, "ok": False, "error": traceback.format_exc()}

        if _out_lock:
            with _out_lock:
                _out_list.append(msg)
        else:
            _out_list.append(msg)
    for request in deferred:
        _in_queue.put(request)
    mcp.service()


def nxe_submit(req_id, action, payload_json):
    _in_queue.put((req_id, action, payload_json, False))
    return 0


def nxe_poll():
    if _out_lock:
        with _out_lock:
            if not _out_list:
                return ""
            batch = list(_out_list)
            _out_list.clear()
    else:
        if not _out_list:
            return ""
        batch = list(_out_list)
        _out_list.clear()
    return json.dumps(batch, ensure_ascii=False).encode("utf-8", "replace").decode("utf-8")


def start():
    # A host may replace the early timer module while initialization is pending.
    timer = sys.modules.get("common_tools.timer")
    if timer is None:
        return False
    try:
        timer.addRepeatTimer(0.02, _pump)
    except AttributeError as exc:
        # Older embedded interpreters only expose the exception text.
        if getattr(exc, "name", None) is not None:
            if exc.name != "callback" or exc.obj is not None:
                raise
        elif str(exc) != "'NoneType' object has no attribute 'callback'":
            raise
        return False
    # addRepeatTimer may return None on success. Only an exception indicates failure.
    host.timer = env["timer"] = timer
    return True
