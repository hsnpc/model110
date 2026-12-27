package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;

/** The strings of Pro: hanging side by side, or in cells when there are many; in Chromatic the twelve notes. Drawn anew only when something about them changes. */
final class Strings extends Board {
    private static final int C_STRING = 0xFFE8637A, F_STRING = 0xFF5E93F5;           // as on harps

    private final ProTuner tuner;
    private Theme theme = Theme.DARK;
    private ProPlace place;
    private float offX, offY;
    private int drawn;

    Strings(Context c, ProTuner tuner) { super(c); this.tuner = tuner; setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }

    void show(Theme theme, ProPlace place, float offX, float offY) { this.theme = theme; this.place = place; this.offX = offX; this.offY = offY; invalidate(); }

    /** For every picture: draws only if a string has begun or ceased to sound, or changed its colour. */
    void refresh() {
        int s = tuner.sel * 31 + (tuner.auto ? 1 : 0) + (tuner.chromatic() ? tuner.midi * 64 : 0);
        for (int i = 0; i < tuner.preset.strings.length; i++) { int side = side(i); if (side != 2) s = s * 31 + i * 64 + side * 16 + shade(i); }
        if (tuner.everyTone()) for (int pc = 0; pc < 12; pc++) { int i = tone(pc); s = s * 31 + (i < 0 ? 0 : side(i) * 16 + shade(i)); }
        else if (tuner.chromatic()) s = s * 31 + sounding() * 16 + shade(0);
        if (s != drawn) { drawn = s; invalidate(); }
    }

    /** Side the string is off: -1 too low, 1 too high, 0 in tune, 2: it does not sound, 3: it does, but how high is not known. */
    private int side(int i) {
        if (tuner.muted || !tuner.listening) return 2;
        if (tuner.poly) return tuner.polySide(i);
        return tuner.heard && i == tuner.sel ? sounding() : 2;
    }

    /** Where the tuner has the lowest tone of this name, in whatever octave it sounds; -1: none. */
    private int tone(int pc) {
        int best = -1;
        for (int i = 0; i < Tuner.TONES; i++) if (side(i) != 2 && Math.floorMod(tuner.toneMidi[i] - tuner.key() - pc, 12) == 0 && (best < 0 || tuner.toneMidi[i] < tuner.toneMidi[best])) best = i;
        return best;
    }

    private int sounding() { return tuner.muted || !tuner.listening || !tuner.heard ? 2 : tuner.inTune ? 0 : tuner.shown < 0 ? -1 : 1; }

    /** How far its colour has faded towards neutral, in eight steps. */
    private int shade(int i) { return (int) Math.round(8 * Meter.away(tuner, tuner.poly ? tuner.polyCents[i] : tuner.shown)); }

    private int tone(int i, int side) { return Theme.mix(theme.light ? 0xFF33312E : 0xFFF1ECDD, theme.tone(side), side == 0 ? 1 : side == 3 ? 0 : shade(i) / 8.); }

    /** Light on a small key: even enough that small numbers on it can be read. Neither flat nor sharp it is simply on. */
    private int[] glow(int side, boolean neutral) { int[] k = theme.toneKey(side); return neutral ? theme.onKey : new int[] {Theme.mix(k[0], k[1], .55), k[1]}; }

    private boolean picked(int i) { return tuner.fixed() && !tuner.poly && i == tuner.sel; }

    /** Letters on the background: redder, the farther the string was moved. */
    private int letter(int by) { return by == 0 ? theme.ink : Theme.mix(theme.ink, theme.movedText, .5 + .5 * Math.min(1, Math.abs(by) / 7.)); }

    @Override protected void onDraw(Canvas c) {
        if (place == null || place.strings == null) return;
        c.scale(dp, dp);
        c.translate(offX, offY);
        if (tuner.chromatic()) { for (int pc = 0; pc < 12; pc++) note(c, pc); return; }
        int n = tuner.preset.strings.length;
        for (int i = 0; i < n; i++) if (place.kind == ProPlace.HANG) hang(c, i, n); else cell(c, i, n);
    }

    /** A plate for a string: on the device a key, else a quiet field. Corners at the rim of the block are rounder. */
    private Path plate(Canvas c, Place.Box b, int i, int n, int[] fill) {
        float u = place.u, small = 5 * u, big = (place.handy ? 5 : 13) * u, last = 13 * u;                // on the device other keys lie above them
        int col = place.kind == ProPlace.TINES ? 1 : i % place.cols, row = place.kind == ProPlace.TINES ? 1 : i / place.cols;
        boolean left = place.kind != ProPlace.TINES && col == 0, right = place.kind != ProPlace.TINES && (col == place.cols - 1), top = row == 0, foot = row == place.rows - 1;
        RectF r = new RectF(b.l, b.t, b.r, b.b);
        float[] k = {left && top ? big : small, right && top ? big : small, right && foot ? last : small, left && foot ? last : small};
        Path p = Shapes.box(r, k);
        Paint q = pen.fill(0xFF000000);
        if (fill != null || place.handy) {
            q.setShader(Pen.down(r.top, r.bottom, fill != null ? fill : theme.key));
            c.drawPath(p, q);
            q.setShader(null);
            r.inset(.5f, .5f);
            q = pen.line(0xFF000000, 1);
            q.setShader(Pen.down(r.top, r.bottom, theme.keyEdge, 0, .3f, 1));
            c.drawPath(Shapes.box(r, k), q);
            q.setShader(null);
        } else {
            c.drawPath(p, pen.fill(theme.light ? 0x8CFFFFFF : 0x17C9D6F2));
            if (theme.light) c.drawPath(p, pen.line(0x1F2A3038, .8f));
        }
        return p;
    }

    // ---- hanging side by side ----

    private void hang(Canvas c, int i, int n) {
        Place.Box b = place.string(i, n);
        float u = place.u, x = (b.l + b.r) / 2, y0 = b.t, y1 = b.b, wide = b.w(), high = y1 - y0, mid = (y0 + y1) / 2 + 3 * u;
        int midi = tuner.midi(i), side = side(i), by = tuner.shift(i), cf = tuner.coloured(i);
        boolean lit = side != 2, picked = picked(i), done = tuner.marked(i) && !lit;
        if (place.handy) {
            Path p = plate(c, b, i, n, lit ? new int[] {theme.light ? 0xFFFBFBFA : 0xFF0B111F, theme.light ? 0xFFF2F3F2 : 0xFF0D1424} : null);
            if (done) c.drawPath(p, pen.line(theme.good, 1.8f));
            if (picked) c.drawPath(p, pen.line(theme.pick, 2.2f));
            c.save();
            c.clipPath(p);
        }
        Notes.Name name = tuner.nameOf(i);
        float size = Math.min(26 * u, high * .3f), oct = .58f;
        size *= Math.min(1, (wide - 6) / pen.width(name, Pen.MEDIUM, size, size * oct));
        float gap = size * .84f, thick = Math.min(thick(midi) * u, wide * .16f);
        int tone = lit ? tone(i, side) : picked ? theme.pick : 0;
        if (lit) lens(c, x, y0, y1, Math.min(wide * .48f, Math.max(23 * u, pen.width(name, Pen.MEDIUM, size, size * oct) / 2 + 5 * u)), tone);      // around the whole name
        else {
            Paint p = pen.fill(0xFF000000);
            int metal = theme.light ? 0xFF6B6860 : 0xFF5F6880, shine = theme.light ? 0xFFA6A298 : 0xFFEAE6DA, dark = theme.light ? 0xFF54514B : 0xFF596279;
            boolean bronze = wound(midi) && !place.handy;
            int[] col = picked ? new int[] {tone, tone, tone} : done ? new int[] {theme.good, theme.good, theme.good} : cf == 1 ? new int[] {C_STRING, C_STRING, C_STRING} : cf == 2 ? new int[] {F_STRING, F_STRING, F_STRING}
                : bronze ? new int[] {0xFF7A5630, theme.light ? 0xFFC79A62 : 0xFFE0B982, 0xFF6E4C28} : new int[] {metal, shine, dark};
            p.setShader(new LinearGradient(x - thick / 2, 0, x + thick / 2, 0, col, new float[] {0, .4f, 1}, Shader.TileMode.CLAMP));
            c.drawRect(x - thick / 2, y0, x + thick / 2, mid - gap, p);
            float below = mid + gap * .62f + (done ? 17 * u : 0), end = y1 + (place.handy ? 0 : 30 * u);      // below the tick
            if (below < end) c.drawRect(x - thick / 2, below, x + thick / 2, end, p);
            p.setShader(null);
            if (picked) for (int s = 1; s < 4; s++) { p = pen.fill(Theme.fade(tone, .1)); float t = (thick + s * 3) / 2; c.drawRect(x - t, y0, x + t, mid - gap, p); if (below < end) c.drawRect(x - t, below, x + t, end, p); }
        }
        if (place.handy) c.restore();
        if (picked && !place.handy) {
            float w = pen.width(name, Pen.MEDIUM, size, size * oct) / 2 + 8 * u;
            RectF r = new RectF(x - w, mid - gap * 1.02f, x + w, mid + gap * .66f);
            c.drawRoundRect(r, 10 * u, 10 * u, pen.fill(Theme.fade(theme.pick, .14)));
            c.drawRoundRect(r, 10 * u, 10 * u, pen.line(theme.pick, 1.8f));
        }
        float small = Math.min(12.5f * u, Math.max(9.5f, high * .12f)), nx = place.handy ? b.l + Math.min(9 * u, wide * .17f) : x - wide * (wide > 44 * u ? .33f : .3f), ny = y0 + (high > 120 * u ? 21 : 15) * u;
        pen.text(c, String.valueOf(tuner.preset.strings[i].num), nx, ny, .5f, Pen.MEDIUM, small, lit ? tone : picked ? theme.pick : theme.faint);
        int ink = done ? theme.good : letter(by);
        pen.name(c, name, x, mid + size * .15f, Pen.MEDIUM, size, ink, size * oct, by != 0 ? ink : theme.faint);
        if (by != 0) moved(c, place.handy ? b.r - 14 * u : Math.max(b.l + 8 * u, nx), place.handy ? ny - 3 * u : ny + 15 * u, by, Math.min(12 * u, wide * .24f), theme.moved);      // with the number of its own string
        if (done) tick(c, x + 1, mid + gap * .62f + 9 * u, theme.good, 2);
    }

    /** A sounding string swings between two bows. */
    private void lens(Canvas c, float x, float y0, float y1, float w, int tone) {
        float h = y1 - y0;
        Paint p = pen.fill(0xFF000000);
        p.setShader(new LinearGradient(x - w * 1.9f, 0, x + w * 1.9f, 0, new int[] {tone & 0xFFFFFF, Theme.fade(tone, .16), tone & 0xFFFFFF}, null, Shader.TileMode.CLAMP));
        c.drawRect(x - w * 1.9f, y0, x + w * 1.9f, y1 + (place.handy ? 0 : 20), p);
        p.setShader(null);
        Path q = new Path();
        q.moveTo(x, y0);
        q.cubicTo(x + w * .57f, y0 + h * .16f, x + w, y0 + h * .34f, x + w, y0 + h / 2);
        q.cubicTo(x + w, y0 + h * .66f, x + w * .57f, y0 + h * .84f, x, y1);
        q.cubicTo(x - w * .57f, y0 + h * .84f, x - w, y0 + h * .66f, x - w, y0 + h / 2);
        q.cubicTo(x - w, y0 + h * .34f, x - w * .57f, y0 + h * .16f, x, y0);
        q.close();
        c.drawPath(q, pen.fill(Theme.fade(tone, .12)));
        pen.halo(c, q, tone, 2, 8, .035);
        c.drawPath(q, pen.line(tone, 1.5f));
    }

    // ---- in cells ----

    private void cell(Canvas c, int i, int n) {
        Place.Box b = place.string(i, n);
        float u = place.u, high = b.h(), wide = b.w();
        int side = side(i), by = tuner.shift(i), midi = tuner.midi(i), cf = tuner.coloured(i);
        boolean lit = side != 2, picked = picked(i), done = tuner.marked(i) && !lit, neutral = side == 3 || lit && side != 0 && shade(i) < 3, tine = place.kind == ProPlace.TINES;
        Path p = plate(c, b, i, n, lit ? glow(side, neutral) : null);
        int ink = lit ? neutral ? theme.onInk : theme.toneInk(side) : done ? theme.good : letter(by), quiet = lit ? ink : by != 0 ? ink : theme.faint;
        if (picked) c.drawPath(p, pen.line(theme.pick, 2));
        else if (done) c.drawPath(p, pen.line(theme.good, 1.6f));
        else if (tine && tuner.preset.strings[i].num == 1) c.drawPath(p, pen.line(Theme.fade(theme.ink, .5), 1.2f));
        float edge = 0;
        if (!tine) {                                                               // the string itself, at the left
            float t = Math.max(1.2f, Math.min(3.4f, thick(midi) * .62f)) * u, x = b.l + Math.min(7 * u, wide * .14f);
            c.save();
            c.clipPath(p);
            c.drawRect(x - t / 2, b.t, x + t / 2, b.b, pen.fill(lit ? Theme.fade(ink, .55) : cf == 1 ? C_STRING : cf == 2 ? F_STRING : wound(midi) ? 0xFFB98A54 : theme.light ? 0xFF8E8A82 : 0xFF97A0B4));
            c.restore();
            edge = x + t / 2 - b.l;
        }
        Notes.Name name = tuner.nameOf(i);
        float x = b.l + edge + (wide - edge) / 2, small = Math.min(11 * u, high * .3f), size = Math.min(20 * u, high * .48f), oct = wide < 26 * u ? 0 : .6f;      // in very small cells without the octave
        size *= Math.min(1, (wide - edge - 5) / pen.width(name, Pen.MEDIUM, size, size * oct));
        String num = String.valueOf(tuner.preset.strings[i].num);
        if (tine) { pen.name(c, name, x, b.t + high * .47f, Pen.MEDIUM, size, ink, size * oct, quiet); String below = by == 0 ? num : num + "  " + signed(by); pen.text(c, below, x, b.b - high * .14f, .5f, Pen.MEDIUM, small * Math.min(1, (wide - 5) / pen.width(below, Pen.MEDIUM, small)), quiet); }
        else if (high < 25 * u) pen.name(c, name, x, (b.t + b.b) / 2 + size * .36f, Pen.MEDIUM, size, ink, size * oct, quiet);      // too low for the number
        else {
            float whole = small + size * .95f, top = b.t + (high - whole) / 2;
            pen.text(c, num, x - wide * .04f, top + small * .82f, .5f, Pen.MEDIUM, small, quiet);
            pen.name(c, name, x, top + small + size * .8f, Pen.MEDIUM, size, ink, size * oct, quiet);
        }
        if (by != 0 && !tine) moved(c, b.r - 11 * u, b.t + Math.min(9 * u, high * .24f), by, Math.min(10.5f * u, high * .28f), theme.moved);
        else if (done && wide > 40 * u) tick(c, b.r - 9 * u, b.t + Math.min(9 * u, high * .24f), theme.good, 1.8f);
    }

    /** One of the twelve notes of Chromatic, with its frequency. */
    private void note(Canvas c, int pc) {
        Place.Box b = place.string(pc, 12);
        int m = tuner.note(pc);
        boolean every = tuner.everyTone(), now = !every && m >= 0 && m == tuner.midi, picked = now && tuner.picked();
        int tone = every ? tone(pc) : -1, side = every ? tone < 0 ? 2 : side(tone) : now ? sounding() : 2;
        boolean lit = side != 2, neutral = lit && side != 0 && (side == 3 || shade(Math.max(0, tone)) < 3);
        Path p = plate(c, b, pc, 12, lit ? glow(side, neutral) : null);
        if (picked) c.drawPath(p, pen.line(theme.pick, 2));
        float x = (b.l + b.r) / 2, size = Math.min(21 * place.u, b.h() * .36f), small = Math.min(12.5f * place.u, b.h() * .23f), y = (b.t + b.b) / 2;
        int written = (tuner.octave() + 1) * 12 + pc, ink = lit ? neutral ? theme.onInk : theme.toneInk(side) : m < 0 ? Theme.fade(theme.ink, .3) : theme.ink;
        Notes.Name n = tuner.name(written);
        size *= Math.min(1, (b.w() - 8) / pen.width(n.toString(), Pen.MEDIUM, size));
        pen.text(c, n.toString(), x, y + size * (every ? .355f : .1f), .5f, Pen.MEDIUM, size, ink);
        if (m >= 0 && !every) pen.text(c, String.format(java.util.Locale.ROOT, "%.1f", Notes.hz(m, tuner.a4(), 0)), x, y + size * .1f + small * 1.45f, .5f, Pen.MEDIUM, small, lit ? ink : theme.faint);
    }
}
