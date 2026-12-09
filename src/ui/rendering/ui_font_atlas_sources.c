#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "ui_font_atlas_internal.h"
#ifndef __linux__
#include "bongo_cat/file.h"
#endif

#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <hb-ot.h>
#include <hb-subset.h>
#elif defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#ifdef __linux__
static bool has_table(hb_face_t *face, hb_tag_t tag) {
    hb_blob_t *table = hb_face_reference_table(face, tag);
    bool present = hb_blob_get_length(table) != 0;
    hb_blob_destroy(table);
    return present;
}

static bool static_stb_face(hb_face_t *face) {
    return !has_table(face, HB_TAG('f','v','a','r')) &&
        !has_table(face, HB_TAG('C','F','F','2')) &&
        has_table(face, HB_TAG('c','m','a','p')) &&
        has_table(face, HB_TAG('h','e','a','d')) &&
        has_table(face, HB_TAG('h','h','e','a')) &&
        has_table(face, HB_TAG('h','m','t','x')) &&
        (has_table(face, HB_TAG('g','l','y','f')) ?
            has_table(face, HB_TAG('l','o','c','a')) :
            has_table(face, HB_TAG('C','F','F',' ')));
}

static bool pin_instance(hb_subset_input_t *input, hb_face_t *face,
    unsigned instance) {
    unsigned count = hb_ot_var_get_axis_count(face);
    if (!instance) return !count || hb_subset_input_pin_all_axes_to_default(input, face);
    if (!count || instance > hb_ot_var_get_named_instance_count(face)) return false;

    /* Fontconfig uses one-based named instances; HarfBuzz uses zero-based. */
    float *coords = calloc(count, sizeof(*coords));
    if (!coords) return false;
    unsigned written = count;
    hb_ot_var_named_instance_get_design_coords(face, instance - 1, &written, coords);
    bool ok = written == count;
    for (unsigned i = 0; ok && i < count; ++i) {
        hb_ot_var_axis_info_t axis;
        unsigned one = 1;
        hb_ot_var_get_axis_infos(face, i, &one, &axis);
        ok = one == 1 && hb_subset_input_pin_axis_location(input, face, axis.tag, coords[i]);
    }
    free(coords);
    return ok;
}

static hb_blob_t *static_subset(hb_face_t *face, unsigned instance,
    const nk_rune *ranges) {
    hb_subset_input_t *input = hb_subset_input_create_or_fail();
    if (!input) return NULL;
    hb_set_t *unicodes = hb_subset_input_unicode_set(input);
    if (!ranges) ranges = nk_font_default_glyph_ranges();
    for (; ranges[0]; ranges += 2)
        hb_set_add_range(unicodes, ranges[0], ranges[1]);
#if defined(HB_VERSION_MAJOR) && HB_VERSION_MAJOR >= 13
    hb_subset_input_set_flags(input, hb_subset_input_get_flags(input) |
        HB_SUBSET_FLAGS_DOWNGRADE_CFF2);
#endif
    hb_face_t *subset = NULL;
    if (hb_set_allocation_successful(unicodes) && pin_instance(input, face, instance))
        subset = hb_subset_or_fail(face, input);
    hb_subset_input_destroy(input);
    if (!subset) return NULL;
    hb_blob_t *blob = static_stb_face(subset) ? hb_face_reference_blob(subset) : NULL;
    hb_face_destroy(subset);
    return blob;
}

static hb_blob_t *load_sfnt(const BongoCatUIFontFace *selection,
    const nk_rune *ranges) {
    if (selection->index < 0) return NULL;
    hb_blob_t *file = hb_blob_create_from_file_or_fail(selection->path);
    if (!file) return NULL;
    unsigned size;
    const char *data = hb_blob_get_data(file, &size);
    unsigned index = (unsigned)selection->index;
    unsigned face_index = index & 0xffffu;
    hb_blob_t *result = NULL;
    if (size >= 12 && face_index < hb_face_count(file)) {
        hb_face_t *face = hb_face_create(file, face_index);
        bool standalone = !memcmp(data, "\0\1\0\0", 4) ||
            !memcmp(data, "OTTO", 4) || !memcmp(data, "true", 4);
        if (!index && standalone && static_stb_face(face))
            result = hb_blob_reference(file);
        else
            result = static_subset(face, index >> 16, ranges);
        hb_face_destroy(face);
    }
    hb_blob_destroy(file);
    return result;
}
#endif

bool bongo_cat_ui_font_source_load(UIFontSource *source,
    const BongoCatUIFontFace *selection, const nk_rune *ranges) {
    if (!selection || !selection->path[0]) return false;
#ifdef __linux__
    hb_blob_t *blob = load_sfnt(selection, ranges);
    if (!blob) return false;
    unsigned size;
    const char *data = hb_blob_get_data(blob, &size);
    if (!data || !size) {
        hb_blob_destroy(blob);
        return false;
    }
    source->blob = blob;
    source->data = (void *)data;
    source->size = size;
#else
    (void)ranges;
    FILE *stream = bongo_cat_file_open(selection->path, "rb");
    if (!stream) return false;
    long size = fseek(stream, 0, SEEK_END) == 0 ? ftell(stream) : -1;
    if (size <= 0) {
        fclose(stream);
        return false;
    }
#ifdef _WIN32
    HANDLE file = (HANDLE)_get_osfhandle(_fileno(stream));
    HANDLE mapping = CreateFileMappingW(file, NULL, PAGE_READONLY, 0, 0, NULL);
    source->data = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : NULL;
    if (mapping) CloseHandle(mapping);
#else
    source->data = mmap(NULL, (size_t)size, PROT_READ, MAP_PRIVATE,
        fileno(stream), 0);
    if (source->data == MAP_FAILED) source->data = NULL;
#endif
    fclose(stream);
    source->size = source->data ? (size_t)size : 0;
#endif
    return source->data != NULL;
}

void bongo_cat_ui_font_source_release(UIFontSource *source) {
#ifdef __linux__
    hb_blob_destroy(source->blob);
#elif defined(_WIN32)
    if (source->data) UnmapViewOfFile(source->data);
#else
    if (source->data) munmap(source->data, source->size);
#endif
    memset(source, 0, sizeof(*source));
}

static struct nk_font_config font_config(float size, const nk_rune *ranges) {
    struct nk_font_config config = nk_font_config(size);
    config.range = ranges;
    /* CJK glyphs dominate the atlas and gain little from subpixel
       oversampling. Keep the sharper 2x bake for Latin and symbols while
       using the native raster for the large fallback ranges. */
    bool fallback_range = ranges && ranges[0] >= 0x1100;
    config.oversample_h = fallback_range ? 1 : 2;
    config.oversample_v = fallback_range ? 1 : 2;
    return config;
}

static struct nk_font *add_font(struct nk_font_atlas *atlas,
    const UIFontSource *source, float size, const nk_rune *ranges, bool merge) {
    struct nk_font_config config = font_config(size, ranges);
    config.merge_mode = merge;
    int before = atlas->font_num;
    struct nk_font *font;
    if (source && source->data) {
        config.ttf_blob = source->data;
        config.ttf_size = source->size;
        config.ttf_data_owned_by_atlas = 1;
        font = nk_font_atlas_add(atlas, &config);
    } else font = nk_font_atlas_add_default(atlas, size, &config);
    return merge && atlas->font_num > before ? atlas->fonts : font;
}

void bongo_cat_ui_font_detach_source(struct nk_font_atlas *atlas,
    const UIFontSource *source) {
    if (!source || !source->data) return;
    for (struct nk_font_config *base = atlas->config; base; base = base->next) {
        struct nk_font_config *config = base;
        do {
            if (config->ttf_blob == source->data) config->ttf_blob = NULL;
            config = config->n;
        } while (config != base);
    }
}

static void font_to_front(struct nk_font_atlas *atlas, struct nk_font *font) {
    if (!atlas || !font || atlas->fonts == font) return;
    struct nk_font *previous = atlas->fonts;
    while (previous && previous->next != font) previous = previous->next;
    if (!previous) return;
    previous->next = font->next;
    font->next = atlas->fonts;
    atlas->fonts = font;
}

struct nk_font *bongo_cat_ui_font_add_family(struct nk_font_atlas *atlas,
    const UIFontSource *primary, const UIFontSource *fallback,
    const UIFontSource *korean_fallback, float size, const nk_rune *all,
    const nk_rune *primary_ranges, const nk_rune *cjk,
    const nk_rune *korean) {
    const UIFontSource *latin = primary && primary->data ? primary :
        (fallback && fallback->data ? fallback : NULL);
    const UIFontSource *han = fallback && fallback->data ? fallback : latin;
    const UIFontSource *hangul = korean_fallback && korean_fallback->data ?
        korean_fallback : han;
    const UIFontSource *sources[] = {latin, han, hangul};
    const nk_rune *ranges[] = {primary_ranges, cjk, korean};

    unsigned first = 0;
    while (first < 3 && (!ranges[first] || !ranges[first][0])) ++first;
    if (first == 3) return add_font(atlas, latin, size, all, false);
    bool merge = false;
    for (unsigned i = first + 1; i < 3; ++i)
        if (ranges[i] && ranges[i][0] && sources[i] != sources[first]) merge = true;
    if (!merge) return add_font(atlas, sources[first], size, all, false);

    /* The config ranges are disjoint, even when two point at the same face. */
    struct nk_font *font = add_font(atlas, sources[first], size, ranges[first], false);
    if (!font) return NULL;
    font_to_front(atlas, font);
    for (unsigned i = first + 1; i < 3; ++i)
        if (ranges[i] && ranges[i][0] && !add_font(atlas, sources[i], size, ranges[i], true))
            return NULL;
    return font;
}
