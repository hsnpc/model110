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

    /** How strong a bar is that stands u of the way from the middle to the end of the strobe. */
    static double fades(double u) { return u < .36 ? 1 : Math.max(0, 1 - Math.pow((u - .36) / .64, 1.25)); }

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
    void moved(Canvas c, float x, float y, int by, float size, int plate) {
        String s = signed(by);
        float w = pen.width(s, Pen.BOLD, size) + size * .85f, h = size * 1.42f;
        c.drawRoundRect(pen.box(x - w / 2, y - h / 2, x + w / 2, y + h / 2), h / 2, h / 2, pen.fill(plate));
        pen.text(c, s, x, y + size * .355f, .5f, Pen.BOLD, size, 0xFFFFFFFF);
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
        c.drawCircle(x, y + 1.4f, 11.9f, pen.fill(0x47000000));
        Path ball = new Path();
        ball.addCircle(x, y, 11.5f, Path.Direction.CW);
        lit(c, ball, neutral ? t.onKey : t.toneKey(side));
        if (neutral) return;
        if (side == 0) tick(c, x, y + .4f, t.toneInk(0), 2); else arrow(c, x, y - side * 2.9f, 5, side, t.toneInk(side));
    }

    /** Width and colour of a string: the lower the thicker, low ones wound with bronze. */
    static float thick(int midi) { return midi > 63 ? 1 : Math.min(6.4f, 1 + 3.6f * (float) Math.pow((64 - midi) / 24., 1.25)); }
    static boolean wound(int midi) { return midi < 53; }
}
