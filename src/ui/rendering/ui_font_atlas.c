#include "ui_font_atlas_internal.h"

#include "bongo_cat/gl_headers.h"
#include <stdlib.h>
#include <string.h>

/* A TTC path can serve several scripts and weights, each at its own index.
   Share identical faces across roles during this bake, never just filenames. */
typedef struct FontBakeSources {
    const BongoCatUIFontFace *faces[6];
    UIFontSource sources[6];
    size_t count;
} FontBakeSources;

static const UIFontSource *load_face(FontBakeSources *bake,
    const BongoCatUIFontFace *face, const nk_rune *ranges) {
    if (!face->path[0]) return NULL;
    for (size_t i = 0; i < bake->count; ++i)
        if (bake->faces[i]->index == face->index &&
            strcmp(bake->faces[i]->path, face->path) == 0)
            return bake->sources[i].data ? &bake->sources[i] : NULL;
    size_t i = bake->count++;
    bake->faces[i] = face;
    if (bongo_cat_ui_font_source_load(&bake->sources[i], face, ranges))
        return &bake->sources[i];
    bongo_cat_ui_font_source_release(&bake->sources[i]);
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
        "Cannot load preferences font: %s (index %d)", face->path, face->index);
    return NULL;
}

bool bongo_cat_ui_font_atlas_create(BongoCatUIBackend *ui,
    const BongoCatUIFontFaces *faces,
    const nk_rune *glyph_ranges, float raster_scale) {
    if (!faces) return false;
    nk_rune *primary_ranges = NULL, *cjk_ranges = NULL;
    nk_rune *korean_ranges = NULL;
    if (!bongo_cat_ui_font_split_ranges(glyph_ranges, &primary_ranges,
        &cjk_ranges, &korean_ranges)) return false;
    nk_font_atlas_init_default(&ui->atlas);
    nk_font_atlas_begin(&ui->atlas);
    GLint maximum_texture = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximum_texture);
    /* Keep the atlas bounded on high-DPI displays. The UI is laid out in
       logical pixels, so a 1.5x raster is enough for crisp text while a 2x
       atlas can quadruple both the texture and bake working memory. */
    float scale_limit = maximum_texture >= 8192 ? 1.5f : 1.0f;
    float font_scale = NK_CLAMP(1.0f, raster_scale, scale_limit);
    if (font_scale + .01f < raster_scale) SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
        "Preferences font raster scale limited to %.2fx by the UI memory "
        "budget (GPU texture limit %d)",
        font_scale, maximum_texture);
    FontBakeSources bake = {0};
    const UIFontSource *body_source = load_face(&bake, &faces->body, glyph_ranges);
    bool need_cjk = (cjk_ranges && *cjk_ranges) || (korean_ranges && *korean_ranges);
    const UIFontSource *fallback_source = (need_cjk || !body_source) ?
        load_face(&bake, &faces->body_fallback, glyph_ranges) : NULL;
    const UIFontSource *body_korean_fallback_source = korean_ranges && *korean_ranges ?
        load_face(&bake, &faces->body_korean_fallback, glyph_ranges) : NULL;
    const UIFontSource *heading_source = load_face(&bake, &faces->heading, glyph_ranges);
    if (!heading_source) heading_source = body_source;
    const UIFontSource *heading_fallback_source = (need_cjk || !heading_source) ?
        load_face(&bake, &faces->heading_fallback, glyph_ranges) : NULL;
    if (!heading_fallback_source) heading_fallback_source = fallback_source;
    const UIFontSource *heading_korean_fallback_source = korean_ranges && *korean_ranges ?
        load_face(&bake, &faces->heading_korean_fallback, glyph_ranges) : NULL;
    if (!heading_korean_fallback_source) heading_korean_fallback_source = body_korean_fallback_source;
    struct nk_font *caption_font = bongo_cat_ui_font_add_family(&ui->atlas,
        body_source, fallback_source, body_korean_fallback_source,
        18.0f * font_scale, glyph_ranges, primary_ranges, cjk_ranges,
        korean_ranges);
    struct nk_font *body_font = bongo_cat_ui_font_add_family(&ui->atlas,
        body_source, fallback_source, body_korean_fallback_source,
        20.0f * font_scale, glyph_ranges, primary_ranges, cjk_ranges,
        korean_ranges);
    struct nk_font *label_font = bongo_cat_ui_font_add_family(&ui->atlas,
        heading_source, heading_fallback_source,
        heading_korean_fallback_source, 20.0f * font_scale, glyph_ranges,
        primary_ranges, cjk_ranges, korean_ranges);
    struct nk_font *heading_font = bongo_cat_ui_font_add_family(&ui->atlas,
        heading_source, heading_fallback_source,
        heading_korean_fallback_source, 28.0f * font_scale, glyph_ranges,
        primary_ranges, cjk_ranges, korean_ranges);
    struct nk_font *hero_font = bongo_cat_ui_font_add_family(&ui->atlas,
        heading_source, heading_fallback_source,
        heading_korean_fallback_source, 36.0f * font_scale, glyph_ranges,
        primary_ranges, cjk_ranges, korean_ranges);
    bool uploaded = caption_font && body_font && label_font && heading_font &&
        hero_font && bongo_cat_ui_font_upload_atlas(ui);
    if (uploaded) {
        ui->caption_font = &caption_font->handle;
        ui->body_font = &body_font->handle;
        ui->label_font = &label_font->handle;
        ui->heading_font = &heading_font->handle;
        ui->hero_font = &hero_font->handle;
        caption_font->handle.height = 18.0f;
        body_font->handle.height = 20.0f;
        label_font->handle.height = 20.0f;
        heading_font->handle.height = 28.0f;
        hero_font->handle.height = 36.0f;
        ui->latin_glyph_ranges = primary_ranges;
        ui->cjk_glyph_ranges = cjk_ranges;
        ui->korean_glyph_ranges = korean_ranges;
        ui->font_probe_loaded = bongo_cat_ui_font_has_ranges(body_font,
            glyph_ranges);
        nk_style_set_font(&ui->context, ui->body_font);
    } else {
        free(korean_ranges); free(cjk_ranges); free(primary_ranges);
    }
    ui->font_path_found = faces->body.path[0] || faces->body_fallback.path[0] ||
        faces->body_korean_fallback.path[0];
    ui->font_file_loaded = body_source || fallback_source || body_korean_fallback_source;
    ui->custom_font_loaded = ui->font_file_loaded && body_font != NULL;
    for (size_t i = 0; i < bake.count; ++i)
        bongo_cat_ui_font_detach_source(&ui->atlas, &bake.sources[i]);
    nk_font_atlas_cleanup(&ui->atlas);
    for (size_t i = 0; i < bake.count; ++i)
        bongo_cat_ui_font_source_release(&bake.sources[i]);
    return uploaded;
}

void bongo_cat_ui_font_atlas_destroy(BongoCatUIBackend *ui) {
    if (!ui) return;
    nk_font_atlas_clear(&ui->atlas);
    free(ui->korean_glyph_ranges); free(ui->cjk_glyph_ranges);
    free(ui->latin_glyph_ranges);
    ui->korean_glyph_ranges = NULL; ui->cjk_glyph_ranges = NULL;
    ui->latin_glyph_ranges = NULL;
    ui->caption_font = NULL;
    ui->body_font = NULL;
    ui->label_font = NULL;
    ui->heading_font = NULL;
    ui->hero_font = NULL;
    ui->font_atlas_width = 0;
    ui->font_atlas_height = 0;
}
