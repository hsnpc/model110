package com.model110.tuner;

import java.util.HashMap;
import java.util.Map;

/** What the user can set. Plain values, kept by {@link Store}. */
final class Settings {
    static final int SYSTEM = 0, LIGHT = 1, DARK = 2;             // theme
    static final int SMART = 0, OLED = 1, LCD = 2;                // look of Basic

    String lang = "";                                             // empty: as the phone
    int theme = SYSTEM;
    boolean inPro;                                                // the screen to begin with
    boolean drawnOut;                                             // the settings page

    int look = SMART;
    boolean strobe, idleNeedle;
    boolean strict, snap = true, green = true;
    int naming = Notes.ENGLISH, signs = Notes.USUAL;
    boolean numbers, octaves;
    String preset = Preset.GUITAR;
    boolean poly;

    boolean click = true;
    int volume = 60;                                              // 0 to 100
    boolean external;                                             // listen to the plugged-in device, not to the microphone
    final Map<String, Boolean> remembered = new HashMap<>();      // device -> use it, without asking again

    Pro pro = new Pro();

    static final class Pro {
        static final int HANDY = 1;                               // look: like a device in the hand
        static final int BIG_VIEW = 0, EVEN = 1, BIG_KEYS = 2;    // what gets the room
        static final int NO_SCALE = 0, SCALE = 1, SCALE_ZOOM = 2; // below the strobe
        static final double[] GREEN = {0, .1, .2, .5, 1, 1.5, 2}; // cents within which a note counts as in tune, 0: never
        static final int[] KEYS = {0, -2, 3, 5};                  // of wind instruments in C, B♭, E♭ and F: so many semitones from the written to the sounding note

        boolean drawnOut = true;                                  // the settings page
        int look, size = EVEN, angle = 75;
        boolean threeBands;                                       // harmonics 1, 2 and 4 only
        int digits = 1;                                           // behind the point, of cents
        int scale;
        boolean thirds, foot = true;                              // marks of the pure thirds; foot switch and speaker of the device

        double a4 = 440;
        int window;                                               // index into GREEN
        boolean green;

        int naming = Notes.ENGLISH, signs = Notes.USUAL, white = Notes.USUAL, key;
        boolean oneFirst, addAtOne, cf;                           // string 1 stands left; new strings come beside string 1; C and F strings coloured

        boolean line = true, strong;                              // the plugged-in device gives the signal of a pickup or a line, it is no microphone; strong noise suppression
        int gate = -66;                                           // dB
        boolean lowNote = true;                                   // advice for notes below 55 Hz

        String tuning = Catalog.CHROMATIC.id, last = "gtr6_std";  // last: before Chromatic was switched on
        boolean poly, twelve;                                     // twelve: keys for the notes of an octave
        int note = 69;                                            // of Chromatic

        double window() { return GREEN[window]; }
    }

    /** Everything on Basic's settings page back to how it came; instrument and language stay. */
    void resetBasic() {
        Settings n = new Settings();
        look = n.look; strobe = n.strobe; idleNeedle = n.idleNeedle;
        strict = n.strict; snap = n.snap; green = n.green; naming = n.naming; signs = n.signs; numbers = n.numbers; octaves = n.octaves;
        resetShared();
    }

    void resetPro() {
        Pro old = pro;
        pro = new Pro();
        pro.tuning = old.tuning; pro.last = old.last; pro.note = old.note; pro.poly = old.poly; pro.drawnOut = old.drawnOut;
        resetShared();
    }

    private void resetShared() { Settings n = new Settings(); theme = n.theme; click = n.click; volume = n.volume; external = n.external; remembered.clear(); }

    /** The strobe has no place on the glass of an LCD. */
    boolean showsStrobe() { return strobe && look != LCD; }
}
