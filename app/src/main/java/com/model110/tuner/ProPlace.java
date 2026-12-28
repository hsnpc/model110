package com.model110.tuner;

import com.model110.tuner.Place.Box;

/**
 * Where everything of Pro stands, in dp. The four rows of keys keep their places whatever the instrument is; meter and strings share the rest.
 * Knows nothing of Android, so all sizes can be checked on a PC.
 */
final class ProPlace {
    static final int NONE = 0, HANG = 1, CELLS = 2, TINES = 3;                // the strings: not shown, hanging side by side, in cells, as the keys of a kalimba

    boolean wide, handy, foot;                                                // side by side; with the body of a device; with its foot switch
    float u;                                                                  // size of the keys, 1 on phones
    float barTop, barLeft, barRight;                                          // room for the small buttons at the top; the keys there are 32 high
    Box tier;                                                                 // Basic and Pro

    // the meter
    Box view;                                                                 // all of it; on the device: its glass
    float k;                                                                  // size of what is written in it
    float headY, scaleY;                                                      // the small line at the top; the scale for cents, 0: none
    float cx, top, radius, half, band;                                        // strobe: middle, upper edge, outer radius (0: straight), half its breadth, height of all rows together
    boolean ring;                                                             // note and cents stand inside it
    float noteY, noteSize, centsY, readY, readL, readR;                       // base lines, and the ends of the line with the frequencies

    // the strings
    int kind, cols, rows;
    Box strings;                                                              // hanging ones: from the nut down to the keys

    // the keys
    Box panel;                                                                // the sheet under the keys; null on the device
    Box minus, count, plus, down, up, edit, editShort, reset;
    Box add, octDown, oct, octUp, twelve;                                     // in their place in Chromatic
    Box preset, chroma, gear, mono, poly, both, a4, first, second, guide, volume, tile;       // both: Mono and Poly together; first and second: 440 and 442
    Box[] trays = {};
    boolean three;                                                            // three rows of keys only: 440 and 442 and the volume are left to the settings
    float bodyL, bodyT, bodyR, bodyB, footX, footY, footR, grilleL, grilleR;  // of the device
    float[] row = new float[4], rowH = new float[4];
    float left, right;                                                        // of the keys

    /**
     * @param w,h size of the window without system bars
     * @param above height of the system bar above it
     * @param n number of strings
     */
    static ProPlace of(float w, float h, float above, Settings.Pro o, int n, boolean chromatic, boolean tines) {
        ProPlace p = new ProPlace();
        boolean flat = w >= 520 && h < 290;
        p.handy = o.look == Settings.Pro.HANDY;
        p.wide = flat || w > h * 1.15f && w >= 520;
        p.u = flat ? 1 : clamp(Math.min(p.wide ? w / 856 : w / 412, h / (p.wide ? 400 : 760)), 1, 1.35f);
        p.arrange(n, chromatic, chromatic && o.twelve, tines);
        if (p.wide) p.sideBySide(w, h, above, o); else p.stacked(w, h, above, o);
        p.keys();
        p.meter(o);
        return p;
    }

    private void arrange(int n, boolean chromatic, boolean twelve, boolean tines) {
        if (chromatic) { kind = twelve ? CELLS : NONE; cols = 6; rows = 2; return; }
        kind = tines && n > 5 ? TINES : n <= 10 ? HANG : CELLS;
        cols = kind == TINES ? n + 1 : kind == HANG ? n : n == 11 || n == 12 ? 6 : !wide ? 7 : n > 30 ? 14 : n > 22 ? 10 : n > 14 ? (n + 1) / 2 : 7;
        rows = kind == TINES ? 2 : (n + cols - 1) / cols;
    }

    /** Heights of the four rows, of the gaps below the first three, and above and below them all, at normal size. */
    private static final float[][] KEYS = {{36, 42, 38, 38, 8, 8, 4, 12, 8}, {40, 50, 46, 46, 10, 10, 4, 16, 12}, {66, 76, 70, 70, 12, 12, 4, 16, 12}};

    /** How high the strings would like to be, and at least. */
    private float wish() { return u * (kind == NONE ? 0 : kind == HANG ? handy ? 82 : 172 : kind == TINES ? 96 : rows * (rows > 5 ? 38 : rows > 2 ? 42 : 58) - 4); }
    private float least() { return u * (kind == NONE ? 0 : kind == HANG ? 56 : kind == TINES ? 62 : rows * 24 - 4); }

    /** Kept free for the strings when the keys are laid out: in a window of usual height enough for a harp. */
    private float spare(float h) { return clamp(62 + (h / u - 480) * .81f, 62, 151) * u; }

    /** What the strings get of the free height: a share of it, but the meter keeps what it needs. Where that is too little for them they are not shown. */
    private float strings(float free, float share, float meter) {
        float s = Math.min(Math.min(wish(), Math.max(least(), free * share)), free - meter);
        if (kind != NONE && s >= least() * .82f) return s;
        kind = NONE;
        return 0;
    }

    private void stacked(float w, float h, float above, Settings.Pro o) {
        float edge = (w < 384 ? 16 : 24) * Math.min(u, 1.2f), tw = 118.7f * u;
        left = edge; right = w - edge;
        barTop = 8 * u; barLeft = edge; barRight = right - tw;
        tier = new Box(barRight, barTop, tw, 32 * u);
        float[] q = KEYS[o.size].clone();
        float keys = 0;
        for (int i = 0; i < 9; i++) keys += q[i] * u;
        float a = barTop + 38 * u, most = h * (o.size == Settings.Pro.BIG_VIEW ? .34f : o.size == Settings.Pro.EVEN ? .4f : .5f), meter = 122 * u;
        float high = Math.min(keys, Math.max(most, 164 * u)), gap = kind == NONE ? 16 * u : kind == HANG ? 22 * u : 14 * u, under = kind == HANG || kind == NONE ? 0 : 10 * u;
        if (handy) { stackedDevice(w, h, above, o, q, high / keys); return; }
        high = Math.min(high, Math.max(132 * u, h - a - 32 * u - spare(h) - meter));       // in a low window the keys give way too, for every instrument alike
        float z = high / keys, s = strings(h - a - high - gap - under, kind == HANG ? .37f : .5f, meter), y = h - q[8] * u * z;
        for (int i = 3; i >= 0; i--) { rowH[i] = q[i] * u * z; y -= rowH[i]; row[i] = y; if (i > 0) y -= q[3 + i] * u * z; }
        panel = new Box(0, y - q[7] * u * z, w, h);
        if (s == 0) { gap = 16 * u; under = 0; }
        strings = s == 0 ? null : new Box(left, panel.t - under - s, right - left, s);
        view = new Box(left + 4 * u, a, right - left - 8 * u, panel.t - a - s - under - gap);
    }

    /** The device: glass, three wells with keys, and at the bottom its foot switch, if there is room for it. */
    private void stackedDevice(float w, float h, float above, Settings.Pro o, float[] q, float z) {
        float in = left - 14 * Math.min(u, 1.2f);
        bodyL = in; bodyR = w - in; bodyT = -clamp(above - 19, -3, 9 * u); bodyB = h - 4;            // up to the words of the system bar
        float gap = 14 * u, end = bodyB - 13 * u, glass = barTop + 46 * u, keys = (q[0] * .9f + q[1] + q[2] + q[3]) * u, want = 236 * u, meter = 132 * u;
        float room = end - glass - 3 * gap - 8 * u;                           // for glass, keys, strings and foot switch
        z = Math.min(z, Math.max(124 * u, room - spare(h) - meter) / keys);
        room -= keys * z;
        float s = kind == NONE ? 0 : wish(), f = o.foot ? 104 * u : 0;
        if (f > 0 && room - s - f < want) f = 0;
        if (f == 0 && kind == HANG) s = Math.max(s, Math.min(s * 1.25f, (room - 300 * u) * .5f));
        if (room - s - f < want) s = strings(room - f, 1, Math.min(want, Math.max(meter, room - f - s)));
        if (room - s - f < want && kind != NONE) s = strings(room - f, Math.max(least(), room - f - want) / Math.max(1, room - f), meter);
        float tools = q[0] * .9f * u * z;
        foot = f > 0;
        float y = end - f;
        rowH[3] = q[3] * u * z; row[3] = y -= rowH[3];
        rowH[2] = q[2] * u * z; row[2] = y -= 4 * u + rowH[2];
        y -= gap;
        if (s > 0) { strings = new Box(left, y - s, right - left, s); y -= s + 4 * u; }
        rowH[0] = tools; row[0] = y -= tools;
        rowH[1] = q[1] * u * z; row[1] = y -= gap + rowH[1];
        view = new Box(left, glass, right - left, y - gap - glass + 2 * u);
        trays = new Box[] {tier, new Box(left, row[1], right - left, rowH[1]), new Box(left, row[0], right - left, rowH[0] + (s > 0 ? 4 * u + s : 0)), new Box(left, row[2], right - left, row[3] + rowH[3] - row[2])};
        if (foot) { footX = w / 2; footR = 33.5f * u; footY = end - f + 20 * u + footR; grilleL = left + 2; grilleR = right - 2; }
    }

    /** Meter at the left, strings and keys at the right. */
    private void sideBySide(float w, float h, float above, Settings.Pro o) {
        float edge = 16 * u, tw = 118.7f * u, share = o.size == Settings.Pro.BIG_VIEW ? .58f : o.size == Settings.Pro.EVEN ? .5f : .44f, middle = w * share;
        barTop = 8 * u; barLeft = edge; left = Math.min(Math.max(middle + 4 * u, w - edge - 470 * u), w - edge - 296 * u); right = w - edge;
        if (handy) { deviceBeside(w, h, above, o, tw, edge); return; }
        tier = new Box(right - tw, barTop, tw, 32 * u); barRight = tier.l - 12 * u;
        float[] q = KEYS[0].clone();
        float a = barTop + 40 * u, room = h - a, part = clamp(room * (o.size == Settings.Pro.BIG_KEYS ? .32f : .37f), 88 * u, 150 * u);      // part: of the strings, the same for every instrument
        if (room - part < 128 * u) part = 0;                                  // too low for both: the keys
        float z = Math.min(1.25f, (room - part) / (194 * u));
        if (three = z < (o.size == Settings.Pro.BIG_KEYS ? 1.05f : .94f)) z = Math.min(1.25f, (room - part) / (152 * u));
        float y = h - q[8] * u * z;
        for (int i = three ? 2 : 3; i >= 0; i--) { rowH[i] = q[i] * u * z; y -= rowH[i]; row[i] = y; if (i > 0) y -= q[3 + i] * u * z; }
        panel = new Box(left - 14 * u, y - q[7] * u * z, w + 60 - left + 14 * u, h + 60);
        float under = kind == HANG ? 0 : 9 * u, s = panel.t - a - under - 8 * u;
        if (part == 0 || s < least() * .82f) kind = NONE;
        if (kind != NONE) strings = new Box(left, a + 8 * u + Math.max(0, s - most()) / 2, right - left, Math.min(s, most()));
        view = new Box(edge + 4 * u, a, panel.l - 14 * u - edge - 4 * u, h - a - 10 * u);
    }

    /** Cells do not grow beyond this. */
    private float most() { return kind == HANG ? 1000 : kind == TINES ? 120 * u : (rows * 62 - 4) * u; }

    private void deviceBeside(float w, float h, float above, Settings.Pro o, float tw, float edge) {
        bodyL = 5; bodyR = w - 5; bodyT = -clamp(above - 19, -3, 5); bodyB = h - 4;
        left = Math.max(w * (o.size == Settings.Pro.BIG_VIEW ? .56f : o.size == Settings.Pro.EVEN ? .53f : .46f), w - edge - 6 * u - 440 * u);
        right = w - edge - 6 * u;
        left = Math.min(left, right - 292 * u);
        float glassR = left - 32 * u;
        tier = new Box(glassR - tw, barTop, tw, 32 * u); barLeft = edge + 8 * u; barRight = tier.l;
        view = new Box(edge + 2, barTop + 44 * u, glassR - edge - 2, bodyB - 12 * u - barTop - 44 * u);
        float gap = 13 * u, end = bodyB - 16 * u, a = barTop + 2 * u;
        float[] q = KEYS[o.size == Settings.Pro.BIG_KEYS ? 1 : 0];
        float room = end - a - 2 * gap - 8 * u, f = o.foot ? 58 * u : 0, keys = (q[0] * .92f + q[1] + q[2] + q[3]) * u, part = clamp(room * .32f, 78 * u, 118 * u);
        if (f > 0 && room - f - part < keys * .99f) f = 0;
        if (room - f - part < 96 * u) part = 0;
        foot = f > 0;
        float z = (room - f - part) / keys;
        if (three = z < .92f) z = (room + 4 * u - f - part) / (keys - q[3] * u);
        z = Math.min(z, 1.15f);
        float s = part == 0 ? 0 : room + (three ? 4 * u : 0) - f - (three ? keys - q[3] * u : keys) * z;      // what the keys leave
        if (kind != NONE && s < least() * .82f) kind = NONE;
        float y = end;
        if (!three) { rowH[3] = q[3] * u * z; row[3] = y -= rowH[3]; y -= 4 * u; }
        rowH[2] = q[2] * u * z; row[2] = y -= rowH[2];
        float foot3 = end;
        y -= gap;
        if (part > 0) y -= s + 4 * u;                                           // the well stays, even with nothing in it
        if (kind != NONE) strings = new Box(left, y + 4 * u, right - left, s);
        rowH[0] = q[0] * .92f * u * z; row[0] = y -= rowH[0];
        rowH[1] = q[1] * u * z; row[1] = y -= gap + rowH[1];
        trays = new Box[] {tier, new Box(left, row[1], right - left, rowH[1]), new Box(left, row[0], right - left, rowH[0] + (part > 0 ? 4 * u + s : 0)), new Box(left, row[2], right - left, foot3 - row[2])};
        if (foot) { footR = 25 * u; footX = (left + right - 84 * u) / 2; footY = Math.max(a - 2 * u + footR, (a + row[1] - 9 * u) / 2 - 2 * u); grilleL = left + 2; grilleR = right - 2; }
    }

    private void keys() {
        minus = at(0, 0, 1, 7); count = at(0, 1, 1, 7); plus = at(0, 2, 1, 7); down = at(0, 3, 1, 7); up = at(0, 4, 1, 7); edit = at(0, 5, 2, 7); editShort = at(0, 5, 1, 7); reset = at(0, 6, 1, 7);
        add = at(0, 0, 2, 7); octDown = at(0, 2, 1, 7); oct = at(0, 3, 1, 7); octUp = at(0, 4, 1, 7); twelve = at(0, 5, 2, 7);
        preset = at(1, 0, 3, 6); chroma = at(1, 3, 2, 6); gear = at(1, 5, 1, 6);
        mono = at(2, 0, 1, 6); poly = at(2, 1, 1, 6); both = at(2, 0, 2, 6); a4 = at(2, 2, 2, 6); first = at(2, 4, 1, 6); second = at(2, 5, 1, 6);
        if (three) { first = second = volume = null; guide = at(2, 4, foot ? 2 : 1, 6); tile = foot ? null : at(2, 5, 1, 6); return; }
        guide = at(3, 0, 2, 6); volume = at(3, 2, foot ? 4 : 3, 6); tile = foot ? null : at(3, 5, 1, 6);
    }

    /** How round a key is, or a string that looks like one, in dp: top left, top right, bottom right, bottom left. Of all that lie together only the outer corners are round. */
    float[] corners(Box b) {
        Box all = block(b);
        boolean l = b.l < all.l + 3 * u, r = b.r > all.r - 3 * u, t = b.t < all.t + 1, f = b.b > all.b - 1;
        return new float[] {l && t ? 13 : 5, r && t ? 13 : 5, r && f ? 13 : 5, l && f ? 13 : 5};
    }

    /** What lies together with it: on the device all in its well, elsewhere the strings or the row of keys. */
    private Box block(Box b) {
        if (handy) for (int i = 1; i < trays.length; i++) if (trays[i].t <= b.t && b.b < trays[i].b + 1 && (i != 2 || strings != null)) return trays[i];
        return strings != null && b.t < strings.b ? strings : new Box(left, b.t, right - left, b.h());
    }

    private Box at(int r, int from, int cells, int of) {
        float g = 4 * u, c = (right - left - (of - 1) * g) / of;
        return new Box(left + from * (c + g), row[r], cells * c + (cells - 1) * g, rowH[r]);
    }

    /** Fits strobe, note and numbers into the view. All of it is as large as the smaller side allows. */
    private void meter(Settings.Pro o) {
        float pad = handy ? 14 * u : 0, l = view.l + pad, r = view.r - pad, t = view.t + (handy ? 8 * u : 0), b = view.b - (handy ? 14 * u : 0), w = r - l, turn = o.angle / 360f;
        k = clamp(Math.min(w / 356, (b - t) / 300), .55f, 1.7f);
        cx = (l + r) / 2; readL = l; readR = r;
        headY = t + 13 * k;
        float y = t + 24 * k;
        if (o.scale != Settings.Pro.NO_SCALE) { scaleY = y + (o.thirds ? 22 : 12) * k; y = scaleY + 16 * k; }
        readY = b - 2 * k;
        double halfTurn = Math.PI * Math.min(1, turn);
        if (ring = o.angle >= 210) {                                          // the frequencies stand in the corners below it
            float tall = (float) (1 - Math.cos(halfTurn)), low = readY - 16 * k;
            radius = Math.min(w / 2, (low - y) / tall);
            boolean clear;
            do {                                                               // smaller until the outer ring and its number behind the end are clear
                top = y + (low - y - radius * tall) * .4f;
                clear = clear(halfTurn + 19 * k / (.93f * radius), .96f * radius);
                for (double a = halfTurn; a > 1.6 && clear; a -= .08) clear = clear(a, radius);
            } while (!clear && (radius -= k) > 20 * k);
            half = radius;
            band = radius * .487f;
            float in = radius - band, mid = top + radius;
            noteSize = in * 1.1f; noteY = mid + in * .13f; centsY = mid + in * .62f;
            return;
        }
        float room = readY - y, z = Math.min(room / 272, w / 356);            // of strobe, note and numbers
        band = 90.5f * z;
        float rest = Math.max(0, room - 272 * z);                             // a tall window spreads them, and the note grows
        noteSize = 148 * z + Math.min(40 * z, rest * .5f);
        top = y + rest * .3f;
        noteY = top + band + 27 * z + .7f * noteSize + rest * .28f;
        centsY = readY;
        half = w / 2 + (handy ? 6 * u : 4 * u);
        if (o.angle < 6) { half = w / 2; return; }
        radius = (float) (half / Math.sin(Math.min(halfTurn, Math.PI / 2)));
        float ends = readY - 46 * k - top;                                    // they stay above the numbers
        radius = Math.min(radius, (float) (ends / (1 - Math.cos(halfTurn))));
        if (o.angle > 100) {                                                  // the note must fit into the dome
            float in = radius - band;
            if (in < .62f * noteSize) { float c = in / (.62f * noteSize); if (c < 1) { band = radius * .45f; noteSize = Math.min(noteSize, (radius - band) / .62f); noteY = top + band + .16f * noteSize + .7f * noteSize; } }
        }
        half = Math.min(half, (float) (radius * Math.sin(Math.min(halfTurn, Math.PI / 2))));
    }

    /** Whether a point of the ring, so far from the top and from its middle, is clear of the frequencies in the corners: their words, and the broader numbers below; both as broad as they become in any language. */
    private boolean clear(double turn, float from) {
        float x = cx - (float) Math.sin(turn) * from - readL, y = readY - top - radius + (float) Math.cos(turn) * from;
        return x > 101 * k || y > (x > 78 * k ? 17 : 38) * k;
    }

    /** The place of string i, counted from the left and from the top. */
    Box string(int i, int n) {
        if (strings == null) return null;
        Box s = strings;
        float g = kind == HANG && !handy ? 0 : cols > 10 && kind == CELLS ? 2.5f * u : 4 * u;
        if (kind == TINES) {
            float c = s.w() / cols, high = (s.h() - g) / 2;
            int middle = n / 2;
            return new Box(s.l + i * c + g / 2, s.t + ((i - middle) % 2 == 0 ? high + g : 0), 2 * c - g, high);
        }
        float c = (s.w() - (cols - 1) * g) / cols, high = (s.h() - (rows - 1) * g) / rows;
        return new Box(s.l + (i % cols) * (c + g), s.t + (i / cols) * (high + g), c, high);
    }

    private static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }
}
