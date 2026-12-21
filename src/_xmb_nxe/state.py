"""Shared GUI object identities and interactive console bindings."""
from . import host

env = host.console_bindings()
objects = {}
object_ids = {}
_next_oid = 1


def register(obj):
    global _next_oid
    if obj is None or issubclass(type(obj), (int, float, bool, str, bytes)):
        return None
    py_id = id(obj)
    oid = object_ids.get(py_id)
    if oid is not None and objects.get(oid) is obj:
        return oid
    oid = str(_next_oid)
    _next_oid += 1
    objects[oid] = obj
    object_ids[py_id] = oid
    return oid
