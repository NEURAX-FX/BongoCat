#define _POSIX_C_SOURCE 200809L
#include "ui_font.h"
#include "test.h"

#include <fontconfig/fontconfig.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int bongo_cat_test_failures;

/* Scan a tiny BDF per face. Isolated scan rules give each file the metadata
   of a collection face/named instance, without depending on system fonts. */
static const char bdf[] =
    "STARTFONT 2.1\nFONT -misc-fixture-medium-r-normal--8-80-75-75-c-80-iso10646-1\n"
    "SIZE 8 75 75\nFONTBOUNDINGBOX 8 8 0 0\nSTARTPROPERTIES 4\nFONT_ASCENT 8\n"
    "FONT_DESCENT 0\nCHARSET_REGISTRY \"ISO10646\"\nCHARSET_ENCODING \"1\"\nENDPROPERTIES\n"
    "CHARS 1\nSTARTCHAR A\nENCODING 65\nSWIDTH 1000 0\nDWIDTH 8 0\nBBX 8 8 0 0\n"
    "BITMAP\n18\n24\n42\n42\n7e\n42\n42\n00\nENDCHAR\nENDFONT\n";

typedef struct FixtureFace { char path[64]; } FixtureFace;

static bool configure_face(FcConfig *config, FixtureFace *face, int slot,
    const char *lang, bool bold) {
    strcpy(face->path, "/tmp/bongocat-font-XXXXXX");
    int fd = mkstemp(face->path);
    if (fd < 0) {
        face->path[0] = '\0';
        return false;
    }
    bool written = write(fd, bdf, sizeof(bdf) - 1) == (ssize_t)sizeof(bdf) - 1;
    if (close(fd) != 0 || !written) return false;

    char rule[1024];
    int count = snprintf(rule, sizeof(rule),
        "<fontconfig><match target=\"scan\">"
        "<test name=\"file\"><string>%s</string></test>"
        "<edit name=\"family\" mode=\"assign\"><string>%s</string></edit>"
        "<edit name=\"lang\" mode=\"assign\"><langset><string>%s</string></langset></edit>"
        "<edit name=\"charset\" mode=\"assign\"><charset><int>65</int>%s</charset></edit>"
        "<edit name=\"weight\" mode=\"assign\"><int>%d</int></edit>"
        "<edit name=\"index\" mode=\"assign\"><int>%d</int></edit>"
        "</match></fontconfig>", face->path, slot ? "sans-serif" : "serif", lang,
        slot >= 2 ? "<int>20013</int><int>54620</int>" : "",
        bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR, slot + (bold ? 0x30000 : 0));
    return count > 0 && (size_t)count < sizeof(rule) &&
        FcConfigParseAndLoadFromMemory(config, (const FcChar8 *)rule, FcTrue);
}

static bool register_pair(FcConfig *config, const FixtureFace pair[2]) {
    return FcConfigAppFontAddFile(config, (const FcChar8 *)pair[0].path) &&
        FcConfigAppFontAddFile(config, (const FcChar8 *)pair[1].path);
}

static void check_pair(const BongoCatUIFontFace *body,
    const BongoCatUIFontFace *heading, const FixtureFace pair[2], int index) {
    CHECK(!strcmp(body->path, pair[0].path));
    CHECK(!strcmp(heading->path, pair[1].path));
    CHECK(body->index == index);
    CHECK(heading->index == 0x30000 + index);
}

int main(void) {
    FcConfig *config = FcConfigCreate();
    if (!config) return 1;
    static const char *const languages[] = {"en", "en", "ja", "zh-tw", "ko", "zh-cn"};
    FixtureFace fixtures[sizeof(languages) / sizeof(languages[0])][2] = {0};
    bool ready = false;
    for (size_t i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i) {
        if (!configure_face(config, &fixtures[i][0], (int)i, languages[i], false) ||
            !configure_face(config, &fixtures[i][1], (int)i, languages[i], true)) goto done;
    }
    if (!FcConfigBuildFonts(config) || !FcConfigSetCurrent(config)) goto done;
    BongoCatUIFontFaces faces;
    memset(&faces, 0xff, sizeof(faces));
    bongo_cat_ui_system_fonts(&faces, NULL);
    CHECK(!faces.body.path[0] && faces.body.index == 0);
    CHECK(!faces.heading_fallback.path[0] && !faces.heading_fallback.index);

    /* A competing family comes first, so omitting sans-serif changes the match. */
    if (!register_pair(config, fixtures[0]) || !register_pair(config, fixtures[1])) goto done;
    bongo_cat_ui_system_fonts(&faces, "en-US");
    check_pair(&faces.body, &faces.heading, fixtures[1], 1);
    CHECK(!faces.body_fallback.path[0] && !faces.heading_fallback.path[0]);
    CHECK(!faces.body_korean_fallback.path[0] && !faces.heading_korean_fallback.path[0]);

    /* Identical Han/Hangul coverage: the locale must disambiguate faces. */
    for (size_t i = 2; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i)
        if (!register_pair(config, fixtures[i])) goto done;
    static const struct { const char *language; int index; } cases[] = {
        {"ja-JP", 2}, {"zh-Hant", 3}, {"ko-KR", 4}, {"zh-CN", 5}, {"en-US", 5}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        bongo_cat_ui_system_fonts(&faces, cases[i].language);
        int index = cases[i].index;
        check_pair(&faces.body_fallback, &faces.heading_fallback, fixtures[index], index);
        check_pair(&faces.body_korean_fallback, &faces.heading_korean_fallback, fixtures[4], 4);
    }
    ready = true;
done:
    for (size_t i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i)
        for (size_t j = 0; j < 2; ++j)
            if (fixtures[i][j].path[0]) unlink(fixtures[i][j].path);
    FcConfigDestroy(config);
    FcFini();
    return !ready || bongo_cat_test_failures != 0;
}
