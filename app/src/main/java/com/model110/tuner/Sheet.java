package com.model110.tuner;

import android.graphics.Canvas;
import android.graphics.Outline;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewOutlineProvider;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** A page that slides in from below, or from the side on a wide screen. Unless it is drawn out the meter stays in view above or beside it. */
final class Sheet extends FrameLayout {
    private final Kit kit;
    private final boolean side, left;                                    // from the side; and that is the left one, in languages written from right to left
    private final FrameLayout panel;                                     // the plate
    private final LinearLayout column;                                   // what stands on it: title, what stays, what scrolls
    private final LinearLayout head;
    private final ScrollView scroll;
    private final LinearLayout middle;                                   // what stays at the side, and the content that scrolls
    private final Runnable closed;
    private final float tall;
    private final int edge, away, top;                                   // of the system's bar at that side, at the other side, above
    boolean big;                                                         // drawn out
    boolean wraps = true, fills = true;                                  // no taller than what is on it needs; drawn out it takes all of the window, whatever is on it
    private final int foot;                                              // room below the content
    private boolean leaving;
    private Grip grip;
    private int held;                                                    // as large as the finger holds it; 0: as large as it is
    int least;                                                           // the content is at least so tall
    Runnable back;                                                       // what Back does on an inner page; null: close

    /** @param tall height in dp from below while it is not drawn out */
    Sheet(Kit kit, boolean side, float tall, int[] bars, Runnable closed) {
        super(kit.c);
        this.kit = kit;
        this.side = side;
        this.tall = tall;
        left = side && kit.c.getResources().getConfiguration().getLayoutDirection() == LAYOUT_DIRECTION_RTL;
        edge = !side ? 0 : left ? bars[0] : bars[2];
        away = left ? bars[2] : bars[0];
        top = bars[1];
        this.closed = closed;
        setClickable(true);
        setOnClickListener(v -> { if (!ownKeys) close(); });              // what has its own Cancel and Done is not lost by a tap beside it
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        panel = new FrameLayout(kit.c) {
            private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            private final Path shape = new Path();
            @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
                float r = kit.px(28), k = kit.px(30);
                shape.set(Shapes.box(left ? new RectF(-k, 0, w, h) : side ? new RectF(0, 0, w + k, h) : new RectF(0, 0, w, h + k), left ? new float[] {0, r, r, 0} : side ? new float[] {r, 0, 0, r} : new float[] {r, r, 0, 0}));
                p.setShader(Pen.down(0, h, kit.theme.sheet));
            }
            @Override protected void onDraw(Canvas c) {
                c.drawPath(shape, p);
                Paint e = new Paint(Paint.ANTI_ALIAS_FLAG);
                e.setStyle(Paint.Style.STROKE); e.setStrokeWidth(kit.dp); e.setColor(kit.theme.sheetEdge);
                c.drawPath(shape, e);
            }
        };
        panel.setWillNotDraw(false);
        panel.setOnTouchListener((v, e) -> true);                        // touches on it must not reach the ground behind, which closes
        panel.setElevation(kit.px(18));
        panel.setOutlineProvider(new ViewOutlineProvider() {
            @Override public void getOutline(View v, Outline o) { int r = kit.px(28); if (side) o.setRoundRect(left ? -r : 0, 0, v.getWidth() + (left ? 0 : r), v.getHeight(), r); else o.setRoundRect(0, 0, v.getWidth(), v.getHeight() + r, r); }
        });
        column = kit.column();
        column.setPadding(kit.px(side && !left ? 32 : 24) + (side && !left ? 0 : bars[0]), kit.px(14) + (side ? bars[1] : 0), kit.px(left ? 32 : 24) + (left ? 0 : bars[2]), 0);      // more on the side where the arrow stands
        panel.addView(column);
        head = new LinearLayout(kit.c);
        head.setGravity(Gravity.CENTER_VERTICAL);
        column.addView(head, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(44)));
        scroll = new ScrollView(kit.c);
        scroll.setVerticalFadingEdgeEnabled(true);
        scroll.setFadingEdgeLength(kit.px(26));
        foot = bars[3] + kit.px(12);
        scroll.setOverScrollMode(OVER_SCROLL_IF_CONTENT_SCROLLS);
        scroll.setScrollBarStyle(SCROLLBARS_OUTSIDE_OVERLAY);            // the bar runs beside the controls, not over them
        scroll.setPaddingRelative(0, 0, kit.px(16), 0);
        middle = new LinearLayout(kit.c);
        LinearLayout.LayoutParams right = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
        right.setMarginEnd(-kit.px(16));
        middle.addView(scroll, right);
        middle.setClipChildren(false);
        for (ViewGroup g : new ViewGroup[] {panel, column}) { g.setClipChildren(false); g.setClipToPadding(false); }
        column.addView(middle, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        addView(panel, new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT, side ? Gravity.END : Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL));
    }

    /** A sheet is never wider than comfortable, nor taller than nine tenths of the window; drawn out it leaves only a strip of what is behind. */
    @Override protected void onMeasure(int ws, int hs) {
        int w = MeasureSpec.getSize(ws), h = MeasureSpec.getSize(hs) - getPaddingBottom(), most = h - top - kit.px(4), small = Math.min(kit.px(tall) + foot - kit.px(12), h * 9 / 10);      // measured anew each time: the keyboard comes and goes
        boolean free = !side && (big ? !fills : wraps);                  // as tall as what is on it now
        LayoutParams p = (LayoutParams) panel.getLayoutParams();
        p.width = side ? big ? w - away - kit.px(20) : Math.min(kit.px(400), w * 56 / 100) + edge : Math.min(w, kit.px(big ? 1000 : 560));
        if (!side) p.height = free ? ViewGroup.LayoutParams.WRAP_CONTENT : big ? most : small;
        if (held > 0) { if (side) p.width = held; else p.height = held; free = false; }
        share(free ? 0 : 1);
        super.onMeasure(ws, hs);
        if (!free) return;
        int now = panel.getMeasuredHeight(), fit = big ? Math.min(most, Math.max(now, small)) : Math.min(now, small);      // drawn out it is never lower than before
        if (big && fit > most - kit.px(40)) fit = most;                  // else a strip of the keys at the top peeps out above it
        if (fit != now) { p.height = fit; share(1); super.onMeasure(ws, hs); }
    }

    /** Gives it a handle by which it is drawn out over nearly the whole window, and back. @param arrange puts what is on it in order for the new size */
    void grows(boolean big, java.util.function.Consumer<Boolean> arrange) {
        if (grip == null) panel.addView(grip = new Grip(), 0, side ? new LayoutParams(kit.px(30), kit.px(120), Gravity.START | Gravity.CENTER_VERTICAL) : new LayoutParams(kit.px(96), kit.px(44), Gravity.TOP | Gravity.CENTER_HORIZONTAL));      // below the keys: where they come near it a tap is theirs
        else if (this.big != big) grip.glide();                          // another page, which was left in another size
        this.big = big;
        grip.arrange = arrange;
        grip.setVisibility(VISIBLE);
        grip.told();
        requestLayout();
    }

    /** What stands below each other, in two columns where it is drawn out in a broad window. @param first so many pieces in the first one, 0: so that both are equally high */
    View broad(LinearLayout l, int first) {
        int w = kit.c.getResources().getConfiguration().screenWidthDp;
        return !big || w < 700 || l.getChildCount() < 2 ? l : kit.halves(l, first > 0 ? first : kit.half(l, Math.min(w, 1000) - 80));
    }

    /** On a page that has nothing to draw out. */
    void fixed() { if (grip != null) grip.setVisibility(GONE); }

    /** An arrow at the edge towards the middle of the window: a tap, or a pull in its direction. */
    private final class Grip extends View {
        private final Pen pen = new Pen();
        private java.util.function.Consumer<Boolean> arrange;
        private float from;
        private int size;
        private boolean pulls;

        Grip() {
            super(kit.c);
            setFocusable(true);
            setOnClickListener(v -> grow(!big));
        }

        private void told() { String s = kit.c.getString(big ? R.string.smaller : R.string.larger); setContentDescription(s); setTooltipText(s); invalidate(); }

        private void glide() { android.transition.TransitionManager.beginDelayedTransition(Sheet.this, new android.transition.ChangeBounds().setDuration(200).addTarget(panel)); }

        private void grow(boolean to) {
            if (leaving) return;                                         // a tap that arrives while the sheet slides away
            glide();
            held = 0;
            big = to;
            told();
            int y = at();
            arrange.accept(to);
            to(y);                                                       // what was being read stays in sight
        }

        @Override public boolean onTouchEvent(android.view.MotionEvent e) {
            float at = side ? left ? e.getRawX() : -e.getRawX() : -e.getRawY();      // more towards the middle of the window
            int a = e.getActionMasked();
            if (a == android.view.MotionEvent.ACTION_DOWN) { from = at; pulls = false; size = side ? panel.getWidth() : panel.getHeight(); }
            if (!pulls && Math.abs(at - from) < kit.px(14)) return super.onTouchEvent(e);
            if (!pulls) { pulls = true; cancelLongPress(); }
            boolean far = Math.abs(at - from) >= kit.px(14) && a == android.view.MotionEvent.ACTION_UP;
            if (a == android.view.MotionEvent.ACTION_MOVE) pull(Math.round(at - from));
            else if (a == android.view.MotionEvent.ACTION_UP || a == android.view.MotionEvent.ACTION_CANCEL) {
                setPressed(false);
                if (far && at < from && !big) { close(); return true; }
                if (far && at > from != big) grow(!big); else { glide(); push(0); requestLayout(); }
                held = 0;
            }
            return true;
        }

        /** It follows the finger: larger or smaller; the small one is pushed away as a whole. */
        private void pull(int by) {
            boolean away = !big && by < 0;
            int most = side ? Sheet.this.getWidth() - Sheet.this.away - kit.px(20) : Sheet.this.getHeight() - Sheet.this.getPaddingBottom() - top - kit.px(4);
            push(away ? -by : 0);
            held = away ? size : Math.max(kit.px(160), Math.min(most, size + by));
            Sheet.this.requestLayout();
        }

        private void push(int by) { if (side) panel.setTranslationX(left ? -by : by); else panel.setTranslationY(by); }

        @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }

        /** Drawn out it lies near the edge of the window, where a pull would otherwise mean Back. */
        @Override protected void onSizeChanged(int w, int h, int ow, int oh) { if (side && android.os.Build.VERSION.SDK_INT >= 29) setSystemGestureExclusionRects(java.util.Collections.singletonList(new android.graphics.Rect(0, 0, w, h))); }

        @Override public void onInitializeAccessibilityNodeInfo(android.view.accessibility.AccessibilityNodeInfo i) { super.onInitializeAccessibilityNodeInfo(i); i.setClassName("android.widget.Button"); }

        @Override protected void onDraw(Canvas c) {
            c.scale(kit.dp, kit.dp);
            float w = getWidth() / kit.dp, h = getHeight() / kit.dp;
            if (side) { c.translate(left ? w : 0, h / 2); c.rotate(left ? 90 : -90); } else c.translate(w / 2, 0);      // now up is towards the middle of the window, the edge at y = 0
            Path a = new Path();
            float d = big ? -3.5f : 3.5f;
            a.moveTo(-11, 11 + d); a.lineTo(0, 11 - d); a.lineTo(11, 11 + d);
            c.drawPath(a, pen.line(isPressed() || isFocused() ? kit.theme.ink : kit.theme.faint, 2.6f));
        }
    }

    /** 1: the content gets what is left below the title and scrolls in it, 0: as much as it needs. */
    private void share(int weight) { LinearLayout.LayoutParams s = (LinearLayout.LayoutParams) middle.getLayoutParams(); s.weight = weight; s.height = weight == 1 ? 0 : ViewGroup.LayoutParams.WRAP_CONTENT; }

    /** Fills the page. Buttons stand before the one that closes. */
    void show(String title, String sub, View fixed, View content, View... buttons) {
        head.removeAllViews();
        if (back != null) head.addView(square(Shapes.BACK, R.string.back, back), square(false));
        TextView t = kit.text(title, 19, Pen.BOLD, kit.theme.ink);
        t.setSingleLine();
        t.setEllipsize(android.text.TextUtils.TruncateAt.END);
        if (android.os.Build.VERSION.SDK_INT >= 28) t.setAccessibilityHeading(true);
        LinearLayout words = new LinearLayout(kit.c);
        words.setGravity(Gravity.CENTER_VERTICAL);
        words.addView(t);
        if (sub != null) { TextView s = kit.text(sub, 15, Pen.MEDIUM, kit.theme.faint); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT); p.setMarginStart(kit.px(7)); words.addView(s, p); }
        LinearLayout.LayoutParams wide = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        if (back != null) wide.setMarginStart(kit.px(10));
        head.addView(words, wide);
        for (View b : buttons) {
            LinearLayout.LayoutParams p = square(true);
            if (b.getMinimumWidth() > 0) { p.width = ViewGroup.LayoutParams.WRAP_CONTENT; p.setMarginStart(kit.px(6)); }
            head.addView(b, p);
        }
        if (!ownKeys) head.addView(square(Shapes.CLOSE, R.string.close, this::close), square(true));
        if (column.getChildCount() > 2) column.removeViewAt(1);
        if (fixed != null) column.addView(fixed, 1);
        rail(null);
        body(content);
        if (android.os.Build.VERSION.SDK_INT >= 28) panel.setAccessibilityPaneTitle(title);
    }

    boolean ownKeys;                                                     // the page brings its own keys to close it

    /** Stands at the side of the content and does not scroll with it. */
    void rail(View v) {
        while (middle.getChildCount() > 1) middle.removeViewAt(0);
        if (v == null) return;
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT);
        p.setMarginEnd(kit.px(12));
        v.setPadding(0, 0, 0, foot);
        ((ViewGroup) v).setClipToPadding(false);
        middle.addView(v, 0, p);
    }

    /** The keyboard covers so much of the window. */
    void keyboard(int px) {
        setPadding(0, 0, 0, px);
        if (column.getChildCount() > 2) column.getChildAt(1).setVisibility(px > 0 && getHeight() - px < kit.px(250) ? GONE : VISIBLE);      // on a turned phone the tabs give their room to what is being written
    }

    int at() { return scroll.getScrollY(); }
    void to(int y) { scroll.post(() -> scroll.scrollTo(0, y)); }

    void body(View content) {
        content.setMinimumHeight(least + foot);
        content.setPaddingRelative(content.getPaddingStart(), content.getPaddingTop(), content.getPaddingEnd(), content.getPaddingBottom() + foot);
        scroll.removeAllViews();
        scroll.scrollTo(0, 0);
        scroll.addView(content);
    }

    Key square(String icon, int name, Runnable does) { return new Key(kit.c).look(kit.theme, Key.ON_SHEET, Key.MAIN, 12).icon(icon, 19).pad(4, 4).does(kit.c.getString(name), does); }

    private LinearLayout.LayoutParams square(boolean gap) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(kit.px(44), kit.px(44)); if (!gap) p.setMarginStart(-kit.px(4)); return p; }

    void open() {
        panel.setAlpha(0);
        post(() -> {
            if (side) panel.setTranslationX((left ? -1 : 1) * panel.getWidth()); else panel.setTranslationY(panel.getHeight());
            panel.setAlpha(1);
            panel.animate().translationX(0).translationY(0).setDuration(230).setInterpolator(new DecelerateInterpolator(1.8f)).start();
        });
    }

    void close() {
        if (leaving) return;
        leaving = true;
        closed.run();
        panel.animate().translationY(side ? 0 : panel.getHeight()).translationX(side ? (left ? -1 : 1) * panel.getWidth() : 0).setDuration(170).withEndAction(() -> { ViewGroup p = (ViewGroup) getParent(); if (p != null) p.removeView(this); }).start();
    }

    /** While it slides away nothing on it can be touched any more. */
    @Override public boolean dispatchTouchEvent(android.view.MotionEvent e) { return leaving || super.dispatchTouchEvent(e); }

    void goBack() { if (back != null) back.run(); else close(); }
}
