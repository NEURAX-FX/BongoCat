#ifndef BONGO_CAT_PREFERENCES_FONTS_H
#define BONGO_CAT_PREFERENCES_FONTS_H

#include "preferences_state.h"
#include "ui_font.h"

typedef struct BongoCatPreferenceFonts {
    BongoCatUIFontFaces faces;
    const nk_rune *ranges;
} BongoCatPreferenceFonts;

void bongo_cat_preferences_fonts_resolve(BongoCatPreferences *preferences,
    BongoCatPreferenceFonts *fonts);

#endif
