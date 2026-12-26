package com.model110.tuner;

import android.content.Context;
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

/** A page that slides in from below, or from the side on a wide screen. The meter stays in view above or beside it. */
final class Sheet extends FrameLayout {
    private final Kit kit;
    private final boolean side, left;                                    // from the side; and that is the left one, in languages written from right to left
    private final LinearLayout panel;
    private final LinearLayout head;
    private final ScrollView scroll;
    private final LinearLayout middle;                                   // what stays at the side, and the content that scrolls
    private final Runnable closed;
    private final float tall;
    private final int edge;                                              // of the system's bar at that side
    private final int foot;                                              // room below the content
    private boolean leaving;
    Runnable back;                                                       // what Back does on an inner page; null: close

    /** @param tall height in dp from below, or 0: as tall as needed */
    Sheet(Kit kit, boolean side, float tall, int[] bars, Runnable closed) {
        super(kit.c);
        this.kit = kit;
        this.side = side;
        this.tall = tall;
        left = side && kit.c.getResources().getConfiguration().getLayoutDirection() == LAYOUT_DIRECTION_RTL;
        edge = !side ? 0 : left ? bars[0] : bars[2];
        this.closed = closed;
        setClickable(true);
        setOnClickListener(v -> { if (!ownKeys) close(); });              // what has its own Cancel and Done is not lost by a tap beside it
        setFocusable(false);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        panel = new LinearLayout(kit.c) {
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
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setOnTouchListener((v, e) -> true);                        // touches on it must not reach the ground behind, which closes
        panel.setElevation(kit.px(18));
        panel.setOutlineProvider(new ViewOutlineProvider() {
            @Override public void getOutline(View v, Outline o) { int r = kit.px(28); if (side) o.setRoundRect(left ? -r : 0, 0, v.getWidth() + (left ? 0 : r), v.getHeight(), r); else o.setRoundRect(0, 0, v.getWidth(), v.getHeight() + r, r); }
        });
        panel.setPadding(kit.px(24) + (side && !left ? 0 : bars[0]), kit.px(14) + (side ? bars[1] : 0), kit.px(24) + (left ? 0 : bars[2]), 0);
        head = new LinearLayout(kit.c);
        head.setGravity(Gravity.CENTER_VERTICAL);
        panel.addView(head, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(44)));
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
        panel.setClipChildren(false);
        panel.setClipToPadding(false);
        panel.addView(middle, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, tall > 0 || side ? 0 : ViewGroup.LayoutParams.WRAP_CONTENT, tall > 0 || side ? 1 : 0));
        LayoutParams at = side ? new LayoutParams(kit.px(400), ViewGroup.LayoutParams.MATCH_PARENT, Gravity.END) : new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, tall > 0 ? kit.px(tall) + bars[3] : ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
        addView(panel, at);
    }

    /** A sheet is never wider than comfortable, nor taller than nine tenths of the window. */
    @Override protected void onMeasure(int ws, int hs) {
        int w = MeasureSpec.getSize(ws), h = MeasureSpec.getSize(hs) - getPaddingBottom();
        LayoutParams p = (LayoutParams) panel.getLayoutParams();
        if (side) p.width = Math.min(kit.px(400), w * 56 / 100) + edge;
        else {
            p.width = Math.min(w, kit.px(560));
            p.gravity = Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL;
            if (tall > 0) p.height = Math.min(kit.px(tall) + foot - kit.px(12), h * 9 / 10);           // measured anew each time: the keyboard comes and goes
            panel.setMinimumHeight(0);
        }
        if (tall == 0 && !side) { p.height = ViewGroup.LayoutParams.WRAP_CONTENT; share(0); }           // as tall as what is on it now, not as the page before
        super.onMeasure(ws, hs);
        if (!side && panel.getMeasuredHeight() > h * 9 / 10) { p.height = h * 9 / 10; share(1); super.onMeasure(ws, hs); }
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
        if (panel.getChildCount() > 2) panel.removeViewAt(1);
        if (fixed != null) panel.addView(fixed, 1);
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
    void keyboard(int px) { setPadding(0, 0, 0, px); }

    int at() { return scroll.getScrollY(); }
    void to(int y) { scroll.post(() -> scroll.scrollTo(0, y)); }

    void body(View content) {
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
