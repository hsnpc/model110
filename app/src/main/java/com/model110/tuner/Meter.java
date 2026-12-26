package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;

/** The meter of Pro: four rings of a strobe, one for each harmonic, the note, and the numbers. Drawn anew for every picture; it covers no more than its own part of the window. */
final class Meter extends Board {
    private static final float[][] BAND = {{24, 30}, {20, 22.5f}, {16.5f, 17}, {13.5f, 13}};      // each harmonic: height, and way from bar to bar
    private static final float GAP = 5.5f;
    /** Rows of flat, in tune, sharp, silent and neither; the third harmonic keeps a tone of its own. */
    private static final int[][] DARK = {{0xFFB3D2FF, 0xFF93BEFB, 0xFFC6A8FF, 0xFF6BA2F5}, {0xFFB4F4CE, 0xFF93EBB7, 0xFFD9EC8C, 0xFF5BCB8B}, {0xFFFFCB87, 0xFFFFB962, 0xFFF3E07C, 0xFFF2953D}, {0xFF6C7890, 0xFF5E6A83, 0xFF6E6A7C, 0xFF525E77}, {0xFFF1ECDD, 0xFFDDD7C7, 0xFFCFC9DE, 0xFFBDB7A9}};
    private static final int[][] LIGHT = {{0xFF2459B0, 0xFF3269C2, 0xFF7A4FC4, 0xFF5B8FE0}, {0xFF167546, 0xFF23905A, 0xFF8A9A12, 0xFF4FB581}, {0xFFD45F00, 0xFFDC6E0C, 0xFFC99700, 0xFFEA903C}, {0xFF8F97A3, 0xFF9AA2AD, 0xFFA79FAE, 0xFFA8AFB9}, {0xFF33312E, 0xFF4B4945, 0xFF5F586F, 0xFF75726C}};

    private final ProTuner tuner;
    private final Settings set;
    private Theme theme = Theme.DARK;
    private ProPlace place;
    private float offX, offY;                                                      // of the content in this view, in dp
    private Shader bloom;
    private int bloomOf;
    private final Path mic = Shapes.path(Shapes.MIC), plug = Shapes.path(Shapes.PLUG), warn = Shapes.path(Shapes.WARN);
    String flat = "", sharp = "", good = "", ready = "", hint = "", paused = "", pausedHint = "", target = "", measured = "", low = "", lowHint = "", notice = "", keys = "", sounds = "";

    Meter(Context c, ProTuner tuner) { super(c); this.tuner = tuner; set = tuner.set; setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES); }

    void show(Theme theme, ProPlace place, float offX, float offY) { this.theme = theme; this.place = place; this.offX = offX; this.offY = offY; bloom = null; invalidate(); }

    private Settings.Pro my() { return set.pro; }
    private boolean idle() { return !tuner.listening || !tuner.heard || tuner.muted; }

    /** Without a range for "in tune" nothing turns green; near the middle the colours fade away instead, so that they do not jump from one side to the other. */
    static double away(ProTuner t, double cents) { double a = Math.min(1, Math.max(0, (Math.abs(cents) - .15) / 1.2)); return t.window() > 0 ? 1 : a * a * (3 - 2 * a); }

    /** Colour for text and marks on the background. */
    int tone() { return tuner.inTune ? theme.good : Theme.mix(theme.note, theme.tone(tuner.shown < 0 ? -1 : 1), away(tuner, tuner.shown)); }

    String words() {
        if (tuner.muted) return paused + ", " + pausedHint;
        if (tuner.poly) {
            StringBuilder s = new StringBuilder();
            for (int i = 0; i < tuner.preset.strings.length; i++) if (tuner.measured(i)) s.append(s.length() > 0 ? ", " : "").append(tuner.nameOf(i)).append(' ').append(tuner.cents(tuner.polyCents[i])).append('¢');
            return s.length() > 0 ? s.toString() : waiting();
        }
        String n = tuner.shownName().full();
        return idle() ? tuner.fixed() ? n + ", " + waiting() : waiting() : n + ", " + tuner.cents(tuner.read) + "¢, " + (tuner.inTune ? good : tuner.shown < 0 ? flat : sharp);
    }

    /** The string whose lane of the graph is at x, or -1. */
    int laneAt(float x) {
        if (place == null || !tuner.poly) return -1;
        int n = tuner.preset.strings.length, best = -1;
        float at = x / dp - offX, least = 60;
        for (int i = 0; i < n; i++) { float d = Math.abs(lane(i, n) - at); if (d < least) { least = d; best = i; } }
        return best;
    }

    @Override protected void onDraw(Canvas c) {
        if (place == null) return;
        c.scale(dp, dp);
        c.translate(offX, offY);
        float k = place.k;
        head(c, k);
        if (tuner.poly) { poly(c, k); return; }
        if (!idle()) glow(c);
        strobe(c);
        if (place.scaleY > 0) scale(c, k);
        note(c);
        numbers(c, k);
        paused(c, k);
    }

    // ---- the line at the top ----

    private void head(Canvas c, float k) {
        float y = place.headY, s = 12.5f * k;
        pen.icon(c, tuner.line() ? plug : mic, place.readL - 2.6f * k, y - 11.4f * k, 14.4f * k, 1.25f * k, theme.faint);
        pen.text(c, tuner.poly ? "Poly" : my().threeBands ? "1f·2f·4f" : "1f–4f", place.readL + 15 * k, y, 0, Pen.MEDIUM, s, theme.faint);
        String r = "A4  " + String.format(java.util.Locale.ROOT, "%.1f", my().a4) + " Hz";
        if (tuner.key() != 0) r = keys + "   " + r;
        pen.text(c, r, place.readR, y, 1, Pen.MEDIUM, s, theme.faint);
    }

    // ---- the strobe ----

    /** Light of the strobe on what lies behind it. */
    private void glow(Canvas c) {
        int t = tone();
        float r = place.radius == 0 ? 0 : place.ring ? place.radius : 0, x = place.cx, y = place.ring ? place.top + r : place.top + place.band * .5f, w = place.ring ? r * 1.25f : place.half * 1.16f, h = Math.min(place.ring ? r * 1.25f : place.band * 1.06f, y + offY);      // it has faded out where this view ends
        if (bloom == null || bloomOf != t) { bloom = Pen.glow(x, y, w, h, Theme.fade(t, theme.light ? .1 : .17)); bloomOf = t; }
        Paint p = pen.fill(0xFF000000);
        p.setAlpha((int) (255 * Math.min(1, tuner.glow)));
        p.setShader(bloom);
        c.drawRect(x - w, y - h, x + w, y + h, p);
        p.setShader(null);
    }

    private void strobe(Canvas c) {
        if (place.band < 6 || place.ring && place.radius < 14) return;             // a window with hardly any height
        boolean idle = idle(), three = my().threeBands;
        int[][] tones = theme.light ? LIGHT : DARK;
        int[] row = tones[idle ? 3 : tuner.inTune ? 1 : tuner.shown < 0 ? 0 : 2];
        double off = idle ? 1 : tuner.inTune ? 1 : away(tuner, tuner.shown);
        float sum = 0, x = place.cx, r = place.radius, y = place.top;
        for (int h = 0; h < 4; h++) if (h != 2 || !three) sum += BAND[h][0] + GAP;
        float z = place.band / (sum - GAP);
        double half = Math.toRadians(my().angle / 2.);
        boolean full = my().angle >= 356;
        int faint = Theme.fade(theme.light ? 0xFF242321 : 0xFFC9D6F2, .16);
        for (int h = 0; h < 4; h++) {
            if (h == 2 && three) continue;
            float high = BAND[h][0] * z, step = BAND[h][1] * z;
            int tone = off < 1 ? Theme.mix(tones[4][h], row[h], off) : row[h];
            double alpha = tuner.muted ? .3 : tuner.inTune ? tuner.glow : Math.max(.22, tuner.glow * tuner.barGlow[h]);
            float speed = idle ? 0 : (float) Math.max(-13.5, Math.min(13.5, tuner.shown * .22 * (h + 1)));
            if (r == 0) straight(c, x, y, high, step, h, tone, alpha, speed, faint, place.k);
            else {
                float in = r - high, mid = r - high / 2;
                float edge = (float) Math.toDegrees(half), a1 = full ? 180 : edge;
                if (full) c.drawCircle(x, place.top + place.radius, in, pen.line(faint, .7f));
                else c.drawArc(pen.box(x - in, place.top + place.radius - in, x + in, place.top + place.radius + in), -90 - Math.min(178, edge * (edge < 60 ? 1.3f : 1.02f)), 2 * Math.min(178, edge * (edge < 60 ? 1.3f : 1.02f)), false, pen.line(faint, .7f));
                int n = Math.max(6, Math.round((float) (2 * Math.PI * mid / step)));
                float turn = 360f / n, solid = turn * .46f, tail = Math.min(turn * .4f, Math.abs(speed) * turn * .05f), cy = place.top + place.radius;
                int shades = place.ring ? 2 : 4;
                float from = full ? 0 : -a1 - turn, at = from + (float) tuner.bars[h] * turn + (full ? 0 : turn * (float) (Math.ceil(a1 / turn) - a1 / turn));
                for (int i = 0; full ? i < n : at < a1; i++, at += turn) {
                    double u = Math.abs(at + solid / 2) / a1, f = full ? 1 : place.ring ? Math.min(1, (a1 - Math.abs(at + solid / 2)) / 24) : fades(u);
                    if (f <= 0) continue;
                    bar(c, x, cy, in, r, at, solid, Theme.fade(tone, alpha * f));
                    for (int j = 0; j < shades && tail > .15f; j++) bar(c, x, cy, in, r, speed > 0 ? at - tail * (j + 1) / shades : at + solid + tail * j / shades, tail / shades + .05f, Theme.fade(tone, alpha * f * .55 * Math.pow(1 - (j + .5) / shades, 1.5)));
                }
                label(c, h, mid, cy, (float) half);
            }
            y += high + GAP * z;
            r = r == 0 ? 0 : r - high - GAP * z;
        }
    }

    private void straight(Canvas c, float x, float y, float high, float step, int h, int tone, double alpha, float speed, int faint, float k) {
        float left = place.readL + 22 * k, right = place.readR, half = (right - left) / 2, mid = (left + right) / 2, solid = step * .46f, tail = Math.min(step * .4f, Math.abs(speed) * step * .05f);
        c.drawLine(left, y + high, right, y + high, pen.line(faint, .7f));
        pen.text(c, h + 1 + "f", place.readL, y + high / 2 + 4.4f * k, 0, Pen.MEDIUM, 12.5f * k, theme.faint);
        for (float a = -(float) Math.ceil(half / step) * step - step + (float) tuner.bars[h] * step; a < half; a += step) {
            double f = fades(Math.abs(a + solid / 2) / half);
            if (f <= 0) continue;
            float l = Math.max(left, mid + a), r = Math.min(right, mid + a + solid);
            if (r > l) c.drawRect(l, y, r, y + high, pen.fill(Theme.fade(tone, alpha * f)));
            for (int j = 0; j < 4 && tail > .15f; j++) {
                float t = mid + (speed > 0 ? a - tail * (j + 1) / 4 : a + solid + tail * j / 4);
                if (t > left && t < right - tail / 4) c.drawRect(t, y, t + tail / 4 + .05f, y + high, pen.fill(Theme.fade(tone, alpha * f * .55 * Math.pow(1 - (j + .5) / 4, 1.5))));
            }
        }
    }

    /** 1f to 4f where the rings fade away at the left. */
    private void label(Canvas c, int h, float mid, float cy, float half) {
        if (place.ring) return;
        float s = 12.5f * place.k, x, y;
        if (my().angle <= 110) {
            float w = Math.min(mid - 1, place.cx - place.readL - 14 * place.k);
            x = place.readL;
            y = cy - (float) Math.sqrt(mid * mid - w * w);
            if (y > place.readY - 52 * place.k) return;
        } else { x = place.cx - (float) Math.sin(half) * mid - s * .5f; y = cy - (float) Math.cos(half) * mid + s; if (y > place.readY - 40 * place.k) return; }
        pen.text(c, h + 1 + "f", x, y + s * .35f, 0, Pen.MEDIUM, s, theme.faint);
    }

    // ---- the scale for cents ----

    private double way(double cents) { double a = Math.max(-50, Math.min(50, cents)); return my().scale == Settings.Pro.SCALE_ZOOM ? Math.signum(a) * Math.atan(Math.abs(a) / 14) / Math.atan(50 / 14.) : a / 50; }

    private void scale(Canvas c, float k) {
        float y = place.scaleY, x = place.cx, half = Math.min((place.readR - place.readL) / 2, 160 * k);
        boolean zoom = my().scale == Settings.Pro.SCALE_ZOOM;
        double dim = tuner.muted ? .4 : 1;
        c.drawLine(x - half, y, x + half, y, pen.line(Theme.fade(theme.ink, .2 * dim), 1.2f));
        for (int a = -50; a <= 50; a += 5) {
            if (zoom && Math.abs(a) > 20 && a % 10 != 0) continue;
            boolean ten = a % 10 == 0 || zoom && Math.abs(a) == 5;
            float high = (a == 0 ? 6.5f : ten ? 4.2f : 2.3f) * k, tx = x + half * (float) way(a);
            c.drawLine(tx, y - high, tx, y + high, pen.line(Theme.fade(theme.ink, (a == 0 ? 1 : ten ? .7 : .35) * dim), a == 0 ? 2 : 1.2f));
        }
        if (my().thirds) for (int i = 0; i < 2; i++) {                            // where the pure thirds are, against those of the piano
            double at = i == 0 ? -13.7 : 15.6;
            int col = !idle() && Math.abs(tuner.shown - at) <= .8 ? theme.good : theme.ink;
            float tx = x + half * (float) way(at);
            c.drawLine(tx, y - 7 * k, tx, y + 5.5f * k, pen.line(col, 2.2f));
            pen.text(c, i == 0 ? "M3" : "m3", tx, y - 10 * k, .5f, Pen.MEDIUM, 11 * k, col);
        }
        if (idle()) return;
        float px = x + half * (float) way(tuner.shown);
        arrow(c, px, y + 9.5f * k, 4.6f * k, -1, tone());
    }

    // ---- note and numbers ----

    private double bright() { return !idle() || tuner.fixed() ? 1 : .34 + .66 * Math.max(0, Math.min(1, (tuner.glow - Tuner.SHOWN_IDLE) / .34)); }

    private void note(Canvas c) {
        if (tuner.muted || place.noteSize < 9) return;
        Notes.Name n = tuner.shownName();
        double b = bright();
        boolean number = !tuner.chromatic();
        int by = tuner.chromatic() ? 0 : tuner.shift(tuner.sel);
        float size = place.noteSize, small = size * .235f, room = place.ring ? (place.radius - place.band) * 1.72f : place.readR - place.readL - (my().angle <= 110 ? 56 * place.k : 0),      // beside 1f to 4f
             whole = pen.bigWidth(n, size) + small * .8f + (number ? size * .3f : 0) + (by != 0 && !place.ring ? 40 * place.k : 0), z = Math.min(1, room / whole);
        size *= z; small *= z;
        if (!place.ring && my().angle > 110) for (int i = 0; i < 3; i++) {          // under a dome no broader than it is at the top of the letters
            float in = place.radius - place.band - 5, d = Math.max(0, place.top + place.radius - (place.noteY - .7f * size)), chord = in > d ? 2 * (float) Math.sqrt(in * in - d * d) : in, letters = pen.bigWidth(n, size);
            if (letters > chord) { small *= chord / letters; size *= chord / letters; }
        }
        float w = pen.bigWidth(n, size), x = place.cx - w / 2 - (n.base.length() > 1 ? small * .25f : 0) + (place.ring ? size * .04f : 0), y = place.noteY;
        float end = pen.big(c, n, x, y, size, Theme.fade(theme.note, b));
        pen.text(c, String.valueOf(n.octave), end + size * .035f, y, 0, Pen.LIGHT, small, Theme.fade(theme.faint, b));
        if (by != 0) moved(c, end + size * .035f + small * (place.ring ? .3f : .75f) + (place.ring ? 0 : 24 * place.k), place.ring ? y - small * 1.35f : y - small * .34f, by, (place.ring ? 12 : 15) * place.k, theme.moved);
        if (!number) return;
        int tone = idle() ? tuner.fixed() ? theme.pick : theme.faint : tone();
        String s = String.valueOf(tuner.preset.strings[tuner.sel].num);
        float r = Math.max(9.5f, size * .08f), rx = x - size * .02f - r, ry = !place.ring && my().angle > 110 ? y - r * 1.2f : y - size * .7f + r;      // under a dome there is more room at its foot
        pen.ring(c, rx, ry, r, Theme.fade(tone, b), 1.5f);
        pen.text(c, s, rx, ry + r * .43f, .5f, Pen.MEDIUM, r * (s.length() > 1 ? 1.06f : 1.24f), Theme.fade(tone, b));
    }

    private boolean tooLow() { return my().lowNote && !tuner.line() && tuner.targetHz < ProTuner.LOW_NOTE; }

    private String waiting() { return !notice.isEmpty() ? notice : ready; }

    private void numbers(Canvas c, float k) {
        float y = place.readY, x = place.cx, l = place.readL, r = place.readR, s = 12.5f * k, big = 20 * k;
        boolean idle = idle(), three = r - l < 300 * k;                          // three: no room for the words beside the cents
        double dim = tuner.muted ? .5 : 1;
        int ink = Theme.fade(theme.ink, dim), faint = Theme.fade(theme.faint, dim);
        pen.text(c, tuner.key() == 0 ? target : sounds + " " + tuner.name(tuner.midi).full(), l, y - 26 * k, 0, Pen.MEDIUM, s, faint);      // for a wind instrument: the note this frequency belongs to
        pen.text(c, measured, r, y - 26 * k, 1, Pen.MEDIUM, s, faint);
        hz(c, l, y, 0, tuner.targetHz, big, s, ink, faint);
        hz(c, r, y, 1, idle ? 0 : tuner.readHz(), big, s, ink, faint);
        if (tuner.muted) return;
        float cy = place.ring ? place.centsY : y, room = place.ring ? (place.radius - place.band) * 1.5f : r - l - 2 * (pen.width("0000.00", Pen.MEDIUM, big) + 22 * k);
        if (idle) {
            boolean told = notice.isEmpty() && tooLow();
            int by = tuner.chromatic() ? 0 : tuner.shift(tuner.sel);
            String one = told ? low : by != 0 && notice.isEmpty() ? tuner.name(tuner.preset.strings[tuner.sel].midi).full() + " → " + tuner.shownName().full() : waiting();
            float f = (by != 0 && !told && notice.isEmpty() ? 15.5f : 13.5f) * k, wide = pen.width(one, Pen.MEDIUM, f), z = Math.min(1, room / wide);
            int col = told ? theme.ink : by != 0 && notice.isEmpty() ? theme.movedText : theme.faint;
            float ty = place.ring ? cy - 6 * k : told ? y - 20 * k : y - 6 * k;
            if (told) pen.icon(c, warn, x - wide * z / 2 - 16 * k, ty - 11.5f * k, 14 * k, 1.3f * k, col);
            pen.text(c, one, x + (told ? 3 * k : 0), ty, .5f, Pen.MEDIUM, f * z, col);
            if (told) pen.text(c, lowHint, x, ty + 17 * k, .5f, Pen.MEDIUM, 12 * k * Math.min(1, room / pen.width(lowHint, Pen.MEDIUM, 12 * k)), theme.faint);
            return;
        }
        int tone = tone();
        String t = tuner.cents(tuner.read) + "¢";
        float f = (place.ring ? Math.min(28 * k, place.noteSize * .28f) : 28 * k), z = Math.min(1, room / pen.width(t, Pen.NORMAL, f));
        pen.text(c, t, x, cy, .5f, Pen.NORMAL, f * z, tone);
        if (!place.ring && !three && (tuner.window() > 0 || !t.startsWith("0"))) pen.text(c, tuner.inTune ? good : tuner.shown < 0 ? flat : sharp, x, y - 27 * k, .5f, Pen.MEDIUM, 13 * k, tone);
    }

    private void hz(Canvas c, float x, float y, float at, double hz, float big, float small, int ink, int faint) {
        String s = hz <= 0 ? "— —" : String.format(java.util.Locale.ROOT, "%.2f", hz);
        float w = pen.width(s, Pen.MEDIUM, big), h = pen.width("Hz", Pen.MEDIUM, small) + 3.5f;
        x -= at * (w + h);
        pen.text(c, s, x, y, 0, Pen.MEDIUM, big, ink);
        pen.text(c, "Hz", x + w + 3.5f, y, 0, Pen.MEDIUM, small, faint);
    }

    private void paused(Canvas c, float k) {
        if (!tuner.muted) return;
        float x = place.cx, y = tuner.poly ? (place.headY + place.readY) / 2 : place.noteY - place.noteSize * .3f, z = Math.min(1.2f, Math.max(.7f, place.noteSize / 148 + .1f));
        if (place.ring && !tuner.poly) z = Math.min(z, (place.radius - place.band) / 82);
        Paint p = pen.line(theme.faint, 7 * z);
        c.drawLine(x - 10 * z, y - 38 * z, x - 10 * z, y + 2 * z, p);
        c.drawLine(x + 10 * z, y - 38 * z, x + 10 * z, y + 2 * z, p);
        pen.text(c, paused, x, y + 34 * z, .5f, Pen.BOLD, 20 * z, theme.ink);
        pen.text(c, pausedHint, x, y + 56 * z, .5f, Pen.MEDIUM, 13 * z, theme.faint);
    }

    // ---- all strings at once ----

    /** Where hanging strings are seen below, the lanes are their upper ends. */
    private boolean through() { return place.kind == ProPlace.HANG && !place.wide && !place.handy; }

    private float lane(int i, int n) {
        if (through()) { Place.Box b = place.string(i, n); return (b.l + b.r) / 2; }
        float step = Math.min(64 * place.k, (place.readR - place.readL) / n);
        return place.cx + step * (i - (n - 1) / 2f);
    }

    private void poly(Canvas c, float k) {
        int n = tuner.preset.strings.length;
        boolean through = through();
        float top = place.headY + 30 * k, bottom = through ? place.strings.t - 3 : place.readY - 24 * k, zero = (top + bottom) / 2, per = (bottom - top) / 2 / 58, l = place.readL - 4, r = place.readR + 4;
        double dim = tuner.muted ? .35 : 1;
        pen.text(c, notice.isEmpty() ? hint : notice, place.cx, place.headY + 17 * k, .5f, Pen.MEDIUM, 12.5f * k, theme.faint);
        Paint p = pen.line(Theme.fade(theme.ink, .13), 1);
        for (int i = -5; i <= 5; i++) if (i != 0) c.drawLine(l, zero + i * 10 * per, r, zero + i * 10 * per, p);
        c.drawLine(l - 5, zero, r + 5, zero, pen.line(Theme.fade(theme.ink, .85 * dim), 1.8f));
        for (int i = 0; i < n; i++) {
            float x = lane(i, n);
            int midi = tuner.midi(i);
            p = pen.line(Theme.fade(wound(midi) ? 0xFFC79A62 : theme.light ? 0xFF8E8A82 : 0xFFC9CDD2, dim), Math.min(through ? 9 : 4.6f, thick(midi) * (through ? place.u : 1)));
            p.setStrokeCap(Paint.Cap.BUTT);
            c.drawLine(x, top - 6 * k, x, bottom + (through ? 3 : 0), p);
            int st = tuner.polyStatus[i];
            if (!tuner.muted && tuner.listening && st != Frame.MISSING) {
                double cents = tuner.polyCents[i];
                float y = Math.max(top + 12, Math.min(bottom - 12, zero - (float) cents * per));
                int side = tuner.polySide(i);
                if (side == 3) c.drawLine(x, top - 6 * k, x, bottom + (through ? 3 : 0), pen.line(Theme.fade(theme.ink, .8), 3 * k));       // it sounds; that is all there is to say
                else if (st == Frame.AMBIGUOUS) pen.ring(c, x, y, 9 * k, theme.tone(side), 3 * k);                                        // one of several strings with this note
                else ball(c, x, y, zero, side, theme, side != 0 && away(tuner, cents) < .3);
            }
            if (through) continue;
            Notes.Name m = tuner.nameOf(i);
            float s = (m.base.length() > 2 ? 15 : 18) * k;
            pen.name(c, m, x, place.readY - 2 * k, Pen.MEDIUM, s, tuner.shift(i) == 0 ? theme.ink : theme.movedText, 10.5f * k, theme.faint);
        }
        paused(c, k);
    }
}
