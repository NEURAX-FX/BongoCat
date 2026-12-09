#include "linux_wayland_paw.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#define MANAGER "org.freedesktop.a11y.Manager"
#define MANAGER_PATH "/org/freedesktop/a11y/Manager"
#define MONITOR "org.freedesktop.a11y.KeyboardMonitor"
#define SETUP_MS 1000

/* Physical keycaps, independent of layout, Shift, IME and Num Lock. There is
 * deliberately no fallback for arbitrary keycodes. Names match linux_x11.c. */
#define LETTER(k) [KEY_##k] = "Key" #k
#define DIGIT(k) [KEY_##k] = "Num" #k
#define FUNCTION(k) [KEY_F##k] = "F" #k
#define KEYPAD(k) [KEY_KP##k] = "Kp" #k
static const char *const model_keys[] = {
    LETTER(A), LETTER(B), LETTER(C), LETTER(D), LETTER(E), LETTER(F), LETTER(G),
    LETTER(H), LETTER(I), LETTER(J), LETTER(K), LETTER(L), LETTER(M), LETTER(N),
    LETTER(O), LETTER(P), LETTER(Q), LETTER(R), LETTER(S), LETTER(T), LETTER(U),
    LETTER(V), LETTER(W), LETTER(X), LETTER(Y), LETTER(Z),
    DIGIT(0), DIGIT(1), DIGIT(2), DIGIT(3), DIGIT(4), DIGIT(5), DIGIT(6),
    DIGIT(7), DIGIT(8), DIGIT(9), FUNCTION(1), FUNCTION(2), FUNCTION(3),
    FUNCTION(4), FUNCTION(5), FUNCTION(6), FUNCTION(7), FUNCTION(8), FUNCTION(9),
    FUNCTION(10), FUNCTION(11), FUNCTION(12), FUNCTION(13), FUNCTION(14), FUNCTION(15),
    FUNCTION(16), FUNCTION(17), FUNCTION(18), FUNCTION(19), FUNCTION(20), FUNCTION(21),
    FUNCTION(22), FUNCTION(23), FUNCTION(24),
    KEYPAD(0), KEYPAD(1), KEYPAD(2), KEYPAD(3), KEYPAD(4), KEYPAD(5),
    KEYPAD(6), KEYPAD(7), KEYPAD(8), KEYPAD(9),
    [KEY_LEFTSHIFT] = "ShiftLeft", [KEY_RIGHTSHIFT] = "ShiftRight",
    [KEY_LEFTCTRL] = "ControlLeft", [KEY_RIGHTCTRL] = "ControlRight",
    [KEY_LEFTALT] = "Alt", [KEY_RIGHTALT] = "AltGr", [KEY_LEFTMETA] = "Meta",
    [KEY_RIGHTMETA] = "Meta", [KEY_CAPSLOCK] = "CapsLock", [KEY_TAB] = "Tab",
    [KEY_ESC] = "Escape", [KEY_BACKSPACE] = "Backspace", [KEY_ENTER] = "Return",
    [KEY_KPENTER] = "Return", [KEY_SPACE] = "Space", [KEY_GRAVE] = "BackQuote",
    [KEY_MINUS] = "Minus", [KEY_EQUAL] = "Equal", [KEY_KPEQUAL] = "Equal",
    [KEY_LEFTBRACE] = "BracketLeft", [KEY_RIGHTBRACE] = "BracketRight",
    [KEY_BACKSLASH] = "Backslash", [KEY_SEMICOLON] = "Semicolon",
    [KEY_APOSTROPHE] = "Quote", [KEY_COMMA] = "Comma", [KEY_DOT] = "Period",
    [KEY_SLASH] = "Slash", [KEY_PAUSE] = "Pause", [KEY_SYSRQ] = "PrintScreen",
    [KEY_SCROLLLOCK] = "ScrollLock", [KEY_NUMLOCK] = "NumLock",
    [KEY_MENU] = "Apps", [KEY_COMPOSE] = "Apps", [KEY_HOME] = "Home",
    [KEY_END] = "End", [KEY_PAGEUP] = "PageUp", [KEY_PAGEDOWN] = "PageDown",
    [KEY_INSERT] = "Insert", [KEY_DELETE] = "Delete", [KEY_UP] = "UpArrow",
    [KEY_DOWN] = "DownArrow", [KEY_LEFT] = "LeftArrow", [KEY_RIGHT] = "RightArrow",
    [KEY_KPDOT] = "KpDecimal", [KEY_KPASTERISK] = "KpMultiply",
    [KEY_KPPLUS] = "KpPlus", [KEY_KPMINUS] = "KpMinus", [KEY_KPSLASH] = "KpDivide",
};
#undef LETTER
#undef DIGIT
#undef FUNCTION
#undef KEYPAD

/* A model has just one keycap for each of these pairs. Releasing one of them
 * must not raise the paw while the other physical key is still depressed. */
static const uint8_t other_key[SDL_arraysize(model_keys)] = {
    [KEY_ENTER] = KEY_KPENTER, [KEY_KPENTER] = KEY_ENTER,
    [KEY_LEFTMETA] = KEY_RIGHTMETA, [KEY_RIGHTMETA] = KEY_LEFTMETA,
    [KEY_EQUAL] = KEY_KPEQUAL, [KEY_KPEQUAL] = KEY_EQUAL,
    [KEY_MENU] = KEY_COMPOSE, [KEY_COMPOSE] = KEY_MENU,
};

struct BongoCatWaylandPaw {
    SDL_Thread *thread;
    int stop_fd;
    atomic_bool stopping;
    bool held[SDL_arraysize(model_keys)];
    void (*key)(void *, const char *, bool);
    void *data;
};

static void set_key(BongoCatWaylandPaw *paw, unsigned code, bool down) {
    if (code >= SDL_arraysize(model_keys) || !model_keys[code] || paw->held[code] == down)
        return;
    paw->held[code] = down;
    if (!paw->held[other_key[code]]) paw->key(paw->data, model_keys[code], down);
}

typedef struct Provider {
    const char *owner; /* Pinned unique sender of the successful watch reply. */
    bool gone;
} Provider;

static int owner_changed(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    Provider *provider = data;
    const char *old = NULL;
    if (provider->owner && sd_bus_message_skip(m, "s") > 0 &&
        sd_bus_message_read(m, "s", &old) > 0 && strcmp(old, provider->owner) == 0)
        provider->gone = true;
    return 0;
}

/* niri v26.04 src/dbus/freedesktop_a11y.rs sends a unicast KeyEvent. Its
 * last field is Smithay Keycode::raw(): the libinput backend adds 8 to the
 * Linux keycode. Skip state/keysym/unichar; none of these drives a keycap. */
static void render_signal(BongoCatWaylandPaw *paw, sd_bus_message *m,
    const char *owner, const char *client) {
    if (!sd_bus_message_is_signal(m, MONITOR, "KeyEvent")) return;
    sd_bus_message_sensitive(m);
    const char *sender = sd_bus_message_get_sender(m);
    const char *dest = sd_bus_message_get_destination(m);
    const char *path = sd_bus_message_get_path(m);
    int released;
    uint16_t code;
    if (sender && strcmp(sender, owner) == 0 && dest && strcmp(dest, client) == 0 &&
        path && strcmp(path, MANAGER_PATH) == 0 && sd_bus_message_has_signature(m, "buuuq") &&
        sd_bus_message_read(m, "b", &released) > 0 && sd_bus_message_skip(m, "uuu") > 0 &&
        sd_bus_message_read(m, "q", &code) > 0 && code >= 8 && !atomic_load(&paw->stopping))
        set_key(paw, code - 8u, !released);
}

static int wait_for_bus(sd_bus *bus, int stop_fd, int timeout_ms) {
    int fd = sd_bus_get_fd(bus), events = sd_bus_get_events(bus);
    if (fd < 0) return fd;
    if (events < 0) return events;
    struct pollfd fds[] = {{fd, (short)events, 0}, {stop_fd, POLLIN, 0}};
    int r = poll(fds, 2, timeout_ms);
    if (r < 0) return errno == EINTR ? 0 : -errno;
    if (fds[1].revents) return -ECANCELED;
    if (fds[0].revents & (POLLHUP | POLLERR | POLLNVAL)) return -ENOTCONN;
    return 0;
}

static int wait_for_hello(BongoCatWaylandPaw *paw, sd_bus *bus) {
    uint64_t deadline = SDL_GetTicks() + SETUP_MS;
    while (!atomic_load(&paw->stopping)) {
        int r = sd_bus_is_ready(bus);
        if (r != 0) return r;
        uint64_t now = SDL_GetTicks();
        if (now >= deadline) return -ETIMEDOUT;
        r = sd_bus_process(bus, NULL);
        if (r == 0) r = wait_for_bus(bus, paw->stop_fd, (int)(deadline - now));
        if (r < 0) return r;
    }
    return -ECANCELED;
}

static int observe(BongoCatWaylandPaw *paw, sd_bus *bus) {
    int r = sd_bus_set_method_call_timeout(bus, SETUP_MS * 1000u);
    if (r >= 0) r = wait_for_hello(paw, bus);
    if (r < 0) return r;
    const char *client = NULL;
    r = sd_bus_get_unique_name(bus, &client);
    if (r < 0) return r;

    Provider provider = {0};
    sd_bus_slot *slot = NULL;
    sd_bus_message *watch = NULL, *reply = NULL;
    r = sd_bus_add_match(bus, &slot, "type='signal',sender='org.freedesktop.DBus',"
        "path='/org/freedesktop/DBus',interface='org.freedesktop.DBus',"
        "member='NameOwnerChanged',arg0='" MANAGER "'", owner_changed, &provider);
    if (r >= 0 && atomic_load(&paw->stopping)) r = -ECANCELED;
    if (r >= 0) r = sd_bus_message_new_method_call(bus, &watch, MANAGER, MANAGER_PATH,
        MONITOR, "WatchKeyboard");
    if (r >= 0) r = sd_bus_message_set_auto_start(watch, 0);
    if (r >= 0) r = sd_bus_call(bus, watch, SETUP_MS * 1000u, NULL, &reply);
    sd_bus_message_unref(watch);
    if (r >= 0) {
        provider.owner = sd_bus_message_get_sender(reply);
        if (!provider.owner || provider.owner[0] != ':') r = -EPROTO;
    }
    if (r >= 0 && !atomic_load(&paw->stopping))
        SDL_Log("niri keyboard pet active (physical model keycaps only)");
    while (r >= 0 && !atomic_load(&paw->stopping)) {
        sd_bus_message *m = NULL;
        r = sd_bus_process(bus, &m);
        if (provider.gone) r = -ENOTCONN;
        if (m && r >= 0) render_signal(paw, m, provider.owner, client);
        sd_bus_message_unref(m);
        /* No asynchronous calls/timers remain on this private connection. */
        if (r == 0) r = wait_for_bus(bus, paw->stop_fd, -1);
    }
    sd_bus_slot_unref(slot);
    sd_bus_message_unref(reply);
    return r;
}

static int SDLCALL paw_thread(void *data) {
    BongoCatWaylandPaw *paw = data;
    sd_bus *bus = NULL;
    int r = sd_bus_open_user(&bus);
    if (r >= 0) r = observe(paw, bus);
    /* Closing the watching client's private connection cancels WatchKeyboard
     * in niri even if the provider stalled or the watch reply timed out. */
    sd_bus_close(bus);
    sd_bus_unref(bus);
    for (unsigned i = 0; i < SDL_arraysize(paw->held); ++i)
        if (paw->held[i]) set_key(paw, i, false);
    if (r < 0 && !atomic_load(&paw->stopping))
        SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "Keyboard pet unavailable: %s. "
            "Use a full niri session with keyboard accessibility support.", strerror(-r));
    return 0;
}

BongoCatWaylandPaw *bongo_cat_wayland_paw_start(
    void (*key)(void *, const char *, bool), void *data) {
    if (!key) return NULL;
    BongoCatWaylandPaw *paw = calloc(1, sizeof(*paw));
    if (paw) {
        atomic_init(&paw->stopping, false);
        paw->key = key;
        paw->data = data;
        paw->stop_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (paw->stop_fd >= 0) {
            paw->thread = SDL_CreateThread(paw_thread, "bongocat-niri-paw", paw);
            if (paw->thread) return paw;
            close(paw->stop_fd);
        }
        free(paw);
    }
    SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "Cannot start keyboard pet worker");
    return NULL;
}

void bongo_cat_wayland_paw_stop(BongoCatWaylandPaw *paw) {
    if (!paw) return;
    atomic_store(&paw->stopping, true);
    while (eventfd_write(paw->stop_fd, 1) < 0 && errno == EINTR) {}
    SDL_WaitThread(paw->thread, NULL);
    close(paw->stop_fd);
    free(paw);
}
