package com.model110.tuner;

import android.graphics.Path;
import android.graphics.RectF;

/** Outlines: SVG path data, boxes with soft corners, and the line icons on a 20 x 20 field. */
final class Shapes {
    static final String
        GLOBE = "M10 2.5a7.5 7.5 0 1 0 0 15a7.5 7.5 0 0 0 0-15ZM2.500 10h15M10 2.500c2.200 2 3.200 4.600 3.200 7.500S12.200 15.500 10 17.500C7.800 15.500 6.800 12.900 6.800 10S7.800 4.500 10 2.500Z",
        HELP = "M10 2.5a7.5 7.5 0 1 0 0 15a7.5 7.5 0 0 0 0-15ZM8 8.100a2 2 0 1 1 3 1.700c-.7.4-1 .8-1 1.500M10 13.600v.05",
        INFO = "M10 2.5a7.5 7.5 0 1 0 0 15a7.5 7.5 0 0 0 0-15ZM10 9.300v4.200M10 6.500v.05",
        FORK = "M6.700 2.600v5.200a3.300 3.300 0 0 0 6.600 0V2.600M10 11.100v6.300",
        FORK_OFF = "M6.700 2.600v5.200a3.300 3.300 0 0 0 6.600 0V2.600M10 11.100v6.300M2.600 17.800 17.600 2.400",
        GEAR = "M8.520 4.290L8.700 2.210L11.300 2.210L11.480 4.290L13 4.920L14.600 3.570L16.430 5.400L15.080 7L15.710 8.520L17.790 8.700L17.790 11.300L15.710 11.480L15.080 13L16.430 14.600L14.600 16.430L13 15.080L11.480 15.710L11.300 17.790L8.700 17.790L8.520 15.710L7 15.080L5.400 16.430L3.570 14.600L4.920 13L4.290 11.480L2.210 11.300L2.210 8.700L4.290 8.520L4.920 7L3.570 5.400L5.400 3.570L7 4.920ZM10 7.300a2.700 2.700 0 1 0 0 5.400a2.700 2.700 0 0 0 0-5.400Z",
        RESET = "M4.600 7.400A6.300 6.300 0 1 1 3.700 10.500M4.300 3.600v4h4",
        CLOSE = "M5.500 5.500l9 9M14.500 5.500l-9 9",
        BACK = "M11.700 6.200 7.900 10l3.800 3.800", NEXT = "M8.300 6.200 12.100 10l-3.800 3.800",
        DOWN = "M6.200 8.200 10 12l3.800-3.800", UP = "M6.200 11.800 10 8l3.800 3.800", PLUS = "M5.500 10h9M10 5.500v9", MINUS = "M5.500 10h9",
        MIC = "M10 2.750a2.500 2.500 0 0 1 2.500 2.500v4a2.500 2.500 0 0 1-5 0v-4A2.500 2.500 0 0 1 10 2.750ZM5.300 9a4.700 4.700 0 0 0 9.400 0M10 13.700v3.300",
        PLUG = "M7.300 2.800v3.700M12.700 2.800v3.700M5.300 6.500h9.400v2.800a4.700 4.700 0 0 1-9.400 0ZM10 14v3.400",
        SPEAKER = "M3 8v4h2.700L9.500 15.200V4.800L5.700 8ZM12.500 7.600a3.400 3.400 0 0 1 0 4.800M14.700 5.400a6.500 6.500 0 0 1 0 9.200",
        SAVE = "M4 5.200a1.200 1.200 0 0 1 1.200-1.200h7.600L16 7.200v7.600a1.200 1.200 0 0 1-1.200 1.200H5.200a1.200 1.200 0 0 1-1.200-1.200ZM7 4.200v3.600h5V4.200M6.800 15.800v-4h6.400v4",
        WARN = "M10 3.600 17.200 16H2.800ZM10 8.200v3.800M10 13.900v.05", BIN = "M4.500 6h11M8 6V4.200h4V6M6 6l.7 10h6.600L14 6M8.700 8.800v4.600M11.300 8.800v4.600",
        PEN = "M4 16l.8-3.400L13.200 4.200a1.300 1.300 0 0 1 1.900 0l.7.7a1.300 1.300 0 0 1 0 1.900L7.400 15.200ZM11.800 5.700l2.500 2.500", COPY = "M7.500 7.500h8v8h-8ZM4.500 12.500v-8h8",
        WAVE = "M2.800 10c2-5.400 5.200-5.400 7.200 0s5.200 5.400 7.200 0", BARS = "M5.500 4.500v11M10 4.500v11M14.500 4.500v11";

    /** The two signs as drawn in the concept art: 10 units tall, 2.97 wide, foot at y = 0. No font needed for them. */
    static final String SHARP = "M0.62 -3.88V-5.77L0 -5.61V-6.93L0.62 -7.1V-9.7H1.03V-7.21L1.91 -7.42V-10H2.32V-7.53L2.97 -7.67V-6.36L2.32 -6.18V-4.29L2.97 -4.45V-3.09L2.32 -2.92V-0.43H1.91V-2.81L1.03 -2.58V0H0.62V-2.49L0 -2.33V-3.69ZM1.91 -4.19V-6.1L1.03 -5.88V-3.98Z", FLAT = "M0 -10H0.46V-4.18Q1.02 -4.73 1.71 -4.73Q2.19 -4.73 2.58 -4.41Q2.97 -4.09 2.97 -3.48Q2.97 -3.01 2.69 -2.6Q2.4 -2.2 1.93 -1.79L0.9 -0.92Q0.61 -0.68 0.38 -0.44Q0.16 -0.21 0 0ZM0.46 -1Q0.85 -1.42 1.12 -1.77Q1.39 -2.13 1.54 -2.39Q1.7 -2.67 1.78 -2.91Q1.86 -3.16 1.86 -3.36Q1.86 -3.78 1.67 -3.97Q1.48 -4.15 1.25 -4.15Q1.02 -4.15 0.78 -3.98Q0.55 -3.81 0.46 -3.51Z";

    /** Reads path data: every command SVG knows except smooth quads. */
    static Path path(String d) { return new Reader(d).read(); }

    /** A box whose corners bend like those of the concept art: the curve starts earlier than a circle and is flatter. Radii: top left, top right, bottom right, bottom left. */
    static Path box(RectF r, float... radii) {
        Path p = new Path();
        float most = Math.min(r.width(), r.height()) / 2;
        float[] k = new float[4];
        for (int i = 0; i < 4; i++) k[i] = Math.min(most, 1.5286f * radii[radii.length == 1 ? 0 : i]);
        p.moveTo(r.left + k[0], r.top);
        corner(p, r.right, r.top, k[1], -1, 0, 0, 1);
        corner(p, r.right, r.bottom, k[2], 0, -1, -1, 0);
        corner(p, r.left, r.bottom, k[3], 1, 0, 0, -1);
        corner(p, r.left, r.top, k[0], 0, 1, 1, 0);
        p.close();
        return p;
    }

    /** From k before the corner (x, y) round to k after it; (ax, ay) points back along the way we come, (bx, by) along the way we go. */
    private static void corner(Path p, float x, float y, float k, int ax, int ay, int bx, int by) {
        p.lineTo(x + ax * k, y + ay * k);
        float[] a = {.7121f, .5682f, .4131f, .2440f, .1106f, .0491f, 0, 0, 0}, b = {0, 0, .0491f, .1106f, .2440f, .4131f, .5682f, .7121f, 1};
        for (int i = 0; i < 9; i += 3) {
            p.cubicTo(x + k * (ax * a[i] + bx * b[i]), y + k * (ay * a[i] + by * b[i]), x + k * (ax * a[i + 1] + bx * b[i + 1]), y + k * (ay * a[i + 1] + by * b[i + 1]),
                x + k * (ax * a[i + 2] + bx * b[i + 2]), y + k * (ay * a[i + 2] + by * b[i + 2]));
        }
    }

    private static final class Reader {
        private final String s;
        private int i;
        Reader(String s) { this.s = s; }

        Path read() {
            Path p = new Path();
            float x = 0, y = 0, sx = 0, sy = 0, cx = 0, cy = 0;
            char c = 0, before = 0;
            while (space()) {
                char n = s.charAt(i);
                if (Character.isLetter(n)) { c = n; i++; }
                else if (c == 'M') c = 'L';
                else if (c == 'm') c = 'l';
                boolean rel = c >= 'a';
                float ox = rel ? x : 0, oy = rel ? y : 0;
                switch (Character.toUpperCase(c)) {
                    case 'M': x = sx = ox + num(); y = sy = oy + num(); p.moveTo(x, y); break;
                    case 'L': x = ox + num(); y = oy + num(); p.lineTo(x, y); break;
                    case 'H': x = ox + num(); p.lineTo(x, y); break;
                    case 'V': y = oy + num(); p.lineTo(x, y); break;
                    case 'C': case 'S': {
                        float x1, y1;
                        if (Character.toUpperCase(c) == 'C') { x1 = ox + num(); y1 = oy + num(); }
                        else { boolean on = "CcSs".indexOf(before) >= 0; x1 = on ? 2 * x - cx : x; y1 = on ? 2 * y - cy : y; }
                        cx = ox + num(); cy = oy + num(); x = ox + num(); y = oy + num();
                        p.cubicTo(x1, y1, cx, cy, x, y);
                        break;
                    }
                    case 'Q': { float x1 = ox + num(), y1 = oy + num(); x = ox + num(); y = oy + num(); p.quadTo(x1, y1, x, y); break; }
                    case 'A': {
                        float rx = num(), ry = num();
                        num();
                        boolean large = flag(), sweep = flag();
                        float ex = ox + num(), ey = oy + num();
                        arc(p, x, y, rx, ry, large, sweep, ex, ey);
                        x = ex; y = ey;
                        break;
                    }
                    case 'Z': p.close(); x = sx; y = sy; break;
                    default: throw new IllegalArgumentException(s);
                }
                before = c;
            }
            return p;
        }

        private boolean space() { while (i < s.length() && (s.charAt(i) <= ' ' || s.charAt(i) == ',')) i++; return i < s.length(); }
        private boolean flag() { space(); return s.charAt(i++) == '1'; }

        private float num() {
            space();
            int a = i;
            boolean dot = false;
            if (s.charAt(i) == '-' || s.charAt(i) == '+') i++;
            while (i < s.length()) {
                char c = s.charAt(i);
                if (c == '.') { if (dot) break; dot = true; }
                else if (c < '0' || c > '9') break;
                i++;
            }
            return Float.parseFloat(s.substring(a, i));
        }

        /** Arcs of the art are never tilted, so an upright ellipse is enough. */
        private static void arc(Path p, double x0, double y0, double rx, double ry, boolean large, boolean sweep, double x1, double y1) {
            if (rx == 0 || ry == 0) { p.lineTo((float) x1, (float) y1); return; }
            double dx = (x0 - x1) / 2 / rx, dy = (y0 - y1) / 2 / ry, q = dx * dx + dy * dy;
            if (q > 1) { double g = Math.sqrt(q); rx *= g; ry *= g; dx /= g; dy /= g; q = 1; }
            double k = (large == sweep ? -1 : 1) * Math.sqrt(Math.max(0, 1 - q) / Math.max(1e-12, q));
            double cx = k * dy, cy = -k * dx, a0 = Math.atan2(dy - cy, dx - cx), a1 = Math.atan2(-dy - cy, -dx - cx), span = a1 - a0;
            if (sweep && span < 0) span += 2 * Math.PI;
            if (!sweep && span > 0) span -= 2 * Math.PI;
            double mx = (x0 + x1) / 2 + cx * rx, my = (y0 + y1) / 2 + cy * ry;
            p.arcTo(new RectF((float) (mx - rx), (float) (my - ry), (float) (mx + rx), (float) (my + ry)), (float) Math.toDegrees(a0), (float) Math.toDegrees(span), false);
        }
    }

    private Shapes() {}
}
