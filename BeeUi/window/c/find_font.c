// Which of the system's fonts has a character that ours lacks.
#include "bee.h"
#include <fontconfig/fontconfig.h>
#include <string.h>

static bool readable(FcPattern *p) { // no bitmaps, no colours, and none that is packed for the web
    FcBool color = FcFalse, outline = FcTrue; FcChar8 *format, *file;
    FcPatternGetBool(p, FC_COLOR, 0, &color);
    FcPatternGetBool(p, FC_OUTLINE, 0, &outline);
    if (color || !outline || FcPatternGetString(p, FC_FONTFORMAT, 0, &format) != FcResultMatch || FcPatternGetString(p, FC_FILE, 0, &file) != FcResultMatch) return false;
    return (!strcmp((const char *)format, "TrueType") || !strcmp((const char *)format, "CFF")) && !strstr((const char *)file, ".woff");
}

// Its file goes to `path`; gives the length, or 0. `which`: its number in a file with several fonts.
size_t bee_find_font(uint32_t ch, uint8_t *path, size_t n, uint32_t *which, size_t which_n) {
    if (!FcInit() || which_n < 1) return 0;
    size_t len = 0;
    FcPattern *want = FcPatternCreate(), *found = 0;
    FcCharSet *set = FcCharSetCreate();
    if (want && set && FcCharSetAddChar(set, ch)) {
        FcPatternAddCharSet(want, FC_CHARSET, set);
        FcPatternAddString(want, FC_FAMILY, (const FcChar8 *)"sans-serif");
        FcPatternAddBool(want, FC_SCALABLE, FcTrue);
        FcPatternAddBool(want, FC_COLOR, FcFalse);
        FcConfigSubstitute(0, want, FcMatchPattern);
        FcDefaultSubstitute(want);
        // Sorted by how well they fit; the first may still lack the character.
        FcResult r;
        FcFontSet *all = FcFontSort(0, want, FcTrue, 0, &r);
        for (int i = 0; all && i < all->nfont && !found; i++) {
            FcPattern *p = all->fonts[i];
            FcCharSet *has;
            if (readable(p) && FcPatternGetCharSet(p, FC_CHARSET, 0, &has) == FcResultMatch && FcCharSetHasChar(has, ch)) found = p;
        }
        FcChar8 *file; int k = 0;
        if (found && FcPatternGetString(found, FC_FILE, 0, &file) == FcResultMatch) {
            FcPatternGetInteger(found, FC_INDEX, 0, &k);
            size_t l = strlen((const char *)file);
            if (l <= n) { memcpy(path, file, l); which[0] = (uint32_t)k & 0xffff; len = l; } // above that: which variation
        }
        if (all) FcFontSetDestroy(all);
    }
    if (set) FcCharSetDestroy(set);
    if (want) FcPatternDestroy(want);
    return len;
}
