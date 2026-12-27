package com.model110.tuner;

/** One report of the engine. The text is read in place, sixty times a second, without making objects for its parts. */
final class Frame {
    static final int MISSING = 0, TRACKED = 1, AMBIGUOUS = 2, UNMEASURED = 3;       // POLY: this string or one with the same note; it sounds, but how high cannot be told
    static final int MAX_STRINGS = 64;

    boolean ok, muted, clipped, poly;
    long sequence;
    int trace, matched;
    double clarity, peakDbfs;
    int status;                                        // of the one note
    double targetHz, hz, cents;
    final int[] partial = new int[4];                  // harmonics 1 to 4
    final double[] partialCents = new double[4], partialSure = new double[4];
    int strings;                                       // of the preset, all of them; without strings the tones that sound, from low to high
    final int[] stringStatus = new int[MAX_STRINGS], stringPlace = new int[MAX_STRINGS];        // place: a tone's own while it sounds, -1 for a string of a preset
    final double[] stringCents = new double[MAX_STRINGS], stringTarget = new double[MAX_STRINGS];      // target: hertz of the note it goes by

    private String s;
    private int i;

    boolean read(String json) {
        ok = false;
        if (json == null || json.length() < 3) return false;
        s = json; i = 0;
        muted = clipped = poly = false;
        sequence = 0; trace = 0; matched = -1; clarity = Double.NaN; peakDbfs = -120; status = MISSING; targetHz = hz = 0; cents = Double.NaN; strings = 0;
        for (int k = 0; k < 4; k++) { partial[k] = -1; partialCents[k] = 0; partialSure[k] = Double.NaN; }
        try {
            expect('{');
            for (boolean more = !at('}'); more; more = more('}')) top(key());
            ok = true;
        } catch (RuntimeException broken) { ok = false; }
        s = null;
        return ok;
    }

    /** Where the report speaks of string i of the preset, or without strings of the tone that has place i; -1: nowhere. */
    int find(int i, boolean tones) {
        if (!tones) return i < strings && stringPlace[i] < 0 ? i : -1;
        for (int n = 0; n < strings; n++) if (stringPlace[n] == i) return n;
        return -1;
    }

    private void top(String k) {
        switch (k) {
            case "sequence": sequence = (long) number(); break;
            case "activeMode": poly = "POLY".equals(text()); break;
            case "traceSession": trace = (int) number(); break;
            case "peakDbfs": peakDbfs = number(); break;
            case "clarity": clarity = number(); break;
            case "clipped": clipped = truth(); break;
            case "muted": muted = truth(); break;
            case "matchedString": matched = (int) number(); break;
            case "mono":
                if (at('n')) { skip(); break; }
                expect('{');
                for (boolean more = !at('}'); more; more = more('}')) {
                    switch (key()) {
                        case "status": status = status(text()); break;
                        case "targetHz": targetHz = number(); break;
                        case "hz": hz = number(); break;
                        case "cents": cents = number(); break;
                        default: skip();
                    }
                }
                break;
            case "harmonics": list(true); break;
            case "strings": list(false); break;
            default: skip();
        }
    }

    private void list(boolean harmonics) {
        if (at('n')) { skip(); return; }
        expect('[');
        int n = 0;
        for (boolean more = !at(']'); more; more = more(']'), n++) {
            if (at('n')) { skip(); continue; }
            int st = MISSING, place = -1;
            double c = 0, sure = Double.NaN, target = 0;
            expect('{');
            for (boolean m = !at('}'); m; m = more('}')) {
                switch (key()) {
                    case "status": st = status(text()); break;
                    case "cents": c = number(); break;
                    case "confidence": sure = number(); break;
                    case "targetHz": target = number(); break;
                    case "place": place = (int) number(); break;
                    default: skip();
                }
            }
            if (harmonics && n < 4) { partial[n] = st; partialCents[n] = Double.isNaN(c) ? 0 : c; partialSure[n] = sure; }
            else if (!harmonics && n < MAX_STRINGS) { stringStatus[n] = Double.isNaN(c) && st == TRACKED ? MISSING : Double.isNaN(c) && st == AMBIGUOUS ? UNMEASURED : st; stringCents[n] = c; stringPlace[n] = place; stringTarget[n] = target; }
        }
        if (!harmonics) strings = Math.min(n, MAX_STRINGS);
    }

    private static int status(String t) { return "tracked".equals(t) ? TRACKED : "ambiguous".equals(t) ? AMBIGUOUS : "unmeasured".equals(t) ? UNMEASURED : MISSING; }

    private void blank() { while (s.charAt(i) <= ' ') i++; }
    private boolean at(char c) { blank(); if (s.charAt(i) != c) return false; if (c == '}' || c == ']') i++; return true; }
    private void expect(char c) { blank(); if (s.charAt(i++) != c) throw new IllegalStateException(); }
    private boolean more(char end) { blank(); char c = s.charAt(i++); if (c == end) return false; if (c != ',') throw new IllegalStateException(); return true; }
    private String text() { expect('"'); int a = i; while (s.charAt(i) != '"') i++; return s.substring(a, i++); }
    private String key() { String k = text(); expect(':'); return k; }
    private boolean truth() { blank(); boolean t = s.charAt(i) == 't'; i += t ? 4 : 5; return t; }

    private double number() {
        blank();
        if (s.charAt(i) == 'n') { i += 4; return Double.NaN; }
        int a = i;
        while ("+-.0123456789eE".indexOf(s.charAt(i)) >= 0) i++;
        return Double.parseDouble(s.substring(a, i));
    }

    private void skip() {
        blank();
        char c = s.charAt(i);
        if (c == '"') { text(); return; }
        if (c == '{' || c == '[') {
            int depth = 0;
            do {
                c = s.charAt(i);
                if (c == '"') { text(); continue; }
                if (c == '{' || c == '[') depth++;
                if (c == '}' || c == ']') depth--;
                i++;
            } while (depth > 0);
            return;
        }
        while (",}]".indexOf(s.charAt(i)) < 0) i++;
    }
}
