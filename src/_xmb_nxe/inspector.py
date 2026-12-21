"""Read and edit the selected object on the host timer."""
import math

from .state import env, object_ids, objects, register
from .values import CONTAINERS, PAGE_SIZE, attrs, entries, preview, safe_repr, static_scene
from . import hierarchy, host


def _vec_to_list(v, dim=2):
    if isinstance(v, (tuple, list)) and len(v) >= dim:
        return [float(v[i]) for i in range(dim)]
    if isinstance(v, dict) and "x" in v and "y" in v:
        res = [float(v["x"]), float(v["y"])]
        if dim == 3:
            res.append(float(v.get("z", 0.0)))
        return res
    if hasattr(v, "x") and hasattr(v, "y"):
        res = [float(v.x), float(v.y)]
        if dim == 3:
            res.append(float(getattr(v, "z", 0.0)))
        return res
    return None


def _size_to_list(v):
    if isinstance(v, (tuple, list)) and len(v) >= 2:
        return [float(v[0]), float(v[1])]
    if isinstance(v, dict) and "width" in v and "height" in v:
        return [float(v["width"]), float(v["height"])]
    if hasattr(v, "width") and hasattr(v, "height"):
        return [float(v.width), float(v.height)]
    return None


def _finite_fields(fields):
    def valid(v):
        if isinstance(v, list):
            return all(valid(part) for part in v)
        return not isinstance(v, float) or math.isfinite(v)
    return {k: v for k, v in fields.items() if valid(v)}


def inspect(payload):
    oid = payload.get("oid")
    try:
        obj = hierarchy.read_target(oid)
        if obj is None:
            return hierarchy.unavailable(oid)
        if oid == hierarchy.running_scene_oid:
            count = getattr(obj, "getChildrenCount", None)
            if callable(count):
                count()  # Detect a null wrapper before reading other scene properties.
            objects[oid] = obj
            object_ids.setdefault(id(obj), oid)
    except (RuntimeError, ReferenceError) as exc:
        if not hierarchy.expired_node(exc):
            raise
        return hierarchy.unavailable(oid)
    env["sel"] = obj

    if oid in hierarchy.static_roots or type(obj).__name__.lower().endswith("scene"):
        return static_scene(obj, oid, payload.get("label"))

    info = {
        "oid": oid,
        "type": type(obj).__name__,
        "name": payload.get("label") or (type(obj).__name__ if isinstance(obj, CONTAINERS) else hierarchy.node_label(obj)),
        "repr": preview(obj, 300),
        "collection": isinstance(obj, CONTAINERS),
        "cc": None,
        "m3d": None,
        "attrs": [],
        "methods": [],
    }

    # Cocos UI 快捷属性
    if hasattr(obj, "getPosition") or hasattr(obj, "isVisible"):
        q = {}
        try:
            if hasattr(obj, "getName"):
                q["name"] = str(obj.getName())
            if hasattr(obj, "getNodePath"):
                q["path"] = str(obj.getNodePath())
            if hasattr(obj, "getFileName"):
                q["file"] = str(obj.getFileName())
            if hasattr(obj, "isVisible"):
                q["visible"] = bool(obj.isVisible())
            if hasattr(obj, "getPosition"):
                p = _vec_to_list(obj.getPosition(), 2)
                if p:
                    q["pos"] = p
            if hasattr(obj, "getContentSize"):
                s = _size_to_list(obj.getContentSize())
                if s:
                    q["size"] = s
            if hasattr(obj, "getScaleX") and hasattr(obj, "getScaleY"):
                q["scale"] = [float(obj.getScaleX()), float(obj.getScaleY())]
            elif hasattr(obj, "getScale"):
                sc = float(obj.getScale())
                q["scale"] = [sc, sc]
            if hasattr(obj, "getRotation"):
                q["rotation"] = float(obj.getRotation())
            if hasattr(obj, "getOpacity"):
                q["opacity"] = int(obj.getOpacity())
            if hasattr(obj, "getLocalZOrder"):
                q["zorder"] = int(obj.getLocalZOrder())
            if hasattr(obj, "getString"):
                q["text"] = str(obj.getString())
            elif hasattr(obj, "getTitleText"):
                q["text"] = str(obj.getTitleText())
        except Exception:
            pass
        info["cc"] = _finite_fields(q)

    # NeoX 3D Model 快捷属性
    elif hasattr(obj, "position") and hasattr(obj, "visible") and not callable(obj.visible):
        q = {}
        try:
            q["visible"] = bool(obj.visible)
            p = _vec_to_list(obj.position, 3)
            if p:
                q["pos"] = p
            if hasattr(obj, "scale"):
                sc = _vec_to_list(obj.scale, 3)
                if sc:
                    q["scale"] = sc
            if hasattr(obj, "filename"):
                q["file"] = str(obj.filename)
        except Exception:
            pass
        if q:
            info["m3d"] = _finite_fields(q)

    safe_getters = {
        "getName", "isVisible", "getPosition", "getPosition3D", "getContentSize",
        "getAnchorPoint", "getScale", "getScaleX", "getScaleY", "getRotation",
        "getOpacity", "getColor", "getTag", "getLocalZOrder", "getGlobalZOrder",
        "getFileName", "getNodePath", "getNodeGlobalPath", "getChildrenCount",
        "getString", "getTitleText", "isEnabled", "isTouchEnabled", "getDescription",
    }

    if info["collection"]:
        total, start, pairs = entries(obj, payload)
        info.update(total=total, offset=start, page_size=PAGE_SIZE)
        for key, value in pairs:
            info["attrs"].append({
                "name": f"[{safe_repr(key, 64)}]",
                "type": type(value).__name__,
                "val": preview(value, 240),
                "editable": False,
                "child_oid": register(value),
            })

    for k in attrs(obj):
        try:
            v = getattr(obj, k)
        except Exception as e:
            info["attrs"].append({"name": k, "type": "Error", "val": str(e), "editable": False, "child_oid": None})
            continue
        if callable(v):
            prev = ""
            if k in safe_getters:
                try:
                    prev = safe_repr(v(), 100)
                except Exception:
                    pass
            info["methods"].append({"name": k, "preview": prev})
        elif not info["collection"]:
            editable = isinstance(v, (int, float, bool, str)) or v is None
            info["attrs"].append({
                "name": k,
                "type": type(v).__name__,
                "val": preview(v, 240),
                "editable": editable,
                "child_oid": register(v),
            })

    return info


def set_property(payload):
    oid = payload.get("oid")
    obj = objects.get(oid)
    if obj is None:
        return {"error": "Object no longer exists."}
    if oid == hierarchy.running_scene_oid and hierarchy.read_target(oid) is not obj:
        return {"error": "Scene changed. Operation cancelled. Select the current scene again."}
    op = payload.get("op")
    val = payload.get("val")

    if op == "visible":
        if hasattr(obj, "setVisible"):
            obj.setVisible(bool(val))
        elif hasattr(obj, "visible"):
            obj.visible = bool(val)
    elif op == "cc_pos":
        x, y = float(val[0]), float(val[1])
        if hasattr(obj, "setPositionX") and hasattr(obj, "setPositionY"):
            obj.setPositionX(x)
            obj.setPositionY(y)
        else:
            obj.setPosition(x, y)
    elif op == "cc_scale":
        sx, sy = float(val[0]), float(val[1])
        if hasattr(obj, "setScaleX") and hasattr(obj, "setScaleY"):
            obj.setScaleX(sx)
            obj.setScaleY(sy)
        else:
            obj.setScale(sx)
    elif op == "cc_rot":
        obj.setRotation(float(val))
    elif op == "cc_opacity":
        obj.setOpacity(int(val))
    elif op == "cc_zorder":
        obj.setLocalZOrder(int(val))
    elif op == "cc_text":
        if hasattr(obj, "setString"):
            obj.setString(str(val))
        elif hasattr(obj, "setTitleText"):
            obj.setTitleText(str(val))
    elif op == "m3d_pos":
        obj.position = host.vector(val)
    elif op == "m3d_scale":
        obj.scale = host.vector(val)
    elif op == "setattr":
        attr = payload.get("attr")
        raw = str(val)
        try:
            parsed = eval(raw, {"__builtins__": {"True": True, "False": False, "None": None}}, {})
        except Exception:
            parsed = raw
        setattr(obj, attr, parsed)
    elif op == "invoke":
        mname = payload.get("attr")
        args_str = str(payload.get("args", "")).strip()
        fn = getattr(obj, mname)
        if not args_str:
            res = fn()
        else:
            args = eval(f"({args_str},)", env)
            res = fn(*args)
        return {"log": f"sel.{mname}({args_str}) => {safe_repr(res, 300)}", "result_oid": register(res)}
    return {"ok": True, "refresh_oid": oid}
