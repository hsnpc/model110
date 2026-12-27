package com.model110.tuner;

/** An instrument and the notes its strings are tuned to. String 0 is the first one of the engine's target list. */
final class Preset {
    static final class Str {
        final int num, midi;          // number as players count, and the note
        final double cents;           // off the note by so much on purpose
        final String alias;           // a name of its own instead of the note's, or ""
        Str(int num, int midi, double cents, String alias) { this.num = num; this.midi = midi; this.cents = cents; this.alias = alias; }
        Str(int num, int midi) { this(num, midi, 0, ""); }
        Str as(int number, int note) { return new Str(number, note, cents, note == midi ? alias : ""); }
        boolean same(Str o) { return num == o.num && midi == o.midi && cents == o.cents; }
    }

    final String id;
    final boolean poly;               // may all strings be measured at once; without strings, every tone there is
    final Str[] strings;              // none: chromatic
    final int first;                  // shown before anything sounds

    // what Pro knows besides
    String instrument = "", name = "";                            // it belongs to; given by the user
    int signs = Notes.USUAL, white = Notes.USUAL;                 // how its notes are usually written
    boolean cf, up, tines;                                        // C and F strings coloured; numbered from the low end; keys of a kalimba, in its own order

    Preset(String id, boolean poly, int first, Str... strings) { this.id = id; this.poly = poly; this.first = first; this.strings = strings; }

    /** The same kind of instrument with other strings. Up to eight can be told apart when all sound. */
    Preset with(String id, Str... s) {
        int first = 0;
        if (tines) for (int i = 0; i < s.length; i++) if (s[i].num == 1) first = i;
        Preset p = new Preset(id, s.length == 0 ? poly : s.length > 1 && s.length < 9, first, s);
        p.instrument = instrument; p.name = name; p.signs = signs; p.white = white; p.cf = cf; p.up = up; p.tines = tines;
        return p;
    }

    /** Strings given from the last number down to 1. */
    static Preset row(String id, int... midi) {
        Str[] s = new Str[midi.length];
        for (int i = 0; i < s.length; i++) s[i] = new Str(s.length - i, midi[i]);
        return new Preset(id, true, 0, s);
    }

    private static Preset kalimba(String id, int... rising) {
        Str[] s = new Str[rising.length];
        for (int i = 0; i < s.length; i++) s[i] = new Str(i + 1, rising[i]);
        return new Preset(id, false, s.length / 2, kalimba(s));
    }

    /** Keys of a kalimba from left to right: 1 in the middle, even numbers to the left, odd ones to the right. */
    static Str[] kalimba(Str... rising) {
        int n = rising.length, left = n / 2;
        Str[] s = new Str[n];
        for (int num = 1; num <= n; num++) s[num % 2 == 0 ? left - num / 2 : left + num / 2] = rising[num - 1];
        return s;
    }

    static final String GUITAR = "basic_gtr_3x3", ELECTRIC = "basic_gtr_6l", BASS = "basic_bass_4l", UKULELE = "basic_uke_2x2",
        KALIMBA = "basic_kalimba17", CHROMATIC = "basic_chromatic";

    static final Preset[] BASIC = {
        row(GUITAR, 40, 45, 50, 55, 59, 64),
        row(ELECTRIC, 40, 45, 50, 55, 59, 64),
        row(BASS, 28, 33, 38, 43),
        row(UKULELE, 67, 60, 64, 69),
        kalimba(KALIMBA, 60, 62, 64, 65, 67, 69, 71, 72, 74, 76, 77, 79, 81, 83, 84, 86, 88),
        new Preset(CHROMATIC, true, 0),
    };

    static Preset basic(String id) {
        for (Preset p : BASIC) if (p.id.equals(id)) return p;
        return BASIC[0];
    }
}
