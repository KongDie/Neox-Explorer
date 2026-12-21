"""Evaluate local commands once and snapshot their output."""
import contextlib
import io
import itertools
import sys

from .state import env, register
from .values import preview, summary


# Console data is a snapshot. Never re-run a command just to expand a result.
def _result_tree(value, max_nodes=96):
    # Keep a bounded amount of data even with recursive or very large lists.
    seen, budget = set(), [max_nodes]

    def visit(obj, key, depth):
        budget[0] -= 1
        kind = type(obj)
        node = {"key": key, "type": kind.__name__, "text": summary(obj),
                "oid": register(obj)}
        if kind not in (list, tuple, dict, set, frozenset):
            return node
        if id(obj) in seen:
            node["ref"] = True
            return node
        seen.add(id(obj))
        children = []
        if depth < 3:
            entries = obj.items() if kind is dict else enumerate(obj)
            for k, child in itertools.islice(entries, 24):
                if budget[0] <= 0:
                    break
                children.append(visit(child, "[" + summary(k, 72) + "]", depth+1))
        node["children"] = children
        node["more"] = len(obj) - len(children)
        return node

    return visit(value, "Result", 0)


def _result_text(tree):
    # Render the same bounded snapshot for Text/Copy, including omitted rows.
    parts = []
    def append(node, depth):
        label = (node["key"] + " = ") if depth else ""
        parts.append("  " * depth + label + node["text"] + (" (ref)" if node.get("ref") else ""))
        for child in node.get("children", []):
            append(child, depth + 1)
        if node.get("more"):
            parts.append("  " * (depth+1) + f"... +{node['more']} more")
    append(tree, 0)
    return "\n".join(parts)


class _ConsoleBuffer(io.StringIO):
    def write(self, text):
        # Constrain captured stdout/stderr on the host thread.
        room = 65536 - self.tell()
        if room >= 0:
            super().write(text[:room])
            if len(text) > room:
                super().write("\n[Output truncated]\n")
        return len(text)


@contextlib.contextmanager
def _console_budget(enabled):
    if not enabled:
        yield
        return
    import time
    if not hasattr(sys, "settrace") or not hasattr(sys, "gettrace") or sys.gettrace() is not None:
        raise RuntimeError("2 s guard unavailable. Another trace may be active.")
    deadline = time.monotonic() + 2.0

    def check(frame, event, arg):
        if event == "call" and frame.f_code.co_filename == "<console>" and hasattr(frame, "f_trace_opcodes"):
            frame.f_trace_opcodes = True  # Also catch tight single-line loops.
        if time.monotonic() >= deadline:
            raise TimeoutError("Console exceeded the 2 s Python execution budget")
        return check

    sys.settrace(check)
    try:
        yield
    finally:
        sys.settrace(None)


def evaluate(payload, take_permit=None):
    code = payload.get("code", "")
    buf = _ConsoleBuffer()
    try:
        compiled = compile(code, "<console>", "eval")
    except SyntaxError:
        compiled = compile(code, "<console>", "exec")
        expression = False
    else:
        expression = True
    if take_permit is not None and not take_permit():
        raise ValueError("Console permission revoked or expired")
    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
        with _console_budget(payload.get("guard", False)):
            if expression:
                val = eval(compiled, env)
                env["_"] = val
                tree = _result_tree(val)
                out = buf.getvalue()
                display_text = _result_text(tree) if "children" in tree else preview(val, 2000)
                return {"output": out + ("\n" if out and not out.endswith("\n") else "") + "=> " + display_text,
                        "stdout": out, "tree": tree, "result_oid": tree["oid"]}
            exec(compiled, env)
    if take_permit is not None:
        return {"output": buf.getvalue() or "(Done)", "stdout": buf.getvalue()}
    return {"output": buf.getvalue() or "(Done)", "result_oid": None}
