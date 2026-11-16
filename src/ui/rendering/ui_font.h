#ifndef BONGO_CAT_UI_FONT_H
#define BONGO_CAT_UI_FONT_H

#include "bongo_cat/common.h"

/* Empty path means absent. Keep the full Fontconfig index: the high bits
   may select a named variation instance in addition to a collection face. */
typedef struct BongoCatUIFontFace {
    char path[BONGO_CAT_PATH_CAP];
    int index;
} BongoCatUIFontFace;

typedef struct BongoCatUIFontFaces {
    BongoCatUIFontFace body, body_fallback, body_korean_fallback;
    BongoCatUIFontFace heading, heading_fallback, heading_korean_fallback;
} BongoCatUIFontFaces;

void bongo_cat_ui_system_fonts(BongoCatUIFontFaces *faces, const char *language);

#endif
