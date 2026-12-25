package com.model110.tuner;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;

/** Letters and digits of a segment LCD: every segment is printed on the glass, the dark ones faintly. Leaning 7.5 degrees. */
final class Lcd {
    private static final float LEAN = (float) Math.tan(Math.toRadians(7.5));
    private static final String[] LETTERS = {"C1101010000", "D1010111110", "E1101010101", "F1101000101", "G1101110001", "A1111100101", "B1010111111"};      // see letter()
    private static final String[] DIGITS = {"1110111", "0010010", "1011101", "1011011", "0111010", "1101011", "1101111", "1010010", "1111111", "1111011"};

    private final Canvas c;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final int on, off;
    private float middle;                                                      // height the leaning turns around
    float left, right, top, bottom;                                            // of what was drawn last

    Lcd(Canvas c, int on, int off) { this.c = c; this.on = on; this.off = off; }

    private void piece(boolean lit, float... xy) {
        path.rewind();
        for (int i = 0; i < xy.length; i += 2) {
            float x = xy[i] + (middle - xy[i + 1]) * LEAN;
            if (i == 0) path.moveTo(x, xy[1]); else path.lineTo(x, xy[i + 1]);
        }
        path.close();
        p.setColor(lit ? on : off);
        c.drawPath(path, p);
    }

    private float lean(float x, float y) { return x + (middle - y) * LEAN; }

    /** Bars with pointed ends, around a line from a to b. */
    private void across(boolean lit, float a, float b, float y, float h) { piece(lit, a, y, a + h, y - h, b - h, y - h, b, y, b - h, y + h, a + h, y + h); }
    private void upright(boolean lit, float x, float a, float b, float h) { piece(lit, x, a, x + h, a + h, x + h, b - h, x, b, x - h, b - h, x - h, a + h); }

    /** One of A to G. Segments: top, upper left, upper right, lower left, lower right, bottom; inner spine: upper, middle, lower; right half of the middle. */
    void letter(char l, float cx, float cy, float h) {
        String mask = LETTERS[2];
        for (String s : LETTERS) if (s.charAt(0) == l) mask = s;
        boolean[] m = new boolean[10];
        for (int i = 0; i < 10; i++) m[i] = mask.charAt(i + 1) == '1';
        middle = cy;
        float w = h * .6f, t = h * .118f, g = Math.max(.95f, h * .022f), x0 = cx - w / 2, x1 = x0 + w, y0 = cy - h / 2, y1 = y0 + h;
        float i0 = x0 + t + g * 1.12f, i1 = i0 + t * .96f, cTop = y0 + t * .44f, cBot = y1 - t * .44f, inTop = y0 + t * 1.24f, inBot = y1 - t * 1.24f, half = t * .48f, r0 = i1 + g * .95f, r1 = x1 - t - g * .95f;
        arch(m[0], x0, x1, cTop, y0 - t * .38f, inTop, t, g);
        arch(m[5], x0, x1, cBot, y1 + t * .38f, inBot, t, g);
        piece(m[1], x0, cTop + g * .75f, x0 + t, inTop + g * .75f, x0 + t, cy - g * .55f, x0, cy - g * .55f);
        piece(m[2], x1 - t, inTop + g * .75f, x1, cTop + g * .75f, x1, cy - g * .55f, x1 - t, cy - g * .55f);
        piece(m[3], x0, cy + g * .55f, x0 + t, cy + g * .55f, x0 + t, inBot - g * .75f, x0, cBot - g * .75f);
        piece(m[4], x1 - t, cy + g * .55f, x1, cy + g * .55f, x1, cBot - g * .75f, x1 - t, inBot - g * .75f);
        piece(m[6], i0, inTop + g * .95f, i1, inTop + g * .95f, i1, cy - half - g * .85f, i0, cy - half - g * .85f);
        piece(m[7], i0, cy - half, i1, cy - half, i1, cy + half, i0, cy + half);
        piece(m[8], i0, cy + half + g * .85f, i1, cy + half + g * .85f, i1, inBot - g * .95f, i0, inBot - g * .95f);
        piece(m[9], r0, cy - half, r1, cy - half, r1, cy + half, r0, cy + half);
        left = x0; right = x1; top = y0; bottom = y1;
    }

    private void arch(boolean lit, float x0, float x1, float edge, float peak, float in, float t, float g) {
        path.rewind();
        path.moveTo(lean(x0 + g * .7f, edge), edge);
        path.quadTo(lean((x0 + x1) / 2, peak), peak, lean(x1 - g * .7f, edge), edge);
        path.lineTo(lean(x1 - t - g * .35f, in), in);
        path.lineTo(lean(x0 + t + g * .35f, in), in);
        path.close();
        p.setColor(lit ? on : off);
        c.drawPath(path, p);
    }

    /** Do Re Mi Fa So La Si in two places: a capital and a small vowel. */
    void syllable(String s, float cx, float cy, float h) {
        middle = cy;
        float cw = h * .565f, gap = h * .09f, vw = h * .468f, x0 = cx - (cw + gap + vw) / 2, x1 = x0 + cw, y0 = cy - h / 2, y1 = y0 + h;
        float sp = Math.max(1.05f, h * .023f), d = sp * .70711f, t = Math.max(2.3f, h * .12f), r = t / 2, rm = t * .46f, cl = x0 + r, cr = x1 - r, cm = (x0 + x1) / 2, ch = t * .95f;
        String m = "D1111110000R1111001001M0111100110F1101001000S1100111000L0101010000";
        m = m.substring(Math.max(0, m.indexOf(s.charAt(0))) + 1);
        boolean[] b = new boolean[10];
        for (int i = 0; i < 10; i++) b[i] = m.charAt(i) == '1';
        piece(b[0], x0 + d, y0, x1 - ch, y0, x1 - ch / 2 - d / 2, y0 + ch / 2 - d / 2, x1 - t - d, y0 + t, x0 + t + d, y0 + t);
        piece(b[1], x0, y0 + d, x0 + t, y0 + t + d, x0 + t, cy - r - d, cl, cy - d, x0, cy - r - d);
        piece(b[2], x1 - t, y0 + t + d, x1 - ch / 2 + d / 2, y0 + ch / 2 + d / 2, x1, y0 + ch, x1, cy - r - d, cr, cy - d, x1 - t, cy - r - d);
        piece(b[3], x0, cy + r + d, cl, cy + d, x0 + t, cy + r + d, x0 + t, y1 - t - d, x0, y1 - d);
        piece(b[4], x1 - t, cy + r + d, cr, cy + d, x1, cy + r + d, x1, y1 - ch, x1 - ch / 2 + d / 2, y1 - ch / 2 - d / 2, x1 - t, y1 - t - d);
        piece(b[5], x0 + t + d, y1 - t, x1 - t - d, y1 - t, x1 - ch / 2 - d / 2, y1 - ch / 2 + d / 2, x1 - ch, y1, x0 + d, y1);
        across(b[6], cl + d, cr - d, cy, rm);
        // the slanting strokes of M and R
        float l = x0 + t + sp, q = x1 - t - sp, up = y0 + t + sp, lo = cy - rm - sp, dx = cm - sp / 2 - l, dy = lo - up, wm = t * .8f, tip = wm * .26f, slope = dy / Math.max(1, dx - tip);
        float bh = Math.min(dy * .46f, wm * (float) Math.hypot(1, slope) * .92f), bw = Math.min(dx * .56f, bh / Math.max(.5f, slope));
        piece(b[7], l, up, l + bw, up, cm - sp / 2, lo - bh * .82f, cm - sp / 2, lo, cm - sp / 2 - tip, lo, l, up + bh);
        piece(b[8], q, up, q, up + bh, cm + sp / 2 + tip, lo, cm + sp / 2, lo, cm + sp / 2, lo - bh * .82f, q - bw, up);
        float rc = cy + rm + sp, rf = y1 - t - sp, rw = t * .86f, a0 = l + (q - l) * .04f, a1 = a0 + rw * 1.12f;
        piece(b[9], a0, rc, a1, rc, q, rf - rw * .42f, q, rf, q - rw * 1.08f, rf);

        float vx0 = x1 + gap, vx1 = vx0 + vw, vt = y1 - h * .665f, tv = Math.max(2, h * .104f), rv = tv / 2, sv = Math.max(.95f, sp * .9f), dv = sv * .70711f;
        float a = vx0 + rv, e = vx1 - rv, ty = vt + rv, by = y1 - rv, my = (vt + y1) / 2;
        String v = "o10111110e11111100a11101110i00011001";
        v = v.substring(Math.max(0, v.indexOf(s.charAt(1))) + 1);
        across(v.charAt(0) == '1', a + dv, e - dv, ty, rv);
        across(v.charAt(1) == '1', a + dv, e - dv, my, tv * .46f);
        across(v.charAt(2) == '1', a + dv, e - dv, by, rv);
        upright(v.charAt(3) == '1', a, ty + dv, my - dv, rv);
        upright(v.charAt(4) == '1', a, my + dv, by - dv, rv);
        upright(v.charAt(5) == '1', e, ty + dv, my - dv, rv);
        upright(v.charAt(6) == '1', e, my + dv, by - dv, rv);
        float dot = rv * 1.04f, dc = vt - tv * 1.25f;
        piece(v.charAt(7) == '1', a - dot, dc - dot * .72f, a + dot, dc - dot * .72f, a + dot, dc + dot * .22f, a, dc + dot * 1.22f, a - dot, dc + dot * .22f);
        left = x0; right = vx1; top = y0; bottom = y1;
    }

    /** @param digit 0 to 9, or below zero for none */
    void digit(int digit, float cx, float cy, float h) {
        float keep = middle;
        middle = cy;
        String m = digit < 0 ? "0000000" : DIGITS[digit % 10];
        float w = h * .56f, t = Math.max(2, h * .134f), r = t / 2, g = Math.max(.82f, h * .025f) * .70711f, x1 = cx - w / 2 + r, x2 = cx + w / 2 - r, y1 = cy - h / 2 + r, y3 = cy + h / 2 - r;
        across(m.charAt(0) == '1', x1 + g, x2 - g, y1, r);
        upright(m.charAt(1) == '1', x1, y1 + g, cy - g, r);
        upright(m.charAt(2) == '1', x2, y1 + g, cy - g, r);
        across(m.charAt(3) == '1', x1 + g, x2 - g, cy, r * .94f);
        upright(m.charAt(4) == '1', x1, cy + g, y3 - g, r);
        upright(m.charAt(5) == '1', x2, cy + g, y3 - g, r);
        across(m.charAt(6) == '1', x1 + g, x2 - g, y3, r);
        middle = keep;
    }

    void sharp(boolean lit, float x, float y, float h) {
        float w = h * .68f, v = Math.max(1.5f, h * .115f), t = Math.max(1.9f, h * .148f), k = h * .11f / w, u0 = x + w * .22f, u1 = u0 + v, u2 = x + w * .66f, u3 = u2 + v;
        path.rewind();
        path.setFillType(Path.FillType.WINDING);
        leg(u0, u1, y + h * .05f, y + h); leg(u2, u3, y, y + h * .95f);
        for (float at : new float[] {.34f, .65f}) {
            float a = y + h * at, b = a - k * w;
            path.moveTo(lean(x, a), a); path.lineTo(lean(x + w, b), b); path.lineTo(lean(x + w, b + t), b + t); path.lineTo(lean(x, a + t), a + t); path.close();
        }
        p.setColor(lit ? on : off);
        c.drawPath(path, p);
    }

    private void leg(float a, float b, float y0, float y1) { path.moveTo(lean(a, y0), y0); path.lineTo(lean(b, y0), y0); path.lineTo(lean(b, y1), y1); path.lineTo(lean(a, y1), y1); path.close(); }

    void flat(boolean lit, float x, float y, float h) {
        float w = h * .56f, s = Math.max(1.8f, w * .22f), b = y + h, j = y + h * .43f, i = x + s;
        c.save();
        c.translate(middle * LEAN, 0);
        c.skew(-LEAN, 0);
        path.rewind();
        path.setFillType(Path.FillType.EVEN_ODD);
        path.moveTo(x, y + s * .45f); path.lineTo(i, y); path.lineTo(i, j + h * .05f);
        path.cubicTo(x + w * .54f, j - h * .11f, x + w * 1.04f, j - h * .01f, x + w * 1.02f, j + h * .19f);
        path.cubicTo(x + w, j + h * .37f, x + w * .46f, b - h * .12f, x + s * .35f, b);
        path.lineTo(x, b); path.close();
        path.moveTo(i, j + h * .13f);
        path.cubicTo(x + w * .5f, j + h * .02f, x + w * .73f, j + h * .09f, x + w * .71f, j + h * .21f);
        path.cubicTo(x + w * .69f, j + h * .32f, x + w * .38f, b - h * .16f, i, b - h * .11f);
        path.close();
        p.setColor(lit ? on : off);
        c.drawPath(path, p);
        path.setFillType(Path.FillType.WINDING);
        c.restore();
    }
}
