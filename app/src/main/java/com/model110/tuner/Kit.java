package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.text.SpannableString;
import android.text.style.ReplacementSpan;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.function.IntConsumer;

/** Parts of the settings page and the other sheets, in the colours of a theme. */
final class Kit {
    final Context c;
    final Theme theme;
    final float dp, grow;                                                    // grow: the phone's font size, but not beyond what the pages can hold
    private final Runnable click;                                            // sounds when something is touched

    Kit(Context c, Theme theme, Runnable click) { this.c = c; this.theme = theme; this.click = click; dp = c.getResources().getDisplayMetrics().density; grow = Math.max(1, Math.min(1.3f, c.getResources().getConfiguration().fontScale)); }

    int px(float v) { return Math.round(v * dp); }

    TextView text(CharSequence s, float size, int weight, int color) { return plain(s, size * grow, weight, color); }

    /** Text of pages that are only read: as large as the phone is set to. */
    TextView reading(CharSequence s, float size, int weight, int color) { return plain(whole(s), size * Math.max(1, c.getResources().getConfiguration().fontScale), weight, color); }

    /** Korean breaks its lines between words, not inside them. */
    private static CharSequence whole(CharSequence s) { return s.toString().replaceAll("(?<=[\\uAC00-\\uD7A3])(?=[\\uAC00-\\uD7A3])", "\u2060"); }

    private TextView plain(CharSequence s, float size, int weight, int color) {
        TextView t = new TextView(c);
        t.setText(signs(s));
        t.setTypeface(Pen.jost(weight));
        t.setTextSize(TypedValue.COMPLEX_UNIT_PX, size * dp);
        t.setTextColor(color);
        t.setLineSpacing(0, 1.12f);
        return t;
    }

    private static CharSequence signs(CharSequence s) {
        SpannableString q = null;
        for (int i = 0; i < s.length(); i++) if (s.charAt(i) == '♯' || s.charAt(i) == '♭') {
            if (q == null) q = new SpannableString(s);
            q.setSpan(new Sign(s.charAt(i) == '♯'), i, i + 1, 0);
        }
        return q == null ? s : q;
    }

    /** ♯ and ♭ from the art instead of the phone's thin ones; to a screen reader they stay letters. */
    private static final class Sign extends ReplacementSpan {
        private final Pen pen = new Pen();
        private final boolean sharp;
        Sign(boolean sharp) { this.sharp = sharp; }
        @Override public int getSize(Paint p, CharSequence s, int from, int to, Paint.FontMetricsInt f) { return Math.round(pen.width(sharp ? "♯" : "♭", Pen.MEDIUM, p.getTextSize())); }
        @Override public void draw(Canvas c, CharSequence s, int from, int to, float x, int top, int y, int bottom, Paint p) { pen.text(c, sharp ? "♯" : "♭", x, y, 0, Pen.MEDIUM, p.getTextSize(), p.getColor()); }
    }

    LinearLayout column() { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.VERTICAL); return l; }

    private static final int BETWEEN = 36;                                   // two columns, in dp

    /** How many pieces make the first of two columns so that both are as equal in height as may be. @param wide room for both, in dp */
    int half(LinearLayout l, float wide) {
        int n = l.getChildCount(), i = 0, all = 0, above = 0, w = View.MeasureSpec.makeMeasureSpec((px(wide) - px(BETWEEN)) / 2, View.MeasureSpec.EXACTLY);
        int[] h = new int[n];
        for (int k = 0; k < n; k++) { View v = l.getChildAt(k); int own = v.getLayoutParams().height; if (own <= 0) v.measure(w, 0); all += h[k] = own > 0 ? own : v.getMeasuredHeight(); }
        while (above + h[i] / 2 < all / 2) above += h[i++];
        return i < n && h[i] <= px(2) ? i + 1 : i;                             // a line does not begin a column
    }

    /** What stands below each other in two columns instead, i pieces in the first. */
    View halves(LinearLayout first, int i) {
        LinearLayout both = new LinearLayout(c), second = column();
        while (first.getChildCount() > i) { View v = first.getChildAt(i); ViewGroup.LayoutParams p = v.getLayoutParams(); first.removeViewAt(i); second.addView(v, p); }
        LinearLayout.LayoutParams a = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1), b = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        b.setMarginStart(px(BETWEEN));
        both.addView(first, a);
        both.addView(second, b);
        return both;
    }

    /** Name on the left, what can be set on the right; below each other where they do not fit side by side. */
    View row(CharSequence label, String note, View control) {
        Row r = new Row(c);
        LinearLayout words = column();
        words.addView(text(label, 15, Pen.MEDIUM, theme.ink));
        if (note != null) words.addView(text(note, 12.5f, Pen.MEDIUM, theme.faint));
        r.addView(words);
        r.addView(control);
        return r;
    }

    private final class Row extends ViewGroup {
        private boolean two;
        private final Paint line = new Paint();
        Row(Context c) { super(c); setWillNotDraw(false); line.setColor(theme.line); }

        @Override protected void onMeasure(int ws, int hs) {
            int w = MeasureSpec.getSize(ws), gap = px(14), free = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
            View a = getChildAt(0), b = getChildAt(1);
            boolean stretch = b instanceof Slider;
            a.measure(MeasureSpec.makeMeasureSpec(w, MeasureSpec.AT_MOST), free);
            b.measure(stretch ? MeasureSpec.makeMeasureSpec(Math.max(px(150), w - a.getMeasuredWidth() - gap), MeasureSpec.EXACTLY) : MeasureSpec.makeMeasureSpec(w, MeasureSpec.AT_MOST), free);
            two = a.getMeasuredWidth() + gap + b.getMeasuredWidth() > w;
            if (two && b instanceof Toggle) { a.measure(MeasureSpec.makeMeasureSpec(w - gap - b.getMeasuredWidth(), MeasureSpec.AT_MOST), free); two = false; }
            if (two) b.measure(MeasureSpec.makeMeasureSpec(w, MeasureSpec.EXACTLY), free);
            int h = two ? a.getMeasuredHeight() + b.getMeasuredHeight() + px(22) : Math.max(px(47), Math.max(a.getMeasuredHeight() + px(12), b.getMeasuredHeight() + px(2)));
            setMeasuredDimension(w, h);
        }

        @Override protected void onLayout(boolean ch, int l, int t, int r, int b) {
            View a = getChildAt(0), k = getChildAt(1);
            int w = r - l, h = b - t;
            boolean back = getLayoutDirection() == LAYOUT_DIRECTION_RTL;
            int ax = back ? w - a.getMeasuredWidth() : 0, kx = back ? 0 : w - k.getMeasuredWidth();
            int ay = two ? px(8) : (h - a.getMeasuredHeight()) / 2, ky = two ? h - px(8) - k.getMeasuredHeight() : (h - k.getMeasuredHeight()) / 2;
            a.layout(ax, ay, ax + a.getMeasuredWidth(), ay + a.getMeasuredHeight());
            k.layout(kx, ky, kx + k.getMeasuredWidth(), ky + k.getMeasuredHeight());
        }

        @Override protected void onDraw(Canvas c) { if (((ViewGroup) getParent()).indexOfChild(this) < ((ViewGroup) getParent()).getChildCount() - 1) c.drawRect(0, getHeight() - Math.max(1, dp), getWidth(), getHeight(), line); }
    }

    /** One of several, each on a key of its own. */
    ViewGroup choice(int now, IntConsumer chosen, String... names) {
        LinearLayout l = new LinearLayout(c);
        for (int i = 0; i < names.length; i++) {
            final int n = i;
            boolean first = i == 0, last = i == names.length - 1;
            Key k = new Key(c).look(theme, Key.ON_SHEET, Key.WEAK, first ? 11 : 4, last ? 11 : 4, last ? 11 : 4, first ? 11 : 4).words(names[i], 14 * grow, Pen.MEDIUM).pad(0, 6).radio();
            k.on(i == now);
            k.setMinimumWidth(px(Math.max(40, k.textWidth() + 25)));
            k.setOnClickListener(v -> {
                click.run();
                for (int j = 0; j < l.getChildCount(); j++) ((Key) l.getChildAt(j)).on(j == n);
                chosen.accept(n);
            });
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, px(46), 1);
            if (!first) p.setMarginStart(px(3));
            l.addView(k, p);
        }
        return l;
    }

    View toggle(boolean now, java.util.function.Consumer<Boolean> set, CharSequence name) { return new Toggle(c, now, set, name); }

    private final class Toggle extends View {
        private boolean on;
        private final Pen pen = new Pen();
        Toggle(Context c, boolean now, java.util.function.Consumer<Boolean> set, CharSequence name) {
            super(c);
            on = now;
            setContentDescription(name);
            setFocusable(true);
            setOnClickListener(v -> { on = !on; click.run(); invalidate(); set.accept(on); });
        }
        @Override protected void onMeasure(int w, int h) { setMeasuredDimension(px(50), px(46)); }
        @Override public void setEnabled(boolean e) { super.setEnabled(e); setAlpha(e ? 1 : .4f); }
        @Override protected void onDraw(Canvas c) {
            c.scale(dp, dp);
            float w = getWidth() / dp, y = getHeight() / dp / 2;
            if (getLayoutDirection() == LAYOUT_DIRECTION_RTL) { c.translate(w, 0); c.scale(-1, 1); }
            c.drawRoundRect(pen.box(w - 42, y - 12.5f, w, y + 12.5f), 12.5f, 12.5f, pen.fill(on ? theme.on : theme.track));
            c.drawCircle(on ? w - 12.5f : w - 29.5f, y, 9.5f, pen.fill(on ? theme.onInk : theme.ink));
            if (isFocused()) c.drawRoundRect(pen.box(w - 44, y - 14.5f, w + 1, y + 14.5f), 14, 14, pen.line(theme.ink, 1.4f));
        }
        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo i) { super.onInitializeAccessibilityNodeInfo(i); i.setClassName("android.widget.Switch"); i.setCheckable(true); i.setChecked(on); }
    }

    /** 0 to 100, in steps of 5. */
    View slider(int now, IntConsumer moved, CharSequence name) { return slider(now, 0, 100, 5, -1, v -> v + "%", moved, name); }

    /** @param usual gets a mark, if it is one of the values, and a wider place than the others: easy to find, and its neighbours stay as easy to take as any value */
    View slider(int now, int least, int most, int step, int usual, java.util.function.IntFunction<String> words, IntConsumer moved, CharSequence name) { return new Slider(c, now, least, most, step, usual, words, moved, name); }

    private final class Slider extends View {
        private int value;
        private float downX, downY;
        private boolean mine;
        private final int slop = android.view.ViewConfiguration.get(c).getScaledTouchSlop();
        private final int least, most, step, usual;
        private static final float WIDER = 3;                             // by so many steps
        private final java.util.function.IntFunction<String> words;
        private final Pen pen = new Pen();
        private final IntConsumer moved;
        Slider(Context c, int now, int least, int most, int step, int usual, java.util.function.IntFunction<String> words, IntConsumer moved, CharSequence name) {
            super(c);
            value = now; this.least = least; this.most = most; this.step = step; this.usual = usual; this.words = words; this.moved = moved;
            setContentDescription(name);
            setFocusable(true);
        }
        @Override protected void onMeasure(int w, int h) { setMeasuredDimension(MeasureSpec.getSize(w), px(46)); }
        private float end() { return getWidth() / dp - 12 - Math.max(pen.width(words.apply(least), Pen.MEDIUM, 15), pen.width(words.apply(most), Pen.MEDIUM, 15)); }
        /** Where a value stands, in steps from the beginning of the track; and the value that stands there. */
        private float at(int v) { return (v - least) / (float) step + (usual < least || v < usual ? 0 : v == usual ? WIDER / 2 : WIDER); }
        private int value(float at) { float u = usual < least ? Float.MAX_VALUE : (usual - least) / (float) step; return least + Math.round(at < u ? at : Math.max(u, at - WIDER)) * step; }
        private void set(int v) { v = Math.max(least, Math.min(most, v)); if (v == value) return; value = v; invalidate(); moved.accept(v); if (android.os.Build.VERSION.SDK_INT >= 30) setStateDescription(words.apply(v)); sendAccessibilityEvent(android.view.accessibility.AccessibilityEvent.TYPE_VIEW_SELECTED); }
        @Override public boolean onTouchEvent(MotionEvent e) {
            // It follows the finger once that goes sideways, or on a tap: whoever wants to scroll the page must not change it, nor whoever taps on the number.
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) { downX = e.getX(); downY = e.getY(); mine = false; return downX / dp < end() + 10; }
            float dx = Math.abs(e.getX() - downX), dy = Math.abs(e.getY() - downY);
            if (!mine && a == MotionEvent.ACTION_MOVE && dx > slop && dx > dy) { mine = true; getParent().requestDisallowInterceptTouchEvent(true); }
            if (mine && a == MotionEvent.ACTION_MOVE || a == MotionEvent.ACTION_UP && (mine || Math.max(dx, dy) <= slop)) {      // up and down on a page that need not be scrolled is no tap
                set(value((e.getX() / dp - 9) / (end() - 18) * at(most)));
                if (e.getActionMasked() == MotionEvent.ACTION_UP) click.run();
            }
            return true;
        }
        @Override protected void onDraw(Canvas c) {
            c.scale(dp, dp);
            float y = getHeight() / dp / 2, e = end(), unit = (e - 18) / at(most), x = 9 + unit * at(value), m = 9 + unit * at(usual);
            if (usual >= least) c.drawLine(m, y + 11.5f, m, y + 16, pen.line(theme.faint, 1.6f));      // below the track and the knob, touching neither
            c.drawRoundRect(pen.box(0, y - 1.7f, e, y + 1.7f), 1.7f, 1.7f, pen.fill(theme.track));
            c.drawRoundRect(pen.box(0, y - 1.7f, x, y + 1.7f), 1.7f, 1.7f, pen.fill(theme.ink));
            c.drawCircle(x, y, isFocused() ? 10.5f : 8.5f, pen.fill(theme.ink));
            pen.text(c, words.apply(value), getWidth() / dp, y + 5.3f, 1, Pen.MEDIUM, 15, theme.ink);
        }
        @Override public boolean onKeyDown(int k, android.view.KeyEvent e) {
            if (k == android.view.KeyEvent.KEYCODE_DPAD_LEFT || k == android.view.KeyEvent.KEYCODE_DPAD_RIGHT) { set(value + (k == android.view.KeyEvent.KEYCODE_DPAD_LEFT ? -step : step)); click.run(); return true; }
            return super.onKeyDown(k, e);
        }
        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo i) {
            super.onInitializeAccessibilityNodeInfo(i);
            i.setClassName("android.widget.SeekBar");
            i.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_INT, least, most, value));
            i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_FORWARD);
            i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_BACKWARD);
        }
        @Override public boolean performAccessibilityAction(int a, android.os.Bundle b) {
            if (a == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD || a == AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD) { set(value + (a == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD ? step : -step)); click.run(); return true; }
            return super.performAccessibilityAction(a, b);
        }
    }

    /** A line that opens another page. */
    View link(CharSequence name, String note, Runnable open) {
        LinearLayout l = new LinearLayout(c) {
            @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo i) { super.onInitializeAccessibilityNodeInfo(i); i.setClassName("android.widget.Button"); }
        };
        l.setGravity(Gravity.CENTER_VERTICAL);
        l.setMinimumHeight(px(52));
        LinearLayout words = column();
        words.addView(text(name, 15.5f, Pen.MEDIUM, theme.ink));
        if (note != null) words.addView(text(note, 12.5f, Pen.MEDIUM, theme.faint));
        l.addView(words, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        View arrow = new View(c) {
            private final Pen pen = new Pen();
            @Override protected void onDraw(Canvas c) { c.scale(dp, dp); if (getLayoutDirection() == LAYOUT_DIRECTION_RTL) { c.scale(-1, 1); c.translate(-18, 0); } pen.icon(c, Shapes.path(Shapes.NEXT), 0, 0, 18, 1.5f, Theme.fade(theme.ink, .55)); }
        };
        l.addView(arrow, new LinearLayout.LayoutParams(px(18), px(18)));
        l.setFocusable(true);
        l.setOnClickListener(v -> { click.run(); open.run(); });
        TypedValue ripple = new TypedValue();
        c.getTheme().resolveAttribute(android.R.attr.selectableItemBackground, ripple, true);
        l.setBackgroundResource(ripple.resourceId);
        return l;
    }

    /** A key with a word on it, as broad as the word needs. */
    Key button(String words, String icon, boolean main, Runnable does) {
        Key k = new Key(c).look(theme, Key.ON_SHEET, main ? Key.MAIN : Key.WEAK, 12).words(words, 14 * grow, Pen.MEDIUM).pad(0, 4);
        if (icon != null) k.icon(icon, 17);
        k.does(null, () -> { click.run(); does.run(); });
        k.setMinimumWidth(px(k.textWidth() + (icon == null ? 26 : 44)));
        k.setMinimumHeight(px(46));
        return k;
    }

    /** A field to write in. */
    android.widget.EditText field(String now, String hint, int most, float size) {
        android.widget.EditText e = new android.widget.EditText(c);
        e.setText(now);
        e.setHint(hint);
        e.setSingleLine();
        e.setFilters(new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(most)});
        e.setTypeface(Pen.jost(Pen.MEDIUM));
        e.setTextSize(TypedValue.COMPLEX_UNIT_PX, size * grow * dp);
        e.setTextColor(theme.ink);
        e.setHintTextColor(Theme.fade(theme.faint, .8));
        android.graphics.drawable.GradientDrawable g = new android.graphics.drawable.GradientDrawable();
        g.setColor(theme.sheetWeak);
        g.setCornerRadius(px(9));
        e.setBackground(g);
        e.setPadding(px(11), 0, px(11), 0);
        e.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE | android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        return e;
    }

    View rule() { View v = new View(c); v.setBackgroundColor(theme.line); v.setLayoutParams(new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, Math.max(1, Math.round(dp)))); return v; }
}
