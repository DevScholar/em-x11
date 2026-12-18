"""IDLE acceptance demo.

The page this runs on loads a standard library archive that carries
CPython's idlelib, so the run answers three questions in order.

- Does `import idlelib` succeed from the repacked archive.
- Does `python -m idlelib` get as far as a Tk window.
- Can a tkinter dialog opened on top of the IDLE window be clicked while
  the Tk heartbeat keeps ticking.

The state below is published through `js.__pyodideTkPublish`, which the
acceptance driver reads. Every failure is recorded in `errors` instead of
escaping, so a failure at one step still leaves a page worth looking at.
"""

import json
import runpy
import sys

import js
import tkinter
from tkinter import messagebox as idle_messagebox

HEARTBEAT_MS = 100
DEMO_MODE = "__IDLE_MODE__"
PROBE_DELAY_MS = 600

state = {
    "stage": "boot",
    "python": sys.version.split()[0],
    "mode": "idle",
    "heartbeat": 0,
    "imports": {},
    "window": None,
    "dialog": None,
    "messagebox": None,
    "dialog_heartbeat": None,
    "returned_heartbeat": None,
    "about": None,
    "about_heartbeat": None,
    "about_returned_heartbeat": None,
    "errors": [],
}

root_ref = [None]
tk_roots = []
probes_started = [False]
about_seen = [False]


def publish():
    js.__pyodideTkPublish(json.dumps(state))


def record_error(stage, error):
    message = f"{stage}: {type(error).__name__}: {error}"
    if message not in state["errors"] and len(state["errors"]) < 20:
        state["errors"].append(message)
        publish()


def live_root():
    # IDLE can create and drop more than one Tk root while it starts, so use
    # the last root that still answers Tk calls instead of the first one.
    for root in reversed(tk_roots):
        try:
            if root.winfo_exists():
                return root
        except tkinter.TclError:
            continue
    return None


def widget_box(widget):
    root = live_root() or root_ref[0]
    path = str(widget)
    return {
        "x": int(root.tk.call("winfo", "rootx", path)),
        "y": int(root.tk.call("winfo", "rooty", path)),
        "width": int(root.tk.call("winfo", "width", path)),
        "height": int(root.tk.call("winfo", "height", path)),
    }


def walk(widget):
    for child in widget.winfo_children():
        yield child
        yield from walk(child)


def current_dialog():
    root = live_root()
    if root is None:
        return None
    # The IDLE shell itself is a Toplevel child of the root, so a dialog is
    # the first Toplevel that carries buttons, not simply the first Toplevel.
    candidates = [
        widget
        for widget in [root] + list(walk(root))
        if widget.winfo_class() == "Toplevel"
    ]
    # The message box is nested inside the shell Toplevel, so check the
    # deepest windows first and report the dialog itself, not its host.
    candidates.sort(key=lambda widget: str(widget).count("."), reverse=True)
    for child in candidates:
        buttons = {}
        for widget in walk(child):
            if widget.winfo_class() == "Button":
                try:
                    label = widget.cget("text")
                except tkinter.TclError:
                    continue
                buttons[label.lower()] = widget_box(widget)
        buttons = {
            name: box
            for name, box in buttons.items()
            if box["width"] > 4 and box["height"] > 4
        }
        if buttons:
            return {"path": str(child), "title": child.title(), "buttons": buttons}
    return None


def find_about_window():
    # The About box is IDLE's own Toplevel, titled after the running
    # Python version. Its title is the only stable handle the driver has.
    root = live_root()
    if root is None:
        return None
    for widget in [root] + list(walk(root)):
        if widget.winfo_class() != "Toplevel":
            continue
        try:
            if widget.title().startswith("About IDLE"):
                return widget
        except tkinter.TclError:
            continue
    return None


def find_about_text():
    # The Help menu entry is a virtual event bound on the editor's Text
    # widget, so generating <<about-idle>> there is the same dispatch a
    # click on Help > About IDLE performs.
    root = live_root()
    if root is None:
        return None
    for widget in [root] + list(walk(root)):
        try:
            if widget.winfo_class() != "Text":
                continue
            if root.tk.call("bind", str(widget), "<<about-idle>>"):
                return widget
        except tkinter.TclError:
            continue
    return None


def safe_get(call, label, default=None):
    try:
        return call()
    except BaseException as error:
        record_error(label, error)
        return default


def visible_top():
    root = live_root()
    if root is None:
        return None
    if root.winfo_ismapped():
        return root
    for child in root.winfo_children():
        if (
            child.winfo_class() == "Toplevel"
            and child.winfo_exists()
            and child.winfo_ismapped()
        ):
            return child
    return root


def publish_window():
    widget = visible_top()
    if widget is None:
        return
    state["window"] = {
        **widget_box(widget),
        "title": widget.title(),
        "children": len(widget.winfo_children()),
    }
    publish()


def scheduler():
    return live_root() or root_ref[0]


def tick():
    state["heartbeat"] += 1
    if state["heartbeat"] % 10 == 0:
        safe_get(publish_window, "publish_window")
    if state["stage"].startswith("messagebox"):
        state["dialog"] = safe_get(current_dialog, "current_dialog")
    if state["stage"] == "about":
        if find_about_window() is not None:
            about_seen[0] = True
            state["dialog"] = safe_get(current_dialog, "current_dialog")
        elif about_seen[0]:
            state["stage"] = "about-returned"
            state["about"] = {"closed": True}
            state["about_returned_heartbeat"] = state["heartbeat"]
    publish()
    scheduler().after(HEARTBEAT_MS, tick)


def open_messagebox():
    # IDLE withdraws the Tk root and shows its shell in a Toplevel. A dialog
    # made transient to a withdrawn root is never mapped, so parent it to the
    # window that is actually on screen.
    root = visible_top() or scheduler()
    state["stage"] = "messagebox"
    state["dialog_heartbeat"] = state["heartbeat"]
    publish()
    try:
        answer = idle_messagebox.askokcancel(
            "IDLE acceptance",
            "This tkinter dialog was opened on top of the IDLE window.\n"
            "Press OK to return the value to the page.",
            parent=root,
        )
    except BaseException as error:
        record_error("messagebox", error)
        return
    state["messagebox"] = {"returned": answer}
    state["returned_heartbeat"] = state["heartbeat"]
    state["stage"] = "messagebox-returned"
    publish()
    scheduler().after(300, open_about)


def open_about():
    text = safe_get(find_about_text, "find_about_text")
    if text is None:
        record_error("open_about", RuntimeError("no Text widget bound to <<about-idle>>"))
        return
    state["stage"] = "about"
    state["about_heartbeat"] = state["heartbeat"]
    publish()
    safe_get(lambda: text.event_generate("<<about-idle>>"), "about_event")


def start_probes(attempt=0):
    if probes_started[0]:
        return
    root = live_root()
    if root is None:
        if attempt < 20:
            scheduler().after(200, lambda: start_probes(attempt + 1))
        else:
            record_error("start_probes", RuntimeError("no live Tk root"))
        return
    probes_started[0] = True
    safe_get(publish_window, "publish_window")
    root.after(HEARTBEAT_MS, tick)
    root.after(PROBE_DELAY_MS, open_messagebox)


original_tk_init = tkinter.Tk.__init__


def capture_tk_init(self, *args, **kwargs):
    original_tk_init(self, *args, **kwargs)
    tk_roots.append(self)
    if root_ref[0] is None:
        root_ref[0] = self
        state["stage"] = "root-created"
        state["roots"] = len(tk_roots)
        publish()
        self.after(PROBE_DELAY_MS, start_probes)


tkinter.Tk.__init__ = capture_tk_init

for module_name in (
    "idlelib",
    "idlelib.pyshell",
    "idlelib.editor",
    "idlelib.help_about",
):
    try:
        module = __import__(module_name, fromlist=["_"])
        state["imports"][module_name] = getattr(module, "__file__", "ok")
    except BaseException as error:
        state["imports"][module_name] = f"{type(error).__name__}: {error}"
publish()

original_show = idle_messagebox._show
state["show_impl"] = original_show.__name__


def traced_show(*args, **kwargs):
    state["show_calls"] = state.get("show_calls", 0) + 1
    state["stage"] = "messagebox-enter"
    publish()
    return original_show(*args, **kwargs)


idle_messagebox._show = traced_show

try:
    state["stage"] = "run-module"
    publish()
    # IDLE starts a second Python process over a TCP socket to run user code
    # and shuts the shell down when that fails. Pyodide has neither, so the
    # page asks for -n, the in-process shell. The default mode was measured
    # separately and returns from main() without opening a window.
    if DEMO_MODE != "default":
        sys.argv = ["idle", "-n"]
        state["mode"] = "idle -n"
    else:
        state["mode"] = "idle, subprocess mode"
    publish()
    runpy.run_module("idlelib", run_name="__main__")
    state["stage"] = "idle-exited"
    publish()
except BaseException as error:
    record_error("run-module", error)
    state["stage"] = "fallback"
    publish()
    try:
        from idlelib import editor

        root = root_ref[0]
        if root is None:
            root = tkinter.Tk(className="Idle")
            root_ref[0] = root
        window = editor.EditorWindow(filename=None, root=root)
        window.top.title("IDLE editor, pyshell unavailable")
        window.top.deiconify()
        start_probes(root)
        root.mainloop()
    except BaseException as fallback_error:
        record_error("fallback", fallback_error)
        state["stage"] = "failed"
        publish()
