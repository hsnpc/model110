package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;

/** Small drawing helpers shared by everything that paints. */
final class Pen {
    static final int LIGHT = 0, NORMAL = 1, MEDIUM = 2, BOLD = 3;                // weights 300, 400, 500 and 600
    private static final Typeface[] JOST = new Typeface[4];
    private static final Path SHARP = Shapes.path(Shapes.SHARP), FLAT = Shapes.path(Shapes.FLAT);

    final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.DITHER_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
    private final Matrix m = new Matrix();
    private final Path path = new Path();
    private final RectF box = new RectF();

    /** Jost for letters it has; anything else (Hangul, Greek, Arabic ...) comes from the phone's own font. */
    static void loadFonts(Context c) {
        if (JOST[0] != null) return;
        for (int i = 0; i < 4; i++) JOST[i] = new Typeface.Builder(c.getAssets(), "fonts/Jost.ttf").setFontVariationSettings("'wght' " + (300 + 100 * i)).setWeight(300 + 100 * i).build();
    }

    static Typeface jost(int weight) { return JOST[weight]; }

    Paint fill(int color) { p.setShader(null); p.setStyle(Paint.Style.FILL); p.setColor(color); return p; }

    Paint line(int color, float width) {
        p.setShader(null); p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(width); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND); p.setColor(color);
        return p;
    }

    /** Colours from the top of a box to its bottom, evenly spaced unless places are given. */
    static Shader down(float top, float bottom, int[] colors, float... at) { return new LinearGradient(0, top, 0, bottom, colors, at.length == 0 ? null : at, Shader.TileMode.CLAMP); }

    static Shader glow(float x, float y, float rx, float ry, int color) {
        RadialGradient g = new RadialGradient(0, 0, 1, color, color & 0xFFFFFF, Shader.TileMode.CLAMP);
        Matrix m = new Matrix();
        m.setScale(rx, ry);
        m.postTranslate(x, y);
        g.setLocalMatrix(m);
        return g;
    }

    // ---- text ----

    Paint font(int weight, float size, int color) { fill(color); p.setTypeface(JOST[weight]); p.setTextSize(size); p.setTextAlign(Paint.Align.LEFT); return p; }

    /** ♯ and ♭ are drawn from the art, as tall as a capital, so that they can be read without glasses; the phone's own are thin and small. */
    private static boolean isSign(char c) { return c == '♯' || c == '♭'; }
    private static boolean hasSign(String s) { return s.indexOf('♯') >= 0 || s.indexOf('♭') >= 0; }
    private static final float SIGN = .42f;                                      // room for one, of the size of the letters

    float width(String s, int weight, float size) {
        p.setTypeface(JOST[weight]);
        p.setTextSize(size);
        if (!hasSign(s)) return p.measureText(s);
        float w = 0;
        for (int i = 0; i < s.length(); i++) w += isSign(s.charAt(i)) ? size * SIGN : p.measureText(s, i, i + 1);
        return w;
    }

    /** @param at 0: x is the left end, .5: the middle, 1: the right end */
    void text(Canvas c, String s, float x, float y, float at, int weight, float size, int color) {
        if (at != 0) x -= at * width(s, weight, size);
        for (int i = 0, from = 0; i <= s.length(); i++) {
            boolean end = i == s.length();
            if (!end && !isSign(s.charAt(i))) continue;
            if (i > from) { font(weight, size, color); c.drawText(s, from, i, x, y, p); x += p.measureText(s, from, i); }
            if (!end) { sign(c, s.charAt(i) == '♯', x + size * .055f, y + size * .045f, size * .8f, 1.35f, color, size * (.012f + .014f * weight)); x += size * SIGN; }
            from = i + 1;
        }
    }

    /** Width of a note name; its octave is written smaller behind it unless octaveSize is 0. */
    float width(Notes.Name n, int weight, float size, float octaveSize) {
        return width(n.toString(), weight, size) + (octaveSize == 0 ? 0 : width(String.valueOf(n.octave), weight, octaveSize) + octaveSize * .1f);
    }

    /** A note name around x. */
    void name(Canvas c, Notes.Name n, float x, float y, int weight, float size, int color, float octaveSize, int octaveColor) {
        float at = x - width(n, weight, size, octaveSize) / 2;
        text(c, n.toString(), at, y, 0, weight, size, color);
        at += width(n.toString(), weight, size);
        if (octaveSize > 0) text(c, String.valueOf(n.octave), at + octaveSize * .1f, y + octaveSize * .12f, 0, weight, octaveSize, octaveColor);
    }

    /** The big note: its sign stands high beside the letter, the octave below it. */
    static final float HIGH_SIGN = .27f;
    float bigWidth(Notes.Name n, float size) { return width(n.base, LIGHT, size) + (n.sign.isEmpty() ? 0 : size * HIGH_SIGN); }

    private final Path letters = new Path();                                       // the big letters as an outline: drawn as text, some phones leave a small bump where their strokes meet
    private String shape = "";
    private float shapeSize;

    /** Letters and sign from x on; answers where they end. */
    float big(Canvas c, Notes.Name n, float x, float y, float size, int color) {
        float w = width(n.base, LIGHT, size);
        if (!n.base.equals(shape) || size != shapeSize) { font(LIGHT, size, color).getTextPath(shape = n.base, 0, n.base.length(), 0, 0, letters); shapeSize = size; }
        c.save();
        c.translate(x, y);
        c.drawPath(letters, fill(color));
        c.restore();
        if (n.sign.isEmpty()) return x + w;
        boolean sharp = n.sign.equals("♯");
        sign(c, sharp, x + w + size * .05f, y - size * (sharp ? .2f : .24f), size * (sharp ? .53f : .5f), 1.15f, color, size * .004f);
        return x + w + size * HIGH_SIGN;
    }

    /** ♯ or ♭, foot at (x, y), broader than in the art and with thicker strokes where it is small. */
    void sign(Canvas c, boolean sharp, float x, float y, float high, float broad, int color, float bold) {
        m.setScale(high / 10 * broad, high / 10);
        m.postTranslate(x, y);
        path.rewind();
        path.addPath(sharp ? SHARP : FLAT, m);
        fill(color);
        if (bold > 0) { p.setStyle(Paint.Style.FILL_AND_STROKE); p.setStrokeWidth(bold); }
        c.drawPath(path, p);
    }

    /** One of the line icons, size by size, from its top left corner. */
    void icon(Canvas c, Path icon, float x, float y, float size, float width, int color) {
        c.save();
        c.translate(x, y);
        c.scale(size / 20, size / 20);
        c.drawPath(icon, line(color, width * 20 / size));
        c.restore();
    }

    /** Glow around a line or an outline: wider and wider, fainter and fainter. */
    void halo(Canvas c, Path q, int color, float inner, float outer, double strength) {
        int n = 6;
        for (int i = 0; i < n; i++) c.drawPath(q, line(Theme.fade(color, strength), inner + (outer - inner) * (n - i) / n));
    }

    void ring(Canvas c, float x, float y, float r, int color, float width) { c.drawCircle(x, y, r, line(color, width)); }

    RectF box(float l, float t, float r, float b) { box.set(l, t, r, b); return box; }
}
