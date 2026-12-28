package com.model110.tuner;

import android.content.Context;
import android.graphics.BlurMaskFilter;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.util.Xml;

import org.xmlpull.v1.XmlPullParser;

import java.io.InputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * A drawing from assets/art: SVG with paths, circles, gradients and clips, as the concept art uses them.
 * Extra marks tell what belongs to which string (data-key, data-string, data-tine), and what is a soft shadow (data-blur).
 */
final class Art {
    /** A key of the instrument, the thing with the note name on it. */
    static final class Key { Path shape; float x, y, ballX, ballY; }       // middle of the name; on the keyboard also that of the lowest ball in Poly
    static final class Line { Path path; float[] at; int color; float width; }   // a string: post, nut, end; on the keyboard the lamp above a key

    final Map<Integer, Key> keys = new HashMap<>();
    final Map<Integer, Line> strings = new HashMap<>();
    private final Group root = new Group();
    private final Map<String, Gradient> gradients = new HashMap<>();
    private final Map<String, Path> clips = new HashMap<>();
    private final Map<String, Group> named = new HashMap<>();

    private static final class Group { Matrix m; String clip; final List<Object> kids = new ArrayList<>(); }
    private static final class Gradient {
        boolean radial, absolute;
        float a, b, c, d;                                                 // x1 y1 x2 y2, or cx cy r
        Matrix m;
        final List<Float> at = new ArrayList<>();
        final List<Integer> color = new ArrayList<>();
    }
    private static final class Shape {
        Path path;
        Matrix m;
        String fill = "#000000", stroke = "none";
        float fillAlpha = 1, strokeAlpha = 1, alpha = 1, width = 1, blur, dy, dark;
        boolean round, soft;
    }

    private static final Map<String, Art> loaded = new HashMap<>();

    static Art load(Context c, String name) {
        Art a = loaded.get(name);
        if (a == null) loaded.put(name, a = new Art(c, name));
        return a;
    }

    private Art(Context c, String name) {
        try (InputStream in = c.getAssets().open("art/" + name + ".svg")) {
            XmlPullParser x = Xml.newPullParser();
            x.setInput(in, "UTF-8");
            List<Group> open = new ArrayList<>();
            open.add(root);
            Gradient g = null;
            String clip = null;
            boolean defs = false;
            for (int e = x.next(); e != XmlPullParser.END_DOCUMENT; e = x.next()) {
                String tag = x.getName();
                if (e == XmlPullParser.START_TAG) {
                    Group top = open.get(open.size() - 1);
                    switch (tag) {
                        case "defs": defs = true; break;
                        case "linearGradient": case "radialGradient": gradients.put(x.getAttributeValue(null, "id"), g = gradient(x, tag.startsWith("r"))); break;
                        case "stop": g.at.add(f(x, "offset", 0)); g.color.add(Theme.fade(color(x.getAttributeValue(null, "stop-color")), f(x, "stop-opacity", 1))); break;
                        case "clipPath": clip = x.getAttributeValue(null, "id"); break;
                        case "g": {
                            Group n = new Group();
                            n.m = matrix(x.getAttributeValue(null, "transform"));
                            String cp = x.getAttributeValue(null, "clip-path"), id = x.getAttributeValue(null, "id");
                            if (cp != null) n.clip = cp.substring(5, cp.length() - 1);
                            if (id != null) named.put(id, n);
                            top.kids.add(n);
                            open.add(n);
                            break;
                        }
                        case "path": case "circle":
                            if (clip != null) { clips.put(clip, Shapes.path(x.getAttributeValue(null, "d"))); break; }
                            if (!defs) add(x, tag, open);
                            break;
                        default:
                    }
                } else if (e == XmlPullParser.END_TAG) {
                    if (tag.equals("g")) open.remove(open.size() - 1);
                    if (tag.equals("defs")) defs = false;
                    if (tag.equals("clipPath")) clip = null;
                }
            }
        } catch (Exception broken) { throw new IllegalStateException(name, broken); }
    }

    private void add(XmlPullParser x, String tag, List<Group> open) {
        Path p;
        if (tag.equals("circle")) { p = new Path(); p.addCircle(f(x, "cx", 0), f(x, "cy", 0), f(x, "r", 0), Path.Direction.CW); }
        else p = Shapes.path(x.getAttributeValue(null, "d"));
        String string = x.getAttributeValue(null, "data-string"), key = x.getAttributeValue(null, "data-key");
        if (string != null) {
            Line l = new Line();
            l.path = p; l.color = color(x.getAttributeValue(null, "stroke")); l.width = f(x, "stroke-width", 1); l.at = numbers(x.getAttributeValue(null, "d"));
            strings.put(Integer.parseInt(string), l);
            return;
        }
        Shape s = new Shape();
        s.path = p;
        s.m = matrix(x.getAttributeValue(null, "transform"));
        String v = x.getAttributeValue(null, "fill");
        if (v != null) s.fill = v;
        v = x.getAttributeValue(null, "stroke");
        if (v != null) s.stroke = v;
        s.fillAlpha = f(x, "fill-opacity", 1); s.strokeAlpha = f(x, "stroke-opacity", 1); s.alpha = f(x, "opacity", 1); s.width = f(x, "stroke-width", 1);
        s.round = "round".equals(x.getAttributeValue(null, "stroke-linecap")); s.soft = "round".equals(x.getAttributeValue(null, "stroke-linejoin"));
        s.blur = f(x, "data-blur", 0); s.dy = f(x, "data-dy", 0); s.dark = f(x, "data-dark", 0);
        open.get(open.size() - 1).kids.add(s);
        if (key != null) {
            Key k = new Key();
            k.shape = new Path(p);
            for (int i = open.size() - 1; i > 0; i--) if (open.get(i).m != null) k.shape.transform(open.get(i).m);
            float[] at = numbers(x.getAttributeValue(null, "data-label"));
            k.x = at[0]; k.y = at[1];
            if (at.length > 2) { k.ballX = at[2]; k.ballY = at[3]; }
            keys.put(Integer.parseInt(key), k);
        }
    }

    // ---- drawing ----

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.DITHER_FLAG);

    /** Draws the named parts, or everything. */
    void draw(Canvas c, Theme t, String... parts) {
        if (parts.length == 0) group(c, root, t);
        else for (String p : parts) { Group g = named.get(p); if (g != null) group(c, g, t); }
    }

    private void group(Canvas c, Group g, Theme t) {
        c.save();
        if (g.m != null) c.concat(g.m);
        if (g.clip != null) c.clipPath(clips.get(g.clip));
        for (Object k : g.kids) if (k instanceof Group) group(c, (Group) k, t); else shape(c, (Shape) k, t);
        c.restore();
    }

    private void shape(Canvas c, Shape s, Theme t) {
        if (s.blur > 0) { shadow(c, s.path, s.blur, s.dy, s.dark, t); return; }
        boolean moved = s.m != null;
        if (moved) { c.save(); c.concat(s.m); }
        if (!s.fill.equals("none")) { paint.setStyle(Paint.Style.FILL); pour(s.fill, s.path, s.fillAlpha * s.alpha); c.drawPath(s.path, paint); }
        if (!s.stroke.equals("none")) {
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(s.width);
            paint.setStrokeCap(s.round ? Paint.Cap.ROUND : Paint.Cap.BUTT);
            paint.setStrokeJoin(s.soft ? Paint.Join.ROUND : Paint.Join.MITER);
            pour(s.stroke, s.path, s.strokeAlpha * s.alpha);
            c.drawPath(s.path, paint);
        }
        paint.setShader(null);
        if (moved) c.restore();
    }

    /** Full strength at the edge of the shape, gone `reach` further out. Only on a canvas that draws into a bitmap. */
    static void shadow(Canvas c, Path p, float reach, float down, float dark, Theme t) {
        Paint q = new Paint(Paint.ANTI_ALIAS_FLAG);
        q.setColor(Theme.fade(t.shadow[0], dark * t.shadow[1] / 100));
        q.setStyle(Paint.Style.FILL_AND_STROKE);
        q.setStrokeWidth(reach);
        q.setStrokeJoin(Paint.Join.ROUND);
        q.setMaskFilter(new BlurMaskFilter(Math.max(.5f, reach * .48f), BlurMaskFilter.Blur.NORMAL));
        c.save();
        c.translate(0, down);
        c.drawPath(p, q);
        c.restore();
    }

    private void pour(String color, Path p, float alpha) {
        if (!color.startsWith("url")) { paint.setShader(null); paint.setColor(Theme.fade(color(color), alpha)); return; }
        Gradient g = gradients.get(color.substring(5, color.length() - 1));
        RectF b = new RectF();
        p.computeBounds(b, true);
        int n = g.at.size();
        int[] col = new int[n];
        float[] at = new float[n];
        for (int i = 0; i < n; i++) { col[i] = g.color.get(i); at[i] = g.at.get(i); }
        Shader s;
        float a = g.a, d = g.b, x2 = g.c, y2 = g.d;
        if (!g.absolute) {
            if (g.radial) { a = b.left + a * b.width(); d = b.top + d * b.height(); x2 *= Math.max(b.width(), b.height()); }
            else { a = b.left + a * b.width(); x2 = b.left + x2 * b.width(); d = b.top + d * b.height(); y2 = b.top + y2 * b.height(); }
        }
        s = g.radial ? new RadialGradient(a, d, Math.max(.01f, x2), col, at, Shader.TileMode.CLAMP) : new LinearGradient(a, d, x2, y2, col, at, Shader.TileMode.CLAMP);
        if (g.m != null) s.setLocalMatrix(g.m);
        paint.setColor(0xFF000000);
        paint.setAlpha(Math.round(255 * alpha));
        paint.setShader(s);
    }

    // ---- reading ----

    private static Gradient gradient(XmlPullParser x, boolean radial) {
        Gradient g = new Gradient();
        g.radial = radial;
        g.absolute = "userSpaceOnUse".equals(x.getAttributeValue(null, "gradientUnits"));
        g.m = matrix(x.getAttributeValue(null, "gradientTransform"));
        if (radial) { g.a = f(x, "cx", .5f); g.b = f(x, "cy", .5f); g.c = f(x, "r", .5f); }
        else { g.a = f(x, "x1", 0); g.b = f(x, "y1", 0); g.c = f(x, "x2", 1); g.d = f(x, "y2", 0); }
        return g;
    }

    private static float f(XmlPullParser x, String name, float otherwise) { String v = x.getAttributeValue(null, name); return v == null ? otherwise : Float.parseFloat(v); }

    static int color(String s) {
        if (s.length() == 4) s = "#" + s.charAt(1) + s.charAt(1) + s.charAt(2) + s.charAt(2) + s.charAt(3) + s.charAt(3);
        return 0xFF000000 | Integer.parseInt(s.substring(1), 16);
    }

    private static float[] numbers(String s) {
        String[] t = s.replaceAll("[A-Za-z,()]", " ").trim().split("\\s+");
        float[] v = new float[t.length];
        for (int i = 0; i < v.length; i++) v[i] = Float.parseFloat(t[i]);
        return v;
    }

    /** translate, scale and rotate, one after another. */
    private static Matrix matrix(String t) {
        if (t == null) return null;
        Matrix m = new Matrix();
        for (String part : t.split("\\)")) {
            if (part.trim().isEmpty()) continue;
            float[] v = numbers(part.substring(part.indexOf('(')));
            if (part.contains("translate")) m.preTranslate(v[0], v.length > 1 ? v[1] : 0);
            else if (part.contains("scale")) m.preScale(v[0], v.length > 1 ? v[1] : v[0]);
            else m.preRotate(v[0]);
        }
        return m;
    }
}
