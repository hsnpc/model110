package com.model110.tuner;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;
import android.graphics.RectF;
import android.graphics.Shader;

/**
 * The picture of Basic: background, the meter or the clip with its screen, and the instrument.
 * What stands still is painted once into a bitmap; needle, strobe, note and lit keys are drawn anew for every picture. All measures are those of the concept art.
 */
final class Stage extends Board {
    private static final float TURN = 43.5f / 50, LCD_TURN = 45f / 50;             // degrees for a cent
    private static final float CX = 206;
    private static final int LCD_INK = 0xFF18211D, PICKED_EDGE = 0xFF5F35C9, TUNED_EDGE = 0xFF157A48, BRASS = 583;                      // BRASS: the rod from which the keys of the kalimba swing

    private final Tuner tuner;
    private final Settings set;
    private Theme theme = Theme.DARK;
    private Place place;
    private Tool tool;
    private Art art;
    private float offX, offY;                                                      // of the content in the window, in dp
    private Bitmap still;
    private String stillKey = "";
    private final Matrix toolAt = new Matrix();
    String flat = "", sharp = "", good = "", ready = "", hint = "", paused = "", pausedHint = "", toolName = "", notice = "";      // texts in the language of the app

    Stage(Context c, Tuner tuner) {
        super(c);
        this.tuner = tuner;
        set = tuner.set;
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
    }

    /** What the picture says, for a screen reader. */
    String words() {
        if (tuner.muted) return paused + ", " + pausedHint;
        if (tuner.poly) {
            StringBuilder s = new StringBuilder();
            boolean free = tuner.chromatic();
            for (int k = 0, n = free ? tones.count : tuner.preset.strings.length, i; k < n; k++) if (side(i = free ? tones.place[k] : k) < 2) s.append(s.length() > 0 ? ", " : "").append(free ? tuner.toneName(i).full() : tuner.name(tuner.midi(i)).toString()).append(' ').append(side(i) == 0 ? good : side(i) < 0 ? flat : sharp);
            return s.length() > 0 ? s.toString() : free && notice.isEmpty() ? waiting() + ". " + hint : waiting();
        }
        if (idle()) return shownShift() != 0 && notice.isEmpty() ? waiting() + ", " + ready : waiting();
        Notes.Name n = tuner.name(tuner.midi);
        return n + String.valueOf(n.octave) + ", " + (tuner.inTune ? good : tuner.shown < 0 ? flat : sharp);
    }

    void show(Theme theme, Place place, float offX, float offY) {
        this.theme = theme; this.place = place; this.offX = offX; this.offY = offY;
        tool = Tool.of(tuner.preset, set.look, theme.light);
        art = place.tool == null ? null : Art.load(getContext(), tool.art);
        if (art != null) {
            Place.Fit f = place.tool;
            toolAt.setValues(new float[] {f.s, 0, f.dx, 0, f.s, f.dy, 0, 0, 1});
        }
        invalidate();
    }

    /** Where the name of a string stands, or a key of the keyboard, in dp of the content; null where there is no room for the instrument. */
    float[] keyAt(int i) {
        if (art == null) return null;
        Art.Key k = art.keys.get(i);
        Place.Fit f = place.tool;
        if (tool.board) {                                                                  // a black key is hit a little beside it, too
            k.shape.computeBounds(bounds, true);
            float more = Notes.black(i) ? 5 : 0;
            return new float[] {f.x(bounds.centerX()), f.y(bounds.centerY() + more), (bounds.width() + 2 * more) * f.s, (bounds.height() + 2 * more) * f.s};
        }
        if (!tool.kalimba) return new float[] {f.x(k.x), f.y(k.y), 46 * f.s, 50 * f.s};
        k.shape.computeBounds(bounds, true);                                               // the whole key, up to its number
        return new float[] {f.x(k.x), f.y(bounds.centerY()), 21.2f * f.s, (bounds.height() + 6) * f.s};
    }

    /** The string whose lane of the poly graph is at this point of the window, or -1. */
    int laneAt(float x, float y) {
        if (!tuner.poly || place == null || tuner.chromatic()) return -1;
        int n = tuner.preset.strings.length;
        float s = place.meter.s, ax = (x / dp - offX - place.meter.dx) / s, ay = (y / dp - offY - place.meter.dy) / s, step = lane(n);
        int i = Math.round((ax - CX) / step + (n - 1) / 2f);
        return ay < 140 || ay > 412 || i < 0 || i >= n ? -1 : i;
    }

    private static float lane(int n) { return 61.33f * 6 / Math.max(6, n) * (n < 6 ? 1.2f : 1); }

    private boolean clip() { return set.look != Settings.SMART; }

    @Override protected void onDraw(Canvas c) {
        if (place == null) return;
        paintStill();
        c.drawBitmap(still, 0, 0, null);
        c.save();
        c.scale(dp, dp);
        c.translate(offX, offY);
        if (art != null && tool.board) board(c); else if (art != null) { strings(c); names(c); }
        c.translate(place.meter.dx, place.meter.dy);
        c.scale(place.meter.s, place.meter.s);
        if (!clip()) bare(c); else if (set.look == Settings.OLED) oled(c); else lcd(c);
        c.restore();
    }

    // ---- what stands still ----

    private void paintScene(Canvas c, int w, int h) {
        Place.Fit m = place.meter;
        float x = (offX + m.x(CX)) * dp, y = (offY + m.y(clip() && !place.wide ? 520 : 290)) * dp, s = Math.max(1, m.s) * dp;
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(0, h, theme.scene, 0, .55f, 1));
        c.drawRect(0, 0, w, h, p);
        p.setShader(Pen.glow(x, y, 235 * s, 255 * s, theme.halo));
        c.drawRect(0, 0, w, h, p);
        p.setShader(null);
    }

    private void paintStill() {
        int w = getWidth(), h = getHeight();
        Place.Fit f = place.tool, m = place.meter;
        String key = w + " " + h + " " + theme.light + set.look + (art == null ? "" : tool.art + f.s + " " + f.dx + " " + f.dy) + " " + m.s + " " + m.dx + " " + m.dy + place.bodyBottom + offX + offY;
        if (key.equals(stillKey)) return;
        stillKey = key;
        if (still == null || still.getWidth() != w || still.getHeight() != h) { still = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888); still.setHasAlpha(false); }
        Canvas c = new Canvas(still);
        paintScene(c, w, h);
        c.scale(dp, dp);
        c.translate(offX, offY);
        if (art != null) {
            c.save();
            c.concat(toolAt);
            art.draw(c, theme, "under");
            if (!tool.kalimba && !tool.board) {
                for (int i = 0; i < tuner.preset.strings.length; i++) string(c, i, 0x38000000, true);
                for (int i = 0; i < tuner.preset.strings.length; i++) string(c, i, art.strings.get(i).color, false);
                art.draw(c, theme, "caps");
            }
            c.restore();
        }
        if (clip()) body(c);
        if (art == null || !tool.kalimba) return;
        c.concat(toolAt);                                                                 // its keys reach over the clamp
        art.draw(c, theme, "tines", "rod");
    }

    private void string(Canvas c, int i, int color, boolean shade) {
        Art.Line l = art.strings.get(i);
        Paint p = pen.line(color, l.width);
        p.setStrokeCap(Paint.Cap.BUTT);
        c.save();
        if (shade) c.translate(1, 1.5f);
        c.drawPath(l.path, p);
        c.restore();
    }

    /** The body of the clip with its dark screen, the clamp below it. */
    private void body(Canvas c) {
        Place.Fit m = place.meter;
        RectF b = new RectF(Place.LEFT, Place.TOP, Place.RIGHT, place.bodyBottom);
        Path shape = Shapes.box(b, 34);
        c.save();
        c.translate(m.dx, m.dy);
        c.scale(m.s, m.s);
        Art.shadow(c, shape, 20, 9, .55f, theme);
        c.restore();
        float side = m.dx + m.s * b.right, high = m.dy + m.s * 198;
        boolean board = art != null && tool.board, cord = art != null && place.wide;      // beside the instrument the body hangs on a cord
        if (board) wire(c, side, high); else clamp(c, side, high, cord);
        c.save();
        c.translate(m.dx, m.dy);
        c.scale(m.s, m.s);
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(b.top, b.bottom, theme.body, 0, .1f, 1));
        c.drawPath(shape, p);
        p.setShader(Pen.glow(124, b.top, 300, 130, theme.sheen));
        c.drawPath(shape, p);
        edge(c, b, 34, 1.2f, theme.bodyEdge, 0, .05f, .5f, 1);
        RectF z = new RectF(28, b.top + 14, 384, b.bottom - 22), s = new RectF(31, b.top + 17, 381, b.bottom - 25);
        z.offset(0, 1);
        c.drawPath(Shapes.box(z, 21), pen.fill(theme.trayRim));
        z.offset(0, -1);
        p = pen.fill(0xFF000000);
        p.setShader(Pen.down(z.top, z.bottom, theme.bezel));
        c.drawPath(Shapes.box(z, 21), p);
        Path glass = Shapes.box(s, 18);
        if (set.look == Settings.OLED) c.drawPath(glass, pen.fill(0xFF030407));
        else {
            p.setShader(Pen.down(s.top, s.bottom, new int[] {0xFFD6DFD2, 0xFFC6D1C3, 0xFFB7C4B5}, 0, .6f, 1));
            c.drawPath(glass, p);
            p = pen.fill(0xFF000000);
            p.setShader(Pen.down(s.top, s.top + 16, new int[] {0x571A221D, 0x001A221D}));
            c.drawPath(glass, p);
            p.setShader(new LinearGradient(s.left, 0, s.right, 0, new int[] {0x291A221D, 0x001A221D, 0x001A221D, 0x291A221D}, new float[] {0, .05f, .95f, 1}, Shader.TileMode.CLAMP));
            c.drawPath(glass, p);
        }
        p.setShader(null);
        pen.text(c, "Tuner 110", CX, b.bottom - 8.400f, .5f, Pen.MEDIUM, 10, theme.label);
        c.restore();
        if (cord && !board) plug(c, side + 4.5f * m.s, high, 13 * m.s, 16 * m.s);
    }

    /** The clamp on the head of the instrument; in a wide window with a cord to the body beside it. */
    private void clamp(Canvas c, float side, float high, boolean cord) {
        Place.Fit m = place.meter, f = place.tool;
        Art clamp = Art.load(getContext(), theme.clamp);
        c.save();
        if (art != null) { c.concat(toolAt); c.scale(1 / tool.scale, 1 / tool.scale, CX, 856); c.translate(CX + (tool.clampX - CX) * tool.scale - CX, 0); }
        else { c.translate(m.dx, m.dy); c.scale(m.s, m.s); }
        if (cord) clamp.draw(c, theme, "grip", "collar"); else clamp.draw(c, theme);
        c.restore();
        if (cord) cord(c, f.dx + f.s * tool.clampX, f.dy + f.s * 856 - f.s / tool.scale * 435, side, high, f.s / tool.scale);
    }

    /** From the top of the clamp in a bow to the side of the body. */
    private void cord(Canvas c, float x, float y, float ex, float ey, float s) {
        float w = x - ex, y0 = y + 11 * s, h = ey - y0, up = Math.min(27 * s, y0 - 7);
        Path p = new Path();
        p.moveTo(x, y0);
        p.cubicTo(x, y0 - up, x - .13f * w, y0 - up * 1.2f, x - .26f * w, y0 - up * .9f);
        p.cubicTo(x - .43f * w, y0 - up * .43f, x - .46f * w, y0 + .39f * h, x - .59f * w, y0 + .72f * h);
        p.cubicTo(x - .69f * w, y0 + .96f * h, x - .81f * w, ey, ex, ey);
        cable(c, p, s);
        plug(c, x, y + 8 * s, 14.4f * s, 16.7f * s);
    }

    /** From the foot of the body to the back of the keyboard; where the keyboard lies beside it, from side to side. */
    private void wire(Canvas c, float side, float high) {
        Place.Fit m = place.meter, f = place.tool;
        boolean wide = place.wide;
        float s = m.s, x0 = wide ? side : m.x(CX), y0 = wide ? high : m.y(place.bodyBottom), x1 = f.x(wide ? Place.LEFT : 300), y1 = f.y(wide ? 160 : Place.BOARD_TOP), dx = wide ? (x1 - x0) * 1.7f : 0, dy = wide ? 0 : (y1 - y0) * .8f;
        Path p = new Path();
        p.moveTo(x0, y0);
        p.cubicTo(x0 + dx, y0 + dy, x1 - dx, y1 - dy, x1, y1);
        cable(c, p, s);
        plug(c, wide ? x1 - 2 * s : x1, wide ? y1 : y1 - 4 * s, (wide ? 9 : 14) * s, 13 * s);
        plug(c, wide ? x0 + 2 * s : x0, wide ? y0 : y0 + 2 * s, (wide ? 9 : 14) * s, 13 * s);
    }

    private void cable(Canvas c, Path p, float s) {
        c.drawPath(p, pen.line(theme.light ? 0xFF8C877D : 0xFF04070E, 6 * s));
        c.drawPath(p, pen.line(theme.light ? 0xFFC6C1B7 : 0xFF6F82AB, 4 * s));
        c.save();
        c.translate(-.6f * s, -s);
        c.drawPath(p, pen.line(theme.light ? 0xB3FFFFFF : 0xE6C9D6F2, 1.1f * s));
        c.restore();
    }

    private void plug(Canvas c, float x, float y, float w, float h) {
        RectF b = new RectF(x - w / 2, y - h / 2, x + w / 2, y + h / 2);
        c.drawRoundRect(b, w * .3f, w * .3f, pen.fill(theme.light ? 0xFFB9B4AA : 0xFF53648C));
        c.drawRoundRect(b, w * .3f, w * .3f, pen.line(theme.light ? 0xFF8C877D : 0xFF9DB0D6, .8f));
    }

    private void edge(Canvas c, RectF b, float r, float width, int[] colors, float... at) {
        RectF i = new RectF(b);
        i.inset(width / 2, width / 2);
        Paint p = pen.line(0xFF000000, width);
        p.setShader(Pen.down(i.top, i.bottom, colors, at));
        c.drawPath(Shapes.box(i, r - width / 2), p);
        p.setShader(null);
    }

    // ---- the instrument ----

    /** Side the string is off: -1 too low, 1 too high, 0 in tune, 2: nothing to say, 3: it sounds, but how high is not known. */
    private int side(int i) {
        if (tuner.muted || !tuner.listening) return 2;
        if (tuner.poly) return tuner.polySide(i);
        if (!tuner.heard || i != tuner.sel) return 2;
        return tuner.inTune ? 0 : tuner.shown < 0 ? -1 : 1;
    }

    private boolean picked(int i) { return tuner.picked() && !tuner.poly && i == tuner.sel; }

    /** Sounding strings and keys light up. */
    private void strings(Canvas c) {
        int n = tuner.preset.strings.length;
        boolean any = false;
        c.save();
        c.concat(toolAt);
        for (int i = 0; i < n; i++) {
            int side = side(i);
            boolean done = tool.kalimba && tuner.marked(i);                      // a peg shows it by itself, further below
            if (side == 2 && !picked(i) && !done) continue;
            any = true;
            if (side == 2 && !picked(i)) { c.drawPath(art.keys.get(i).shape, pen.line(TUNED_EDGE, 2.8f)); c.drawPath(art.keys.get(i).shape, pen.line(theme.good, 1.6f)); continue; }
            if (tool.kalimba) { tine(c, i, side); continue; }
            Art.Line l = art.strings.get(i);
            int tone = side == 2 ? theme.pick : side == 3 || side == 0 && !set.green ? theme.light ? 0xFF2F2D2A : 0xFFF1ECDD : tone(side);
            float w = l.width + .4f;
            pen.halo(c, l.path, tone, w, w + 9, .055);
            if (side != 2) swing(c, l, tone); else c.drawPath(l.path, pen.line(tone, w));
            if (side != 2) c.drawLine(l.at[0], l.at[1], l.at[2], l.at[3], pen.line(tone, w));
        }
        if (any) art.draw(c, theme, tool.kalimba ? "rod" : "caps");             // over the lit string or key; without one they are in the still picture
        for (int i = 0; i < n && !tool.kalimba; i++) {
            int side = side(i);
            Art.Key k = art.keys.get(i);
            if (side == -1 || side == 1) {
                pen.halo(c, k.shape, tone(side), 2, 17, .06);
                lit(c, k.shape, theme.toneKey(side));
            } else if (side == 0 && set.green || tuner.marked(i)) {
                if (side == 0) pen.halo(c, k.shape, theme.good, 2, 15, .05);
                c.drawPath(k.shape, pen.line(theme.good, 2.2f));
            }
            if (picked(i)) {
                c.save();
                c.scale(1.2f, 1.19f, k.x, k.y);
                c.drawPath(k.shape, pen.line(theme.pick, 2.7f));
                c.restore();
            }
        }
        c.restore();
    }

    private int tone(int side) { return theme.light ? theme.toneKey(side)[0] : theme.tone(side); }

    /** Beyond the nut a sounding string swings between two bows. */
    private void swing(Canvas c, Art.Line l, int tone) {
        float x0 = l.at[2], y0 = l.at[3], x1 = l.at[4], y1 = l.at[5], wide = 5.4f;
        path.rewind();
        path.moveTo(x0, y0);
        path.quadTo(x0 + (x1 - x0) * .4f + wide * 1.7f, y0 + (y1 - y0) * .4f, x1 + wide, y1);
        path.lineTo(x1 - wide, y1);
        path.quadTo(x0 + (x1 - x0) * .4f - wide * 1.7f, y0 + (y1 - y0) * .4f, x0, y0);
        c.drawPath(path, pen.fill(Theme.fade(tone, .26)));
        c.drawPath(path, pen.line(tone, 1.1f));
        c.drawLine(x0, y0, x1, y1, pen.line(Theme.fade(tone, .55), 1.8f));
    }

    private final RectF bounds = new RectF();

    /** A key of the kalimba. Too low: shorten the swinging part, push the front end in. Too high: from the back. */
    private void tine(Canvas c, int i, int side) {
        Art.Key k = art.keys.get(i);
        if (side >= 2 || side == 0 && !set.green) {
            if (picked(i)) ring(c, k.shape); else c.drawPath(k.shape, pen.line(0xFF2F2D2A, 2));
            return;
        }
        float tip = k.y + 35, x = k.x;
        path.rewind();
        path.moveTo(x - 6.2f, BRASS);
        path.cubicTo(x - 6.2f, BRASS + (tip - BRASS) * .41f, x - 11.5f, BRASS + (tip - BRASS) * .6f, x - 14.6f, tip - 12.5f);
        path.quadTo(x - 14.6f, tip, x, tip);
        path.quadTo(x + 14.6f, tip, x + 14.6f, tip - 12.5f);
        path.cubicTo(x + 11.5f, BRASS + (tip - BRASS) * .6f, x + 6.2f, BRASS + (tip - BRASS) * .41f, x + 6.2f, BRASS);
        path.close();
        int tone = side == 0 ? 0xFF7FE0A8 : side < 0 ? 0xFF86B8FF : 0xFFFFB85C;                       // on wood the bright ones in both themes
        pen.halo(c, path, tone, 1, 13, .05);
        c.drawPath(path, pen.fill(Theme.fade(tone, .36)));
        c.drawPath(path, pen.line(tone, 1.1f));
        lit(c, k.shape, theme.toneKey(side));
        if (picked(i)) ring(c, k.shape);
        if (side == 0) return;
        k.shape.computeBounds(bounds, true);
        float y = side < 0 ? tip + 16.5f : bounds.top - 13;
        bead(c, x, y, 8.8f, theme.toneKey(side));
        arrow(c, x, y + (side < 0 ? 2.6f : -2.6f), 4.2f, side, theme.toneInk(side));
    }

    /** Around a key of the kalimba chosen by hand: violet between dark edges, to be seen on steel and on wood. */
    private void ring(Canvas c, Path key) {
        key.computeBounds(bounds, true);
        c.save();
        c.scale(1 + 2.4f / bounds.width(), 1 + 2.4f / bounds.height(), bounds.centerX(), bounds.centerY());       // a little outside, to leave the key to its name
        pen.halo(c, key, theme.pick, 2, 11, .06);
        c.drawPath(key, pen.line(PICKED_EDGE, 4.2f));
        c.drawPath(key, pen.line(theme.pick, 2.6f));
        c.restore();
    }

    /** The twelve keys of the keyboard. What sounds lights up under its lamp; in Poly, where one name may sound in several octaves, each tone has a ball of its own there. Around the one held by hand there is a ring. */
    private void board(Canvas c) {
        boolean every = tuner.everyTone();
        c.save();
        c.concat(toolAt);
        for (int pc = 0; pc < 12; pc++) {
            Art.Key k = art.keys.get(pc);
            int m = tuner.note(pc), n = every ? tuner.tonesOf(pc, alike) : 0, side = n > 0 ? 3 : every || idle() || m != tuner.midi ? 2 : side();
            boolean black = Notes.black(pc), held = tuner.picked() && m == tuner.midi, lit = side < 2 && (side != 0 || set.green), out = m < 0;      // out: such a high note there is none
            if (lit) press(c, k.shape, black, theme.toneKey(side)); else if (n > 0 && !black) press(c, k.shape, false, new int[] {0xFFE4E0D6, 0xFFD6D1C4});
            if (out) c.drawPath(k.shape, pen.fill(Theme.fade(theme.body[1], black ? .5 : .62)));
            if (held) hold(c, k.shape, black);
            if (side != 2 || held) {
                Path lamp = art.strings.get(pc).path;
                int glow = lit ? Theme.DARK.tone(side) : side != 2 ? 0xFFF1ECDD : Theme.DARK.pick;
                pen.halo(c, lamp, glow, 1, 9, .07);
                c.drawPath(lamp, pen.fill(glow));
            }
            int ink = lit ? theme.toneInk(side) : Theme.fade(black ? 0xFFEDE8DC : 0xFF4A4740, out ? .45 : 1);
            float y = k.y - (black ? 16 : 19);
            if (lit && side != 0) arrow(c, k.x, y - side * 2.6f, 5, side, ink); else if (lit) tick(c, k.x, y, ink, 2.1f);
            float low = low(k, n), step = step(k, n), r = Math.min(black ? 10.4f : 11.4f, .54f * step);
            for (int j = 0; j < n; j++) { int i = alike[j], s = side(i); octave(c, k.ballX, low - j * step, r, tuner.toneName(i).octave, s, s == 3 || s == 0 && !set.green, theme); }
            if (low > k.y) continue;
            Notes.Name name = tuner.name((tuner.octave() + 1) * 12 + pc);
            float size = black ? 13 : set.naming == Notes.SOLFEGE ? 16 : 18, oct = !set.octaves || every ? 0 : black ? 8 : 11, fit = black ? Math.min(1, 21 / pen.width(name, Pen.MEDIUM, size, oct)) : 1;
            pen.name(c, name, k.x, k.y + 4, Pen.MEDIUM, size * fit, ink, oct * fit, ink);
        }
        c.restore();
    }

    /** Height of the lowest ball on a key: above the name. More than two have room on a black key only if they cover it. */
    private static float low(Art.Key k, int n) { return n > 2 && k.ballY < 124 ? 124 : k.ballY; }
    /** From one ball on a key to the next one above it; all of them below the strip with the lamps. */
    private static float step(Art.Key k, int n) { return apart(n, 23.5f, low(k, n) - 77); }

    /** The tone of this name whose ball is nearest to a height in the window, of those that sound; -1: none does. */
    int toneAt(int pc, float y) {
        int n = tuner.tonesOf(pc, alike);
        Art.Key k = art.keys.get(pc);
        return n == 0 ? -1 : tuner.toneMidi[alike[nearest(low(k, n) - (y / dp - offY - place.tool.dy) / place.tool.s, n, step(k, n))]];
    }

    /** Light in a key: on a white one its front and the shadows of the black ones stay to be seen. */
    private void press(Canvas c, Path key, boolean black, int[] colors) {
        key.computeBounds(bounds, true);
        Paint p = pen.fill(0xFF000000);
        p.setShader(black ? Pen.down(bounds.top, bounds.bottom, new int[] {Theme.mix(0xFF000000, colors[0], .5), colors[0], colors[1]}, 0, .2f, 1) : Pen.down(bounds.top, bounds.bottom, colors));
        if (!black) p.setXfermode(new PorterDuffXfermode(PorterDuff.Mode.MULTIPLY));
        c.drawPath(key, p);
        p.setXfermode(null);
        p.setShader(null);
    }

    /** Violet with a dark edge around the key held by hand: within a white one, on the rim of a black one. */
    private void hold(Canvas c, Path key, boolean black) {
        if (black) { ring(c, key); return; }
        c.save();
        c.clipPath(key);
        c.drawPath(key, pen.line(PICKED_EDGE, 8));
        c.drawPath(key, pen.line(theme.light ? theme.pick : 0xFF9A72FF, 5.6f));
        c.restore();
    }

    /** Names on the keys. */
    private void names(Canvas c) {
        Place.Fit f = place.tool;
        for (int i = 0; i < tuner.preset.strings.length; i++) {
            Art.Key k = art.keys.get(i);
            Notes.Name n = tuner.name(tuner.midi(i));
            int side = side(i), by = tuner.shift(i), ink = side == -1 || side == 1 ? theme.toneInk(side) : Theme.movedLetter(by);
            boolean long3 = n.base.length() > 2, sol = set.naming == Notes.SOLFEGE;
            if (tool.kalimba) {
                boolean lit = side < 2 && (side != 0 || set.green);
                ink = lit ? theme.toneInk(side) : Theme.movedLetter(by);
                int quiet = lit ? ink : 0xFF565B63;
                float size = sol ? long3 ? 9.6f : 11.5f : 14.6f;
                float room = picked(i) ? 14.4f : 15.6f;
                size *= Math.min(1, room / pen.width(n.toString(), Pen.BOLD, size));                        // inside the key, sign included
                if (by != 0) {
                    at(c, f, k.x, k.y - 6);
                    pen.text(c, signed(by), 0, 4.2f, .5f, Pen.BOLD, 12 * Math.min(1, room / pen.width(signed(by), Pen.BOLD, 12)), ink);
                    c.restore();
                }
                if (set.octaves) {
                    label(c, f, k.x, k.y + 10.3f, n, size, ink);
                    at(c, f, k.x, k.y + 24.5f);
                    pen.text(c, String.valueOf(n.octave), 0, 3.3f, .5f, Pen.MEDIUM, 9.4f, quiet);
                    c.restore();
                } else label(c, f, k.x, k.y + 17.3f, n, size, ink);
                if (set.numbers) {
                    at(c, f, k.x, 508);
                    String num = String.valueOf(tuner.preset.strings[i].num);
                    pen.text(c, num, 0, 3.4f, .5f, Pen.BOLD, 9.8f * Math.min(1, (picked(i) ? 9.8f : 11) / pen.width(num, Pen.BOLD, 9.8f)), lit ? ink : 0xFF3A3E45);
                    c.restore();
                }
                continue;
            }
            boolean done = side == 0 && set.green || side >= 2 && tuner.marked(i), up = done || side == -1 || side == 1;
            float size = (sol ? 18.5f : 22) * (set.octaves ? .84f : 1), most = tuner.preset.id.equals(Preset.ELECTRIC) ? 33 : 37;
            size *= Math.min(1, most / pen.width(n, Pen.BOLD, size, set.octaves ? size * .62f : 0));
            at(c, f, k.x, k.y);
            pen.name(c, n, 0, up ? 3.1f : size * .35f, Pen.BOLD, size, ink, set.octaves ? size * .62f : 0, up && !done ? ink : 0xFF565B63);
            if (done) tick(c, 0, 11.5f, 0xFF157A48, 2.1f);
            else if (up) arrow(c, 0, side < 0 ? 13.6f : 8.2f, 4.6f, side, ink);
            if (set.numbers) {
                float nx = k.x < CX ? -35 : 35;                                                           // the number stands outside the key
                pen.text(c, String.valueOf(tuner.preset.strings[i].num), nx, 4.5f, .5f, Pen.MEDIUM, 13, side != 2 || picked(i) ? theme.ink : theme.faint);
            }
            if (by != 0) moved(c, k.x > CX ? 20 : -20, -22, by, 12.5f, theme);                 // at the outer corner of the key
            c.restore();
        }
    }

    /** On the LCD the plate is only an outline. */
    private void movedOnLcd(Canvas c, float x, float y, int by, float size) {
        String s = signed(by);
        float w = pen.width(s, Pen.BOLD, size) + size * .85f, h = size * 1.42f;
        c.drawRoundRect(pen.box(x - w / 2, y - h / 2, x + w / 2, y + h / 2), h / 2, h / 2, pen.line(Theme.fade(LCD_INK, .9), 1.5f));
        pen.text(c, s, x, y + size * .355f, .5f, Pen.BOLD, size, Theme.fade(LCD_INK, .92));
    }

    /** The shift of the string whose note is shown. */
    private int shownShift() { return tuner.chromatic() || tuner.poly ? 0 : tuner.shift(tuner.sel); }

    private void at(Canvas c, Place.Fit f, float x, float y) { c.save(); c.translate(f.x(x), f.y(y)); c.scale(f.s, f.s); }

    private void label(Canvas c, Place.Fit f, float x, float y, Notes.Name n, float size, int ink) {
        at(c, f, x, y);
        pen.name(c, n, 0, 5.2f, Pen.BOLD, size, ink, 0, 0);
        c.restore();
    }

    // ---- the meter ----

    private boolean idle() { return !tuner.listening || !tuner.heard || tuner.muted; }

    /** Without a sound the last note stays only as a faint reminder; picked by hand it is the goal and stays bright. */
    private double bright() {
        if (tuner.muted) return .3;
        return !idle() || tuner.picked() ? 1 : .34 + .66 * Math.max(0, Math.min(1, (tuner.glow - Tuner.SHOWN_IDLE) / .34));
    }

    private int side() { return tuner.inTune ? 0 : tuner.shown < 0 ? -1 : 1; }

    private void bare(Canvas c) {
        if (tuner.poly) { float up = tuner.chromatic() ? 5 : 0; poly(c, 157, 381 - up, 269 - up / 2, 2.06f, 405 - up, 149, theme.ink, theme.faint, false); return; }      // larger names stand a little higher
        double dim = tuner.muted ? .4 : 1;
        int tone = theme.light ? theme.toneKey(side())[0] : theme.tone(side());
        if (set.showsStrobe()) strobe(c, CX, 402, new float[] {250, 226, 220.5f, 200.5f}, 43.5f, theme.light);
        else {
            Paint p = pen.line(Theme.fade(theme.ink, .32 * dim), 1);
            for (float a = -47.5f; a < 50; a += 2.5f) if (a % 10 != 0) spoke(c, CX, 402, a * TURN, 235, 243, p);
            p = pen.line(Theme.fade(theme.ink, .78 * dim), 1.8f);
            for (int a = -50; a <= 50; a += 10) if (a != 0) spoke(c, CX, 402, a * TURN, 229, 244, p);
            double at = set.snap ? tuner.needle : Math.max(-50, Math.min(50, tuner.shown));
            if (!idle()) {
                if (tuner.inTune) { path.rewind(); path.moveTo(CX, 160); path.lineTo(CX, 202); pen.halo(c, path, tone, 2, 29, .075); }
                else trail(c, (float) at * TURN, tone);
            }
            c.drawLine(CX, 177, CX, 153, pen.line(Theme.fade(theme.ink, dim), 2.6f));
            if (!idle() || set.idleNeedle && !tuner.muted) needle(c, CX, 402, (float) at * TURN, 156, 251, .5f, 1.9f + .7f * (float) tuner.pull, idle() ? Theme.fade(theme.faint, .8) : tone);
        }
        note(c, 350, 136, 300, theme.note, theme.faint);
        if (!idle()) pen.text(c, word(), CX, 391, .5f, Pen.MEDIUM, 18.5f, theme.tone(side())); else if (!tuner.muted) waiting(c, 391, theme);
        pausedText(c, 300, theme.ink, theme.faint);
    }

    private void pausedText(Canvas c, float y, int ink, int faint) {
        if (!tuner.muted) return;
        Paint p = pen.line(faint, 7);
        c.drawLine(CX - 10, y - 38, CX - 10, y + 6, p);
        c.drawLine(CX + 10, y - 38, CX + 10, y + 6, p);
        pen.text(c, paused, CX, y + 48, .5f, Pen.BOLD, 20, ink);
        pen.text(c, pausedHint, CX, y + 72, .5f, Pen.MEDIUM, 13.5f, faint);
    }

    /** Without a sound: ready for one, or what stands in the way. */
    private String waiting() { return !notice.isEmpty() ? notice : shownShift() == 0 ? ready : usual() + " → " + full(tuner.midi(tuner.sel)); }
    private String usual() { return full(tuner.preset.strings[tuner.sel].midi); }
    private String full(int midi) { Notes.Name n = tuner.name(midi); return n.toString() + n.octave; }

    private void waiting(Canvas c, float y, Theme t) {
        boolean told = notice.isEmpty() && shownShift() != 0;
        pen.text(c, waiting(), CX, y, .5f, Pen.MEDIUM, told ? 17 : 14, told ? t.movedText(shownShift()) : t == theme ? theme.faint : 0xFF9AA6BD);
    }

    /** What is written under the note. */
    private String word() {
        if (set.showsStrobe()) { double v = Math.abs(tuner.shown) < .05 ? 0 : tuner.shown; return (v > 0 ? "+" : v < 0 ? "−" : "") + String.format(java.util.Locale.ROOT, "%.1f¢", Math.abs(v)); }
        return tuner.inTune ? good : tuner.shown < 0 ? flat : sharp;
    }

    /** The big letter in the middle, octave behind it, number of the string in a ring before it. */
    private void note(Canvas c, float y, float size, float room, int ink, int faint) {
        if (tuner.muted) return;
        Notes.Name n = tuner.name(tuner.midi);
        double b = bright();
        boolean number = set.numbers && !tuner.chromatic();
        float small = size * .235f, whole = pen.bigWidth(n, size) + small * .8f + (number ? size * .3f : 0), k = Math.min(1, room / whole);
        size *= k;
        small *= k;
        float w = pen.bigWidth(n, size), x = CX - w / 2 - (n.base.length() > 1 ? small * .25f : 0);
        float end = pen.big(c, n, x, y, size, Theme.fade(ink, b));
        if (shownShift() != 0) moved(c, end + size * .035f + small * .75f + 24, y - small * .34f, shownShift(), 15, theme);
        pen.text(c, String.valueOf(n.octave), end + size * .035f, y, 0, Pen.LIGHT, small, Theme.fade(faint, b));
        if (!number) return;
        int tone = idle() ? faint : theme.tone(side());
        if (set.look == Settings.OLED) tone = idle() ? faint : Theme.DARK.tone(side());
        float r = Math.max(9.5f, size * .08f), rx = x - size * .02f - r, ry = y - size * .7f + r;
        boolean oled = set.look == Settings.OLED;
        if (set.showsStrobe()) ry = beside(ry, y - r * 1.2f, CX - rx, oled ? 404 : 402, (oled ? 173 : 200.5f) - r - 4);
        pen.ring(c, rx, ry, r, Theme.fade(tone, b), 1.5f);
        pen.text(c, String.valueOf(tuner.preset.strings[tuner.sel].num), rx, ry + r * .43f, .5f, Pen.MEDIUM, r * 1.24f, Theme.fade(tone, b));
    }

    private void needle(Canvas c, float x, float y, float degrees, float in, float out, float thin, float thick, int color) {
        c.save();
        c.rotate(degrees, x, y);
        path.rewind();
        path.moveTo(x - thin, y - in);
        path.lineTo(x - thick, y - out);
        path.arcTo(new RectF(x - thick, y - out - thick, x + thick, y - out + thick), 180, 180, false);
        path.lineTo(x + thin, y - in);
        path.close();
        c.drawPath(path, pen.fill(color));
        c.restore();
    }

    /** The way from the middle to the needle, stronger towards the needle. */
    private void trail(Canvas c, float degrees, int tone) {
        if (Math.abs(degrees) < .3f) return;
        float end = CX + 244 * (float) Math.sin(Math.toRadians(degrees));
        Paint p = pen.line(0xFF000000, 15);
        p.setStrokeCap(Paint.Cap.BUTT);
        p.setShader(new LinearGradient(CX, 0, end, 0, new int[] {Theme.fade(tone, .04), Theme.fade(tone, .3), Theme.fade(tone, .82)}, new float[] {0, .55f, 1}, Shader.TileMode.CLAMP));
        c.drawArc(pen.box(CX - 236.5f, 402 - 236.5f, CX + 236.5f, 402 + 236.5f), -90 + Math.min(0, degrees), Math.abs(degrees), false, p);
        p.setShader(null);
    }

    /** Two rows of bars, for the first and the second harmonic, that run along with the beat between the string and its goal. */
    private void strobe(Canvas c, float x, float y, float[] r, float half, boolean light) {
        int[] row = (light ? ON_LIGHT : ON_DARK)[idle() ? 3 : side() + 1];
        for (int k = 0; k < 2; k++) {
            float out = r[2 * k], in = r[2 * k + 1], mid = (out + in) / 2, step = (float) Math.toDegrees((k == 0 ? 30 : 22) / mid);
            c.drawArc(pen.box(x - in + 1, y - in + 1, x + in - 1, y + in - 1), -90 - half, half * 2, false, pen.line(Theme.fade(theme.light && set.look == Settings.SMART ? 0xFF242321 : 0xFFC9D6F2, .16), .7f));
            ring(c, x, y, in, out, step, tuner.bars[k], half, Theme.fade(row[k], strength(tuner, k)));
        }
    }

    /** All strings at once, or without an instrument all tones that sound: a ball on each, up when it is too high; a line for every ten cents. */
    private void poly(Canvas c, float top, float bottom, float zero, float perCent, float nameY, float hintY, int ink, int faint, boolean glass) {
        boolean free = tuner.chromatic();
        float step = free ? tones.put(tuner, CX, glass ? 324 : 346, 66) : lane(tuner.preset.strings.length);
        int n = free ? tones.count : tuner.preset.strings.length;
        boolean silent = free && n == 0;
        float x0 = CX - step * (n - 1) / 2, big = free ? fit(tuner, Math.min(25, step * .4f), step) : 0;
        if (silent && !tuner.muted) nothing(c, CX, zero - 14, 1, glass ? 300 : 346, notice.isEmpty() ? ready : notice, notice.isEmpty() ? hint : "", ink, faint);
        else if (hintY > 0 && !free) pen.text(c, notice.isEmpty() ? hint : notice, CX, hintY, .5f, Pen.MEDIUM, 12.5f, faint);
        Paint p = pen.line(Theme.fade(ink, .13), 1);
        for (int k = -5; k <= 5 && !silent; k++) { float y = zero + k * 10 * perCent; if (k != 0 && y > top && y < bottom) c.drawLine(glass ? 48 : 35.7f, y, glass ? 364 : 376.3f, y, p); }
        if (!silent) c.drawLine(glass ? 44 : 29.7f, zero, glass ? 368 : 382.3f, zero, pen.line(Theme.fade(ink, .85), 1.8f));
        for (int k = 0; k < n; k++) {
            int i = free ? tones.place[k] : k;
            float x = free ? tones.x(i) : x0 + step * k, w = glass || free ? 1.4f : 3.4f - 2.2f * k / Math.max(1, n - 1);
            Art.Line l = free || art == null || tool.kalimba ? null : art.strings.get(i);
            c.drawLine(x, top, x, bottom, pen.line(glass || l == null ? Theme.fade(ink, .35) : l.color == 0xFFC79A62 ? l.color : theme.light ? 0xFF8E8A82 : 0xFFC9CDD2, w));      // wound strings keep their bronze
            int side = side(i), st = tuner.polyStatus[i];
            if (!tuner.muted && tuner.listening && st != Frame.MISSING) {
                float y = Math.max(top + 12, Math.min(bottom - 12, zero - (float) tuner.polyCents[i] * perCent));
                Theme t = glass ? Theme.DARK : theme;
                if (side == 3) c.drawLine(x, top, x, bottom, pen.line(Theme.fade(ink, .8), w + 1.6f));              // it sounds; that is all there is to say
                else if (st == Frame.AMBIGUOUS) pen.ring(c, x, y, 8, set.look == Settings.LCD ? LCD_INK : t.tone(side), 3);     // one of several strings with this note
                else if (set.look == Settings.LCD) {
                    c.drawCircle(x, y, 11.5f, pen.fill(LCD_INK));
                    if (side == 0) tick(c, x, y + .4f, 0xFFC6D1C3, 2); else arrow(c, x, y - side * 2.9f, 5, side, 0xFFC6D1C3);
                } else ball(c, x, y, zero, side, t, false);
            }
            if (free) { heard(c, x, nameY, tuner.toneName(i), big, ink, faint); continue; }
            Notes.Name m = tuner.name(tuner.midi(i));
            float size = m.base.length() > 2 ? 16 : 19;
            if (set.numbers) pen.text(c, String.valueOf(tuner.preset.strings[i].num), x - pen.width(m, Pen.MEDIUM, size, set.octaves ? 11 : 0) / 2 - 4, nameY, 1, Pen.MEDIUM, 11.5f, faint);
            pen.name(c, m, x, nameY, Pen.MEDIUM, size, tuner.shift(i) == 0 || set.look == Settings.LCD ? ink : (glass ? Theme.DARK : theme).movedText(tuner.shift(i)), set.octaves ? 11 : 0, faint);
        }
        if (tuner.muted) pausedText(c, zero, ink, faint);
    }

    /** The same on the screen of the clip. */
    private void behindGlass(Canvas c, float tall, int ink, int faint) { poly(c, 194, 338 + tall, 266 + tall / 2, 1.36f * (1 + tall / 144), 363 + tall, 0, ink, faint, true); }

    // ---- the OLED screen ----

    private void head(Canvas c, int ink) {
        float y = 180;
        pen.text(c, "440 Hz", 47, y, 0, Pen.MEDIUM, 13, ink);
        pen.text(c, toolName, 365, y, 1, Pen.MEDIUM, 13, ink);
    }

    private void oled(Canvas c) {
        float tall = place.bodyBottom - Place.FOOT;                                                       // in a wide window it is taller
        head(c, 0xFF9AA6BD);
        if (tuner.poly) { behindGlass(c, tall, 0xFFF1ECDD, 0xFF9AA6BD); return; }
        float cy = 404;
        Theme t = Theme.DARK;
        int side = side(), tone = t.tone(side);
        boolean idle = idle();
        double off = idle ? 0 : Math.max(-50, Math.min(50, tuner.shown));
        if (set.showsStrobe()) strobe(c, CX, cy, new float[] {216, 195, 190, 173}, 46.5f, false);
        else {
            for (int i = 1; i <= 12; i++) for (int s = -1; s <= 1; s += 2) {
                double lit = off * s <= 0 || tuner.inTune ? 0 : Math.max(0, Math.min(1, off * s / 50 * 12 - i + 1));
                int base = s < 0 ? Theme.mix(0xFFB4D2FF, 0xFF5B9BFF, i / 12.) : Theme.mix(0xFFFFD59B, 0xFFFF7223, i / 12.);
                float a = 2.27f + 3.737f * (i - 1);
                bar(c, CX, cy, 186, 207, s > 0 ? a : -a - 3.03f, 3.03f, lit > 0 ? Theme.mix(0x1FC9D6F2, Theme.fade(base, .33 + .67 * i / 12), lit) : 0x1FC9D6F2);
            }
            boolean hit = !idle && tuner.inTune;
            if (hit) { path.rewind(); path.moveTo(CX, cy - 211); path.lineTo(CX, cy - 182); pen.halo(c, path, tone, 6, 30, .07); }
            Paint p = pen.line(hit ? tone : 0xD9F1ECDD, 7);
            p.setStrokeCap(Paint.Cap.BUTT);
            c.drawLine(CX, cy - 211, CX, cy - 182, p);
            double at = set.snap ? tuner.needle : Math.max(-50, Math.min(50, tuner.shown));
            if (!idle && !(hit && set.snap) || idle && set.idleNeedle && !tuner.muted) spoke(c, CX, cy, (float) at * 46.4f / 50, 176, 213, pen.line(idle ? 0xFF9AA6BD : 0xFFF6F1E3, 3));
        }
        float y = 332 + tall * .62f, size = 112 + tall * .28f;
        note(c, y, size, 280, 0xFFF6F1E3, 0xFF9AA6BD);
        if (!idle) pen.text(c, word(), CX, place.bodyBottom - 44, .5f, Pen.MEDIUM, 18.5f, tone); else if (!tuner.muted) waiting(c, place.bodyBottom - 44, Theme.DARK);
        pausedText(c, y - 40, 0xFFF1ECDD, 0xFF9AA6BD);
    }

    // ---- the LCD ----

    private void lcd(Canvas c) {
        float tall = place.bodyBottom - Place.FOOT, cy = 399;
        head(c, Theme.fade(LCD_INK, .9));
        if (tuner.poly) { behindGlass(c, tall, LCD_INK, Theme.fade(LCD_INK, .6)); return; }
        boolean idle = idle();
        Paint p = pen.line(Theme.fade(LCD_INK, .9), 1.5f);
        p.setStrokeCap(Paint.Cap.BUTT);
        c.drawArc(pen.box(CX - 206, cy - 206, CX + 206, cy + 206), -135, 90, false, p);
        for (int a = -50; a <= 50; a += 5) {
            p.setStrokeWidth(a % 10 == 0 ? 1.7f : 1.1f);
            spoke(c, CX, cy, a * LCD_TURN, a == 0 ? 191 : a % 10 == 0 ? 195.5f : 199.5f, 206, p);
        }
        p = pen.line(Theme.fade(LCD_INK, .07), 2);
        p.setStrokeCap(Paint.Cap.BUTT);
        for (int a = -50; a <= 50; a += 2) spoke(c, CX, cy, a * LCD_TURN, 152, 189, p);
        int ink = Theme.fade(LCD_INK, .9);
        pen.text(c, "0", CX, cy - 212, .5f, Pen.MEDIUM, 12.5f, ink);
        pen.text(c, "−50", 52, cy - 151.7f, .5f, Pen.MEDIUM, 12.5f, ink);
        pen.text(c, "+50", 360, cy - 151.7f, .5f, Pen.MEDIUM, 12.5f, ink);
        if (!idle || set.idleNeedle && !tuner.muted) {
            float a = (float) (set.snap ? tuner.needle : Math.max(-50, Math.min(50, tuner.shown))) * LCD_TURN, thick = 2.3f + .8f * (float) tuner.pull;
            c.save(); c.translate(1.3f, 2); needle(c, CX, cy, a, 146, 204, 1, thick, Theme.fade(LCD_INK, .12)); c.restore();
            needle(c, CX, cy, a, 146, 204, 1, thick, Theme.fade(LCD_INK, .92));
        }
        double b = bright();
        float h = (set.naming == Notes.SOLFEGE ? 73 : 76) + tall * .41f, y = 302 + tall * .48f;
        if (tuner.muted) pausedText(c, y, LCD_INK, Theme.fade(LCD_INK, .7));
        else {
            c.save(); c.translate(1.3f, 2); segments(c, y, h, Theme.fade(LCD_INK, .12 * b), 0); c.restore();
            segments(c, y, h, Theme.fade(LCD_INK, .92 * b), Theme.fade(LCD_INK, .07));
            if (shownShift() != 0) movedOnLcd(c, 354, y + h * .3f, shownShift(), 14);
        }
        float foot = place.bodyBottom - 42;
        if (!notice.isEmpty()) { pen.text(c, notice, CX, foot, .5f, Pen.MEDIUM, 14, ink); return; }
        if (idle && !tuner.muted && shownShift() != 0) { pen.text(c, waiting(), CX, foot, .5f, Pen.MEDIUM, 17, ink); return; }
        int now = idle ? 2 : side();
        row(c, now == -1, flat, 97.7f, foot, -1); row(c, now == 0, good, CX, foot, 0); row(c, now == 1, sharp, 307.4f, foot, 1);
    }

    private void row(Canvas c, boolean lit, String s, float x, float y, int side) {
        int ink = Theme.fade(LCD_INK, lit ? .92 : .17);
        pen.text(c, s, x, y, .5f, Pen.MEDIUM, 14, ink);
        if (side == 0) return;
        float w = pen.width(s, Pen.MEDIUM, 14) / 2 + 8, tip = x + side * (w + 8.6f), base = x + side * w;
        path.rewind();
        path.moveTo(tip, y - 4.9f); path.lineTo(base, y - 10.1f); path.lineTo(base, y + .3f); path.close();
        c.drawPath(path, pen.fill(ink));
    }

    private void segments(Canvas c, float y, float h, int on, int off) {
        Notes.Name n = tuner.name(tuner.midi);
        Lcd g = new Lcd(c, on, off);
        boolean number = set.numbers && !tuner.chromatic();
        if (set.naming == Notes.SOLFEGE) g.syllable(n.base, CX - h * (number ? .04f : .16f), y, h); else g.letter(n.base.charAt(0), CX - h * (number ? .06f : .14f), y, h);
        int num = number ? tuner.preset.strings[tuner.sel].num : 0;
        if (number) g.digit(num, g.left - h * .36f, y + h * .18f, h * .56f);
        if (num > 9) new Lcd(c, on, 0).digit(num / 10, g.left - h * .74f, y + h * .18f, h * .56f);         // only ever 1: its other segments would lie on the frame
        float x = g.right + h * .13f, z = set.naming == Notes.SOLFEGE ? .82f : 1;
        boolean sharps = set.signs != Notes.FLATS, flats = set.signs != Notes.SHARPS;                       // a sign that is never used is not printed on the glass
        if (sharps) g.sharp(n.sign.equals("♯"), x, g.top - h * .03f, h * .54f * z);
        if (flats) g.flat(n.sign.equals("♭"), sharps ? x + h * .42f * z : x, g.top - h * .05f, h * .61f * z);
        g.digit(n.octave, x + h * .25f, g.bottom + h * .11f - h * .23f, h * .46f);
    }
}
