#include "ui_font.h"

#include <string.h>

#if defined(__linux__)
#include "bongo_cat/config.h"
#include <fontconfig/fontconfig.h>

/* FC_LANG selects regional Han forms even among fonts with identical
   coverage. Fontconfig orthographies and system rules use zh-tw for Hant. */
static const char *cjk_language(const char *language) {
    BongoCatLanguage locale;
    if (bongo_cat_language_from_locale(language, NULL, &locale)) {
        switch (locale) {
        case BONGO_CAT_LANG_ZH_HANT: return "zh-tw";
        case BONGO_CAT_LANG_JA_JP: return "ja";
        case BONGO_CAT_LANG_KO_KR: return "ko";
        default: break;
        }
    }
    /* Model names and the language menu may need Han even in a Latin UI. */
    return "zh-cn";
}

static void match_face(FcConfig *config, BongoCatUIFontFace *face,
    int weight, const char *language, FcChar32 required) {
    FcPattern *query = FcPatternBuild(NULL,
        FC_FAMILY, FcTypeString, "sans-serif",
        FC_WEIGHT, FcTypeInteger, weight,
        FC_SCALABLE, FcTypeBool, FcTrue, NULL);
    if (!query) return;
    FcPattern *match = NULL;
    if (language && !FcPatternAddString(query, FC_LANG, (const FcChar8 *)language))
        goto done;
    if (required) {
        /* A family override can outrank language. Ask for a script glyph
           too, so a Latin-only sans isn't mistaken for a CJK fallback. */
        FcCharSet *chars = FcCharSetCreate();
        if (!chars) goto done;
        FcBool added = FcCharSetAddChar(chars, required) &&
            FcPatternAddCharSet(query, FC_CHARSET, chars);
        FcCharSetDestroy(chars);
        if (!added) goto done;
    }
    if (!FcConfigSubstitute(config, query, FcMatchPattern)) goto done;
    FcDefaultSubstitute(query);
    FcResult result;
    match = FcFontMatch(config, query, &result);
    if (!match || result != FcResultMatch) goto done;
    FcCharSet *coverage;
    if (required && (FcPatternGetCharSet(match, FC_CHARSET, 0, &coverage) !=
        FcResultMatch || !FcCharSetHasChar(coverage, required))) goto done;
    FcChar8 *file;
    int index;
    if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch &&
        FcPatternGetInteger(match, FC_INDEX, 0, &index) == FcResultMatch) {
        size_t length = strlen((const char *)file);
        if (length && length < sizeof(face->path)) {
            memcpy(face->path, file, length + 1);
            face->index = index;
        }
    }
done:
    if (match) FcPatternDestroy(match);
    FcPatternDestroy(query);
}

static void resolve_faces(BongoCatUIFontFaces *faces, const char *language) {
    FcConfig *config = FcConfigReference(NULL);
    if (!config) return;
    const char *cjk = cjk_language(language);
    match_face(config, &faces->body, FC_WEIGHT_REGULAR, NULL, 0);
    match_face(config, &faces->heading, FC_WEIGHT_BOLD, NULL, 0);
    match_face(config, &faces->body_fallback, FC_WEIGHT_REGULAR, cjk, 0x4e2d);
    match_face(config, &faces->heading_fallback, FC_WEIGHT_BOLD, cjk, 0x4e2d);
    match_face(config, &faces->body_korean_fallback, FC_WEIGHT_REGULAR, "ko", 0xd55c);
    match_face(config, &faces->heading_korean_fallback, FC_WEIGHT_BOLD, "ko", 0xd55c);
    FcConfigDestroy(config);
}

#elif defined(_WIN32) || defined(__APPLE__)
#include "bongo_cat/file.h"
#ifdef _WIN32
#include "bongo_cat/path.h"
#include <SDL3/SDL.h>
#endif

/* Preserve the legacy platform choices (first face of a collection). */
static void legacy_match(BongoCatUIFontFace *face, const char *directory,
    const char *const candidates[]) {
    for (size_t i = 0; candidates[i]; ++i) {
#ifdef _WIN32
        if (!bongo_cat_path_join(face->path, sizeof(face->path), directory,
            candidates[i])) continue;
#else
        (void)directory;
        size_t length = strlen(candidates[i]);
        if (length >= sizeof(face->path)) continue;
        memcpy(face->path, candidates[i], length + 1);
#endif
        FILE *file = bongo_cat_file_open(face->path, "rb");
        if (file) {
            fclose(file);
            return;
        }
    }
    face->path[0] = '\0';
}

static void resolve_faces(BongoCatUIFontFaces *faces, const char *language) {
    (void)language;
#ifdef _WIN32
    const char *directory = SDL_getenv("WINDIR");
    if (!directory) directory = SDL_getenv("SystemRoot");
    if (!directory) return;
    static const char *const latin[] = {"Fonts/segoeui.ttf", "Fonts/msyhl.ttc", NULL};
    static const char *const cjk[] = {"Fonts/msyh.ttc", "Fonts/msyhl.ttc", NULL};
    static const char *const korean[] = {"Fonts/malgun.ttf", "Fonts/malgunsl.ttf", NULL};
    static const char *const latin_heading[] = {"Fonts/seguisb.ttf", "Fonts/segoeui.ttf", NULL};
    static const char *const cjk_heading[] = {"Fonts/msyhbd.ttc", "Fonts/msyhl.ttc", NULL};
    static const char *const korean_heading[] = {"Fonts/malgunbd.ttf", "Fonts/malgun.ttf", NULL};
#else
    const char *directory = NULL;
    static const char *const latin[] = {"/System/Library/Fonts/Helvetica.ttc",
        "/System/Library/Fonts/PingFang.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc", NULL};
    static const char *const cjk[] = {"/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc", NULL};
    static const char *const korean[] = {"/System/Library/Fonts/AppleSDGothicNeo.ttc",
        "/System/Library/Fonts/Supplemental/AppleGothic.ttf", NULL};
#endif
    legacy_match(&faces->body, directory, latin);
    legacy_match(&faces->body_fallback, directory, cjk);
    legacy_match(&faces->body_korean_fallback, directory, korean);
    if (!faces->body_korean_fallback.path[0]) faces->body_korean_fallback = faces->body_fallback;
#ifdef _WIN32
    legacy_match(&faces->heading, directory, latin_heading);
    legacy_match(&faces->heading_fallback, directory, cjk_heading);
    legacy_match(&faces->heading_korean_fallback, directory, korean_heading);
    if (!faces->heading.path[0]) faces->heading = faces->body;
    if (!faces->heading_fallback.path[0]) faces->heading_fallback = faces->body_fallback;
    if (!faces->heading_korean_fallback.path[0]) faces->heading_korean_fallback = faces->heading_fallback;
#else
    faces->heading = faces->body;
    faces->heading_fallback = faces->body_fallback;
    faces->heading_korean_fallback = faces->body_korean_fallback;
#endif
}
#endif

void bongo_cat_ui_system_fonts(BongoCatUIFontFaces *faces, const char *language) {
    if (!faces) return;
    memset(faces, 0, sizeof(*faces));
    resolve_faces(faces, language);
}
