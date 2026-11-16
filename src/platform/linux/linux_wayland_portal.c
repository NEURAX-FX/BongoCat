#include "linux_wayland_portal.h"

#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <unistd.h>

#define DESKTOP "org.freedesktop.portal.Desktop"
#define DESKTOP_PATH "/org/freedesktop/portal/desktop"
#define SCREENCAST "org.freedesktop.portal.ScreenCast"
#define REQUEST "org.freedesktop.portal.Request"
#define SESSION "org.freedesktop.portal.Session"

enum { SOURCE_MONITOR = 1, CURSOR_METADATA = 4, PERSIST_NONE = 0 };

struct BongoCatWaylandPortal {
    GThread *thread;
    GMainContext *context;
    GCancellable *cancel;
    void *data;
    void (*connected)(void *, int, uint32_t, int, int, int, int);
    void (*disconnected)(void *);

    /* Worker-only. Signal handlers run on context, never on the render thread. */
    GDBusConnection *bus;
    char *owner;
    const char *request_path;
    GVariant *response;
    gboolean ended;
};

static gboolean live(BongoCatWaylandPortal *p) {
    return !p->ended && !g_cancellable_is_cancelled(p->cancel) &&
        !g_dbus_connection_is_closed(p->bus);
}

static void owner_changed(GObject *proxy, GParamSpec *prop, gpointer data) {
    (void)proxy;
    (void)prop;
    ((BongoCatWaylandPortal *)data)->ended = TRUE;
}

static void portal_signal(GDBusConnection *bus, const char *sender, const char *path,
    const char *iface, const char *name, GVariant *args, gpointer data) {
    (void)bus;
    (void)sender;
    (void)iface;
    BongoCatWaylandPortal *p = data;
    if (g_str_equal(name, "Closed")) p->ended = TRUE;
    else if (!p->response && g_strcmp0(path, p->request_path) == 0)
        p->response = g_variant_ref(args);
}

/* Subscribe before issuing requests. The synchronous method reply contains
 * only a handle (not the user's decision). Response signals arriving even
 * before the reply are queued on this worker's context; match the actual path
 * before dispatching them. Neither stop nor revocation waits for a Response. */
static GVariant *request(BongoCatWaylandPortal *p, const char *method, GVariant *args) {
    g_autoptr(GVariant) handle = g_dbus_connection_call_sync(p->bus, p->owner,
        DESKTOP_PATH, SCREENCAST, method, args, G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, p->cancel, NULL);
    if (!handle) return NULL;
    g_variant_get(handle, "(&o)", &p->request_path);
    while (!p->response && live(p)) g_main_context_iteration(p->context, TRUE);
    p->request_path = NULL;
    g_autoptr(GVariant) response = g_steal_pointer(&p->response);
    if (!live(p) || !response || !g_variant_is_of_type(response, G_VARIANT_TYPE("(ua{sv})")))
        return NULL;
    guint32 status;
    g_variant_get_child(response, 0, "u", &status);
    return status == 0 ? g_variant_get_child_value(response, 1) : NULL;
}

static guint32 property(GDBusProxy *proxy, const char *name) {
    g_autoptr(GVariant) value = g_dbus_proxy_get_cached_property(proxy, name);
    return value && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)
        ? g_variant_get_uint32(value) : 0;
}

static int open_remote(BongoCatWaylandPortal *p, const char *session) {
    g_autoptr(GUnixFDList) fds = NULL;
    g_autoptr(GVariant) reply = g_dbus_connection_call_with_unix_fd_list_sync(p->bus,
        p->owner, DESKTOP_PATH, SCREENCAST, "OpenPipeWireRemote",
        g_variant_new("(oa{sv})", session, NULL), G_VARIANT_TYPE("(h)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, &fds, p->cancel, NULL);
    if (!reply || !fds) return -1;
    gint32 index;
    g_variant_get(reply, "(h)", &index);
    if (index < 0 || index >= g_unix_fd_list_get_length(fds)) return -1;
    return g_unix_fd_list_get(fds, index, NULL);
}

static void deliver_stream(BongoCatWaylandPortal *p, const char *session, GVariant *result) {
    g_autoptr(GVariant) streams = g_variant_lookup_value(result, "streams", G_VARIANT_TYPE("a(ua{sv})"));
    if (!streams || g_variant_n_children(streams) != 1) return;
    guint32 node, type;
    g_autoptr(GVariant) props = NULL;
    g_variant_get_child(streams, 0, "(u@a{sv})", &node, &props);
    if (node == UINT32_MAX || (g_variant_lookup(props, "source_type", "u", &type) &&
        type != SOURCE_MONITOR)) return;

    gint32 x = 0, y = 0, w = 0, h = 0;
    if (g_variant_lookup(props, "size", "(ii)", &w, &h) && w > 0 && h > 0)
        g_variant_lookup(props, "position", "(ii)", &x, &y);
    else w = h = 0;

    int fd = open_remote(p, session);
    if (fd < 0) return;
    /* Account for Closed or name loss queued while obtaining the descriptor. */
    while (live(p) && g_main_context_iteration(p->context, FALSE)) {}
    if (live(p)) {
        p->connected(p->data, fd, node, x, y, w, h);
        while (live(p)) g_main_context_iteration(p->context, TRUE);
    } else close(fd);
}

static void request_options(GVariantBuilder *options, const char *token, const char *step) {
    g_variant_builder_init(options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(options, "{sv}", "handle_token",
        g_variant_new_take_string(g_strconcat(token, step, NULL)));
}

static void run_session(BongoCatWaylandPortal *p, const char *token, const char *session,
    guint32 version) {
    GVariantBuilder options;
    request_options(&options, token, "_create");
    g_variant_builder_add(&options, "{sv}", "session_handle_token", g_variant_new_string(token));
    g_autoptr(GVariant) created = request(p, "CreateSession", g_variant_new("(a{sv})", &options));
    const char *handle = NULL;
    if (!created || !g_variant_lookup(created, "session_handle", "&s", &handle) ||
        !g_str_equal(session, handle)) return;

    request_options(&options, token, "_select");
    g_variant_builder_add(&options, "{sv}", "types", g_variant_new_uint32(SOURCE_MONITOR));
    g_variant_builder_add(&options, "{sv}", "multiple", g_variant_new_boolean(FALSE));
    g_variant_builder_add(&options, "{sv}", "cursor_mode", g_variant_new_uint32(CURSOR_METADATA));
    if (version >= 4)
        g_variant_builder_add(&options, "{sv}", "persist_mode", g_variant_new_uint32(PERSIST_NONE));
    g_autoptr(GVariant) selected = request(p, "SelectSources", g_variant_new("(oa{sv})", session, &options));
    if (!selected) return;

    request_options(&options, token, "_start");
    g_autoptr(GVariant) started = request(p, "Start", g_variant_new("(osa{sv})", session, "", &options));
    if (started) deliver_stream(p, session, started);
}

static void use_portal(BongoCatWaylandPortal *p) {
    g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_sync(p->bus, G_DBUS_PROXY_FLAGS_DO_NOT_CONNECT_SIGNALS,
        NULL, DESKTOP, DESKTOP_PATH, SCREENCAST, p->cancel, NULL);
    if (!proxy) return;
    p->owner = g_dbus_proxy_get_name_owner(proxy);
    guint32 version = property(proxy, "version");
    if (!p->owner || version < 2 || !(property(proxy, "AvailableCursorModes") & CURSOR_METADATA) ||
        !(property(proxy, "AvailableSourceTypes") & SOURCE_MONITOR)) return;

    g_autofree char *sender = g_strdup(g_dbus_connection_get_unique_name(p->bus) + 1);
    g_autofree char *token = g_uuid_string_random();
    g_autofree char *session = g_strconcat(DESKTOP_PATH "/session/", g_strdelimit(sender, ".", '_'),
        "/", g_strdelimit(token, "-", '_'), NULL);
    gulong watch = g_signal_connect(proxy, "notify::g-name-owner", G_CALLBACK(owner_changed), p);
    guint closed = g_dbus_connection_signal_subscribe(p->bus, p->owner, SESSION, "Closed", session,
        NULL, G_DBUS_SIGNAL_FLAGS_NONE, portal_signal, p, NULL);
    guint response = g_dbus_connection_signal_subscribe(p->bus, p->owner, REQUEST, "Response", NULL,
        NULL, G_DBUS_SIGNAL_FLAGS_NO_MATCH_RULE, portal_signal, p, NULL);
    run_session(p, token, session, version);
    g_dbus_connection_signal_unsubscribe(p->bus, response);
    g_dbus_connection_signal_unsubscribe(p->bus, closed);
    g_signal_handler_disconnect(proxy, watch);
}

static gpointer portal_worker(gpointer data) {
    BongoCatWaylandPortal *p = data;
    g_main_context_push_thread_default(p->context);
    g_autofree char *address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, p->cancel, NULL);
    if (address) p->bus = g_dbus_connection_new_for_address_sync(address,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, p->cancel, NULL);
    if (p->bus) {
        g_dbus_connection_set_exit_on_close(p->bus, FALSE);
        use_portal(p);
        /* The portal treats loss of the client's unique bus name as closing
         * all its requests and sessions, even if stop raced CreateSession or
         * the picker is still open. Never close the process-wide bus. */
        g_dbus_connection_close_sync(p->bus, NULL, NULL);
        g_clear_object(&p->bus);
    }
    g_free(p->owner);
    while (g_main_context_iteration(p->context, FALSE)) {}
    g_main_context_pop_thread_default(p->context);
    if (p->disconnected) p->disconnected(p->data);
    return NULL;
}

BongoCatWaylandPortal *bongo_cat_wayland_portal_start(void *data,
    void (*connected)(void *, int, uint32_t, int, int, int, int), void (*disconnected)(void *)) {
    if (!connected) return NULL;
    BongoCatWaylandPortal *p = g_new0(BongoCatWaylandPortal, 1);
    p->data = data;
    p->connected = connected;
    p->disconnected = disconnected;
    p->context = g_main_context_new();
    p->cancel = g_cancellable_new();
    p->thread = g_thread_try_new("cat-portal", portal_worker, p, NULL);
    if (p->thread) return p;
    bongo_cat_wayland_portal_stop(p);
    return NULL;
}

void bongo_cat_wayland_portal_stop(BongoCatWaylandPortal *p) {
    if (!p) return;
    g_cancellable_cancel(p->cancel);
    g_main_context_wakeup(p->context);
    if (p->thread) g_thread_join(p->thread);
    g_object_unref(p->cancel);
    g_main_context_unref(p->context);
    g_free(p);
}
