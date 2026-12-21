"""Discover roots, keep expanded pages in sync and retire stale references."""
import itertools
import os
import sys

from .state import env, object_ids, objects, register
from .values import CONTAINERS, PAGE_SIZE, page_start, preview, storage
from . import host

running_scene_oid = None
_roots_live = set()
_pages_live = {}
_tree_ids = set()
static_roots = set()


def node_vis(obj):
    try:
        if hasattr(obj, "isVisible"):
            return True, bool(obj.isVisible())
        if hasattr(obj, "visible") and not callable(obj.visible):
            return True, bool(obj.visible)
    except Exception:
        pass
    return False, True


def node_label(obj, fallback_name=""):
    tname = type(obj).__name__
    name = fallback_name
    extra = ""
    try:
        if hasattr(obj, "getName"):
            n = obj.getName()
            if n:
                name = str(n)
    except Exception:
        pass
    if not name:
        try:
            if hasattr(obj, "name") and not callable(obj.name):
                name = str(obj.name)
        except Exception:
            pass
    try:
        if hasattr(obj, "getFileName"):
            fn = obj.getFileName()
            if fn:
                extra = f" [{os.path.basename(str(fn))}]"
        elif hasattr(obj, "filename") and not callable(obj.filename) and obj.filename:
            extra = f" [{os.path.basename(str(obj.filename))}]"
    except Exception:
        pass
    return f"{name or '<unnamed>'} ({tname}){extra}"


# Hierarchy membership is determined by the source of a relationship.
# Only declared roots, node children and scene-owned objects can be rows.
_NON_NODES = CONTAINERS + (int, float, complex, str, bytes, bytearray,
                           memoryview, range, type(sys), type)
_SCENE_GROUPS = ("get_models", "get_lights", "get_cameras", "get_all_sfx", "get_sfxes")


def tree_object(value):
    return value is not None and not issubclass(type(value), _NON_NODES) and not callable(value)


def is_scene(obj):
    return type(obj).__name__ == "Scene" and callable(getattr(obj, "get_models", None))


def _child_count(obj):
    """Never infer children from the number of Python members or array entries."""
    if not tree_object(obj):
        return 0
    try:
        if not callable(getattr(obj, "getChildren", None)):
            return None if is_scene(obj) else 0
        count = getattr(obj, "getChildrenCount", None)
        return max(0, int(count())) if callable(count) else None
    except Exception:
        return None


def _make_item(obj, label=None):
    oid = register(obj)
    has_vis, vis = node_vis(obj) if oid else (False, True)
    count = _child_count(obj) if oid else 0
    return {
        "oid": oid,
        "label": label or node_label(obj),
        "has_children": count != 0,
        "child_count": -1 if count is None else count,
        "collection": isinstance(obj, CONTAINERS),
        "has_vis": has_vis,
        "vis": vis,
        "type": type(obj).__name__,
    }


class ScanLimit(Exception):
    pass


def _object_rows(values, owner=None, seen=None, budget=None):
    """Consume exactly one engine-provided level. Never walk nested fields."""
    if values is None or isinstance(values, (str, bytes, bytearray)):
        return
    if isinstance(values, dict):
        values = values.values()
    if seen is None:
        seen = set()
    for value in values:
        if budget is not None:
            budget[0] -= 1
            if budget[0] < 0:
                raise ScanLimit
        if value is owner or not tree_object(value) or id(value) in seen:
            continue
        seen.add(id(value))
        yield value


def expired_node(exc):
    # Other RuntimeErrors must retain their original diagnostics.
    return isinstance(exc, ReferenceError) or (
        isinstance(exc, RuntimeError) and "self==null" in "".join(str(exc).lower().split()))


def _forget_node(oid):
    obj = objects.pop(oid, None)
    if obj is not None:
        if object_ids.get(id(obj)) == oid:
            del object_ids[id(obj)]
        if env.get("sel") is obj:
            env["sel"] = None


def read_target(oid):
    # Never redirect an old request to a replacement scene.
    obj = objects.get(oid)
    if oid is not None and oid == running_scene_oid:
        current = host.running_scene()
        if current is not obj:
            _forget_node(oid)
            return None
        return current
    return obj


def unavailable(oid):
    _forget_node(oid)
    if oid is not None and oid == running_scene_oid:
        return {"oid": oid, "error": "UI scene unavailable. Wait for the scene to load, then click Retry or Refresh."}
    return {"oid": oid, "error": "Node expired. Reload its parent or refresh the hierarchy."}


def root_sources():
    # GUI and MCP discover the same objects but own independent references.
    roots, seen = [], set()

    def add(obj, scope, label):
        if tree_object(obj) and id(obj) not in seen:
            roots.append((obj, scope, f"[{scope}] {label}"))
            seen.add(id(obj))

    # A missing source should not hide the other independent roots.
    try:
        scene = host.running_scene()
        add(scene, "UI", "Running Scene")
    except Exception:
        pass
    try:
        add(host.active_scene(), "3D", "Active Scene")
    except Exception:
        pass
    try:
        for scene in itertools.islice(_object_rows(host.scenes(), budget=[512]), 128):
            if id(scene) not in seen:
                name = storage(scene).get("name")
                label = name[:120] if type(name) is str and name else "Scene"
                add(scene, "3D", f"{label} ({type(scene).__name__})")
    except Exception:
        pass
    host.add_managers(add)
    return roots


def declared_children(obj):
    for base in type.__getattribute__(type(obj), "__mro__")[:16]:
        names = type.__getattribute__(base, "__dict__")
        if "getChildren" in names or "get_models" in names:
            return True
    return False


def _collect_roots():
    global running_scene_oid
    running_scene_oid = None
    roots = []
    for obj, scope, label in root_sources():
        if scope == "UI":
            row = _make_item(obj, label)
            running_scene_oid = row["oid"]
            # An empty boot scene may be replaced before the first click.
            row.update(has_children=True)
        else:
            oid = register(obj)
            static_roots.add(oid)
            expandable = declared_children(obj)
            row = {"oid": oid, "label": label,
                   "type": type.__getattribute__(type(obj), "__name__"),
                   "has_children": expandable, "child_count": -1 if expandable else 0}
        roots.append(row)
    _roots_live.clear()
    _roots_live.update(row["oid"] for row in roots)
    _tree_ids.update(_roots_live)
    return roots


def roots(_payload):
    objects.clear()
    object_ids.clear()
    static_roots.clear()
    _tree_ids.clear()
    _pages_live.clear()
    env["sel"] = None
    return {"roots": _collect_roots()}


def _prune_tree():
    reachable = set(_roots_live)
    todo = list(reachable)
    while todo:
        for child in _pages_live.get(todo.pop(), ()):
            if child not in reachable:
                reachable.add(child)
                todo.append(child)
    retired = _tree_ids - reachable
    for oid in retired:
        _pages_live.pop(oid, None)
        static_roots.discard(oid)
        _forget_node(oid)
    _tree_ids.difference_update(retired)
    return list(retired)


def direct_children(obj, budget=None):
    if not tree_object(obj):
        return
    getter = getattr(obj, "getChildren", None)
    if callable(getter):
        yield from _object_rows(getter(), obj, budget=budget)
        return
    if is_scene(obj):
        # A scene API may return a list or a mapping. Present the individual
        # objects as rows; never show a method, wrapper or index as a node.
        seen = set()
        for source in _SCENE_GROUPS:
            try:
                fetch = getattr(obj, source, None)
                if callable(fetch):
                    yield from _object_rows(fetch(), obj, seen, budget)
            except ScanLimit:
                raise
            except Exception:
                # Optional groups can be unsupported for a particular scene.
                if source == "get_models":
                    raise


def list_children(payload, live=False):
    oid = payload.get("oid")
    try:
        obj = read_target(oid)
        if obj is None:
            return unavailable(oid)
        # Count raw entries too: invalid/duplicate objects also cost time.
        children = list(direct_children(obj, [2000] if live else None))
    except ScanLimit:
        return None
    except (RuntimeError, ReferenceError) as exc:
        if not expired_node(exc):
            raise
        return unavailable(oid)

    total = len(children)
    start = page_start(payload, total)
    items = [_make_item(child) for child in children[start:start + PAGE_SIZE]]
    if oid in _tree_ids:
        _pages_live[oid] = {row["oid"] for row in items}
        _tree_ids.update(_pages_live[oid])
    return {"oid": oid, "items": items, "offset": start, "total": total,
            "page_size": PAGE_SIZE}


def sync(payload):
    roots = _collect_roots()
    retired = _prune_tree()
    pages, oversized = [], []
    for branch in payload.get("branches", [])[:2]:
        oid = branch.get("oid")
        if oid not in _tree_ids:
            continue
        page = list_children(branch, live=True)
        if page is None:
            oversized.append(oid)
        elif "error" not in page:
            pages.append(page)
    # A child can move between both branches in this same snapshot.
    if pages:
        retired.extend(_prune_tree())
    data = {"roots": roots, "pages": pages, "retired": retired, "oversized": oversized}
    selected = payload.get("selected")
    obj = objects.get(selected)
    if obj is not None and obj is env.get("sel"):
        # Only lightweight, already stored values. Never auto-run Inspector.
        scalars = {}
        for name, value in itertools.islice(storage(obj).items(), 128):
            if type(name) is str and type(value) in (str, bool, float, int, type(None)):
                scalars[name] = preview(value, 180 if selected in static_roots else 240)
        data.update(selected=selected, scalars=scalars)
    return data


def search(payload):
    q = str(payload.get("query", "")).strip().lower()
    scope = payload.get("scope", "ui")
    results = []

    if scope == "ui":
        rs = host.running_scene()
        stack = [rs] if rs is not None else []
        visited = 0
        while stack and len(results) < 120 and visited < 15000:
            cur = stack.pop()
            visited += 1
            lbl = node_label(cur)
            path = ""
            try:
                if hasattr(cur, "getNodePath"):
                    path = str(cur.getNodePath())
            except Exception:
                pass
            if not q or q in lbl.lower() or q in path.lower():
                item = _make_item(cur, lbl)
                item["path"] = path
                results.append(item)
            try:
                if hasattr(cur, "getChildren"):
                    for ch in reversed(cur.getChildren()):
                        stack.append(ch)
            except Exception:
                pass
    elif scope == "3d":
        sc = host.active_scene()
        if sc is not None and hasattr(sc, "get_models"):
            for m in sc.get_models():
                lbl = node_label(m)
                if not q or q in lbl.lower():
                    results.append(_make_item(m, lbl))
                    if len(results) >= 120:
                        break
    elif scope == "modules":
        for k in sorted(sys.modules.keys()):
            if not q or q in k.lower():
                m = sys.modules[k]
                if m is not None:
                    results.append(_make_item(m, f"{k} (module)"))
                    if len(results) >= 120:
                        break
    return {"results": results}
