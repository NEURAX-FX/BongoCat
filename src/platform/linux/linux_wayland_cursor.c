#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "linux_wayland_cursor.h"

#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/pod/builder.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct BongoCatWaylandCursor {
    struct pw_thread_loop *loop;
    struct pw_context *context;
    struct pw_core *core;
    struct pw_stream *stream;
    struct spa_hook listener;
    bool running, ended, reported;
    uint32_t hidden_cursor_id;
    struct spa_rectangle pixels;
    int origin_x, origin_y, logical_width, logical_height;
    void (*move)(void *, double, double);
    void *data;
};

static pthread_once_t pw_once = PTHREAD_ONCE_INIT;

static void init_pipewire(void)
{
    pw_init(NULL, NULL);
}

static void format_changed(void *data, uint32_t id, const struct spa_pod *format)
{
    BongoCatWaylandCursor *cursor = data;
    if (id != SPA_PARAM_Format)
        return;

    /* A null format removes the old buffer geometry during renegotiation. */
    cursor->pixels = SPA_RECTANGLE(0, 0);
    cursor->hidden_cursor_id = 0;
    struct spa_video_info_raw raw = {0};
    uint32_t type, subtype;
    if (!format || cursor->ended || spa_format_parse(format, &type, &subtype) < 0 ||
        type != SPA_MEDIA_TYPE_video || subtype != SPA_MEDIA_SUBTYPE_raw ||
        spa_format_video_raw_parse(format, &raw) < 0 || !raw.size.width || !raw.size.height)
        return;

    uint64_t storage[64];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
    /* Some compositors require space for a cursor bitmap. Accept that metadata
     * layout without ever dereferencing the bitmap pixels or video data. */
    const int header = sizeof(struct spa_meta_cursor);
    const int max_meta = header + sizeof(struct spa_meta_bitmap) + 1024 * 1024 * 4;
    const struct spa_pod *params[] = {
        spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
            SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Cursor),
            SPA_PARAM_META_size, SPA_POD_CHOICE_RANGE_Int(header, header, max_meta)),
        spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
            SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(
                (1 << SPA_DATA_DmaBuf) | (1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr)))
    };
    if (pw_stream_update_params(cursor->stream, params, 2) >= 0)
        cursor->pixels = raw.size;
}

static bool cursor_position(BongoCatWaylandCursor *cursor, const struct spa_buffer *buffer,
    double *x, double *y)
{
    if (!buffer || cursor->ended || !cursor->pixels.width || !cursor->pixels.height)
        return false;

    const struct spa_meta *meta = spa_buffer_find_meta(buffer, SPA_META_Cursor);
    if (!meta || !meta->data || meta->size < sizeof(struct spa_meta_cursor))
        return false;
    const struct spa_meta_cursor *m = meta->data;
    if (!m->id)
        return false;

    if (m->bitmap_offset) {
        if (m->bitmap_offset < sizeof(*m) || m->bitmap_offset > meta->size ||
            meta->size - m->bitmap_offset < sizeof(struct spa_meta_bitmap))
            return false;
        /* Read only the descriptor; the producer controls its alignment. */
        struct spa_meta_bitmap bitmap;
        memcpy(&bitmap, (const char *)meta->data + m->bitmap_offset, sizeof(bitmap));
        if (bitmap.format) {
            if (bitmap.offset && (bitmap.offset < sizeof(bitmap) ||
                bitmap.offset >= meta->size - m->bitmap_offset))
                return false;
            cursor->hidden_cursor_id = !bitmap.offset || !bitmap.size.width ||
                !bitmap.size.height ? m->id : 0;
        }
    }
    if (cursor->hidden_cursor_id == m->id)
        return false;

    /* The hotspot is already included in position. Check frame-local bounds,
     * not the resulting desktop coordinates (outputs may be left of zero). */
    struct spa_point p = m->position;
    if (p.x < 0 || (uint32_t)p.x >= cursor->pixels.width ||
        p.y < 0 || (uint32_t)p.y >= cursor->pixels.height)
        return false;
    *x = cursor->origin_x + (cursor->logical_width ?
        (double)p.x * cursor->logical_width / cursor->pixels.width : (double)p.x);
    *y = cursor->origin_y + (cursor->logical_height ?
        (double)p.y * cursor->logical_height / cursor->pixels.height : (double)p.y);
    return true;
}

static void process(void *data)
{
    BongoCatWaylandCursor *cursor = data;
    struct pw_buffer *buffer;
    while ((buffer = pw_stream_dequeue_buffer(cursor->stream)) != NULL) {
        double x, y;
        bool valid = cursor_position(cursor, buffer->buffer, &x, &y);
        pw_stream_queue_buffer(cursor->stream, buffer);
        if (valid) {
            cursor->move(cursor->data, x, y);
            if (!cursor->reported) {
                fputs("BongoCat: received first Wayland cursor position\n", stderr);
                cursor->reported = true;
            }
        }
    }
}

static void state_changed(void *data, enum pw_stream_state old, enum pw_stream_state state,
    const char *error)
{
    BongoCatWaylandCursor *cursor = data;
    (void)old;
    (void)error;
    if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED)
        cursor->ended = true;
}

static const struct pw_stream_events events = {
    .version = PW_VERSION_STREAM_EVENTS,
    .state_changed = state_changed,
    .param_changed = format_changed,
    .process = process,
};

static const struct spa_pod *offer_raw(struct spa_pod_builder *b, bool dmabuf)
{
    struct spa_pod_frame frame;
    spa_pod_builder_push_object(b, &frame, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(b,
        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
        SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&SPA_RECTANGLE(1920, 1080),
            &SPA_RECTANGLE(1, 1), &SPA_RECTANGLE(INT32_MAX, INT32_MAX)), 0);
    if (dmabuf) {
        /* niri offers a mandatory modifier. Any layout is fine since we never
         * import the image; let the producer fixate a modifier it can render. */
        spa_pod_builder_add(b, SPA_POD_Propf(SPA_FORMAT_VIDEO_modifier,
            SPA_POD_PROP_FLAG_MANDATORY | SPA_POD_PROP_FLAG_DONT_FIXATE,
            SPA_POD_CHOICE_RANGE_Long(INT64_C(0), INT64_MIN, INT64_MAX)), 0);
    }
    return spa_pod_builder_pop(b, &frame);
}

BongoCatWaylandCursor *bongo_cat_wayland_cursor_start(int owned_fd, uint32_t node,
    int origin_x, int origin_y, int logical_width, int logical_height,
    void (*move)(void *, double, double), void *data)
{
    BongoCatWaylandCursor *cursor = NULL;
    if (owned_fd < 0 || node == PW_ID_ANY || node == PW_ID_CORE || !move ||
        logical_width < 0 || logical_height < 0 || (!logical_width != !logical_height))
        goto fail;
    cursor = calloc(1, sizeof(*cursor));
    if (!cursor)
        goto fail;
    cursor->origin_x = origin_x;
    cursor->origin_y = origin_y;
    cursor->logical_width = logical_width;
    cursor->logical_height = logical_height;
    cursor->move = move;
    cursor->data = data;

    pthread_once(&pw_once, init_pipewire);
    cursor->loop = pw_thread_loop_new("bongocat-cursor", NULL);
    if (!cursor->loop)
        goto fail;
    cursor->context = pw_context_new(pw_thread_loop_get_loop(cursor->loop), NULL, 0);
    if (!cursor->context)
        goto fail;
    cursor->core = pw_context_connect_fd(cursor->context, owned_fd, NULL, 0);
    owned_fd = -1; /* connect_fd takes ownership on both success and error. */
    if (!cursor->core)
        goto fail;

    struct pw_properties *props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Video",
        PW_KEY_MEDIA_CATEGORY, "Capture", "node.dont-fallback", "true",
        "node.dont-move", "true", NULL);
    if (!props)
        goto fail;
    cursor->stream = pw_stream_new(cursor->core, "BongoCat cursor", props);
    if (!cursor->stream)
        goto fail;
    pw_stream_add_listener(cursor->stream, &cursor->listener, &events, cursor);

    uint64_t storage[128];
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
    const struct spa_pod *formats[] = { offer_raw(&b, true), offer_raw(&b, false) };
    if (pw_stream_connect(cursor->stream, PW_DIRECTION_INPUT, node,
            PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_DONT_RECONNECT, formats, 2) < 0 ||
        pw_thread_loop_start(cursor->loop) < 0)
        goto fail;
    cursor->running = true;
    return cursor;

fail:
    if (owned_fd >= 0)
        close(owned_fd);
    bongo_cat_wayland_cursor_stop(cursor);
    return NULL;
}

void bongo_cat_wayland_cursor_stop(BongoCatWaylandCursor *cursor)
{
    if (!cursor)
        return;
    if (cursor->running)
        pw_thread_loop_stop(cursor->loop);
    if (cursor->stream) {
        spa_hook_remove(&cursor->listener);
        pw_stream_destroy(cursor->stream);
    }
    if (cursor->core)
        pw_core_disconnect(cursor->core);
    if (cursor->context)
        pw_context_destroy(cursor->context);
    if (cursor->loop)
        pw_thread_loop_destroy(cursor->loop);
    free(cursor);
}
