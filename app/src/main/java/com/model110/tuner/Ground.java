package com.model110.tuner;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;

/** What stands still behind Pro: the background with the sheet of the keys, or the body of the device. Painted once. */
final class Ground extends Board {
    private final Settings set;
    private Theme theme = Theme.DARK;
    private ProPlace place;
    private float offX, offY;
    private Bitmap still;
    private String key = "";

    Ground(Context c, Settings set) { super(c); this.set = set; setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }

    void show(Theme theme, ProPlace place, float offX, float offY) { this.theme = theme; this.place = place; this.offX = offX; this.offY = offY; invalidate(); }

    @Override protected void onDraw(Canvas canvas) {
        if (place == null) return;
        int w = getWidth(), h = getHeight();
        Settings.Pro o = set.pro;
        String k = w + " " + h + theme.light + o.look + " " + o.size + place.foot + place.kind + (place.strings == null ? "" : place.strings.t + " " + place.strings.b) + offX + offY + place.view.b;
        if (!k.equals(key)) {
            key = k;
            if (still == null || still.getWidth() != w || still.getHeight() != h) { still = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888); still.setHasAlpha(false); }
            paint(new Canvas(still), w / dp, h / dp);
        }
        canvas.drawBitmap(still, 0, 0, null);
    }

    private void paint(Canvas c, float w, float h) {
        c.scale(dp, dp);
        Paint p = pen.fill(0xFF000000);
        if (place.handy) p.setShader(Pen.down(0, h, theme.light ? new int[] {0xFFEEF0F2, 0xFFCBD0D6} : new int[] {0xFF0B101A, 0xFF05070C}));
        else p.setShader(Pen.down(0, h, theme.scene, 0, .55f, 1));
        c.drawRect(0, 0, w, h, p);
        if (!place.handy) {
            float s = Math.max(1, place.k);
            p.setShader(Pen.glow(offX + place.cx, offY + (place.view.t + place.view.b) / 2, 250 * s, 270 * s, theme.halo));
            c.drawRect(0, 0, w, h, p);
        }
        p.setShader(null);
        c.translate(offX, offY);
        if (place.handy) device(c); else sheet(c, w, h);
    }

    private void sheet(Canvas c, float w, float h) {
        Place.Box b = place.panel;
        if (place.kind == ProPlace.HANG && place.strings != null && !place.wide) {
            Place.Box s = place.strings;                                             // under the sheet it is a little darker, where the strings vanish
            Paint p = pen.fill(0xFF000000);
            p.setShader(Pen.down(s.t, s.b, new int[] {0, theme.light ? 0x0A000000 : 0x30000000}));
            c.drawRect(-offX, s.t, w, s.b, p);
            p.setShader(null);
        }
        float r = 28 * place.u;
        RectF q = place.wide ? new RectF(b.l, b.t, w + 60, h + 60) : new RectF(-offX - 1, b.t, w - offX + 1, h - offY + 60);
        float[] k = {r, place.wide ? 0 : r, 0, 0};
        for (int i = 7; i > 0; i--) { RectF s = new RectF(q); s.top -= i * 2.4f; s.left -= place.wide ? i * 2.4f : 0; c.drawPath(Shapes.box(s, k), pen.fill(Theme.fade(theme.light ? 0xFF262B33 : 0xFF000000, theme.light ? .016 : .05))); }
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(b.t, Math.min(b.b, b.t + 300 * place.u), theme.sheet));
        c.drawPath(Shapes.box(q, k), p);
        p.setShader(null);
        c.drawPath(Shapes.box(q, k), pen.line(theme.sheetEdge, 1));
        float room = b.t - place.tier.b;
        if (place.wide && place.strings == null && room > 70) fork(c, (place.left + place.right) / 2, (b.t + place.tier.b) / 2, Math.min(100 * place.u, room - 14));
    }

    /** Beside the meter, where an instrument has its strings: the fork that stands for all notes. */
    private void fork(Canvas c, float x, float y, float size) {
        android.graphics.drawable.Drawable d = getContext().getDrawable(R.drawable.ic_chromatic).mutate();
        d.setTint(Theme.fade(theme.ink, .2));
        c.save();
        c.translate(x - size / 2, y - size / 2);
        c.scale(size / 48, size / 48);
        d.setBounds(0, 0, 48, 48);
        d.draw(c);
        c.restore();
    }

    /** The nut the strings run over; it lies on top of them. */
    static void nut(Canvas c, Pen pen, ProPlace place) {
        if (place.handy || place.kind != ProPlace.HANG || place.strings == null) return;
        Place.Box s = place.strings;
        float u = place.u, h = 5.5f * u;
        c.drawRoundRect(new RectF(s.l, s.t - h + 1.6f, s.r, s.t + 1.6f), 2.5f, 2.5f, pen.fill(0x38000000));
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(s.t - h, s.t, new int[] {0xFFFFFCF2, 0xFFD8CDB2}));
        c.drawRoundRect(new RectF(s.l, s.t - h, s.r, s.t), 2.5f, 2.5f, p);
        p.setShader(null);
    }

    // ---- the device ----

    private void device(Canvas c) {
        float u = place.u;
        RectF b = new RectF(place.bodyL, place.bodyT, place.bodyR, place.bodyB);
        Path shape = Shapes.box(b, 40);
        Art.shadow(c, shape, 24, 10, .5f, theme);
        Paint p = pen.fill(0xFF000000);
        p.setShader(Pen.down(b.top, b.bottom, theme.body, 0, .1f, 1));
        c.drawPath(shape, p);
        p.setShader(Pen.glow(b.left + b.width() * .28f, b.top, 330, 165, theme.sheen));
        c.drawPath(shape, p);
        p.setShader(null);
        rim(c, b, 40, 1.2f, theme.bodyEdge, 0, .05f, .5f, 1);

        Place.Box v = place.view;                                                  // the glass, 2 inside its bezel
        RectF g = new RectF(v.l - 3 * u, v.t, v.r + 3 * u, v.b), q = new RectF(g);
        q.offset(0, 1);
        c.drawPath(Shapes.box(q, 28), pen.fill(theme.trayRim));
        p = pen.fill(0xFF000000);
        p.setShader(Pen.down(g.top, g.bottom, theme.bezel));
        c.drawPath(Shapes.box(g, 28), p);
        g.inset(2.6f, 2.6f);
        Path glass = Shapes.box(g, 26);
        p.setShader(Pen.down(g.top, g.bottom, theme.light ? new int[] {0xFFFAFBFB, 0xFFE7EBED} : new int[] {0xFF060A13, 0xFF0A101E}));
        c.drawPath(glass, p);
        p.setShader(Pen.down(g.top, g.top + 26, theme.light ? new int[] {0x213A3D42, 0x003A3D42} : new int[] {0x73000000, 0}));
        c.drawPath(glass, p);
        p.setShader(null);

        for (Place.Box t : place.trays) {
            float m = 3 * u;
            RectF r = new RectF(t.l - m, t.t - m, t.r + m, t.b + m);
            r.offset(0, 1);
            float k = (t == place.tier ? 19 : 17) * u;
            c.drawPath(Shapes.box(r, k), pen.fill(theme.trayRim));
            r.offset(0, -1);
            p = pen.fill(0xFF000000);
            p.setShader(Pen.down(r.top, r.bottom, theme.light ? theme.bezel : theme.tray));
            c.drawPath(Shapes.box(r, k), p);
            p.setShader(null);
        }
        if (place.foot) grille(c);
        float x = place.barLeft + 4 * u, y = place.barTop + 22 * u;                 // its name
        float a = pen.width("Tuner", Pen.MEDIUM, 17.5f * u) + 5 * u, z = Math.min(1, (place.tier.l - 114 * u - x) / (a + pen.width("110", Pen.LIGHT, 17.5f * u)));      // up to the small buttons
        if (z < .7f) return;
        pen.text(c, "Tuner", x, y, 0, Pen.MEDIUM, 17.5f * u * z, theme.ink);
        pen.text(c, "110", x + a * z, y, 0, Pen.LIGHT, 17.5f * u * z, theme.ink);
    }

    private void rim(Canvas c, RectF b, float r, float width, int[] colors, float... at) {
        RectF i = new RectF(b);
        i.inset(width / 2, width / 2);
        Paint p = pen.line(0xFF000000, width);
        p.setShader(Pen.down(i.top, i.bottom, colors, at));
        c.drawPath(Shapes.box(i, r - width / 2), p);
        p.setShader(null);
    }

    /** Holes of the speaker at both sides of the foot switch: larger towards it. */
    private void grille(Canvas c) {
        float step = 7.67f * place.u, near = place.footR + 30 * place.u, word = place.wide ? 84 * place.u : 0;      // beside the device the word for the switch stands at the right
        int rows = place.wide ? 7 : 9;
        for (int side = -1; side <= 1; side += 2) {
            float room = (side < 0 ? place.footX - place.grilleL : place.grilleR - word - place.footX) - near;
            int n = Math.max(0, Math.min(16, (int) (room / step) + 1));
            for (int i = 0; i < n; i++) for (int j = 0; j < rows; j++) {
                float x = place.footX + side * (near + i * step), y = place.footY + (j - (rows - 1) / 2f) * step, r = (1.6f - .98f * i / 15) * place.u;
                c.drawCircle(x, y + .55f, r, pen.fill(theme.light ? 0x8CFFFFFF : 0x3DC9D6F2));
                c.drawCircle(x, y, r, pen.fill(theme.light ? 0xFF4A4741 : 0xFF060911));
            }
        }
    }
}
