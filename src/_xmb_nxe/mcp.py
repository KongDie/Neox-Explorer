"""Timer-side MCP request queue, expiring handles and authorized console calls."""
import itertools
import json
import os
import time

from .console import evaluate
from .expressions import kind_of, public_name, restricted_console
from .hierarchy import ScanLimit, declared_children, direct_children, root_sources
from .state import env
from .values import static_scene, storage, summary


# Independent MCP timer slot. Full Python needs a live, single-use native permit.
_task = None
_cache = None
_generation = 0


def nxe_mcp_exchange(text, authorize=None):
    global _task, _generation
    if text in ("reset", "cancel"):
        _task = None
        if text == "reset":
            _generation += 1
        return ""
    if text:
        _task = [text, time.monotonic() + 4, None, authorize]
        return ""
    task = _task
    if task is None or task[2] is None:
        return ""
    _task = None
    return task[2]


def _label(obj, scope):
    name = storage(obj).get("name")
    if type(name) is not str and scope == "UI":
        try:
            name = obj.getName()
        except Exception:
            pass
    return name[:120] if type(name) is str and name else kind_of(obj)


def _full_console(code, selected, use_ref, take_permit):
    if type(code) is not str or not code.strip() or "\x00" in code or len(code.encode("utf-8")) > 8192:
        raise ValueError("Expected 1-8192 UTF-8 bytes of code")

    def bounded(text):
        return text if len(text) <= 4096 else text[:4096] + "\n[Output truncated]"

    previous = env.get("sel")
    if use_ref:
        env["sel"] = selected
    try:
        result = evaluate({"code": code, "guard": True}, take_permit)
        return {"output": bounded(result["output"]), "stdout": bounded(result["stdout"]),
                "type": result["tree"]["type"][:100] if "tree" in result else "NoneType"}
    except BaseException as exc:
        return {"error": (kind_of(exc) + ": " + str(exc))[:1024]}
    finally:
        if use_ref:
            env["sel"] = previous


class _McpCache:
    def __init__(self):
        self.generation = _generation
        self.prefix = os.urandom(8).hex() + "-"
        self.seq = 0
        self.handles = {}
        self.expires = time.monotonic() + 60

    def row(self, chain, scope, label):
        key = tuple(map(id, chain))
        handle = self.handles.pop(key, None)
        if handle is None:
            self.seq += 1
            handle = (self.prefix + str(self.seq), chain, scope)
        self.handles[key] = handle
        if len(self.handles) > 512:
            del self.handles[next(iter(self.handles))]
        obj = chain[-1]
        return {"ref": handle[0], "label": label[:180], "type": kind_of(obj),
                "canExpand": declared_children(obj)}

    def resolve(self, ref):
        for key, (token, chain, scope) in self.handles.items():
            if token == ref:
                break
        else:
            raise ValueError("Unknown or expired ref. Start with nxe_roots.")
        # Confirm the entire chain by identity, never by its previous row index.
        valid = any(root is chain[0] and area == scope for root, area, _ in root_sources())
        budget = [4096]
        for parent, child in zip(chain, chain[1:]):
            if not valid or not any(node is child for node in direct_children(parent, budget)):
                valid = False
                break
        if not valid:
            del self.handles[key]
            raise ValueError("The object moved or expired. Start with nxe_roots.")
        self.handles[key] = self.handles.pop(key)
        return chain, scope

    def request(self, request, authorize=None, deadline=0):
        tools = {"nxe_roots": (), "nxe_children": ("ref", "offset", "limit"),
                 "nxe_search": ("ref", "query"), "nxe_inspect": ("ref",),
                 "nxe_watch": ("ref", "fields"), "nxe_console_eval": ("code", "ref")}
        if type(request) is not dict or set(request) not in ({"name", "arguments"}, {"name", "arguments", "permit"}):
            raise ValueError("Invalid request")
        name, args = request["name"], request["arguments"]
        if type(name) is not str or name not in tools or type(args) is not dict or set(args) - set(tools[name]):
            raise ValueError("Unknown tool or argument")
        if name == "nxe_roots":
            return {"roots": [self.row((obj,), scope, label) for obj, scope, label in root_sources()]}
        ref = args.get("ref")
        if "ref" in args and (type(ref) is not str or not 1 <= len(ref) <= 64):
            raise ValueError("Expected an object ref from nxe_roots or nxe_children")
        if name == "nxe_console_eval":
            selected = self.resolve(ref)[0][-1] if ref is not None else env.get("sel")
            if "permit" not in request:
                return restricted_console(args.get("code"), selected)
            ticket = request["permit"]
            if authorize is None or type(ticket) is not int or ticket <= 0:
                raise ValueError("Full console authorization unavailable on this host")
            return _full_console(args.get("code"), selected, ref is not None,
                                     lambda: time.monotonic() < deadline and authorize(ticket))
        if ref is None:
            raise ValueError("Expected an object ref from nxe_roots or nxe_children")
        chain, scope = self.resolve(ref)
        obj = chain[-1]
        if name == "nxe_inspect":
            snapshot = static_scene(obj, ref, "")
            fields = [{"name": a["name"], "type": a["type"][:100], "value": a["val"]}
                      for a in snapshot["attrs"] if public_name(a["name"])]
            methods = [m["name"] for m in snapshot["methods"] if public_name(m["name"])]
            return {"ref": ref, "type": kind_of(obj), "fields": fields[:64],
                    "methods": methods[:64], "static": True,
                    "limited": len(fields) > 64 or len(methods) > 64}
        if name == "nxe_watch":
            fields = args.get("fields")
            if type(fields) is not list or not 1 <= len(fields) <= 16 or not all(map(public_name, fields)):
                raise ValueError("Provide 1 to 16 public stored field names")
            values = storage(obj)
            return {"ref": ref, "values": {n: summary(values[n]) if n in values
                                             else "<not stored>" for n in fields}}
        if len(chain) >= 12:
            raise ValueError("Maximum hierarchy depth reached")
        if name == "nxe_children":
            offset, limit = args.get("offset", 0), args.get("limit", 25)
            if type(offset) is not int or not 0 <= offset <= 1999 or type(limit) is not int or not 1 <= limit <= 50:
                raise ValueError("Expected offset 0..1999 and limit 1..50")
            rows, more, limited = [], False, False
            try:
                children = direct_children(obj, [2000])
                for child in itertools.islice(children, offset, offset + limit + 1):
                    if len(rows) == limit:
                        more = True
                        break
                    rows.append(self.row(chain + (child,), scope, _label(child, scope)))
            except ScanLimit:
                limited = True
            return {"items": rows, "nextOffset": offset + len(rows) if more else None, "limited": limited}
        query = args.get("query")
        if type(query) is not str or not query.strip() or len(query) > 80:
            raise ValueError("Provide a nonempty query up to 80 characters")
        return self.search(chain, scope, query.casefold())

    def search(self, chain, scope, query):
        # Explore a small breadth-first window. Never recursively traverse Python fields.
        queue_ = [chain]
        seen = set(map(id, chain))
        budget, rows, scanned, limited = [200], [], 0, False
        for path in queue_:
            try:
                for child in direct_children(path[-1], budget):
                    if id(child) in seen:
                        continue
                    seen.add(id(child))
                    scanned += 1
                    title = _label(child, scope)
                    if query in title.casefold() or query in kind_of(child).casefold():
                        rows.append(self.row(path + (child,), scope, title))
                        if len(rows) >= 24:
                            limited = True
                            break
                    if declared_children(child):
                        if len(queue_) < 16 and len(path) + 1 < min(12, len(chain) + 3):
                            queue_.append(path + (child,))
                        else:
                            limited = True
            except ScanLimit:
                limited = True
                break
            if len(rows) >= 24:
                break
        return {"matches": rows, "scanned": scanned, "limited": limited}


def _pump():
    global _cache
    now = time.monotonic()
    if _cache is not None and (_cache.expires <= now or _cache.generation != _generation):
        # Destruction of retained wrappers also belongs on the engine thread.
        _cache = None
    task = _task
    if task is None or task[2] is not None or task[0] is None:
        return
    text, task[0] = task[0], None
    try:
        if task[1] <= now:
            raise ValueError("Request expired before the timer ran")
        if _cache is None:
            _cache = _McpCache()
        _cache.expires = now + 60
        result = _cache.request(json.loads(text), task[3], task[1])
        task[2] = json.dumps(result, ensure_ascii=False, allow_nan=False).encode("utf-8", "replace").decode("utf-8")
    except ScanLimit:
        task[2] = '{"error":"Hierarchy scan budget exceeded"}'
    except ValueError as exc:
        task[2] = json.dumps({"error": str(exc)[:180]})
    except Exception:
        task[2] = '{"error":"Object unavailable. Refresh from nxe_roots."}'


def service():
    if _task is not None or _cache is not None:
        _pump()
