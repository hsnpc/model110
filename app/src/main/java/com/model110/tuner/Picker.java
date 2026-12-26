package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.View;
import android.view.ViewGroup;

import java.util.function.IntConsumer;

/** A plate with keys to choose one of, opened from the key that shows the present one: the instruments of Basic, the octaves of Pro. */
final class Picker extends ViewGroup {
    private final Theme theme;
    private final View from;
    private final float dp, wide, high;
    private final int columns, rows;
    private final int[] bars;
    private final Runnable closed;
    private final Pen pen = new Pen();
    private final RectF plate = new RectF();

    /** @param pictures one for each word, or null; @param now the present one; @param high height of a key in dp */
    Picker(Context tr, Theme theme, View from, float dp, int[] bars, int columns, float high, String[] words, int[] pictures, int now, IntConsumer chosen, Runnable closed) {
        super(tr);
        this.theme = theme; this.from = from; this.dp = dp; this.bars = bars; this.closed = closed; this.columns = columns;
        rows = (words.length + columns - 1) / columns;
        this.high = 20 + rows * high + (rows - 1) * 4;
        wide = pictures == null ? 250 : 330;
        setWillNotDraw(false);
        setLayoutDirection(LAYOUT_DIRECTION_LTR);
        setOnClickListener(v -> close());
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        for (int i = 0; i < words.length; i++) {
            int n = i, col = i % columns, row = i / columns;
            boolean l = col == 0, r = col == columns - 1, t = row == 0, b = row == rows - 1;
            Key k = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, t && l ? 14 : 5, t && r ? 14 : 5, b && r ? 14 : 5, b && l ? 14 : 5).stacked().words(words[i], pictures == null ? 14.5f : 13.5f, Pen.MEDIUM).radio();
            if (pictures != null) k.picture(tr.getDrawable(pictures[i]).mutate(), 58);
            k.on(i == now);
            k.setOnClickListener(v -> { close(); chosen.accept(n); });
            addView(k);
        }
    }

    /** Beside the plate a tap closes; between its keys nothing happens. */
    @Override public boolean onTouchEvent(android.view.MotionEvent e) { return plate.contains(e.getX(), e.getY()) || super.onTouchEvent(e); }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(MeasureSpec.getSize(w), MeasureSpec.getSize(h)); }

    @Override protected void onLayout(boolean ch, int l, int t, int r, int b) {
        float m = 8 * dp, w = Math.min(wide * dp, r - l - bars[0] - bars[2] - 2 * m), h = Math.min(high * dp, b - t - bars[1] - bars[3] - 2 * m);
        float x = Math.max(bars[0] + m, Math.min(from.getRight() - w + 10 * dp, r - l - bars[2] - m - w));
        float y = from.getTop() - h - 8 * dp;
        if (y < bars[1] + m) { y = Math.max(bars[1] + m, Math.min(from.getTop(), b - t - bars[3] - m - h)); x = Math.max(bars[0] + m, from.getLeft() - w - 8 * dp); }       // no room above: beside it
        plate.set(x, y, x + w, y + h);
        float kw = (w - 20 * dp - (columns - 1) * 4 * dp) / columns, kh = (h - 20 * dp - (rows - 1) * 4 * dp) / rows;
        for (int i = 0; i < getChildCount(); i++) { float kx = x + 10 * dp + (i % columns) * (kw + 4 * dp), ky = y + 10 * dp + (i / columns) * (kh + 4 * dp); getChildAt(i).layout(Math.round(kx), Math.round(ky), Math.round(kx + kw), Math.round(ky + kh)); }
    }

    @Override protected void onDraw(Canvas c) {
        c.save();                                                        // the keys on it are drawn with the same canvas
        c.scale(dp, dp);
        RectF q = new RectF(plate.left / dp, plate.top / dp, plate.right / dp, plate.bottom / dp);
        for (int i = 8; i > 0; i--) { RectF s = new RectF(q); s.inset(-i * 2, -i * 2); s.offset(0, 5); c.drawRoundRect(s, 22 + i * 2, 22 + i * 2, pen.fill(Theme.fade(theme.light ? 0xFF262B33 : 0xFF000000, theme.light ? .022 : .06))); }
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(q.top, q.bottom, theme.sheet));
        c.drawPath(Shapes.box(q, 22), p);
        p.setShader(null);
        c.drawPath(Shapes.box(q, 22), pen.line(theme.sheetEdge, 1));
        c.restore();
    }

    void close() { ViewGroup p = (ViewGroup) getParent(); if (p != null) p.removeView(this); closed.run(); }
}
