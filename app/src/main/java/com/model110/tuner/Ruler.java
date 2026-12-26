package com.model110.tuner;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.animation.DecelerateInterpolator;

/** Values side by side that turn behind a window in the middle. They follow the finger; the one nearest to the window is taken at once and comes to rest in it. */
final class Ruler extends View {
    interface Does {
        /** Moves on by so many; false if that is too far. */
        boolean step(int by);
        /** How many are left on this side. */
        int room(boolean up);
        /** What stands on the cell so many beside the middle one. */
        void paint(Canvas c, Pen pen, RectF r, int by, int ink, int quiet, boolean inWindow);
    }

    private static final int CELLS = 7;
    private static final float ROUND = 5, END = 12;                // corners of a cell, of the whole row
    private static final float OVER = .55f;                        // a little more than half way, so that a finger resting on the border does not make it jump to and fro
    private static final int REST = 135;                           // ms until it has come to rest

    private final Pen pen = new Pen();
    private final Theme theme;
    private final Does does;
    private final float dp, slop;
    private float zoom = 1, gap = 4;
    private Object of;                                             // whose value it is
    private int value;
    private float off;                                             // how far right of the window the value stands, in cells
    private float lastX;
    private boolean down, turns;                                   // a finger is on it, and turns it
    private int touched = NONE;                                    // the cell under a finger that does not turn it
    private static final int NONE = 99;
    private ValueAnimator roll;

    Ruler(Context c, Theme theme, Does does) {
        super(c);
        this.theme = theme; this.does = does;
        dp = c.getResources().getDisplayMetrics().density;
        slop = ViewConfiguration.get(c).getScaledTouchSlop();
        setFocusable(true);
        setDefaultFocusHighlightEnabled(false);
    }

    void shape(float zoom, float gap) { if (this.zoom != zoom || this.gap != gap) { this.zoom = zoom; this.gap = gap; invalidate(); } }

    /** Told at every change. A value that was changed elsewhere rolls into the window, another string's is simply there. */
    void show(Object of, int now, String words) {
        if (!of.equals(this.of)) { this.of = of; value = now; still(); down = turns = false; off = 0; }
        else if (now != value) { off += now - value; value = now; if (!turns) rest(); }
        setContentDescription(words);
        invalidate();
    }

    /** Opened again it does not roll from where it was last time. */
    @Override public void onVisibilityAggregated(boolean visible) { super.onVisibilityAggregated(visible); if (!visible) of = null; }

    private float cell() { return (getWidth() / dp / zoom - (CELLS - 1) * gap) / CELLS; }
    private float pitch() { return (cell() + gap) * dp * zoom; }  // in pixels

    private boolean take(int by) {
        value += by; off += by;                                    // first, as the step tells of the change while it is made
        if (does.step(by)) return true;
        value -= by; off -= by;
        return false;
    }

    private void still() { if (roll != null) { roll.cancel(); roll = null; } }

    private void rest() {
        still();
        roll = ValueAnimator.ofFloat(off, 0);
        roll.setDuration(REST + Math.round(20 * Math.min(5, Math.abs(off))));
        roll.setInterpolator(new DecelerateInterpolator(1.5f));
        roll.addUpdateListener(a -> { off = (float) a.getAnimatedValue(); invalidate(); });
        roll.start();
    }

    private int under(float x) { return Math.round((x - getWidth() / 2f) / pitch() - off); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = e.getX();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                still();
                down = true; turns = false;
                lastX = x;
                touched = under(x);
                getParent().requestDisallowInterceptTouchEvent(true);
                break;
            case MotionEvent.ACTION_MOVE:
                if (!down) return true;
                if (!turns) {
                    if (Math.abs(x - lastX) < slop) return true;
                    turns = true;
                    touched = NONE;
                    lastX += Math.copySign(slop, x - lastX);
                }
                turn((x - lastX) / pitch());
                lastX = x;
                break;
            case MotionEvent.ACTION_UP:
                if (down && !turns) take(under(x));
                // fall through
            case MotionEvent.ACTION_CANCEL:
                if (down) { down = turns = false; touched = NONE; rest(); }
                break;
            case MotionEvent.ACTION_POINTER_UP:
                if (e.getActionIndex() == 0) lastX = e.getX(1);    // the other finger goes on from where it is
                return true;
            default:
                return true;
        }
        invalidate();
        return true;
    }

    private void turn(float by) {
        if (does.room(off + by < 0) < 1) { off = Math.max(-.4f, Math.min(.4f, off + by * .3f)); return; }      // the end: it gives way only a little
        off += by;
        if (Math.abs(off) > OVER) take(Math.max(-does.room(false), Math.min(does.room(true), Math.round(-off))));
        off = Math.max(-OVER, Math.min(OVER, off));
    }

    @Override protected void onDraw(Canvas c) {
        float z = dp * zoom, w = getWidth() / z, h = getHeight() / z, cell = cell(), pitch = cell + gap;
        c.scale(z, z);
        RectF all = new RectF(0, 0, w, h), r = new RectF();
        Path ends = Shapes.box(all, new float[] {END});
        int middle = Math.round(-off);
        for (int i = middle - CELLS / 2 - 1; i <= middle + CELLS / 2 + 1; i++) {
            float x = w / 2 + (i + off) * pitch - cell / 2;
            if (x + cell <= 0 || x >= w) continue;
            r.set(x, 0, x + cell, h);
            Path plate = Shapes.box(r, new float[] {ROUND});
            if (x < END || x + cell > w - END) plate.op(ends, Path.Op.INTERSECT);
            c.drawPath(plate, pen.fill(theme.sheetWeak));
            if (i == touched) c.drawPath(plate, pen.fill(Theme.fade(theme.faint, .14)));
            int ink = Theme.fade(theme.faint, does.room(i > 0) < Math.abs(i) ? .4 : 1);
            does.paint(c, pen, r, i, ink, ink, false);
        }
        RectF window = new RectF(w / 2 - cell / 2, 0, w / 2 + cell / 2, h);
        c.drawPath(Shapes.box(window, new float[] {ROUND}), pen.fill(theme.on));
        c.save();
        c.clipRect(window);
        for (int i = middle - 1; i <= middle + 1; i++) {
            float x = w / 2 + (i + off) * pitch - cell / 2;
            r.set(x, 0, x + cell, h);
            if (does.room(i > 0) >= Math.abs(i)) does.paint(c, pen, r, i, theme.onInk, theme.onInk, true);
        }
        c.restore();
        if (isFocused()) { all.inset(.8f, .8f); c.drawPath(Shapes.box(all, new float[] {END}), pen.line(theme.ink, 1.6f)); }
    }

    private boolean nudge(int by) {
        if (!take(by)) return false;
        rest();
        sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_SELECTED);
        return true;
    }

    @Override public boolean onKeyDown(int k, KeyEvent e) {
        if (k == KeyEvent.KEYCODE_DPAD_LEFT || k == KeyEvent.KEYCODE_DPAD_RIGHT) { nudge(k == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 1); return true; }
        return super.onKeyDown(k, e);
    }

    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo i) {
        super.onInitializeAccessibilityNodeInfo(i);
        i.setClassName("android.widget.SeekBar");
        if (does.room(true) > 0) i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_FORWARD);
        if (does.room(false) > 0) i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_BACKWARD);
    }

    @Override public boolean performAccessibilityAction(int a, Bundle b) {
        if (a == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD || a == AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD) return nudge(a == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD ? 1 : -1);
        return super.performAccessibilityAction(a, b);
    }
}
