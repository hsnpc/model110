package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.RectF;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;

import java.util.function.IntConsumer;

/** The volume on the main screen of Pro: a key one slides on, 0 to 100 in steps of 5. */
final class Fader extends Key {
    private int value, before = 60;
    private boolean onNumber;
    private final IntConsumer moved;
    private final Runnable settled;

    Fader(Context c, Theme theme, boolean plastic, int now, IntConsumer moved, Runnable settled) {
        super(c);
        value = now;
        this.moved = moved;
        this.settled = settled;
        face((canvas, pen, r, ink, quiet) -> {
            float l = r.left + 15, e = end(r), x = l + (e - l) * value / 100, y = r.centerY();
            canvas.drawLine(l, y, e, y, pen.line(plastic ? theme.light ? 0xFF8C877D : 0xE604070E : theme.track, plastic ? 4 : 3.4f));
            canvas.drawLine(l, y, x, y, pen.line(ink, plastic ? 2.2f : 3.4f));
            if (plastic) {
                canvas.drawCircle(x, y + 1.6f, 9.4f, pen.fill(0x59000000));
                android.graphics.Paint p = pen.fill(0xFF000000);
                p.setShader(Pen.down(y - 8.6f, y + 8.6f, theme.light ? new int[] {0xFFFFFFFF, 0xFFDCD9D2} : new int[] {0xFFFBF7EB, 0xFFC9C2AE}));
                canvas.drawCircle(x, y, 8.6f, p);
                p.setShader(null);
            } else canvas.drawCircle(x, y, 8.5f, pen.fill(ink));
            pen.text(canvas, value + "%", r.right - 11, y + 5, 1, Pen.MEDIUM, 14, ink);
        });
    }

    private float end(RectF r) { return r.right - 60; }

    void set(int v) { v = Math.max(0, Math.min(100, v)); if (v == value) return; value = v; invalidate(); }

    private void move(int v) {
        int was = value;
        set(v);
        if (value == was) return;
        moved.accept(value);
        if (android.os.Build.VERSION.SDK_INT >= 30) setStateDescription(value + "%");
        sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_SELECTED);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float z = zoom(), l = 15, end = getWidth() / z - 60;
        if (e.getActionMasked() == MotionEvent.ACTION_DOWN) { getParent().requestDisallowInterceptTouchEvent(true); onNumber = e.getX() / z > end + 12; }
        if (onNumber) {                                                      // a tap on the number: silent, and back
            if (e.getActionMasked() == MotionEvent.ACTION_UP) { int was = value; move(value == 0 ? before : 0); if (was > 0) before = was; settled.run(); }
            return true;
        }
        if (e.getActionMasked() <= MotionEvent.ACTION_MOVE) {
            move(Math.round((e.getX() / z - l) / (end - l) * 20) * 5);
            if (e.getActionMasked() == MotionEvent.ACTION_UP) settled.run();
        }
        return true;
    }

    @Override public boolean onKeyDown(int k, KeyEvent e) {
        if (k == KeyEvent.KEYCODE_DPAD_LEFT || k == KeyEvent.KEYCODE_DPAD_RIGHT) { move(value + (k == KeyEvent.KEYCODE_DPAD_LEFT ? -5 : 5)); settled.run(); return true; }
        return super.onKeyDown(k, e);
    }

    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo i) {
        super.onInitializeAccessibilityNodeInfo(i);
        i.setClassName("android.widget.SeekBar");
        i.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_INT, 0, 100, value));
        i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_FORWARD);
        i.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_BACKWARD);
    }

    @Override public boolean performAccessibilityAction(int a, android.os.Bundle b) {
        if (a == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD || a == AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD) { move(value + (a == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD ? 5 : -5)); settled.run(); return true; }
        return super.performAccessibilityAction(a, b);
    }
}
