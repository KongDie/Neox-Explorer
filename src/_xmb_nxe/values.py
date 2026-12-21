"""Bounded object previews, static storage reads and paginated collections."""
import itertools
import types


def safe_repr(obj, limit=180):
    try:
        s = repr(obj)
    except Exception as e:
        s = f"<repr error: {e}>"
    if len(s) > limit:
        s = s[:limit] + "..."
    return s


CONTAINERS = (dict, list, tuple, set, frozenset)
PAGE_SIZE = 100


def preview(obj, limit=180):
    # Do not materialize the entire repr of a large or cyclic container.
    if isinstance(obj, CONTAINERS) and len(obj):
        # Small numeric tuples/lists (e.g. coordinates) are legible inline.
        # Preserve the item link so the user can still inspect each component.
        if type(obj) in (list, tuple) and 2 <= len(obj) <= 4 and all(
                type(component) in (int, float) for component in obj):
            return safe_repr(obj, limit)
        return f"{type(obj).__name__} ({len(obj)} items)"
    if isinstance(obj, (str, bytes)) and len(obj) > limit:
        return safe_repr(obj[:limit], limit)
    return safe_repr(obj, limit)


def page_start(payload, total):
    requested = max(0, int(payload.get("offset", 0)))
    # A live collection can shrink between clicks.
    return (min(requested, max(0, total - 1)) // PAGE_SIZE) * PAGE_SIZE


def entries(obj, payload):
    """Page through a collection inside the inspector only."""
    total = len(obj)
    start = page_start(payload, total)
    stop = min(total, start + PAGE_SIZE)
    if isinstance(obj, dict):
        pairs = itertools.islice(obj.items(), start, stop)
    elif isinstance(obj, (tuple, list)):
        pairs = ((i, obj[i]) for i in range(start, stop))
    else:
        pairs = enumerate(itertools.islice(obj, start, stop), start)
    return total, start, pairs


def attrs(obj):
    try:
        own = list(vars(obj))
    except Exception:
        own = []
    try:
        names = dir(obj)
    except Exception:
        names = []
    seen = set()
    for name in itertools.chain(own, names):
        if isinstance(name, str) and not name.startswith("__") and name not in seen:
            seen.add(name)
            yield name


def storage(obj):
    # Never resolve properties, custom __dict__ or __getattr__ on a native scene.
    for cls in type.__getattribute__(type(obj), "__mro__"):
        data = type.__getattribute__(cls, "__dict__")
        if "__dict__" in data:
            slot = data["__dict__"]
            if type(slot) is types.GetSetDescriptorType:
                try:
                    fields = slot.__get__(obj, type(obj))
                    if type(fields) is dict:
                        return fields
                except Exception:
                    pass
            break
    return {}


def static_scene(obj, oid, label):
    # Snapshot declared names and stored scalars, never invoke a descriptor,
    # getter, __dir__, __repr__ or scene enumeration on selection.
    fields, methods, seen = [], [], set()
    cls = type(obj)
    kind = type.__getattribute__(cls, "__name__")
    spaces = [storage(obj)]
    spaces.extend(type.__getattribute__(base, "__dict__")
                  for base in type.__getattribute__(cls, "__mro__")[:16])
    remaining = 512
    for space in spaces:
        for name, value in itertools.islice(space.items(), remaining):
            remaining -= 1
            if type(name) is not str or name.startswith("__") or name in seen:
                continue
            if len(seen) >= 192:
                break
            seen.add(name)
            if callable(value) or type(value) in (staticmethod, classmethod):
                methods.append({"name": name, "preview": ""})
                continue
            value_type = type(value)
            if value_type in (str, bytes, int, bool, float, type(None)):
                text = preview(value, 180)
            elif value_type in (list, dict, tuple, set, frozenset):
                text = f"{len(value)} items"
            else:
                text = "<not evaluated>"
            fields.append({"name": name, "type": type.__getattribute__(value_type, "__name__"),
                           "val": text, "child_oid": None, "editable": False})
        if remaining <= 0 or len(seen) >= 192:
            break
    return {"oid": oid, "type": kind, "name": label or kind, "attrs": fields,
            "methods": methods, "collection": False, "cc": None, "m3d": None,
            "repr": "Scene snapshot (read-only). Properties and getters are not evaluated."}


def summary(value, limit=180):
    kind = type(value)
    if kind in (dict, list, tuple, set, frozenset):
        return f"{kind.__name__} ({len(value)} items)"
    if kind in (int, bool, float, complex, str, bytes, type(None)):
        return preview(value, limit)
    return f"<{kind.__name__}>"
