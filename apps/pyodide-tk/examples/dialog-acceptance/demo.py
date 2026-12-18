"""Dialog acceptance demo.

Opens a Tk window with a heartbeat, one button per message box call, and
the value the last call returned. The heartbeat is updated from a Tk
timer, so a dialog that freezes the event loop stops the count and the
page shows it immediately.

The same state is published to the host through
`js.__pyodideTkPublish` as JSON, so the headless driver in
apps/pyodide-tk/tests can click real buttons and assert the same strings
the window shows.
"""

import json
import os
import ctypes
import tkinter as tk
from tkinter import messagebox, ttk

import js

HEARTBEAT_MS = 100
DIALOG_WATCH_MS = 100

state = {"heartbeat": 0, "status": "idle", "buttons": {}, "dialog": None}


class PollFd(ctypes.Structure):
    _fields_ = [
        ("fd", ctypes.c_int),
        ("events", ctypes.c_short),
        ("revents", ctypes.c_short),
    ]


def seed_byte_loss(count=4):
    """Give the page counters to show before a dialog opens.

    The side module links no read wrapper, so poll()'s readiness
    fallback drops the byte it consumed and the library counts it.
    MEMFS files answer FIONREAD with ENOTTY, which is the fallback path,
    so a poll over one of them records a drop without touching Tk. The
    number is published in the page, not asserted here.
    """
    poll_fn = ctypes.CDLL("/usr/lib/libem_x11_libc_override.so").__wrap_poll
    poll_fn.argtypes = [ctypes.POINTER(PollFd), ctypes.c_ulong, ctypes.c_int]
    poll_fn.restype = ctypes.c_int
    for index in range(count):
        path = f"/tmp/em-x11-loss-{index}"
        with open(path, "wb") as handle:
            handle.write(b"abcd")
        descriptor = os.open(path, os.O_RDONLY)
        entry = PollFd(descriptor, 1, 0)  # POLLIN
        poll_fn(ctypes.byref(entry), 1, 0)
        os.close(descriptor)
    return count


seed_byte_loss()


def publish():
    js.__pyodideTkPublish(json.dumps(state))


def path_box(path):
    return {
        "x": int(root.tk.call("winfo", "rootx", path)),
        "y": int(root.tk.call("winfo", "rooty", path)),
        "width": int(root.tk.call("winfo", "width", path)),
        "height": int(root.tk.call("winfo", "height", path)),
    }


def widget_box(widget):
    return path_box(str(widget))


def walk(widget):
    for child in widget.winfo_children():
        yield child
        yield from walk(child)


def find_dialog():
    # The runtime builds a plain Toplevel for a message box, so the first
    # Toplevel child of the root is the open dialog.
    for child in root.winfo_children():
        if child.winfo_class() != "Toplevel":
            continue
        buttons = {}
        for widget in walk(child):
            if widget.winfo_class() == "Button":
                buttons[widget.cget("text").lower()] = widget_box(widget)
        return {"path": str(child), "box": widget_box(child), "buttons": buttons}
    return None


def watch_dialog():
    # Runs from a Tk timer while tk_messageBox is inside its own tkwait.
    # Getting here at all means the nested loop is dispatching timers.
    dialog = find_dialog()
    state["dialog"] = dialog
    publish()
    if dialog is not None:
        root.after(DIALOG_WATCH_MS, watch_dialog)


def tick():
    state["heartbeat"] += 1
    state["buttons"] = {
        "showinfo": widget_box(info_button),
        "askokcancel": widget_box(ask_button),
    }
    heartbeat_label.configure(text=f"heartbeat {state['heartbeat']}")
    publish()
    root.after(HEARTBEAT_MS, tick)


def run_showinfo():
    state["status"] = "showinfo pending"
    status_label.configure(text=state["status"])
    publish()
    root.after(DIALOG_WATCH_MS, watch_dialog)
    answer = messagebox.showinfo(
        "Information",
        "The main window keeps counting while this box is open.\n"
        "Press OK to return the value to it.",
        parent=root,
    )
    state["dialog"] = None
    state["status"] = f"showinfo returned: {answer}"
    status_label.configure(text=state["status"])
    publish()
    print(f"showinfo returned: {answer}")


def run_askokcancel():
    state["status"] = "askokcancel pending"
    status_label.configure(text=state["status"])
    publish()
    root.after(DIALOG_WATCH_MS, watch_dialog)
    answer = messagebox.askokcancel(
        "Confirm",
        "Press OK to accept and Cancel to decline.\n"
        "The main window shows the boolean the call returns.",
        parent=root,
    )
    state["dialog"] = None
    state["status"] = f"askokcancel returned: {answer}"
    status_label.configure(text=state["status"])
    publish()
    print(f"askokcancel returned: {answer}")


root = tk.Tk()
root.title("Dialog acceptance")
root.geometry("880x420")
root.configure(bg="#f4f4f4")

# Message box buttons are ttk buttons in Tk 8.6, so the style is where
# their size comes from. Big enough for a headless click to land.
root.tk.call("ttk::style", "configure", "TButton", "-font", "Helvetica 16")
root.tk.call("ttk::style", "configure", "TButton", "-padding", "{28 14}")
root.tk.call("ttk::style", "configure", "TLabel", "-font", "Helvetica 15")

tk.Label(
    root,
    text="Python tkinter message boxes",
    font=("Helvetica", 22, "bold"),
    bg="#f4f4f4",
).pack(padx=30, pady=(24, 8), anchor="w")

heartbeat_label = tk.Label(
    root,
    text="heartbeat 0",
    font=("Helvetica", 18),
    bg="#f4f4f4",
    fg="#1a4d8f",
)
heartbeat_label.pack(padx=30, anchor="w")

buttons = tk.Frame(root, bg="#f4f4f4")
buttons.pack(padx=30, pady=20, anchor="w")

info_button = tk.Button(
    buttons,
    text="Show info",
    font=("Helvetica", 20),
    padx=36,
    pady=18,
    command=run_showinfo,
)
info_button.pack(side="left", padx=(0, 24))

ask_button = tk.Button(
    buttons,
    text="Ask ok / cancel",
    font=("Helvetica", 20),
    padx=36,
    pady=18,
    command=run_askokcancel,
)
ask_button.pack(side="left")

status_label = tk.Label(
    root,
    text="idle",
    font=("Helvetica", 20, "bold"),
    bg="#ffffff",
    fg="#1d3d1d",
    relief="sunken",
    bd=2,
    anchor="w",
    padx=16,
    pady=12,
)
status_label.pack(fill="x", padx=30, pady=(0, 20))

root.after(HEARTBEAT_MS, tick)
print("Dialog acceptance ready.")
root.mainloop()
