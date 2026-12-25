package com.model110.tuner;

/**
 * Where everything of Basic stands, in dp. One set of rules for every window: the artwork is scaled as a whole to fit, the buttons keep their size.
 * The artwork uses the coordinates of the concept drawings (412 wide). Knows nothing of Android, so all sizes can be checked on a PC.
 */
final class Place {
    static final class Box {
        final float l, t, r, b;
        Box(float l, float t, float w, float h) { this.l = l; this.t = t; r = l + w; b = t + h; }
        float w() { return r - l; }
        float h() { return b - t; }
        boolean hits(Box o, float gap) { return l < o.r + gap && o.l < r + gap && t < o.b + gap && o.t < b + gap; }
    }

    /** Artwork to screen: x = dx + s * X, y = dy + s * Y. */
    static final class Fit {
        final float s, dx, dy;
        Fit(float s, float dx, float dy) { this.s = s; this.dx = dx; this.dy = dy; }
        float x(float ax) { return dx + s * ax; }
        float y(float ay) { return dy + s * ay; }
    }

    static final float KEY = 57.33f, GAP = 4, PAIR = 2 * KEY + GAP;           // widths of the keys
    static final int BESIDE = 0, ICON = 1, BELOW = 2;                         // the word on the reset key: beside its icon, not at all, below it
    private static final float MIDDLE = 206, FLOOR = 856;                     // of the artwork

    boolean wide, tiny, steps;                                                // side by side; too small for the instrument; with keys for semitones
    float u;                                                                  // size of the buttons, 1 on phones
    float barTop, barLeft, barRight;                                          // the small buttons at the top may take the room between; the keys there are 32 high
    Fit meter, tool;                                                          // tool null: no instrument
    Box voices, tier, tile, down, up, kind, gear, reset;                      // Mono and Poly, Basic and Pro; kind: choose the instrument
    int resetWord;
    float spaceLeft, spaceRight;                                              // beside the meter in a wide window: the instrument stands in its middle
    float bodyLeft, bodyTop, bodyRight, bodyBottom;                           // of the clip, in artwork coordinates

    /**
     * @param w,h size of the window without system bars; everything is measured from its corner
     * @param clip the clip with its body, else the bare meter
     * @param art scale of this instrument's drawing around the middle of its floor, 0 without an instrument
     * @param low where its lowest key ends, in the coordinates of the artwork
     * @param middle of what one sees of it there; where all pegs are on one side that is not the neck
     */
    static Place basic(float w, float h, boolean clip, float art, float low, float middle, boolean kalimba, float voicesWidth) {
        Place p = new Place();
        boolean flat = h < (w < 520 ? 308 : 290);
        p.wide = flat || w > h * 1.15f && w >= 520;
        p.u = flat ? 1 : clamp(Math.min(p.wide ? w / 856 : w / 412, h / (p.wide ? 400 : 760)), 1, 1.35f);
        p.bodyLeft = 14; p.bodyRight = 398; p.bodyTop = art > 0 ? 138 : 154; p.bodyBottom = art > 0 ? 410 : 546;
        p.barTop = 8 * p.u;
        p.steps = art > 0;
        if (flat) p.flat(w, h, clip, voicesWidth); else if (p.wide) p.sideBySide(w, h, clip, art, middle, kalimba, voicesWidth); else p.stacked(w, h, clip, art, low, kalimba, voicesWidth);
        if (p.tiny && !flat && art > 0 && w >= 520) { p.wide = true; p.tiny = false; p.bodyTop = 138; p.sideBySide(w, h, clip, art, middle, kalimba, voicesWidth); }        // nearly square: no room below the meter, but beside it
        return p;
    }

    /** One below the other: row, Mono and Poly, meter, instrument; the buttons in the corners at the bottom. */
    private void stacked(float w, float h, boolean clip, float art, float low, boolean kalimba, float vw) {
        float edge = (w < 384 ? 16 : 24) * Math.min(u, 1.2f), mid = w / 2, top = 100 * u, tw = 118.7f * u, foot = h - 12 * u;
        barLeft = edge; barRight = w - edge - tw;
        tier = new Box(barRight, barTop, tw, 32 * u);
        voices = new Box(mid - vw * u / 2, 58 * u, vw * u, 34 * u);
        float s = Math.min(1.7f, Math.min(w / 412, (h - top) / 726)), rest = h - top - 726 * s;
        Box corner = new Box(w - edge - 44 * u, 58 * u, 44 * u, 34 * u);        // beside Mono and Poly, free on every screen
        resetWord = ICON;
        if (art > 0) {
            float my = top - 130 * s + rest * (clip ? .35f : .3f), ty = h - FLOOR * s - rest * (clip ? .65f : .35f);
            meter = new Fit(s, mid - MIDDLE * s, my);
            float y = clip ? my : ty, room = foot - y - s * low - 2, k = room / (112 * u);      // from the lowest key to the edge
            tool = fit(s, art, mid - MIDDLE * s, y);
            tiny = k < .72f;
            if (!tiny) {
                float side = kalimba ? foot - y - s * 664 - 2 : room, with = side / (149 * u);
                boolean more = with >= .88f;                                                                                 // room for one more above the others
                float high = u * Math.max(31, 32 * Math.min(1, with));
                if (more) k = Math.min(k, (side - high - 5 * u) / (112 * u));
                k = Math.min(1, k);
                controls(edge, w - edge, foot, 112 * u * k, k);
                if (!more) reset = corner;
                else {
                    resetWord = kalimba ? ICON : BESIDE;
                    reset = kalimba ? new Box(kind.l, kind.t - high - 5 * u, kind.w(), high) : new Box(tile.l, tile.t - high - 5 * u, tile.w(), high);
                }
                return;
            }
            tool = null;                                                       // a window too small for the instrument shows the meter alone
        }
        if (art == 0 && foot - 122 * u - top < .6f * (clip ? 640 - bodyTop : 262)) tiny = true;
        if (tiny) { bodyTop = 138; bodyBottom = 410; }
        float high = tiny ? 48 * u : 112 * u, tall = clip ? (tiny ? 410 : 640) - bodyTop : 262, a = clip ? bodyTop : 142;
        controls(edge, w - edge, foot, high, 1);
        float room = foot - high - 10 - top, k = Math.min(1.7f, Math.min(w / (clip ? 412 : 380), room / tall));
        meter = new Fit(k, mid - MIDDLE * k, top + (room - tall * k) * .4f - a * k);
        reset = corner;
    }

    /** A low window, as in a split screen: one row above, below it the keys at both sides and the meter alone between them. */
    private void flat(float w, float h, boolean clip, float vw) {
        float edge = w < 384 ? 12 : 16, y0 = barTop + 40, foot = h - 10;
        tiny = true;
        bodyTop = 138; bodyBottom = 410;
        controls(edge, w - edge, foot, clamp(foot - y0, 40, 56), 1);
        float left = tile.r + 10, right = kind.l - 10, tall = clip ? 272 : 262, a = clip ? bodyTop : 142;
        float s = clamp(Math.min((right - left) / (clip ? 396 : 350), (foot - y0) / tall), .12f, 1.7f);
        meter = new Fit(s, (left + right) / 2 - MIDDLE * s, y0 + (foot - y0 - tall * s) / 2 - a * s);
        corners(w, edge, w < 400 ? 100 : 118.7f);
        row(w, vw);
    }

    /**
     * The upright screen taken apart: its upper part, the meter, stands at the left, as large as the height allows. In the middle of the space beside it stands the instrument,
     * with a group of keys at each foot, equally broad. Meter and keys keep their places whatever the instrument is, so they are laid out for the one that needs most room.
     */
    private void sideBySide(float w, float h, boolean clip, float art, float middle, boolean kalimba, float vw) {
        float edge = 16 * u, top = barTop + 44 * u, foot = h - 12 * u, room = foot - top, beside = clip ? 14 : 8;
        corners(w, edge, 118.7f * u);
        row(w, vw);
        float roof = clip ? 404 : 428, floor = 842;                             // of the artwork: above the clamp the cord needs room; below the kalimba's sound hole there is only wood
        float head = Math.min(1.7f, (h - top) / (FLOOR - roof)), wood = Math.min(1.7f, (h - top) / (floor - roof));      // scales of the heads and of the kalimba
        float half = Math.max(128 * head + 92 * u, 180 * wood + 60 * u);         // of the space: pegs and a group of keys, or the kalimba's keys and the reset key beside them
        float less = Math.min(1, (.62f * w / 2 - 92 * u) / (half - 92 * u));      // in a narrow window all instruments become smaller, not only the meter
        if (less < 1) { head *= less; wood *= less; half = .31f * w; }
        float broad = clip ? 384 : 340, tall = clip ? 272 : 254, ms = Math.min(1.7f, Math.min((w - 2 * half - 20 - beside) / broad, room / tall)), y = top + (room - tall * ms) / 2 - 148 * ms;
        if (clip) {                                                             // the body fills the height, down to where the wells of the keys end
            room += 3 * u;
            bodyTop = 138; bodyBottom = bodyTop + Math.min(392, room / ms);
            y = top + (room - (bodyBottom - bodyTop) * ms) / 2 - bodyTop * ms;
        }
        meter = new Fit(ms, 12 - (clip ? bodyLeft : 36) * ms, y);
        spaceLeft = 12 + broad * ms + beside; spaceRight = w - 8;
        float cx = (spaceLeft + spaceRight) / 2, side = clamp((spaceRight - spaceLeft) / 2 - 12 - 128 * head, 72 * u, 100 * u), out = cx - spaceLeft - 8;      // out: from the middle to the outer edge of the keys
        float ends = h - (floor - tip(206 - (out - side) / wood)) * wood, high = Math.min(112 * u, foot - ends - 2);
        controls(cx - out, cx + out, side, side, foot, high, high / (112 * u));
        resetWord = BELOW;
        reset = new Box(tile.l, tile.t - 48 * u, 50 * u, 44 * u);
        if (art > 0) { float s = kalimba ? wood : head; tool = fit(s, art, cx - middle * s, h - (kalimba ? floor : FLOOR) * s); }
    }

    /** Down to where the kalimba's keys reach between its left edge and x, in the artwork; at the right side they are a little shorter. */
    private static float tip(float x) { float a = Math.max(0, x + 8 - 36); return Math.max(628 + .72f * a, 650 + .52f * a); }

    /** Small buttons at the left, Basic and Pro in the right corner. */
    private void corners(float w, float edge, float tw) { barLeft = edge; tier = new Box(w - edge - tw, barTop, tw, 32 * u); }

    /** Mono and Poly in the middle of the window; the small buttons get what is left of it. */
    private void row(float w, float vw) {
        float gap = 12 * u, l = barLeft + 82 * u + gap, r = tier.l - gap, v = Math.min(vw * u, r - l);        // 82: the small buttons without words
        voices = new Box(clamp(w / 2 - v / 2, l, r - v), barTop - u, v, 34 * u);
        barRight = voices.l - gap;
    }

    private void controls(float left, float right, float foot, float high, float k) { controls(left, right, PAIR * u, KEY * u, foot, high, k); }

    /** Tuning over flat and sharp at the left, together as broad as pair; the instrument over the settings at the right, as broad as mate. */
    private void controls(float left, float right, float pair, float mate, float foot, float high, float k) {
        if (tiny) {                                                             // all in one row
            tile = new Box(left, foot - high, KEY * u, high);
            down = up = null;
            gear = new Box(right - KEY * u, foot - high, KEY * u, high);
            kind = new Box(gear.l - GAP - KEY * u, foot - high, KEY * u, high);
            return;
        }
        float bottom = Math.min(44 * u, Math.max(44 * k * u, high - GAP - 42 * u)), tall = high - bottom - GAP, half = (pair - GAP * u) / 2;      // the lower ones suffer first when it gets tight, so they get their share
        tile = new Box(left, foot - high, pair, steps ? tall : high);
        down = steps ? new Box(left, foot - bottom, half, bottom) : null;
        up = steps ? new Box(left + pair - half, foot - bottom, half, bottom) : null;
        kind = new Box(right - mate, foot - high, mate, tall);
        gear = new Box(right - mate, foot - bottom, mate, bottom);
    }

    private static Fit fit(float s, float art, float dx, float dy) { return new Fit(s * art, dx + s * MIDDLE * (1 - art), dy + s * FLOOR * (1 - art)); }

    static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }
}
