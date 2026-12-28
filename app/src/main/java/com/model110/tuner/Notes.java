package com.model110.tuner;

/** Pitch is a frequency here; a name is only put on it for showing. */
final class Notes {
    private static final String[][] NATURAL = {
        {"C", null, "D", null, "E", "F", null, "G", null, "A", null, "B"},
        {"Do", null, "Re", null, "Mi", "Fa", null, "Sol", null, "La", null, "Si"},
        {"C", null, "D", null, "E", "F", null, "G", null, "A", null, "H"},
    };
    static final int ENGLISH = 0, SOLFEGE = 1, GERMAN = 2;        // note names
    static final int USUAL = 0, SHARPS = 1, FLATS = 2;            // C♯ E♭ F♯ A♭ B♭, or one sign for all
    static final int WHITE_SHARP = 1, WHITE_FLAT = 2;             // white keys named after their neighbour: E♯ and B♯, or C♭ and F♭

    /** A name to show: letter(s), sign ("♯", "♭" or ""), octave. */
    static final class Name {
        final String base, sign;
        final int octave;
        Name(String base, String sign, int octave) { this.base = base; this.sign = sign; this.octave = octave; }
        @Override public String toString() { return base + sign; }
        String full() { return base + sign + octave; }
    }

    /** Whether a note is a black key of the piano. */
    static boolean black(int midi) { return NATURAL[ENGLISH][Math.floorMod(midi, 12)] == null; }

    static double hz(double midi, double a4, double cents) { return a4 * Math.pow(2, (midi - 69 + cents / 100) / 12); }

    static double cents(double hz, double from) { return 1200 * Math.log(hz / from) / Math.log(2); }

    static Name name(int midi, int system, int signs) { return name(midi, system, signs, USUAL); }

    static Name name(int midi, int system, int signs, int white) {
        int pc = Math.floorMod(midi, 12), octave = Math.floorDiv(midi, 12) - 1;
        if (white == WHITE_SHARP && (pc == 5 || pc == 0)) return sharp(system, pc == 0 ? 11 : 4, pc == 0 ? octave - 1 : octave);
        if (white == WHITE_FLAT && (pc == 4 || pc == 11)) return flat(system, pc == 11 ? 0 : 5, pc == 11 ? octave + 1 : octave);
        String n = NATURAL[system][pc];
        if (n != null) return new Name(n, "", octave);
        return signs == SHARPS || signs == USUAL && (pc == 1 || pc == 6) ? sharp(system, pc - 1, octave) : flat(system, pc + 1, octave);
    }

    private static Name sharp(int system, int pc, int octave) { String n = NATURAL[system][pc]; return system == GERMAN ? new Name(n + "is", "", octave) : new Name(n, "♯", octave); }

    private static Name flat(int system, int pc, int octave) {
        String n = NATURAL[system][pc];
        return system != GERMAN ? new Name(n, "♭", octave) : new Name(pc == 11 ? "B" : pc == 4 || pc == 9 ? n + "s" : n + "es", "", octave);
    }

    /** A name the user wrote on a string, like "Low G" or "F#3". */
    static Name written(String s, int octave) {
        s = s.trim();
        int n = s.length();
        if (n > 1 && Character.isDigit(s.charAt(n - 1))) { octave = s.charAt(n - 1) - '0'; s = s.substring(0, n - 1); n--; }
        char c = s.charAt(n - 1);
        String sign = n > 1 && (c == '♯' || c == '#') ? "♯" : n > 1 && (c == '♭' || c == 'b' && n == 2 && "ABCDEFGH".indexOf(s.charAt(0)) >= 0) ? "♭" : "";
        return new Name(sign.isEmpty() ? s : s.substring(0, n - 1), sign, octave);
    }

    private Notes() {}
}
