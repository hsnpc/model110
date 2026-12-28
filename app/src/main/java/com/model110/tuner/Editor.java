package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.View;
import android.view.ViewGroup;

/** The pitch editor: lies over the keys of Pro and moves one string or all of them by semitones, while strobe and strings stay in view. */
final class Editor extends ViewGroup {
    private final ProTuner tuner;
    private final Screen.Host host;
    private final Context tr;
    private final Theme theme;
    private final float dp;
    private final Pen pen = new Pen();
    private final Key back, cancel, done, one, every, down, up;
    private final Ruler ruler;
    private final RectF title = new RectF();
    private float zoom = 1;
    private float barRight, barFoot;                               // what the system bars cover of it
    private boolean low, sheet;                                    // low: little room, two rows; sheet: as the sheet below it, else a card

    Editor(Context tr, ProTuner tuner, Theme theme, Screen.Host host, Runnable close) {
        super(tr);
        this.tr = tr; this.tuner = tuner; this.theme = theme; this.host = host;
        dp = tr.getResources().getDisplayMetrics().density;
        setWillNotDraw(false);
        setClickable(true);
        setFocusable(false);
        back = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 12).words(t(R.string.all_back), 13.5f, Pen.MEDIUM).icon(Shapes.RESET, 17).does(null, () -> { host.click(true); tuner.reset(); host.changedSettings(); }));
        cancel = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 12).words(t(R.string.cancel), 14, Pen.MEDIUM).does(null, () -> { host.click(false); tuner.done(false); close.run(); }));
        done = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 12).words(t(R.string.done), 14, Pen.MEDIUM).does(null, () -> { host.click(true); tuner.done(true); close.run(); }));
        done.on(true);
        one = add(new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, 12, 5, 5, 12).words(t(R.string.this_string), 14, Pen.MEDIUM).radio().does(null, () -> { host.click(false); tuner.editAll(false); }));
        every = add(new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, 5, 12, 12, 5).words(tr.getString(R.string.every_string, tuner.preset.strings.length), 14, Pen.MEDIUM).radio().does(null, () -> { host.click(false); tuner.editAll(true); }));
        addView(ruler = new Ruler(tr, theme, new Ruler.Does() {
            @Override public boolean step(int by) { return Editor.this.step(by); }
            @Override public int room(boolean up) { return tuner.room(up); }
            @Override public void paint(Canvas c, Pen p, RectF r, int by, int ink, int quiet) { cell(c, p, r, by, ink, quiet); }
        }));
        down = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 13, 5, 5, 13).face((c, p, r, ink, quiet) -> big(c, p, r, false, ink)).does(t(R.string.semitone_down), () -> step(-1)));
        up = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 5, 13, 13, 5).face((c, p, r, ink, quiet) -> big(c, p, r, true, ink)).does(t(R.string.semitone_up), () -> step(1)));
    }

    private String t(int id) { return tr.getString(id); }
    private Key add(Key k) { addView(k); return k; }

    private boolean step(int by) {
        if (by == 0) return true;
        if (tuner.room(by > 0) < Math.abs(by)) { host.click(false); host.say(R.string.say_far); return false; }
        boolean ok = tuner.step(by) == Tuner.STEPPED;
        host.click(shift() == 0);
        if (ok) host.changedSettings();
        return ok;
    }

    /** How far the string, or all of them together, is moved now. */
    private int shift() { return tuner.all ? tuner.whole : tuner.shift(tuner.sel); }

    /** To be told before it gets its place. */
    void shape(float zoom, boolean low, boolean sheet, float barRight, float barFoot) {
        if (this.barRight != barRight || this.barFoot != barFoot || this.low != low || this.zoom != zoom) requestLayout();
        this.zoom = zoom; this.low = low; this.sheet = sheet; this.barRight = barRight; this.barFoot = barFoot;
    }

    void update() {
        int n = tuner.preset.strings.length;
        one.on(!tuner.all); every.on(tuner.all);
        every.words(tr.getString(R.string.every_string, n), 14, Pen.MEDIUM).setContentDescription(tr.getString(R.string.every_string, n));
        every.dim(n < 2);
        for (int i = 0; i < getChildCount(); i++) if (getChildAt(i) instanceof Key) ((Key) getChildAt(i)).zoom(zoom);
        ruler.zoom(zoom);
        ruler.show(tuner.all ? "all" : tuner.preset.strings[tuner.sel].num, shift(), (tuner.all ? t(R.string.every_short) : tuner.nameOf(tuner.sel).full()) + ", " + (shift() == 0 ? t(R.string.usual) : Board.signed(shift())));
        invalidate();
    }

    private void cell(Canvas c, Pen p, RectF r, int by, int ink, int quiet) {
        int m = tuner.midi(tuner.sel) + by, to = shift() + by;
        if (m < Tuner.LOW || m > Tuner.HIGH) return;
        if (tuner.all) {                                               // all strings: by how much, not whose note
            String a = to == 0 ? t(R.string.usual) : Board.signed(to), b = to > 0 ? tr.getString(R.string.capo_n, to) : "";
            float size = Math.min(to == 0 ? 14 : 18, r.height() * .38f), small = Math.min(11.5f, r.height() * .25f);
            size *= Math.min(1, (r.width() - 6) / p.width(a, Pen.MEDIUM, size));
            if (!b.isEmpty()) small *= Math.min(1, (r.width() - 4) / p.width(b, Pen.MEDIUM, small));
            p.text(c, a, r.centerX(), r.centerY() + size * (b.isEmpty() ? .355f : .06f), .5f, Pen.MEDIUM, size, moved(to, ink));
            p.text(c, b, r.centerX(), r.centerY() + size * .06f + small * 1.4f, .5f, Pen.MEDIUM, small, quiet);
            return;
        }
        Notes.Name n = tuner.name(m);
        String s = to == 0 ? t(R.string.usual) : Board.signed(to);
        float size = Math.min(18.5f, r.height() * .4f), small = Math.min(12.5f, r.height() * .28f);
        size *= Math.min(1, (r.width() - 6) / p.width(n, Pen.MEDIUM, size, size * .62f));
        small *= Math.min(1, (r.width() - 4) / p.width(s, Pen.MEDIUM, small));
        p.name(c, n, r.centerX(), r.centerY() + size * .02f, Pen.MEDIUM, size, ink, size * .62f, quiet);
        p.text(c, s, r.centerX(), r.centerY() + size * .02f + small * 1.45f, .5f, Pen.MEDIUM, small, moved(to, quiet));
    }

    /** A colour that tells up and down, as faint as the one it comes from. */
    private int moved(int by, int color) { return by == 0 ? color : Theme.mix(color, theme.movedText(by) & 0xFFFFFF | color & 0xFF000000, .75); }

    private void big(Canvas c, Pen p, RectF r, boolean sharp, int ink) {
        String s = low ? "" : t(sharp ? R.string.semitone_up : R.string.semitone_down);
        float size = 15, w = s.isEmpty() ? 0 : p.width(s, Pen.MEDIUM, size), z = Math.min(1, (r.width() - 34) / Math.max(1, w)), x = r.centerX() - (w * z + (s.isEmpty() ? 5 : 15)) / 2, y = r.centerY();
        size *= z;
        if (!sharp) { p.sign(c, false, x, y + 8, 17, 1.3f, ink, .5f); x += 15; }
        p.text(c, s, x, y + size * .355f, 0, Pen.MEDIUM, size, ink);
        if (sharp) p.sign(c, true, x + w * z + (s.isEmpty() ? 0 : 8), y + 8.6f, 18, 1.3f, ink, .5f);
    }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(MeasureSpec.getSize(w), MeasureSpec.getSize(h)); }

    @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
        float z = dp * zoom, w = (r - l) / z, h = (b - t) / z, side = sheet ? 24 : 12, top = sheet ? 12 : 10, foot = 10 + barFoot / zoom, gap = 7, room = h - top - foot;
        if (w < 384) side = Math.min(side, 16);
        float x = side, inner = w - 2 * side - barRight / zoom, small = Math.min(44, inner * .17f);
        if (low) {
            float a = Math.min(38, (room - gap) * .45f), y2 = top + a + gap, h2 = room - a - gap, bw = Math.min(44, a + 6);
            back.words("", 13.5f, Pen.MEDIUM).setContentDescription(t(R.string.all_back));
            at(back, x, top, bw, a); at(done, x + inner - 54, top, 54, a); at(cancel, x + inner - 112, top, 54, a);
            float sw = Math.min(78, (inner - bw - 122) * .3f);
            at(every, x + inner - 118 - sw, top, sw, a); at(one, x + inner - 121 - 2 * sw, top, sw, a);
            title.set(x + bw + 6, top, x + inner - 126 - 2 * sw, top + a);
            at(down, x, y2, small, h2); at(up, x + inner - small, y2, small, h2);
            at(ruler, x + small + 3, y2, inner - 2 * small - 6, h2);
            return;
        }
        back.words(this.t(R.string.all_back), 13.5f, Pen.MEDIUM);
        float k = (room - 3 * gap) / 176, y = top, bw = back.textWidth() + 40;
        at(back, x, y, bw, 37 * k); at(done, x + inner - 56, y, 56, 37 * k); at(cancel, x + inner - 116, y, 56, 37 * k);
        title.set(x + bw + 6, y, x + inner - 122, y + 37 * k);
        y += 37 * k + gap;
        at(one, x, y, inner / 2 - 2, 35 * k); at(every, x + inner / 2 + 2, y, inner / 2 - 2, 35 * k);
        y += 35 * k + gap;
        at(ruler, x, y, inner, 60 * k);
        y += 60 * k + gap;
        at(down, x, y, inner / 2 - 2, 44 * k); at(up, x + inner / 2 + 2, y, inner / 2 - 2, 44 * k);
    }

    private void at(View v, float l, float t, float w, float h) { float z = dp * zoom; v.layout(Math.round(l * z), Math.round(t * z), Math.round((l + w) * z), Math.round((t + h) * z)); }

    @Override protected void onDraw(Canvas c) {
        float z = dp * zoom;
        c.save();
        c.scale(z, z);
        float w = getWidth() / z, h = getHeight() / z, r = sheet ? 28 : 20;
        RectF b = new RectF(sheet ? -1 : .5f, .5f, w + (sheet ? 1 : -.5f), sheet ? h + 40 : h - .5f);
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(0, h, theme.sheet));
        c.drawPath(Shapes.box(b, sheet ? new float[] {r, r, 0, 0} : new float[] {r}), p);
        p.setShader(null);
        c.drawPath(Shapes.box(b, sheet ? new float[] {r, r, 0, 0} : new float[] {r}), pen.line(theme.sheetEdge, 1));
        // whose note it is
        String a = tuner.all ? tr.getString(R.string.every_string, tuner.preset.strings.length) : tr.getString(tuner.base.up ? R.string.key_n : R.string.string_n, tuner.preset.strings[tuner.sel].num, tuner.nameOf(tuner.sel).full()), s = shift() == 0 ? "" : "  " + Board.signed(shift());
        float size = 15.5f, wide = pen.width(a + s, Pen.MEDIUM, size);
        size *= Math.min(1, title.width() / wide);
        if (title.width() > 30) {
            float x = title.centerX() - pen.width(a + s, Pen.MEDIUM, size) / 2, y = title.centerY() + size * .355f;
            pen.text(c, a, x, y, 0, Pen.MEDIUM, size, theme.ink);
            pen.text(c, s, x + pen.width(a, Pen.MEDIUM, size), y, 0, Pen.MEDIUM, size, theme.movedText(shift()));
        }
        c.restore();
    }
}
