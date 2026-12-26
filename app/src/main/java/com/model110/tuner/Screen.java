package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Path;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityManager;
import android.view.accessibility.AccessibilityNodeInfo;

/** What Basic and Pro have in common: the row at the top, and how things are put in their places. */
abstract class Screen extends ViewGroup {
    /** What a screen asks of the app. */
    interface Host {
        void click(boolean high);
        void clunk(boolean down);
        void say(int text);
        void say(CharSequence text);
        void changedSettings();                                // keep them, tell the engine
        void openSettings(int tab);
        void openLanguage();
        void openHelp();
        void openAbout();
        void open(boolean pro);
        void pickInstrument(View from);
        void openPresets(boolean save);
        void askMic();
        void backNeeded();                                     // something to close has come or gone
    }

    static final int NO_LEAVE = 1, NO_START = 2;               // the app may not use the microphone, or it does not open

    final Tuner tuner;
    final Settings set;
    final Host host;
    final Context tr;                                          // speaks the language of the app
    final Theme theme;
    final float dp;
    final int[] bars = new int[4];                             // system bars and cutouts, in pixels
    final Key basic, pro;
    int trouble;
    private final Word[] words = new Word[3];
    private final AccessibilityManager readers;

    Screen(Context tr, Tuner tuner, Theme theme, Host host, boolean inPro, boolean plastic) {
        super(tr);
        this.tr = tr; this.tuner = tuner; this.theme = theme; this.host = host;
        set = tuner.set;
        readers = (AccessibilityManager) tr.getSystemService(Context.ACCESSIBILITY_SERVICE);
        dp = tr.getResources().getDisplayMetrics().density;
        words[0] = new Word(tr, Shapes.GLOBE, tr.getString(R.string.language), host::openLanguage);
        words[1] = new Word(tr, Shapes.HELP, tr.getString(R.string.help), host::openHelp);
        words[2] = new Word(tr, Shapes.INFO, tr.getString(R.string.about), host::openAbout);
        int ground = plastic ? Key.PLASTIC : Key.ON_SCENE;
        basic = new Key(tr).look(theme, ground, Key.WEAK, 14, 5, 5, 14).words(tr.getString(R.string.basic), 13.5f, Pen.MEDIUM).pad(0, 8).radio();
        pro = new Key(tr).look(theme, ground, Key.WEAK, 5, 14, 14, 5).words(tr.getString(R.string.pro), 13.5f, Pen.MEDIUM).pad(0, 8).radio();
        (inPro ? pro : basic).on(true);
        (inPro ? basic : pro).does(null, () -> host.open(!inPro));
    }

    /** Adds the row at the top; what is added before lies below it. */
    void addTop() { for (Word w : words) addView(w); addView(basic); addView(pro); }

    Key add(Key k) { addView(k); return k; }

    /** After anything but needle and strobe has changed. */
    abstract void update();
    /** For every picture. */
    abstract void draw();
    abstract boolean wide();
    /** What the picture says, for a screen reader; and the view that says it. */
    abstract String words();
    abstract View picture();
    /** Something lies over the keys that Back closes first. */
    boolean covered() { return false; }
    void uncover() {}

    void trouble(int v) { if (trouble != v) { trouble = v; update(); } }

    void bars(int l, int t, int r, int b) { bars[0] = l; bars[1] = t; bars[2] = r; bars[3] = b; requestLayout(); }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(MeasureSpec.getSize(w), MeasureSpec.getSize(h)); }

    // ---- a screen reader ----

    private boolean telling;
    private String settled = "";
    void tellSoon() { if (!telling && readers.isEnabled()) { telling = true; postDelayed(tell, 300); } }

    /** Gives it the note once it has settled, not every quiver of it. It is there to be read, not spoken by itself: the microphone would hear it. */
    private final Runnable tell = new Runnable() {
        @Override public void run() {
            String s = words();
            if (s.equals(settled)) { telling = false; View p = picture(); if (!s.contentEquals(p.getContentDescription() == null ? "" : p.getContentDescription())) p.setContentDescription(s); }
            else { settled = s; postDelayed(this, 300); }
        }
    };

    // ---- places ----

    /** The words at the top: all three where there is ample room, else only Language, else none. */
    void row(float left, float right, float top, float u, boolean wide) {
        float room = (right - left) / u, all = 0, one = 0;
        for (int i = 0; i < 3; i++) { all += words[i].wide(true) + (i > 0 ? 12 : 0); one += words[i].wide(i == 0) + (i > 0 ? 12 : 0); }
        int say = all + (wide ? 0 : 20) <= room ? 3 : one + (wide ? 0 : 12) <= room ? 1 : 0;
        float x = left, mid = top + 16 * u;
        for (int i = 0; i < 3; i++) { words[i].say(i < say, u); float ww = words[i].wide(i < say) * u; at(words[i], x - 6 * u, mid - 24 * u, x + ww + 6 * u, mid + 24 * u); x += ww + 12 * u; }
    }

    /** Only their icons, up to the keys at the right; the name of the device stands before them. */
    void icons(float right, float top, float u) {
        float mid = top + 16 * u, step = 34 * u, x = right - 3 * step - 2.5f * u;
        for (int i = 0; i < 3; i++) { words[i].say(false, u); at(words[i], x - 6 * u, mid - 24 * u, x + 25 * u, mid + 24 * u); x += step; }
    }

    void halves(Place.Box b, Key a, Key c, float more, float u) {
        float m = (b.l + b.r) / 2;
        more *= u;
        at(a, b.l, b.t - more, m - 2 * u, b.b + more);
        at(c, m + 2 * u, b.t - more, b.r, b.b + more);
    }

    void at(View v, Place.Box b) { if (v == null) return; if (b == null) v.layout(0, 0, 0, 0); else at(v, b.l, b.t, b.r, b.b); }

    void at(View v, float l, float t, float r, float b) { v.layout(Math.round(l * dp) + bars[0], Math.round(t * dp) + bars[1], Math.round(r * dp) + bars[0], Math.round(b * dp) + bars[1]); }

    /** A small button of the row at the top: icon and word, no plate. */
    private final class Word extends View {
        private final Pen pen = new Pen();
        private final Path icon;
        private final String text;
        private boolean say;
        private float zoom = 1;

        Word(Context c, String icon, String text, Runnable open) {
            super(c);
            this.icon = Shapes.path(icon);
            this.text = text;
            setContentDescription(text);
            setFocusable(true);
            setDefaultFocusHighlightEnabled(false);
            setOnClickListener(v -> { host.click(false); open.run(); });
        }

        float wide(boolean said) { return 19 + (said ? 3.5f + pen.width(text, Pen.MEDIUM, 13.5f) : 0); }
        void say(boolean v, float u) { if (say != v || zoom != u) { say = v; zoom = u; invalidate(); } }
        @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }

        @Override protected void onDraw(Canvas c) {
            float z = dp * zoom;
            c.scale(z, z);
            int ink = Theme.fade(theme.ink, isPressed() ? .5 : .88);
            if (isFocused()) c.drawRoundRect(pen.box(1, 8, getWidth() / z - 1, 40), 8, 8, pen.line(theme.ink, 1.4f));
            pen.icon(c, icon, 6, 14.5f, 19, 1.4f, ink);
            if (say) pen.text(c, text, 28.5f, 28.9f, 0, Pen.MEDIUM, 13.5f, ink);
        }

        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo i) { super.onInitializeAccessibilityNodeInfo(i); i.setClassName("android.widget.Button"); }
    }

    /** The place of a string's key, to tap on. In Poly a tap picks the string too. */
    abstract class StringKey extends View {
        final int i;
        private final Pen pen = new Pen();
        StringKey(Context c, int i, Runnable tap) { super(c); this.i = i; setFocusable(true); setDefaultFocusHighlightEnabled(false); setOnClickListener(v -> { host.click(false); tap.run(); host.changedSettings(); }); }
        abstract boolean picked();
        abstract String name();
        void describe() { setContentDescription(name()); setSelected(picked()); }
        @Override protected void onDraw(Canvas c) { if (isFocused()) { c.scale(dp, dp); c.drawRoundRect(pen.box(1, 1, getWidth() / dp - 1, getHeight() / dp - 1), 14, 14, pen.line(theme.ink, 1.6f)); } }
        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo n) { super.onInitializeAccessibilityNodeInfo(n); n.setClassName("android.widget.ToggleButton"); n.setCheckable(true); n.setChecked(isSelected()); }
    }
}
