package com.model110.tuner;

/** The colours of one appearance. Another theme is another object of this class. */
final class Theme {
    boolean light;
    int[] scene;                                 // background from top to bottom, at 0, .55 and 1
    int halo;                                    // glow behind the meter
    int ink, note, faint;                        // text, the big letter, quiet text
    int weak, main, on, onInk;                   // keys on the background: quiet, normal, switched on
    int woodWeak, woodMain;                      // the same keys when they lie on wood
    int[] sheet; int sheetEdge, sheetWeak, sheetMain, line, track;
    int sharp, flat, good;                       // for text, needle and glow
    int[] sharpKey, flatKey, goodKey;            // for what lies on something bright
    int sharpInk, flatInk;
    int pick;                                    // the string chosen by hand: ring and line
    private int[] moved, movedText;              // a string whose note was moved by semitones, down and up: the plate with the number, and words on the background
    int[] shadow;                                // colour, and strength in percent of the dark one
    // things made of plastic: the body of the clip and the keys that go with it
    int[] body, bodyEdge, bezel, key, keyEdge, soft, softEdge, onKey, onEdge, tray;
    int sheen, trayRim, label;
    String clamp;

    static final Theme DARK = new Theme(), LIGHT = new Theme();

    static {
        Theme t = DARK;
        t.scene = new int[] {0xFF121A2A, 0xFF0B101B, 0xFF070A11}; t.halo = 0x6B3A4F7C;
        t.ink = 0xFFF1ECDD; t.note = 0xFFF6F1E3; t.faint = 0xFF9AA6BD;
        t.weak = 0x13C9D6F2; t.main = 0x22C9D6F2; t.on = 0xFFEFE9DA; t.onInk = 0xFF18223A; t.woodWeak = 0xCC171D2A; t.woodMain = 0xF01D2433;
        t.sheet = new int[] {0xFF1A2437, 0xFF121A29}; t.sheetEdge = 0x29C9D6F2; t.sheetWeak = t.weak; t.sheetMain = t.main; t.line = 0x16C9D6F2; t.track = 0x38F1ECDD;
        t.sharp = 0xFFFFB85C; t.flat = 0xFF86B8FF; t.good = 0xFF7FE0A8;
        t.sharpKey = new int[] {0xFFFFC67C, 0xFFF39A3C}; t.flatKey = new int[] {0xFFA9CCFF, 0xFF6BA2F5}; t.goodKey = new int[] {0xFFA9F0C6, 0xFF62CC92}; t.sharpInk = 0xFF2A1A06; t.flatInk = 0xFF0B1A36;
        t.pick = 0xFFAE8CFF; t.moved = new int[] {0xFF0B7F8C, 0xFFCF2F6E}; t.movedText = new int[] {0xFF54D6E4, 0xFFFF8DB4};
        t.shadow = new int[] {0xFF000000, 100};
        t.body = new int[] {0xFF24324F, 0xFF1D2A44, 0xFF141D31}; t.bodyEdge = new int[] {0xFF93A5C6, 0xFF4E5F81, 0xFF2C3A57, 0xFF0C1220}; t.sheen = 0x1FB4C6EA; t.bezel = new int[] {0xFF05080F, 0xFF0B111E};
        t.key = new int[] {0xFF2C3A57, 0xFF243049}; t.keyEdge = new int[] {0x30FFFFFF, 0x0DFFFFFF, 0x38000000}; t.soft = new int[] {0xFF1A2439, 0xFF172033}; t.softEdge = new int[] {0x1AFFFFFF, 0x08FFFFFF, 0x2E000000};
        t.onKey = new int[] {0xFFF1ECDD, 0xFFDAD3BF}; t.onEdge = new int[] {0xE6FFFFFF, 0x26FFFFFF, 0x598C836A}; t.tray = new int[] {0xFF070B14, 0xFF0B111E}; t.trayRim = 0x1AC9D6F2; t.label = 0xFF9AA6BD; t.clamp = "clamp_dark";

        t = LIGHT;
        t.light = true;
        t.scene = new int[] {0xFFF2F4F6, 0xFFE4E8EC, 0xFFC9D0D8}; t.halo = 0xBFFFFFFF;
        t.ink = 0xFF242321; t.note = 0xFF1F1E1C; t.faint = 0xFF54514B;
        t.weak = 0x0F2A3038; t.main = 0xA8FFFFFF; t.on = 0xFF2F2D2A; t.onInk = 0xFFF5F3EE; t.woodWeak = 0xE0E9EBEE; t.woodMain = 0xF2FFFFFF;
        t.sheet = new int[] {0xFFFFFFFF, 0xFFF4F6F8}; t.sheetEdge = 0xE6FFFFFF; t.sheetWeak = 0x0F2A3038; t.sheetMain = 0x1D2A3038; t.line = 0x172A3038; t.track = 0x33242321;
        t.sharp = 0xFFAB4800; t.flat = 0xFF2459B0; t.good = 0xFF1B7F4E;
        t.sharpKey = new int[] {0xFFE06E10, 0xFFB95100}; t.flatKey = new int[] {0xFF4C86E0, 0xFF2A62BE}; t.goodKey = new int[] {0xFF2B9A62, 0xFF167546}; t.sharpInk = 0xFFFFF6EA; t.flatInk = 0xFFF3F8FF;
        t.pick = 0xFF6E3FDB; t.moved = new int[] {0xFF007585, 0xFFC01F5E}; t.movedText = new int[] {0xFF00606C, 0xFFA8124B};
        t.shadow = new int[] {0xFF262B33, 40};
        t.body = new int[] {0xFFD8D5CF, 0xFFCECAC3, 0xFFB7B2A9}; t.bodyEdge = new int[] {0xFFFFFFFF, 0xFFF3F1EC, 0xFFD3CFC7, 0xFF8F8A80}; t.sheen = 0x66FFFFFF; t.bezel = new int[] {0xFF66625B, 0xFF837E75};
        t.key = new int[] {0xFFF1EFEA, 0xFFE1DED7}; t.keyEdge = new int[] {0xF2FFFFFF, 0x40FFFFFF, 0x598C877D}; t.soft = new int[] {0xFFD2CEC6, 0xFFC9C4BB}; t.softEdge = new int[] {0x80FFFFFF, 0x1FFFFFFF, 0x407C776D};
        t.onKey = new int[] {0xFF3A3835, 0xFF282624}; t.onEdge = new int[] {0x38FFFFFF, 0x0DFFFFFF, 0x4D000000}; t.tray = new int[] {0xFFA3A19B, 0xFFB9B7B1}; t.trayRim = 0x8CFFFFFF; t.label = 0xFF54514B; t.clamp = "clamp_light";
    }

    /** Quiet keys on the bare background of the light theme are milky, not grey. */
    int weakOnScene() { return light ? 0x5CFFFFFF : weak; }

    /** @param side below zero: too low, above: too high, 0: in tune */
    int tone(int side) { return side < 0 ? flat : side > 0 ? sharp : good; }
    int[] toneKey(int side) { return side < 0 ? flatKey : side > 0 ? sharpKey : goodKey; }
    int toneInk(int side) { return side < 0 ? flatInk : side > 0 ? sharpInk : light ? 0xFFF2FFF8 : 0xFF07301B; }

    int moved(int by) { return moved[by < 0 ? 0 : 1]; }
    int movedText(int by) { return movedText[by < 0 ? 0 : 1]; }
    /** Letters on a silver key of a string moved by so many semitones. */
    static int movedLetter(int by) { return by == 0 ? 0xFF26282C : LIGHT.movedText(by); }

    static int fade(int color, double alpha) { return color & 0xFFFFFF | (int) Math.round((color >>> 24) * Math.max(0, Math.min(1, alpha))) << 24; }

    static int mix(int a, int b, double t) {
        int r = 0;
        for (int s = 0; s < 32; s += 8) r |= (int) Math.round((a >>> s & 255) * (1 - t) + (b >>> s & 255) * t) << s;
        return r;
    }
}
