#include "linux_wayland_input.h"
#include "linux_wayland_cursor.h"
#include "linux_wayland_paw.h"
#include "linux_wayland_portal.h"

#include <SDL3/SDL.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef struct BongoCatWaylandInput {
    BongoCatPlatform *platform;
    BongoCatWaylandPaw *paw;
    BongoCatWaylandPortal *portal;
    BongoCatWaylandCursor *cursor; /* Owned by the serialized portal callbacks. */
    bool keys_requested, cursor_requested, picker_started, visible;
    atomic_bool cursor_ready;
} WaylandInput;

static bool enabled(const char *name) {
    const char *value = SDL_getenv(name);
    return value && strcmp(value, "1") == 0;
}

static bool niri_desktop(void) {
    const char *part = SDL_getenv("XDG_CURRENT_DESKTOP");
    while (part && *part) {
        size_t n = strcspn(part, ":");
        if (n == 4 && SDL_strncasecmp(part, "niri", n) == 0) return true;
        part = part[n] ? part + n + 1 : NULL;
    }
    return false;
}

static void wake(BongoCatPlatform *platform) {
    SDL_Event event = {0};
    event.type = platform->wake_event_type;
    SDL_PushEvent(&event);
}

static void model_key(void *data, const char *name, bool down) {
    WaylandInput *state = data;
    BongoCatInputEvent event = {.kind = down ? BONGO_CAT_INPUT_MODEL_KEY_DOWN :
        BONGO_CAT_INPUT_MODEL_KEY_UP, .value = down ? 1.0f : 0.0f};
    SDL_strlcpy(event.name, name, sizeof(event.name));
    if (bongo_cat_input_push(state->platform->input, &event)) wake(state->platform);
}

static void cursor_move(void *data, double x, double y) {
    WaylandInput *state = data;
    atomic_store(&state->cursor_ready, true);
    if (bongo_cat_input_mouse(state->platform->input, x, y)) wake(state->platform);
}

static void connected(void *data, int fd, uint32_t node, int x, int y, int w, int h) {
    WaylandInput *state = data;
    state->cursor = bongo_cat_wayland_cursor_start(fd, node, x, y, w, h,
        cursor_move, state);
    if (!state->cursor)
        SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "Could not open the authorized PipeWire cursor stream");
}

static void disconnected(void *data) {
    WaylandInput *state = data;
    bongo_cat_wayland_cursor_stop(state->cursor);
    state->cursor = NULL;
    atomic_store(&state->cursor_ready, false);
    SDL_Log("Wayland cursor sharing ended or was not granted");
    wake(state->platform);
}

bool bongo_cat_wayland_has_cursor(const BongoCatPlatform *platform) {
    return platform->wayland_input && atomic_load(&platform->wayland_input->cursor_ready);
}

void bongo_cat_wayland_input_visible(BongoCatPlatform *platform, bool visible) {
    WaylandInput *state = platform->wayland_input;
    if (!state || state->visible == visible) return;
    state->visible = visible;
    if (!visible) {
        bongo_cat_wayland_paw_stop(state->paw);
        state->paw = NULL;
        bongo_cat_wayland_portal_stop(state->portal);
        state->portal = NULL;
        return;
    }
    if (state->keys_requested)
        state->paw = bongo_cat_wayland_paw_start(model_key, state);
    if (state->cursor_requested && !state->picker_started) {
        state->picker_started = true;
        state->portal = bongo_cat_wayland_portal_start(state, connected, disconnected);
    }
}

void bongo_cat_wayland_input_start(BongoCatPlatform *platform, bool visible) {
    const char *driver = SDL_GetCurrentVideoDriver();
    bool keys = enabled("BONGOCAT_WAYLAND_KEYS") && niri_desktop();
    bool cursor = enabled("BONGOCAT_WAYLAND_CURSOR");
    if ((!keys && !cursor) || !driver || strcmp(driver, "wayland") != 0) return;
    WaylandInput *state = calloc(1, sizeof(*state));
    if (!state) { SDL_LogWarn(SDL_LOG_CATEGORY_INPUT, "Wayland pet input allocation failed"); return; }
    state->platform = platform;
    state->keys_requested = keys;
    state->cursor_requested = cursor;
    atomic_init(&state->cursor_ready, false);
    platform->wayland_input = state;
    bongo_cat_wayland_input_visible(platform, visible);
}

void bongo_cat_wayland_input_stop(BongoCatPlatform *platform) {
    bongo_cat_wayland_input_visible(platform, false);
    free(platform->wayland_input);
    platform->wayland_input = NULL;
}
