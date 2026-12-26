package com.model110.tuner;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.Reader;
import java.util.ArrayList;
import java.util.List;

/** The instruments of Pro, read from assets/pro.txt, and the ones the user made. */
final class Catalog {
    static final class Instrument {
        final String id, group;
        final List<Preset> tunings = new ArrayList<>();
        Instrument(String id, String group) { this.id = id; this.group = group; }
    }

    static final int MOST = 49;                                   // strings of one instrument
    static final Preset CHROMATIC = new Preset("chromatic", false, 0), FREE = new Preset("free", false, 0, new Preset.Str(1, 57));

    final List<String> groups = new ArrayList<>();
    final List<Instrument> instruments = new ArrayList<>();
    final List<Preset> own = new ArrayList<>();                   // made by the user

    Catalog(Reader in) throws IOException {
        BufferedReader r = new BufferedReader(in);
        String group = "";
        Instrument now = null;
        for (String l = r.readLine(); l != null; l = r.readLine()) {
            if (l.isEmpty() || l.charAt(0) == '#') continue;
            if (l.charAt(0) == '=') groups.add(group = l.substring(2));
            else if (l.charAt(0) == '-') instruments.add(now = new Instrument(l.substring(2), group));
            else now.tunings.add(tuning(l.split(" "), now.id));
        }
        own.addAll(examples());
    }

    private static Preset tuning(String[] w, String instrument) {
        String marks = w[1];
        boolean tines = marks.indexOf('k') >= 0, up = tines || marks.indexOf('u') >= 0;
        int n = w.length - 2;
        Preset.Str[] s = new Preset.Str[n];
        for (int i = 0; i < n; i++) s[i] = new Preset.Str(up ? i + 1 : n - i, Integer.parseInt(w[i + 2]));
        Preset like = new Preset("", false, 0);
        like.instrument = instrument;
        like.tines = tines; like.up = up; like.cf = marks.indexOf('c') >= 0;
        like.signs = marks.indexOf('s') >= 0 ? Notes.SHARPS : marks.indexOf('f') >= 0 || marks.indexOf('F') >= 0 ? Notes.FLATS : Notes.USUAL;
        like.white = marks.indexOf('F') >= 0 ? Notes.WHITE_FLAT : Notes.USUAL;
        return like.with(w[0], s);
    }

    /** Two instruments of one's own to begin with. */
    static List<Preset> examples() {
        List<Preset> l = new ArrayList<>();
        l.add(tuning("gayageum25_std c 31 33 35 36 38 40 41 43 45 47 48 50 52 53 55 57 59 60 62 64 65 67 69 71 72".split(" "), "own"));
        l.add(tuning("custom_harp_cb Fc 47 49 51 52 54 56 58".split(" "), "own"));
        return l;
    }

    Preset find(String id) {
        for (Preset p : own) if (p.id.equals(id)) return p;
        for (Instrument i : instruments) for (Preset p : i.tunings) if (p.id.equals(id)) return p;
        return id.equals(FREE.id) ? FREE : CHROMATIC;
    }

    Instrument instrument(String id) { for (Instrument i : instruments) if (i.id.equals(id)) return i; return null; }

    /** The strings an instrument usually gets next, below and above. */
    private static final Object[][] USUAL_NEXT = {
        {"gtr6_std", new int[] {35, 30, 25}, new int[] {69, 74}}, {"gtr6_dropd", new int[] {33, 28}, new int[] {69}}, {"gtr7_std", new int[] {30, 25}, new int[] {69}},
        {"bass4_std", new int[] {23, 18}, new int[] {48, 53}}, {"bass5_lowb", new int[] {18}, new int[] {48}}, {"vln_4", new int[] {48, 41}, new int[] {83}},
        {"vc_4", new int[] {29}, new int[] {64}}, {"db_4", new int[] {23}, new int[] {48}}};

    /**
     * The note of a new string below or above the others: the one such an instrument usually gets, the next of the scale, or as far away as its neighbours are.
     * @param now the notes there are, from low to high
     */
    static int next(int[] now, Preset base, boolean below) {
        int n = now.length, side = below ? -1 : 1, edge = below ? now[0] : now[n - 1], far = edge;
        for (Preset.Str s : base.strings) if (side * s.midi > side * far) far = s.midi;
        if (far == edge) for (Object[] u : USUAL_NEXT) if (u[0].equals(base.id)) for (int m : (int[]) u[below ? 1 : 2]) if (side * m > side * edge) return m;
        boolean scale = n > 3;
        for (int i = 1; i < n && scale; i++) scale = now[i] - now[i - 1] >= 1 && now[i] - now[i - 1] <= 3;
        for (int root = 0; root < 12 && scale; root++) {
            boolean fits = true;
            for (int m : now) fits &= major(m - root);
            for (int d = 1; d < 4 && fits; d++) if (major(edge + side * d - root)) return within(edge + side * d);
        }
        if (n < 2) return within(edge + side * 5);
        int gap = below ? now[1] - now[0] : now[n - 1] - now[n - 2], most = 1;
        for (int i = 1; i < n && below && n > 3; i++) {           // the most frequent distance
            int count = 0;
            for (int j = 1; j <= i; j++) if (now[j] - now[j - 1] == now[i] - now[i - 1]) count++;
            if (count > most && now[i] > now[i - 1]) { most = count; gap = now[i] - now[i - 1]; }
        }
        return within(edge + side * Math.max(1, Math.min(12, gap == 0 ? 5 : gap)));
    }

    private static boolean major(int m) { return (0b101010110101 >> Math.floorMod(m, 12) & 1) == 1; }
    private static int within(int m) { return Math.max(Tuner.LOW, Math.min(Tuner.HIGH, m)); }
}
