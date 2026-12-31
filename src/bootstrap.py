def _xmb_nxe_install(sources):
    """Advance once per startup attempt. Closing a pending install rolls it back."""
    import sys
    import types

    name = "_xmb_nxe"
    existing = sys.modules.get(name)
    if getattr(existing, "_ready", False):
        return
    keys = [name] + [name + "." + short for short, _ in sources]
    if any(key in sys.modules for key in keys):
        raise ImportError("Explorer module name already in use")

    package = types.ModuleType(name)
    package.__path__ = []
    package.__package__ = name
    package._ready = False
    created = {name: package}
    sys.modules[name] = package
    try:
        for short, source in sources:
            key = name + "." + short
            module = types.ModuleType(key)
            module.__file__ = "<NeoxExplorer/src/_xmb_nxe/" + short + ".py>"
            module.__package__ = name
            created[key] = sys.modules[key] = module
            setattr(package, short, module)
            exec(compile(source, module.__file__, "exec", dont_inherit=True), vars(module))
        # Suspend only registration. Keep compiled handlers across host updates.
        while not package.dispatch.start():
            yield "timer_pending"
        package._ready = True
    finally:
        if not package._ready:
            for key, module in created.items():
                if sys.modules.get(key) is module:
                    del sys.modules[key]
