package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;

/** A key: a plate with an icon, words, or both. The view may be larger than the plate, so that small plates are easy to hit. */
class Key extends View {
    /** Paints what stands on the key, in place of icon and words. */
    interface Face { void paint(Canvas c, Pen pen, RectF r, int ink, int quiet); }

    static final int WEAK = 0, MAIN = 1;                                   // how much it stands out
    static final int ON_SCENE = 0, ON_WOOD = 1, ON_SHEET = 2, PLASTIC = 3, ON_EDGE = 4;      // what it lies on; plastic keys belong to the clip; ON_EDGE: half on wood, nothing shines through

    private final Pen pen = new Pen();
    private final float dp;
    private Theme theme = Theme.DARK;
    private int rank = MAIN, ground = ON_SCENE;
    private float[] radii = {5};
    private float padX, padY;
    private boolean on, dim, toggles, radio, checked, bare, bright;
    private Path icon;
    private Drawable picture;
    private String text = "";
    private float iconSize = 20, textSize = 14;
    private int weight = Pen.MEDIUM;
    private boolean stacked;
    private float zoom = 1;
    private int light;                                                     // little lamp in the corner: 0 none
    private boolean lightOut;
    private Face face;
    private int sign;                                                      // 1: ♯ with an arrow up, -1: ♭ with one down

    Key(Context c) {
        super(c);
        dp = c.getResources().getDisplayMetrics().density;
        setClickable(true);
        setFocusable(true);
        setDefaultFocusHighlightEnabled(false);
    }

    Key look(Theme t, int ground, int rank, float... radii) { theme = t; this.ground = ground; this.rank = rank; this.radii = radii; invalidate(); return this; }
    void round(float... r) { if (!java.util.Arrays.equals(radii, r)) { radii = r; invalidate(); } }
    Key words(String s, float size, int weight) { text = s; textSize = size; this.weight = weight; if (getContentDescription() == null) setContentDescription(s); invalidate(); return this; }
    Key icon(String path, float size) { icon = path == null ? null : Shapes.path(path); iconSize = size; invalidate(); return this; }
    Key picture(Drawable d, float size) { picture = d; iconSize = size; invalidate(); return this; }
    Key stacked() { return stacked(true); }
    Key stacked(boolean v) { stacked = v; return this; }
    void zoom(float v) { if (zoom != v) { zoom = v; invalidate(); } }         // larger on tablets, with all that is on it
    float zoom() { return dp * zoom; }                                      // pixels for one unit
    void ground(int g) { if (ground != g) { ground = g; invalidate(); } }
    Key sign(int s) { sign = s; return this; }
    Key face(Face f) { face = f; return this; }
    Key pad(float x, float y) { if (padX != x || padY != y) { padX = x; padY = y; invalidate(); } return this; }
    Key does(String description, Runnable r) { if (description != null) { setContentDescription(description); setTooltipText(description); } setOnClickListener(v -> r.run()); return this; }
    /** Goes on while the key is held down. */
    Key repeats(Runnable r) {
        setOnLongClickListener(v -> { post(new Runnable() { @Override public void run() { if (isPressed()) { r.run(); postDelayed(this, 70); } } }); return true; });
        return this;
    }
    Key toggles() { toggles = true; return this; }
    Key radio() { radio = true; return this; }
    /** Its words stand out although its plate does not. */
    Key bright() { bright = true; return this; }
    /** Only its words, no plate. */
    Key quiet() { bare = true; return this; }

    /** Told to a screen reader where the key does not light up as a whole. */
    void checked(boolean v) { checked = v; }
    void on(boolean v) { if (on != v) { on = v; invalidate(); } }
    void dim(boolean v) { if (dim != v) { dim = v; invalidate(); } }
    void lamp(int color, boolean out) { if (light != color || lightOut != out) { light = color; lightOut = out; invalidate(); } }

    float textWidth() { return pen.width(text, weight, textSize); }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(resolveSize(getSuggestedMinimumWidth(), w), resolveSize(getSuggestedMinimumHeight(), h)); }

    @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }

    @Override protected void onDraw(Canvas c) {
        float z = dp * zoom;
        c.scale(z, z);
        float w = getWidth() / z, h = getHeight() / z;
        RectF r = new RectF(padX, padY, w - padX, h - padY);
        float[] round = radii.length == 4 && getLayoutDirection() == LAYOUT_DIRECTION_RTL ? new float[] {radii[1], radii[0], radii[3], radii[2]} : radii;      // a row of keys runs the other way there
        Path plate = Shapes.box(r, round);
        Paint p;
        int ink;
        if (ground == PLASTIC) {
            p = pen.fill(0xFF000000);
            p.setShader(Pen.down(r.top, r.bottom, on ? theme.onKey : rank == MAIN ? theme.key : theme.soft));
            c.drawPath(plate, p);
            p.setShader(null);
            RectF e = new RectF(r);
            e.inset(.5f, .5f);
            p = pen.line(0xFF000000, 1);
            p.setShader(Pen.down(e.top, e.bottom, on ? theme.onEdge : rank == MAIN ? theme.keyEdge : theme.softEdge, 0, .3f, 1));
            c.drawPath(Shapes.box(e, round), p);
            p.setShader(null);
        } else {
            int fill = on ? theme.on : ground == ON_SHEET ? rank == MAIN ? theme.sheetMain : theme.sheetWeak : ground == ON_WOOD ? rank == MAIN ? theme.woodMain : theme.woodWeak : ground == ON_EDGE ? 0xFF000000 | (rank == MAIN ? theme.woodMain : theme.woodWeak) : rank == MAIN ? theme.main : sign != 0 ? theme.weakOnScene() : theme.weak;
            if (!bare) c.drawPath(plate, pen.fill(fill));
        }
        ink = on ? theme.onInk : bright || rank == MAIN || ground == ON_SCENE && toggles ? theme.ink : theme.faint;
        if (isPressed() || isFocused()) c.drawPath(plate, pen.fill(Theme.fade(ink, isPressed() ? .14 : .08)));
        if (isFocused()) c.drawPath(plate, pen.line(ink, 1.6f));
        double a = dim || !isEnabled() ? .4 : 1;
        ink = Theme.fade(ink, a);
        float cx = r.centerX(), cy = r.centerY();
        if (sign != 0) { signs(c, cx, cy, ink); return; }
        if (face != null) { face.paint(c, pen, r, ink, Theme.fade(on ? theme.onInk : theme.faint, a)); return; }
        float tw = text.isEmpty() ? 0 : pen.width(text, weight, textSize), size = textSize, room = r.width() - 6;
        boolean glyph = (icon != null || picture != null) && (stacked || text.isEmpty() || iconSize + 5 + tw <= room);      // too narrow for both: the word
        if (tw > room && !(glyph && !stacked)) { size *= room / tw; tw = room; }
        if (stacked && glyph) {
            float gap = Math.min(5, r.height() * .06f), fit = Math.min(1, (r.height() - 6) / (iconSize + gap + size)), icon = iconSize * fit, y = cy - (icon + gap + size * fit) / 2;
            size *= fit;
            glyph(c, cx - icon / 2, y, icon, ink);
            pen.text(c, text, cx, y + icon + gap + size * .82f, .5f, weight, size, ink);
        } else {
            float gap = glyph && !text.isEmpty() ? 5 : 0, x = cx - ((glyph ? iconSize : 0) + gap + tw) / 2;
            if (glyph) glyph(c, x, cy - iconSize / 2, iconSize, ink);
            if (!text.isEmpty()) pen.text(c, text, x + (glyph ? iconSize : 0) + gap, cy + size * .355f, 0, weight, size, ink);
        }
        if (light != 0) {
            float off = Math.min(15, r.width() * .2f), lx = r.right - off, ly = r.top + off;
            if (lightOut) pen.ring(c, lx, ly, 3.2f, Theme.fade(ink, .55), 1.3f);
            else {
                c.drawCircle(lx, ly, 8, pen.fill(Theme.fade(light, .1)));
                c.drawCircle(lx, ly, 6, pen.fill(Theme.fade(light, .16)));
                c.drawCircle(lx, ly, 3.4f, pen.fill(light));
            }
        }
    }

    private void glyph(Canvas c, float x, float y, float iconSize, int ink) {
        if (picture != null) {
            picture.setBounds(0, 0, 48, 48);
            picture.setTint(ink);
            c.save();
            c.translate(x, y);
            c.scale(iconSize / 48, iconSize / 48);
            picture.draw(c);
            c.restore();
        } else pen.icon(c, icon, x, y, iconSize, Math.max(1.35f, iconSize * .073f), ink);
    }

    private void signs(Canvas c, float cx, float cy, int ink) {
        boolean up = sign > 0;
        float s = up ? 1 : -1, ax = cx + s * 10;
        pen.sign(c, up, cx - s * 9 - 3.8f, cy + (up ? 10 : 8.6f), up ? 20 : 19, 1.3f, ink, .5f);
        Path a = new Path();
        a.moveTo(ax - 5.4f, cy + s * 3.5f);
        a.lineTo(ax + 5.4f, cy + s * 3.5f);
        a.lineTo(ax, cy - s * 3.5f);
        a.close();
        c.drawPath(a, pen.fill(Theme.fade(ink, .8)));
    }

    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        info.setClassName(radio ? "android.widget.RadioButton" : toggles ? "android.widget.ToggleButton" : "android.widget.Button");
        info.setCheckable(radio || toggles);
        info.setChecked(on || checked);
    }
}
