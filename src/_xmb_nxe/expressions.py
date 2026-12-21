"""Restricted MCP expressions, separate from the full Python console."""
import itertools
import math
import types

from .state import env
from .values import preview, storage


def public_name(name):
    if type(name) is not str or not name or len(name) > 96 or name.startswith("_"):
        return False
    key = name.lower().replace("_", "")
    return not any(p in key for p in ("password", "passwd", "credential", "secret", "token",
                                      "cookie", "authorization", "privatekey", "apikey"))


def kind_of(obj):
    return type.__getattribute__(type(obj), "__name__")[:100]


def restricted_console(code, selected):
    # Parse a single expression, never compile it into executable bytecode.
    # Engine objects may only be used as opaque values or plain stored fields.
    if type(code) is not str or not code.strip() or len(code) > 512 or "\x00" in code:
        raise ValueError("Expected one expression, up to 512 characters")
    try:
        import ast
        root = ast.parse(code.strip(), mode="eval").body
    except ImportError:
        raise ValueError("This host does not include the Python ast module")
    except (SyntaxError, RecursionError):
        raise ValueError("Expected a single expression. Use nxe_console_draft for scripts.")
    if sum(1 for _ in ast.walk(root)) > 80:
        raise ValueError("Expression too complex")

    def number(value):
        if type(value) is int and value.bit_length() <= 128:
            return value
        if type(value) is float and math.isfinite(value):
            return value
        raise ValueError("Expected a small finite number")

    def show(value, quoted=False):
        if type(value) is str:
            return preview(value, 1024) if quoted else value[:1024]
        if type(value) is int or type(value) is float:
            return str(number(value))
        if type(value) is bool or value is None:
            return str(value)
        if type(value) in (dict, list, tuple, set, frozenset, bytes):
            return f"{kind_of(value)} ({len(value)} items)"
        return "<" + kind_of(value) + ">"

    def visit(node, depth=0):
        if depth > 12:
            raise ValueError("Expression nesting limit reached")

        def read(child):
            return visit(child, depth+1)

        if isinstance(node, ast.Constant):
            if node.value is None or type(node.value) in (str, bool):
                return node.value
            return number(node.value)
        if isinstance(node, ast.Name):
            if node.id == "sel":
                return selected
            if node.id.startswith("nx_") and public_name(node.id) and node.id in env:
                return env[node.id]
        if isinstance(node, ast.Attribute):
            base = node.value
            if (node.attr == "__name__" and isinstance(base, ast.Call) and
                    isinstance(base.func, ast.Name) and base.func.id == "type" and
                    len(base.args) == 1 and not base.keywords):
                return kind_of(read(base.args[0]))
            if isinstance(base, ast.Name) and public_name(node.attr):
                obj = read(base)
                if type(obj) is not types.ModuleType and not issubclass(type(obj), type):
                    fields = storage(obj)
                    if node.attr in fields:
                        return fields[node.attr]
                raise ValueError("No public stored field. Properties are not evaluated.")
        if isinstance(node, ast.Subscript):
            value = read(node.value)
            key = read(node.slice.value if isinstance(node.slice, ast.Index) else node.slice)
            if type(value) in (list, tuple, str, bytes) and type(key) is int and -len(value) <= key < len(value):
                return value[key]
            if type(value) is dict and (type(key) is int or public_name(key)):
                # Avoid equality or hash dispatch to user-defined key classes.
                for k, v in itertools.islice(value.items(), 256):
                    if type(k) is type(key) and k == key:
                        return v
            raise ValueError("Unavailable key or index")
        if isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and not node.keywords:
            if node.func.id == "len" and len(node.args) == 1:
                value = read(node.args[0])
                if type(value) in (dict, list, tuple, set, frozenset, str, bytes):
                    return len(value)
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.UAdd, ast.USub)):
            value = number(read(node.operand))
            return -value if isinstance(node.op, ast.USub) else value
        if isinstance(node, ast.BinOp):
            a, b = number(read(node.left)), number(read(node.right))
            if isinstance(node.op, ast.Add):
                return number(a + b)
            if isinstance(node.op, ast.Sub):
                return number(a - b)
            if isinstance(node.op, ast.Mult):
                return number(a * b)
            if isinstance(node.op, ast.Div):
                return number(a / b)
            if isinstance(node.op, ast.FloorDiv):
                return number(a // b)
            if isinstance(node.op, ast.Mod):
                return number(a % b)
        if isinstance(node, ast.Compare) and len(node.ops) == 1 and read(node.comparators[0]) is None:
            if isinstance(node.ops[0], ast.Is):
                return read(node.left) is None
            if isinstance(node.ops[0], ast.IsNot):
                return read(node.left) is not None
        if isinstance(node, ast.IfExp):
            condition = read(node.test)
            if type(condition) is bool:
                return read(node.body if condition else node.orelse)
        raise ValueError("Unsupported expression. Use nxe_console_draft for manual review.")

    try:
        if (isinstance(root, ast.Call) and isinstance(root.func, ast.Name) and root.func.id == "print"
                and len(root.args) <= 8 and not root.keywords):
            output = " ".join(show(visit(node)) for node in root.args)[:2048] + "\n"
            return {"output": output, "stdout": output, "type": "NoneType"}
        value = visit(root)
        return {"output": "=> " + show(value, True), "stdout": "", "type": kind_of(value)}
    except ArithmeticError:
        raise ValueError("Arithmetic error")
