"""Read watch paths without evaluating arbitrary expressions."""
from .state import env
from .values import summary


def _watch_read(path):
    # Parse names, literal subscripts and plain stored fields only. Do not
    # evaluate a Python expression, invoke properties or call user __getitem__.
    import re
    if not isinstance(path, str) or not path or len(path) > 160:
        raise ValueError("Use a path of 1 to 160 characters")
    name = re.match(r'[A-Za-z_][A-Za-z0-9_]*', path)
    if not name or name.group().startswith("__"):
        raise ValueError("Start with a variable, sel or _")
    if name.group() not in env:
        raise LookupError("Variable not defined")
    value = env[name.group()]
    rest = path[name.end():]
    for _step in range(8):
        if not rest:
            break
        attr = re.match(r'\.([A-Za-z_][A-Za-z0-9_]*)', rest)
        index = re.match(r'''\[(-?[0-9]+|'[^'\\]*'|"[^"\\]*")\]''', rest)
        if attr and not attr.group(1).startswith("__"):
            field = attr.group(1)
            # Only the built-in instance dictionary descriptor is safe to
            # consult here. Even __dict__ can be overridden with a property.
            from types import GetSetDescriptorType
            cls = type(value)
            descriptor = None
            for base in type.__getattribute__(cls, "__mro__"):
                mapping = type.__getattribute__(base, "__dict__")
                if "__dict__" in mapping:
                    descriptor = mapping["__dict__"]
                    break
            if type(descriptor) is not GetSetDescriptorType:
                raise LookupError("No stored field. Use Inspector.")
            namespace = descriptor.__get__(value, cls)
            if type(namespace) is not dict or field not in namespace:
                raise LookupError("No stored field. Use Inspector.")
            value = namespace[field]
            rest = rest[attr.end():]
        elif index:
            key = index.group(1)
            key = key[1:-1] if key[0] in ("'", '"') else int(key)
            if type(value) is dict:
                value = value[key]
            elif type(value) in (list, tuple, str, bytes) and type(key) is int:
                value = value[key]
            else:
                raise TypeError("Use a dict key or an integer index")
            rest = rest[index.end():]
        else:
            raise ValueError("Use .field, [0] or ['key']. No calls.")
    if rest:
        raise ValueError("Maximum path depth is 8")
    return value


def read_watches(payload):
    out = []
    for path in payload.get("paths", [])[:16]:
        try:
            value = _watch_read(path)
            out.append({"path": path, "type": type(value).__name__, "text": summary(value, 240)})
        except Exception as exc:
            out.append({"path": path, "error": str(exc)[:150] or type(exc).__name__})
    return {"watches": out}
