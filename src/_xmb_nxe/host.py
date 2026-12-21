"""Bridge to host-provided NeoX bindings. Manager discovery is optional."""
import sys

import cc
import common_tools.timer as timer
import math3d
import world

_initial_kernel = sys.modules.get("game_kernel")
_waiting_for_kernel = _initial_kernel is None


def console_bindings():
    return {"sys": sys, "cc": cc, "world": world, "math3d": math3d,
            "timer": timer, "GK": _initial_kernel, "sel": None}


def refresh_bindings(env):
    global _waiting_for_kernel
    if _waiting_for_kernel:
        kernel = sys.modules.get("game_kernel")
        if kernel is not None:
            # Populate the default once. Leave user reassignments alone.
            if "GK" in env and env["GK"] is None:
                env["GK"] = kernel
            _waiting_for_kernel = False


def running_scene():
    director = cc.Director.getInstance()
    return director.getRunningScene() if director is not None else None


def active_scene():
    getter = getattr(world, "get_active_scene", None)
    return getter() if getter is not None else None


def scenes():
    return world.get_scene_list()


def vector(values):
    return math3d.vector(float(values[0]), float(values[1]), float(values[2]))


def add_managers(add):
    # Do not initiate imports of application code. A host can supply this
    # module after the first scene is already visible.
    GK = sys.modules.get("game_kernel")
    if GK is None:
        return
    try:
        manager = getattr(GK, "g_world_mgr", None)
        if manager is not None and hasattr(manager, "get_current_world"):
            add(manager.get_current_world(), "3D", "Current World")
    except Exception:
        pass
    # Explicit manager instances are entry points. The Python module itself
    # remains available through Object Search, not as a scene parent.
    for attr, title in (("g_ui_mgr", "UIManager"), ("g_world_mgr", "WorldManager")):
        try:
            add(getattr(GK, attr, None), "Core", title)
        except Exception:
            pass
