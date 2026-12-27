package com.model110.tuner;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.animation.DecelerateInterpolator;

/** A wheel with values and marks on its rim that turns below a pointer. It follows the finger; the value nearest to the pointer is taken at once and comes to rest there. */
final class Ruler extends View {
    interface Does {
        /** Moves on by so many; false if that is too far. */
        boolean step(int by);
        /** How many are left on this side. */
        int room(boolean up);
        /** What stands on the wheel so many beside the middle one, within r. */
        void paint(Canvas c, Pen pen, RectF r, int by, int ink, int quiet);
    }

    private static final int CELLS = 7;                            // values in sight
    private static final double RIM = 1.25;                        // so far round one sees the wheel to each side, in radians
    private static final float ENDS = 18;                          // room for the arrows at both ends
    private static final float OVER = .55f;                        // a little more than half way, so that a finger resting on the border does not make it jump to and fro
    private static final int REST = 135, SHOWN = 420;              // ms until it has come to rest; when it appears it turns in slowly, to show that it can be turned

    private final Pen pen = new Pen();
    private final Theme theme;
    private final Does does;
    private final float dp, slop;
    private float zoom = 1;
    private Object of;                                             // whose value it is
    private int value;
    private float off;                                             // how far right of the pointer the value stands, in cells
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

    void zoom(float z) { if (zoom != z) { zoom = z; invalidate(); } }

    /** Told at every change. A value that was changed elsewhere rolls to the pointer, another string's is simply there. */
    void show(Object of, int now, String words) {
        if (!of.equals(this.of)) { boolean appears = this.of == null; this.of = of; value = now; still(); down = turns = false; off = appears ? 1 : 0; if (appears) rest(SHOWN); }
        else if (now != value) { off += now - value; value = now; if (!turns) rest(REST); }
        setContentDescription(words);
        invalidate();
    }

    /** Opened again it does not roll from where it was last time. */
    @Override public void onVisibilityAggregated(boolean visible) { super.onVisibilityAggregated(visible); if (!visible) of = null; }

    private float radius() { return (getWidth() / dp / zoom / 2 - ENDS) / (float) Math.sin(RIM); }
    private float cell() { return 2 * (float) RIM * radius() / CELLS; }                     // from value to value along the rim
    private float pitch() { return cell() * dp * zoom; }                                    // the same in pixels, as it looks in the middle

    private boolean take(int by) {
        value += by; off += by;                                    // first, as the step tells of the change while it is made
        if (does.step(by)) return true;
        value -= by; off -= by;
        return false;
    }

    private void still() { if (roll != null) { roll.cancel(); roll = null; } }

    private void rest(int ms) {
        still();
        roll = ValueAnimator.ofFloat(off, 0);
        roll.setDuration(ms + Math.round(20 * Math.min(5, Math.abs(off))));
        roll.setInterpolator(new DecelerateInterpolator(1.5f));
        roll.addUpdateListener(a -> { off = (float) a.getAnimatedValue(); invalidate(); });
        roll.start();
    }

    /** The value under x, so many beside the middle one; on an arrow at the end: the next one. */
    private int under(float x) {
        double a = (x - getWidth() / 2f) / dp / zoom / radius();
        return Math.abs(a) > Math.sin(RIM) ? a > 0 ? 1 : -1 : (int) Math.round(Math.asin(a) * radius() / cell() - off);
    }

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
                if (down) { down = turns = false; touched = NONE; rest(REST); }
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
        float z = dp * zoom, w = getWidth() / z, h = getHeight() / z, mid = w / 2, radius = radius(), cell = cell(), marks = Math.min(11, h * .2f);
        c.scale(z, z);
        RectF all = new RectF(0, 0, w, h), r = new RectF(-cell / 2, 0, cell / 2, h - marks);
        Path plate = Shapes.box(all, 12);
        Paint p = pen.fill(0xFF000000);                            // lighter where the wheel comes nearest
        p.setShader(new LinearGradient(0, 0, w, 0, theme.light ? new int[] {theme.sheetMain, Theme.fade(theme.sheetMain, .3), theme.sheetMain} : new int[] {Theme.fade(theme.sheetMain, .3), theme.sheetMain, Theme.fade(theme.sheetMain, .3)}, null, Shader.TileMode.CLAMP));
        c.drawPath(plate, p);
        p.setShader(null);
        if (down) c.drawPath(plate, pen.fill(Theme.fade(theme.ink, .06)));
        int middle = Math.round(-off);
        for (int i = middle - CELLS / 2 - 1; i <= middle + CELLS / 2 + 1; i++) {
            if (does.room(i > 0) < Math.abs(i)) continue;
            double a = (i + off) * cell / radius, near = Math.max(0, 1 - Math.abs(i + off));
            if (Math.abs(a) > RIM) continue;
            float x = mid + radius * (float) Math.sin(a), size = .9f + .2f * (float) near;
            c.drawLine(x, 3, x, marks, pen.line(Theme.fade(theme.ink, .85 * Math.cos(a)), 1.6f));      // one for each value there is, none between: nothing finer can be set
            int ink = Theme.fade(Theme.mix(theme.faint, theme.ink, i == touched ? 1 : near), Math.min(1, 1.25 * Math.cos(a)));
            c.save();
            c.translate(x, marks - 1);
            c.scale(size * (float) Math.cos(a), size, 0, r.centerY());
            does.paint(c, pen, r, i, ink, Theme.fade(theme.faint, Math.min(1, 1.25 * Math.cos(a))));
            c.restore();
        }
        c.drawLine(mid, 2, mid, marks + 1.5f, pen.line(theme.sharp, 2.4f));
        for (int s = -1; s <= 1; s += 2) {                                                  // it goes this way and that
            float x = mid + s * (w / 2 - 9), y = h / 2, d = Math.min(6, h * .12f);
            Path arrow = new Path();
            arrow.moveTo(x - s * d * .5f, y - d);
            arrow.lineTo(x + s * d * .5f, y);
            arrow.lineTo(x - s * d * .5f, y + d);
            c.drawPath(arrow, pen.line(Theme.fade(theme.faint, does.room(s > 0) > 0 ? 1 : .3), 1.9f));
        }
        if (isFocused()) { all.inset(.8f, .8f); c.drawPath(Shapes.box(all, 12), pen.line(theme.ink, 1.6f)); }
    }

    private boolean nudge(int by) {
        if (!take(by)) return false;
        rest(REST);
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
