/*
 * Wait core: the single place where a wasm client blocks for events.
 *
 * Every blocking Xlib entry point (poll, select, XNextEvent, XIfEvent,
 * XPeekEvent, XMaskEvent) routes through em_x11_wait(). There is one
 * interval policy, one clock, and one loop-ownership stack.
 *
 * Two backends, chosen at compile time, never mixed inside one function:
 *
 *   EM_X11_HAVE_JSPI=1  em_x11_wait() suspends the wasm stack with
 *                       emscripten_sleep and returns only when the probe
 *                       reports ready or the deadline passes. Callers
 *                       stay synchronous.
 *
 *   EM_X11_HAVE_JSPI=0  em_x11_wait() probes once and returns
 *                       EM_X11_WAIT_SUSPEND. Nothing in C can yield, so
 *                       the application must drive the loop from JS with
 *                       emX11.display.waitForEvents(), which polls with
 *                       em_x11_pump_step() and awaits between polls.
 *                       A blocking call made in this mode is a
 *                       programming error and is reported once.
 *
 * Loop ownership exists because Tk runs nested loops (tkwait, vwait,
 * tk_messageBox). While a nested loop owns the event stream, an outer
 * JS-driven pump must not dispatch the same events, or the dialog
 * never sees its ButtonPress. em_x11_loop_is_blocking() is the gate the
 * outer pump consults, and em_x11_loop_enter(EM_X11_LOOP_OUTER) refuses
 * to run while a blocking frame is on the stack.
 */

#ifndef EM_X11_WAIT_CORE_H
#define EM_X11_WAIT_CORE_H

#include <stdbool.h>

#define EM_X11_LOOP_MAX_DEPTH 16

typedef enum {
  EM_X11_LOOP_NONE = 0,
  EM_X11_LOOP_OUTER,   /* application main loop                       */
  EM_X11_LOOP_NESTED,  /* tkwait, vwait, modal dialog                 */
  EM_X11_LOOP_BLOCKING /* inside poll/select/XNextEvent and friends   */
} EmX11LoopKind;

/* Returns non-zero when the wait can end. Must not consume the event it
 * observes: after a READY result the caller reads the event itself, so
 * a probe that removes the event would make the caller miss it. */
typedef int (*EmX11WaitProbe)(void* context);

/* Processes one queued event, returning 1 when it handled one and 0 when
 * nothing was left. The wait core calls it at most `event_budget` times
 * between two probes, which is what keeps a nested loop responsive when
 * timers or input arrive faster than it can drain them. */
typedef int (*EmX11WaitService)(void* context);

/* Rounds between two suspensions are capped at this many serviced events
 * unless the caller overrides event_budget. */
#define EM_X11_WAIT_DEFAULT_EVENT_BUDGET 8

typedef struct {
  EmX11WaitProbe probe;
  void* context;
  int timeout_ms;            /* 0 probes once, negative waits forever */
  void (*after_yield)(void); /* optional, runs after each suspension  */

  /* Optional event dispatcher. Without one the round cap cannot apply,
   * because there is nothing to service. */
  EmX11WaitService service;
  int event_budget; /* 0 uses EM_X11_WAIT_DEFAULT_EVENT_BUDGET */
} EmX11WaitSpec;

typedef enum {
  EM_X11_WAIT_READY = 0,
  EM_X11_WAIT_TIMEOUT = 1,
  EM_X11_WAIT_SUSPEND = 2, /* no sync backend, retry from JS */
  EM_X11_WAIT_REFUSED = 3  /* loop depth exhausted           */
} EmX11WaitStatus;

/* Push/pop one loop frame. enter returns false when the frame would
 * break the single-owner rule or exceed EM_X11_LOOP_MAX_DEPTH. */
bool em_x11_loop_enter(EmX11LoopKind kind);
void em_x11_loop_leave(void);

EmX11LoopKind em_x11_loop_kind(void);
unsigned int em_x11_loop_depth(void);

/* True while any frame is EM_X11_LOOP_BLOCKING. The outer pump checks
 * this before dispatching so a nested loop keeps its events. */
bool em_x11_loop_is_blocking(void);

/* True when em_x11_wait() can suspend the wasm stack by itself. Exposed
 * to JS as em_x11_wait_backend_is_sync so waitForEvents() can pick the
 * blocking or the polling path. */
bool em_x11_wait_backend_is_sync(void);

/* Replace emscripten_sleep with a host-supplied suspension point. The
 * pyodide-tk side module and tcldide both install one that awaits the
 * main module's asyncio loop. Cleared by passing NULL. No effect in a
 * build without JSPI, where nothing suspends. */
typedef void (*EmX11WaitYield)(int ms);
void em_x11_wait_set_yield(EmX11WaitYield fn);

double em_x11_wait_now_ms(void);
unsigned int em_x11_wait_interval_ms(double remaining_ms);

EmX11WaitStatus em_x11_wait(const EmX11WaitSpec* spec);

/* Round statistics of the most recent em_x11_wait call, for logging a
 * nested loop that keeps servicing events without making progress. Both
 * reset when a wait starts and stay zero in a build without JSPI. */
unsigned int em_x11_wait_round_count(void);
unsigned int em_x11_wait_max_round_events(void);

#endif /* EM_X11_WAIT_CORE_H */
