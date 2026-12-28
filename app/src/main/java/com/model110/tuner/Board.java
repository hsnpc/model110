package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.View;

/** What the pictures of Basic and Pro have in common: small marks, lit keys and the bars of the strobe. */
abstract class Board extends View {
    final Pen pen = new Pen();
    final Path path = new Path();
    private final RectF bounds = new RectF();
    final float dp;
    final Tones tones = new Tones();                                      // what Poly shows without an instrument

    Board(Context c) { super(c); dp = c.getResources().getDisplayMetrics().density; Pen.loadFonts(c); }

    /** A line on a dial, degrees counted from the top. */
    void spoke(Canvas c, float x, float y, float degrees, float in, float out, Paint p) {
        double a = Math.toRadians(degrees);
        float s = (float) Math.sin(a), k = (float) Math.cos(a);
        c.drawLine(x + s * in, y - k * in, x + s * out, y - k * out, p);
    }

    /** A short piece of a ring, degrees counted from the top. Its long edges are straight, which nobody can see; for a true arc the graphics chip would go over the whole ring each time. */
    void bar(Canvas c, float x, float y, float in, float out, float from, float sweep, int color) {
        double a = Math.toRadians(from), b = Math.toRadians(from + sweep);
        float s0 = (float) Math.sin(a), k0 = (float) Math.cos(a), s1 = (float) Math.sin(b), k1 = (float) Math.cos(b);
        path.rewind();
        path.moveTo(x + s0 * in, y - k0 * in);
        path.lineTo(x + s0 * out, y - k0 * out);
        path.lineTo(x + s1 * out, y - k1 * out);
        path.lineTo(x + s1 * in, y - k1 * in);
        path.close();
        c.drawPath(path, pen.fill(color));
    }

    /** Colours of the strobe on dark and on light ground: rows of flat, in tune, sharp, silent and neither, in each the four harmonics. The third keeps a tone of its own. */
    static final int[][] ON_DARK = {{0xFF5AA5FF, 0xFF4691F7, 0xFFAE82FF, 0xFF3D80E6}, {0xFF43E396, 0xFF33CC82, 0xFFC0E650, 0xFF2DB574}, {0xFFFFA434, 0xFFFA9022, 0xFFF7D545, 0xFFE67D18}, {0xFF6C7890, 0xFF5E6A83, 0xFF6E6A7C, 0xFF525E77}, {0xFFF1ECDD, 0xFFDDD7C7, 0xFFCFC9DE, 0xFFBDB7A9}};
    static final int[][] ON_LIGHT = {{0xFF1F5CC4, 0xFF2F6BD0, 0xFF7A4FC4, 0xFF4A80DC}, {0xFF0F7A46, 0xFF1C8C56, 0xFF7F9010, 0xFF36A46E}, {0xFFD85C00, 0xFFE06A06, 0xFFC08E00, 0xFFE8842A}, {0xFF8F97A3, 0xFF9AA2AD, 0xFFA79FAE, 0xFFA8AFB9}, {0xFF33312E, 0xFF4B4945, 0xFF5F586F, 0xFF75726C}};

    /** Where the number of a string stands beside the note: as high as wished, but clear of a strobe around y that leaves so much room inside, and not below foot. @param dx how far left of the strobe's middle */
    static float beside(float wish, float foot, float dx, float y, float inside) { return (float) Math.min(foot, Math.max(wish, y - Math.sqrt(Math.max(0, inside * inside - dx * dx)))); }

    /** How strongly the bars of a harmonic are painted: whatever sounds is plain to see, what is loud a little plainer. */
    static double strength(Tuner t, int harmonic) { double x = t.muted ? 0 : t.inTune ? t.glow : t.glow * t.barGlow[harmonic]; return Math.max(.3, x * (2 - x)); }

    static final float SOLID = .46f, THIN = .08f;                         // of the way from bar to bar: what is painted, and what is left out because it would look like a scratch at the end

    /** A ring of the strobe: bars that run behind a window reaching so many degrees to both sides, 180 for the whole ring; run: how far, in bars. */
    void ring(Canvas c, float x, float y, float in, float out, float step, double run, float half, int color) {
        for (float a = (float) (run - Math.ceil(half / step) - 1 - SOLID / 2) * step; a < half; a += step) {
            float from = Math.max(a, -half), to = Math.min(a + SOLID * step, half);
            if (to - from > THIN * step) bar(c, x, y, in, out, from, to - from, color);
        }
    }

    /** Fills a key with light. */
    void lit(Canvas c, Path shape, int[] colors) {
        shape.computeBounds(bounds, true);
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(bounds.top, bounds.bottom, colors));
        c.drawPath(shape, p);
        p = pen.line(0xFF000000, 1.1f);
        p.setShader(Pen.down(bounds.top, bounds.bottom, new int[] {0xBFFFFFFF, 0x26FFFFFF, 0x40000000}));
        c.drawPath(shape, p);
        p.setShader(null);
    }

    void arrow(Canvas c, float x, float y, float half, int side, int color) {
        path.rewind();
        path.moveTo(x - half, y);
        path.lineTo(x + half, y);
        path.lineTo(x, y + side * half * 1.25f);
        path.close();
        c.drawPath(path, pen.fill(color));
    }

    void tick(Canvas c, float x, float y, int color, float width) {
        path.rewind();
        path.moveTo(x - 4.8f, y);
        path.rLineTo(3.3f, 3.3f);
        path.rLineTo(6.2f, -6.6f);
        c.drawPath(path, pen.line(color, width));
    }

    static String signed(int by) { return (by > 0 ? "+" : "−") + Math.abs(by); }

    /** By how many semitones a string was moved from its usual note, on a plate around (x, y). */
    void moved(Canvas c, float x, float y, int by, float size, Theme t) {
        String s = signed(by);
        float w = pen.width(s, Pen.BOLD, size) + size * .85f, h = size * 1.42f;
        c.drawRoundRect(pen.box(x - w / 2, y - h / 2, x + w / 2, y + h / 2), h / 2, h / 2, pen.fill(t.moved(by)));
        pen.text(c, s, x, y + size * .355f, .5f, Pen.BOLD, size, 0xFFFFFFFF);
    }

    /** A lit ball. */
    void bead(Canvas c, float x, float y, float r, int[] colors) {
        c.drawCircle(x, y + r * .12f, r * 1.03f, pen.fill(0x47000000));
        Path ball = new Path();
        ball.addCircle(x, y, r, Path.Direction.CW);
        lit(c, ball, colors);
    }

    /** One string of the graph for all strings: a ball, above the line when it is too high. side 2: neither. */
    void ball(Canvas c, float x, float y, float zero, int side, Theme t, boolean neutral) {
        if (side != 0 && !neutral) {
            Paint p = pen.fill(0xFF000000);
            p.setShader(new android.graphics.LinearGradient(0, zero, 0, y, Theme.fade(t.tone(side), .05), Theme.fade(t.tone(side), .55), android.graphics.Shader.TileMode.CLAMP));
            c.drawRect(x - 11.5f, Math.min(zero, y), x + 11.5f, Math.max(zero, y), p);
            p.setShader(null);
            for (int q = 0; q < 6; q++) c.drawCircle(x, y, 13 + q * 1.6f, pen.fill(Theme.fade(t.tone(side), .04)));
        }
        bead(c, x, y, 11.5f, neutral ? t.onKey : t.toneKey(side));
        if (neutral) return;
        if (side == 0) tick(c, x, y + .4f, t.toneInk(0), 2); else arrow(c, x, y - side * 2.9f, 5, side, t.toneInk(side));
    }

    final int[] alike = new int[Tuner.TONES];                             // places of the tones of one name

    /** On a key or a cell that stands for one name in every octave each tone that sounds has a ball with the number of its octave. */
    void octave(Canvas c, float x, float y, float r, int octave, int side, boolean neutral, Theme t) {
        bead(c, x, y, r, neutral ? t.onKey : t.toneKey(side));
        pen.text(c, String.valueOf(octave), x, y + r * .43f, .5f, Pen.BOLD, r * 1.22f, neutral ? t.onInk : t.toneInk(side));
    }

    /** From one of n balls in a row to the next: closer together where there is no room. And which of them is nearest to a place so far from the first; the first where nothing was touched. */
    static float apart(int n, float usual, float room) { return Math.min(usual, room / Math.max(1, n - 1)); }
    static int nearest(float at, int n, float step) { return Math.max(0, Math.min(n - 1, Math.round(at / step))); }

    /** The names of all tones that sound are as large as the broadest of them may be. */
    float fit(Tuner t, float size, float room) { for (int k = 0; k < tones.count; k++) size *= Math.min(1, (room - 8) / pen.width(t.toneName(tones.place[k]), Pen.MEDIUM, size, size * .58f)); return size; }

    /** The name of a tone below its ball; always with its octave, for no instrument tells it. */
    void heard(Canvas c, float x, float y, Notes.Name n, float size, int ink, int faint) { pen.name(c, n, x, y, Pen.MEDIUM, size, ink, size * .58f, faint); }

    private float longest(String lines, float size) { float w = 0; for (String s : lines.split("\n")) w = Math.max(w, pen.width(s, Pen.MEDIUM, size)); return w; }

    /** Nothing sounds: what to do, and what to know beforehand. */
    void nothing(Canvas c, float x, float y, float k, float room, String first, String more, int ink, int faint) {
        pen.text(c, first, x, y, .5f, Pen.MEDIUM, 17 * k * Math.min(1, room / pen.width(first, Pen.MEDIUM, 17 * k)), ink);
        float size = 12.5f * k * Math.min(1, room / Math.max(1, longest(more, 12.5f * k)));
        y += 7 * k;
        for (String s : more.split("\n")) pen.text(c, s, x, y += 17 * k, .5f, Pen.MEDIUM, size, faint);
    }

    /** Width and colour of a string: the lower the thicker, low ones wound with bronze. */
    static float thick(int midi) { return midi > 63 ? 1 : Math.min(6.4f, 1 + 3.6f * (float) Math.pow((64 - midi) / 24., 1.25)); }
    static boolean wound(int midi) { return midi < 53; }
}
