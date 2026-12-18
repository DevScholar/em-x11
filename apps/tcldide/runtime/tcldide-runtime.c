/*
 * tcldide-runtime -- generic Tcl/Tk wasm runtime exposing a Pyodide-style
 * JS API. main() initialises Tcl + Tk, kicks one update so the main
 * window realises, then registers an rAF-driven tick via
 * emscripten_set_main_loop and returns. The runtime stays alive
 * (noExitRuntime). All evaluation happens through cwrap'd entry points
 * the JS loader calls:
 *
 *   tcldide_eval        -- Tcl_Eval into a private result slot + drain.
 *   tcldide_eval_queue  -- run now, or hold the script until the loop frees.
 *   tcldide_pending_run -- run the held script, refused while the loop is owned.
 *   tcldide_result      -- last captured result (or errorInfo on TCL_ERROR).
 *   tcldide_refusal     -- reason the most recent entry was refused.
 *   tcldide_get_var     -- Tcl_GetVar in global scope.
 *   tcldide_set_var     -- Tcl_SetVar in global scope.
 *
 * Tcl uses its default Unix notifier (tclUnixNotfy.c) which calls
 * select(). The Tk build lands in em-x11's poll.c and the Tcl-only build
 * in tcl-poll.c; both hand the blocking wait to wait_core.c, which
 * suspends under JSPI.
 */

#include <tcl.h>
#ifdef WITH_TK
#include <tk.h>
#include "wait_core.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <emscripten.h>

extern int Tcldide_Init(Tcl_Interp *interp);

/* Package init functions from the archives ext/ builds. Both register their
 * package with Tcl_PkgProvide, so this replaces the load step. */
#ifdef TCLDIDE_HAVE_TDOM
extern int Tdom_Init(Tcl_Interp *interp);
#endif
#ifdef TCLDIDE_HAVE_RLJSON
extern int Rl_json_Init(Tcl_Interp *interp);
#endif

/* --------------------------------------------------------------------- */

static Tcl_Interp *g_interp     = NULL;
static char       *g_result     = NULL;  /* malloc'd; raw UTF-8 for JS */
static char       *g_var_result = NULL;  /* malloc'd; raw UTF-8 for JS (get/set) */
static Tcl_Encoding g_utf8_enc  = NULL;

#ifdef WITH_TK
/* Every place this runtime pumps Tcl events uses one budget, so a
 * runaway `after 0` chain costs a bounded slice of work per animation
 * frame instead of the whole frame. The wait core caps its own rounds
 * again while it suspends, which is what keeps a nested loop able to
 * observe its exit condition. */
#define TCLDIDE_BATCH_EVENTS 128

static unsigned int g_pump_ticks;
static unsigned int g_pump_refusals;
static unsigned int g_pump_events;
static unsigned int g_pump_max_batch;

static int drain_tcl_events(int budget) {
    int handled = 0;
    while (handled < budget && Tcl_DoOneEvent(TCL_ALL_EVENTS | TCL_DONT_WAIT))
        handled++;
    if (handled > 0) {
        g_pump_events += (unsigned int)handled;
        if ((unsigned int)handled > g_pump_max_batch)
            g_pump_max_batch = (unsigned int)handled;
    }
    return handled;
}
#endif

/* Tk 8.6 (TCL_UTF_MAX=3) stores emoji internally as CESU-8 surrogate
 * pairs (6 bytes/emoji). Stock `wish file.tcl` gets there because the
 * file channel runs source bytes through the "utf-8" encoding, whose
 * UtfToUtfProc normalises native 4-byte UTF-8 to CESU-8. Our JS bridge
 * hands `Tcl_Eval` a raw UTF-8 buffer from `stringToUTF8`, skipping
 * that normalisation -- entry/text DeleteChars then assumes 3-byte
 * surrogate-half stride and corrupts the heap on any emoji edit.
 * Convert at the boundary in both directions to match stock semantics. */
static void ensure_utf8_enc(void) {
    if (!g_utf8_enc) g_utf8_enc = Tcl_GetEncoding(NULL, "utf-8");
}

static const char *to_cesu8(const char *src, Tcl_DString *ds) {
    Tcl_DStringInit(ds);
    ensure_utf8_enc();
    if (!g_utf8_enc || !src) {
        if (src) Tcl_DStringAppend(ds, src, -1);
        return Tcl_DStringValue(ds);
    }
    Tcl_ExternalToUtfDString(g_utf8_enc, src, -1, ds);
    return Tcl_DStringValue(ds);
}

static const char *from_cesu8(const char *src, Tcl_DString *ds) {
    Tcl_DStringInit(ds);
    ensure_utf8_enc();
    if (!g_utf8_enc || !src) {
        if (src) Tcl_DStringAppend(ds, src, -1);
        return Tcl_DStringValue(ds);
    }
    Tcl_UtfToExternalDString(g_utf8_enc, src, -1, ds);
    return Tcl_DStringValue(ds);
}

static void set_slot(char **slot, const char *s) {
    if (*slot) { free(*slot); *slot = NULL; }
    if (s) {
        Tcl_DString ds;
        const char *out = from_cesu8(s, &ds);
        size_t n = strlen(out);
        *slot = (char *)malloc(n + 1);
        if (*slot) memcpy(*slot, out, n + 1);
        Tcl_DStringFree(&ds);
    }
}

#ifdef WITH_TK
/* A refused evaluation has no result of its own and must not replace the
 * last successful one. The reason lives here instead, so a host reading
 * tcldide_result after a refusal still sees the previous evaluation's
 * output and learns the refusal from tcldide_refusal. */
static char *g_refusal = NULL;  /* malloc'd; raw UTF-8 for JS */

static void set_refusal(const char *s) { set_slot(&g_refusal, s); }

static void clear_refusal(void) {
    if (g_refusal) { free(g_refusal); g_refusal = NULL; }
}
#endif

static int eval_impl(const char *code, char **sink) {
    if (!g_interp) { set_slot(sink, "tcldide: interp not initialised"); return TCL_ERROR; }
    Tcl_DString ds;
    const char *cesu = to_cesu8(code, &ds);

    /* Normalise CRLF → LF so Tcl line continuation (backslash-newline)
     * works on CRLF files from Windows git clones. Emscripten has no
     * text-mode fopen, so `source` and `Tcl_Eval` both see raw bytes. */
    Tcl_DString norm;
    Tcl_DStringInit(&norm);
    const char *s = cesu;
    while (*s) {
        if (*s == '\r' && *(s+1) == '\n') { s++; continue; }
        Tcl_DStringAppend(&norm, s, 1);
        s++;
    }
    Tcl_DStringFree(&ds);

    int rc = Tcl_Eval(g_interp, Tcl_DStringValue(&norm));
    Tcl_DStringFree(&norm);

    /* Drain idle/expose handlers right away so widget realize/map paints
     * before the next rAF tick. Without this, a `pack [button .b ...]`
     * wouldn't appear on screen for up to 16ms. Same budget as the rAF
     * tick to cap runaway `after 0` chains.
     *
     * A re-entrant evaluation -- an `after` handler, a widget command --
     * runs inside whatever nested loop called it. Draining there would
     * take events away from the loop that owns the wasm stack, so the
     * drain only runs while no blocking wait is on it. */
#ifdef WITH_TK
    if (!em_x11_loop_is_blocking())
        drain_tcl_events(TCLDIDE_BATCH_EVENTS);
#else
    for (int i = 0; i < 256; i++) {
        if (!Tcl_DoOneEvent(TCL_ALL_EVENTS | TCL_DONT_WAIT)) break;
    }
#endif

    if (rc == TCL_OK) {
        set_slot(sink, Tcl_GetStringResult(g_interp));
    } else {
        /* Match Pyodide's PythonError: include the traceback (errorInfo). */
        const char *info = Tcl_GetVar(g_interp, "errorInfo", TCL_GLOBAL_ONLY);
        set_slot(sink, info ? info : Tcl_GetStringResult(g_interp));
    }
    return rc;
}

#ifdef WITH_TK
/* Evaluations take the loop owner lock. The frame is held for the whole
 * call, including a tk_messageBox it suspends inside, so a second
 * tcldide_eval that arrives while Tcl_Eval is still on the wasm stack is
 * refused with a Tcl error. Running it anyway would re-enter the
 * interpreter from another stack. The same lock is what keeps the rAF
 * tick in tick() from draining events under an evaluation.
 *
 * A refusal does not touch the result slot. The suspended evaluation
 * still owns that slot and overwrites it when it returns, so writing the
 * refusal there would both lie about the refused call and lose the
 * previous result for any host that reads it in between. */
EMSCRIPTEN_KEEPALIVE
int tcldide_eval(const char *code) {
    if (!em_x11_loop_enter(EM_X11_LOOP_EVAL)) {
        set_refusal("tcldide: another evaluation is already running");
        return TCL_ERROR;
    }
    clear_refusal();
    int rc = eval_impl(code, &g_result);
    em_x11_loop_leave();
    return rc;
}
#else
EMSCRIPTEN_KEEPALIVE
int tcldide_eval(const char *code) {
    return eval_impl(code, &g_result);
}
#endif

#ifndef WITH_TK
/* JSPI-safe async entry point for the base (Tcl-only) build.
 * tcldide_eval is a plain sync export (not in JSPI_EXPORTS) so
 * runTcl returns synchronously. This wrapper IS in JSPI_EXPORTS
 * so runTclAsync can suspend across vwait / blocking after. */
EMSCRIPTEN_KEEPALIVE
int tcldide_eval_async(const char *code) {
    return eval_impl(code, &g_result);
}
#endif

#ifdef WITH_TK
/* ---- evaluation queue --------------------------------------------------
 *
 * The owner lock refuses a second evaluation, which drops it. A host that
 * reads dialog state or a result while a dialog is open has no way to run
 * the read later, so the request is lost. The queue below holds exactly one
 * script while the loop is owned and runs it once the owner returns.
 *
 * The run itself is a separate JS call (tcldide_pending_run) on the host's
 * own JSPI-capable stack, not from the rAF tick. A held script can open a
 * dialog, which suspends, and the tick callback cannot suspend. Keeping the
 * run on the caller's stack is what makes that legal.
 *
 * The held script writes its own result slot. The owning evaluation has
 * already copied its result by the time it returns, so neither call can
 * overwrite the other. */

#define TCLDIDE_EVAL_QUEUED 101
#define TCLDIDE_EVAL_QUEUE_FULL 102

#define TCLDIDE_PENDING_EMPTY 0
#define TCLDIDE_PENDING_WAITING 1
#define TCLDIDE_PENDING_DONE 2
#define TCLDIDE_PENDING_RUNNING 3

static char *g_pending_code = NULL;
static char *g_pending_result = NULL;
static int g_pending_rc = TCL_ERROR;
static int g_pending_state = TCLDIDE_PENDING_EMPTY;

/* Run now when nothing owns the loop, otherwise hold the script. Returns
 * the eval return code, TCLDIDE_EVAL_QUEUED when held, or
 * TCLDIDE_EVAL_QUEUE_FULL when another script is already held. */
EMSCRIPTEN_KEEPALIVE
int tcldide_eval_queue(const char *code) {
    if (!em_x11_loop_is_evaluating() && !em_x11_loop_is_blocking())
        return tcldide_eval(code);

    if (g_pending_state == TCLDIDE_PENDING_WAITING ||
        g_pending_state == TCLDIDE_PENDING_RUNNING) {
        set_refusal("tcldide: an evaluation is already queued");
        return TCLDIDE_EVAL_QUEUE_FULL;
    }
    if (!code || !*code) {
        set_refusal("tcldide: empty evaluation");
        return TCL_ERROR;
    }

    size_t n = strlen(code);
    char *copy = (char *)malloc(n + 1);
    if (!copy) {
        set_refusal("tcldide: out of memory queueing the evaluation");
        return TCL_ERROR;
    }
    memcpy(copy, code, n + 1);

    free(g_pending_code);
    g_pending_code = copy;
    if (g_pending_result) { free(g_pending_result); g_pending_result = NULL; }
    g_pending_rc = TCL_ERROR;
    g_pending_state = TCLDIDE_PENDING_WAITING;
    clear_refusal();
    return TCLDIDE_EVAL_QUEUED;
}

/* Run the held script. Returns TCLDIDE_PENDING_DONE when it ran,
 * TCLDIDE_PENDING_WAITING when the loop is still owned, and
 * TCLDIDE_PENDING_EMPTY when nothing is held. The caller retries on
 * WAITING; a script that suspends inside this call keeps it on the stack
 * until the dialog it opened closes. */
EMSCRIPTEN_KEEPALIVE
int tcldide_pending_run(void) {
    if (g_pending_state != TCLDIDE_PENDING_WAITING || !g_pending_code)
        return TCLDIDE_PENDING_EMPTY;
    if (!em_x11_loop_enter(EM_X11_LOOP_EVAL))
        return TCLDIDE_PENDING_WAITING;

    char *code = g_pending_code;
    g_pending_code = NULL;
    g_pending_state = TCLDIDE_PENDING_RUNNING;
    g_pending_rc = eval_impl(code, &g_pending_result);
    free(code);
    em_x11_loop_leave();
    g_pending_state = TCLDIDE_PENDING_DONE;
    return TCLDIDE_PENDING_DONE;
}

EMSCRIPTEN_KEEPALIVE
int tcldide_pending_state(void) { return g_pending_state; }

EMSCRIPTEN_KEEPALIVE
int tcldide_pending_rc(void) { return g_pending_rc; }

EMSCRIPTEN_KEEPALIVE
const char *tcldide_pending_result(void) {
    return g_pending_result ? g_pending_result : "";
}

/* The queued evaluation's retry. It suspends until no evaluation frame
 * owns the interpreter, or the deadline passes. It pushes no loop frame
 * because the owner pops its frame from another JS stack, and a frame
 * here would make that pop take the wrong entry.
 * em_x11_loop_leave() wakes it on the turn the owner returns, so the
 * retry costs no fixed delay and an idle caller sleeps without a timer. */
static int interpreter_free(void *context) {
    (void)context;
    return !em_x11_loop_is_evaluating() && !em_x11_loop_is_blocking();
}

EMSCRIPTEN_KEEPALIVE
int tcldide_pending_wait(int timeout_ms) {
    EmX11WaitSpec spec = {interpreter_free, NULL, timeout_ms, NULL, NULL, 0};
    EmX11WaitStatus status = em_x11_wait_unframed(&spec);
    return status == EM_X11_WAIT_READY ? 1 : 0;
}
#endif

EMSCRIPTEN_KEEPALIVE
const char *tcldide_result(void) {
    return g_result ? g_result : "";
}

/* Empty unless the most recent tcldide_eval was refused by the loop owner
 * lock. A successful entry clears it, so a host can tell a real Tcl error
 * (result slot written) from a refusal (only this slot written). */
EMSCRIPTEN_KEEPALIVE
const char *tcldide_refusal(void) {
#ifdef WITH_TK
    return g_refusal ? g_refusal : "";
#else
    return "";
#endif
}

/* get/set return raw UTF-8 to JS (so emoji round-trip cleanly through
 * UTF8ToString). The returned pointer lives until the next get/set call. */
static const char *stash_var_result(const char *cesu) {
    if (g_var_result) { free(g_var_result); g_var_result = NULL; }
    if (!cesu) return NULL;
    Tcl_DString ds;
    const char *out = from_cesu8(cesu, &ds);
    size_t n = strlen(out);
    g_var_result = (char *)malloc(n + 1);
    if (g_var_result) memcpy(g_var_result, out, n + 1);
    Tcl_DStringFree(&ds);
    return g_var_result;
}

EMSCRIPTEN_KEEPALIVE
const char *tcldide_get_var(const char *name) {
    if (!g_interp) return NULL;
    Tcl_DString name_ds;
    const char *cesu_name = to_cesu8(name, &name_ds);
    const char *val = Tcl_GetVar(g_interp, cesu_name, TCL_GLOBAL_ONLY);
    Tcl_DStringFree(&name_ds);
    return stash_var_result(val);
}

EMSCRIPTEN_KEEPALIVE
const char *tcldide_set_var(const char *name, const char *value) {
    if (!g_interp) return NULL;
    Tcl_DString name_ds, val_ds;
    const char *cesu_name = to_cesu8(name, &name_ds);
    const char *cesu_val  = to_cesu8(value, &val_ds);
    const char *result = Tcl_SetVar(g_interp, cesu_name, cesu_val, TCL_GLOBAL_ONLY);
    Tcl_DStringFree(&name_ds);
    Tcl_DStringFree(&val_ds);
    return stash_var_result(result);
}

/* NOT an XIM bypass. This wrapper sits ON the standard XIM ingress
 * path (em-x11_set_pending_key_text -> Xutf8LookupString) and only
 * performs a UTF-8 -> CESU-8 transcode required by Tcl 8.6's character
 * model:
 *
 *   em-x11's `Xutf8LookupString` honours its X11 spec contract and
 *   returns standard 4-byte UTF-8. Tk 8.6 (TCL_UTF_MAX=3) however
 *   needs CESU-8 surrogate pairs in entry/text storage -- stock Tk's
 *   tkUnixKey.c `TkpGetString` zero-converts the bytes from XIM, which
 *   surfaces as `DeleteChars` byte-stride mismatch and a `Tcl_Alloc`
 *   underflow on the next backspace against a 4-byte emoji.
 *
 * Rather than patching upstream Tk or breaking em-x11's X11 contract,
 * we intercept the keypress text at this tcldide-only seam: launch.ts
 * rebinds Module._em_x11_set_pending_key_text to point at this wrapper,
 * which converts the JS-staged UTF-8 to CESU-8 before forwarding to
 * the real `em_x11_set_pending_key_text`. Other em-x11 wasm clients
 * (pyodide-tk via CPython, future Motif clients, etc.) keep the
 * unmodified UTF-8 path because their string model isn't CESU-8.
 *
 * The proper long-term fix is upgrading Tcl/Tk from 8.6 to 9.x, whose
 * internal Unicode IS real UTF-8 -- at that point this wrapper can
 * be deleted and launch.ts's _em_x11_set_pending_key_text rebind
 * removed. Until then this is the load-bearing compatibility layer
 * between X11 UTF-8 and Tcl 8.6 CESU-8, NOT temporary scaffolding. */
#ifdef WITH_TK
extern void em_x11_set_pending_key_text(const char *utf8);

EMSCRIPTEN_KEEPALIVE
void tcldide_push_key_text(const char *utf8) {
    if (!utf8 || !*utf8) {
        em_x11_set_pending_key_text(utf8);
        return;
    }
    Tcl_DString ds;
    const char *cesu = to_cesu8(utf8, &ds);
    em_x11_set_pending_key_text(cesu);
    Tcl_DStringFree(&ds);
}
#endif

/* rAF-driven event pump. emscripten_set_main_loop calls this each
 * animation frame. We drain a bounded batch of pending Tcl events (X11,
 * timer, idle) then return so the browser stays responsive.
 *
 * The drain runs under an outer loop frame. That frame is what stops
 * this pump from stealing events: while tkwait, vwait or tk_messageBox
 * is suspended in the wait core, a blocking frame is on the loop stack
 * and the core refuses the outer frame, so the dialog keeps the
 * ButtonPress it is waiting for. An evaluation frame refuses the pump
 * the same way, because the evaluation owns the interpreter until it
 * returns. Refusals are counted rather than silent, so a host can tell
 * "no events" from "not allowed to pump".
 *
 * Tcl uses its default UNIX notifier (tclUnixNotfy.c), whose select()
 * lands in em-x11's poll.c override and therefore in the same wait
 * core. That is the notifier integration point: one place suspends,
 * one stack decides who owns the event stream. */
#ifdef WITH_TK
void tick(void) {
    if (!g_interp) return;
    g_pump_ticks++;
    if (!em_x11_loop_enter(EM_X11_LOOP_OUTER)) {
        g_pump_refusals++;
        return;
    }
    drain_tcl_events(TCLDIDE_BATCH_EVENTS);
    em_x11_loop_leave();
}

/* Pump statistics for tests and host diagnostics. All four are totals
 * since startup; max_batch is the largest single drain. */
EMSCRIPTEN_KEEPALIVE
unsigned int tcldide_pump_ticks(void) { return g_pump_ticks; }

EMSCRIPTEN_KEEPALIVE
unsigned int tcldide_pump_refusals(void) { return g_pump_refusals; }

EMSCRIPTEN_KEEPALIVE
unsigned int tcldide_pump_events(void) { return g_pump_events; }

EMSCRIPTEN_KEEPALIVE
unsigned int tcldide_pump_max_batch(void) { return g_pump_max_batch; }
#endif

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    setenv("TCL_LIBRARY", "/tcl", 1);
#ifdef WITH_TK
    setenv("TK_LIBRARY",  "/tk",  1);
    setenv("DISPLAY",     ":0",   1);
#endif

    Tcl_FindExecutable("tcldide-runtime");

    /* Emscripten has no locale database; TclpSetInitialEncodings would
     * fall back to iso8859-1. DEFAULT_ENV at link time + this call give
     * us UTF-8 even if the env-var path is a no-op. */
    Tcl_SetSystemEncoding(NULL, "utf-8");

    g_interp = Tcl_CreateInterp();
    if (!g_interp) {
        fprintf(stderr, "tcldide-runtime: Tcl_CreateInterp failed\n");
        return 1;
    }

    if (Tcl_Init(g_interp) != TCL_OK) {
        fprintf(stderr, "tcldide-runtime: Tcl_Init failed: %s\n",
                Tcl_GetStringResult(g_interp));
        return 1;
    }

    /* Register ::tcldide::dom and ::tcldide::jscall (opt/tcldide.c). Failures
     * here are non-fatal -- a runtime without the JS bridge can still
     * eval pure-Tcl/Tk code. */
    if (Tcldide_Init(g_interp) != TCL_OK) {
        fprintf(stderr, "tcldide-runtime: Tcldide_Init failed: %s\n",
                Tcl_GetStringResult(g_interp));
    }

    /* tDOM and rl_json are linked in because this Tcl is built with
     * --disable-load, so a package cannot be opened from a file. Their Init
     * functions register the package the same way a loadable module would,
     * which makes `package require` reach them. A build without the ext step
     * leaves both calls out. */
#ifdef TCLDIDE_HAVE_TDOM
    if (Tdom_Init(g_interp) != TCL_OK) {
        fprintf(stderr, "tcldide-runtime: Tdom_Init failed: %s\n",
                Tcl_GetStringResult(g_interp));
    }
#endif
#ifdef TCLDIDE_HAVE_RLJSON
    if (Rl_json_Init(g_interp) != TCL_OK) {
        fprintf(stderr, "tcldide-runtime: Rl_json_Init failed: %s\n",
                Tcl_GetStringResult(g_interp));
    }
#endif

#ifdef WITH_TK
    /* Belt-and-braces: source auto.tcl so tcl_findLibrary is loaded
     * before Tk_Init asks for it. */
    Tcl_Eval(g_interp, "catch {source /tcl/auto.tcl}");

    if (Tk_Init(g_interp) != TCL_OK) {
        fprintf(stderr, "tcldide-runtime: Tk_Init failed: %s\n",
                Tcl_GetStringResult(g_interp));
        return 1;
    }

    /* Drain pending events (MapNotify, Expose) without blocking so Tk's
     * main window is realised before the first user eval. The rAF tick
     * will keep driving events thereafter. */
    drain_tcl_events(TCLDIDE_BATCH_EVENTS);
    set_slot(&g_result, "");

    /* emscripten_set_main_loop schedules tick() at rAF rate and returns.
     * Module.noExitRuntime keeps the runtime alive so cwrap'd entry
     * points (tcldide_eval, etc.) remain callable between ticks. */
    emscripten_set_main_loop(tick, 0, 0);
#endif
    return 0;
}
