# screen-probe: a second X client the screen probe page loads next to
# twm. It opens a display, subscribes to root ConfigureNotify and RandR
# screen changes, and exposes probe_screen_* entries the page calls to
# read the event and tree results.
#
# main() only opens the display and keeps the runtime alive; the page
# drives the resize and the assertions.

add_executable(screen-probe probe-screen.c)

em_x11_finalize_demo(screen-probe
    EXPORT_NAME createScreenProbe
    LIBS Xext X11
    EXTRA_FUNCTIONS
        _probe_screen_setup
        _probe_screen_pump
        _probe_screen_walk_parent_chain
        _probe_screen_translate
        _probe_screen_randr_changes
        _probe_screen_randr_major
        _probe_screen_randr_minor
        _probe_screen_root_configure_count
        _probe_screen_root_configure_width
        _probe_screen_root_configure_height
        _probe_screen_randr_event_count
        _probe_screen_chain_length
        _probe_screen_chain_at
        _probe_screen_window_id
        _probe_screen_root_id
        _probe_screen_translate_x
        _probe_screen_translate_y
        _probe_screen_local_x
        _probe_screen_local_y
        _probe_screen_screen_width
        _probe_screen_screen_height
    JSPI_EXPORTS main __main_argc_argv
)

target_compile_options(screen-probe PRIVATE ${EM_X11_WARN_FLAGS})

# em_x11_internal.h for em_x11_randr_screen_changes, which live in the
# library rather than the public X11 headers.
target_include_directories(screen-probe PRIVATE
    "${CMAKE_SOURCE_DIR}/native/em_x11"
)
