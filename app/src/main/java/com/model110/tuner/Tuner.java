package com.model110.tuner;

import java.util.Arrays;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * Turns the reports of the engine into what the screen shows: the note, the needle, the strobe and the tuned marks.
 * Knows nothing of Android, so it runs on a PC too and can be compared there with the old screen.
 */
class Tuner {
    static final int STEPPED = 0, PICK_FIRST = 1, AT_LIMIT = 2;    // answers of step()
    static final double SHOWN_IDLE = .22;                          // brightness left when nothing sounds
    static final int LOW = 12, HIGH = 108;                         // C0 to C8
    static final int TONES = 8;                                    // so many at most when Poly listens for every tone, as the engine's maxPolyStrings

    /** Told when something besides needle and strobe changed: another string, a mark, a mode. */
    interface Listener { void changed(); }

    final Settings set;
    private final Listener listener;

    Preset preset;
    boolean poly, auto = true;                                     // auto: listen for every string, not for the picked one
    int sel;                                                       // string picked or heard
    int midi = 69;                                                 // note shown
    boolean listening, heard, muted;                               // engine runs; a note sounds; the user paused it

    double targetHz = 440;
    double cents, shown, needle, pull;                             // measured; smoothed; with the snap to zero, and how far that has come (0 to 1)
    double glow = SHOWN_IDLE;                                      // brightness of strobe and note
    boolean inTune;
    final double[] bars = new double[4], barGlow = {SHOWN_IDLE, SHOWN_IDLE, SHOWN_IDLE, SHOWN_IDLE};   // strobe: travelled bars (0 to 1) and brightness of each harmonic

    // Of every string; without strings of the places 0 to TONES - 1, on which the tones that sound are shown. A tone keeps its place while it sounds.
    final int[] polyStatus = new int[Frame.MAX_STRINGS];
    final double[] polyCents = new double[Frame.MAX_STRINGS];
    final boolean[] polyInTune = new boolean[Frame.MAX_STRINGS];
    final int[] toneMidi = new int[TONES];                         // the note the tone at each place goes by
    private final double[] toneSince = new double[TONES], toneSeen = new double[TONES];      // when it came, and when it was last heard
    private static final double HOLD = 300;                        // ms a tone may be gone before it leaves the screen, but no longer than it had been there: a real one comes back, a wrong one was short

    private double clarity;
    private final int[] partial = {-1, -1, -1, -1};                // -1: the engine reported none
    private final double[] partialCents = new double[4], partialSure = new double[4], partialShown = new double[4];

    private double last = Double.NaN, lastHeard = -1e9, lastPoly = -1e9;      // the last: when Poly had a report
    private long lastSequence;
    private int streak;
    private boolean fresh;                                         // a new report or a tap since the last tick

    private boolean latched;
    private double lockedHz;
    private double steady;                                         // seconds in tune without a break
    private int steadyOn = -1, waits = -1;                         // waits: its mark was cleared while it rang, it must sound anew to earn one
    private String seen = "";
    private final Map<String, Map<Integer, Double>> marks = new HashMap<>();   // preset -> string -> pitch it was tuned to
    final Map<String, int[]> steps = new HashMap<>();              // preset -> semitones each string is moved by

    Tuner(Settings set, Listener listener) { this(set, listener, Preset.basic(set.preset), set.poly); }

    Tuner(Settings set, Listener listener, Preset preset, boolean poly) {
        this.set = set;
        this.listener = listener;
        this.preset = preset;
        this.poly = poly && preset.poly;
        sel = preset.first;
        settle();
    }

    // ---- what Pro decides otherwise ----

    double a4() { return 440; }
    /** Cents within which a note counts as in tune, 0: it never does. */
    double window() { return set.strict ? 1.5 : 3; }
    /** So much farther off it must be to be out of tune again. */
    double slack() { return .45; }
    double polySlack() { return .42; }
    /** Cents within which a string gets its mark. */
    double markWindow() { return window(); }
    boolean showsMarks() { return set.green; }
    boolean snaps() { return set.snap && !set.showsStrobe(); }
    /** How far a string of this note may be moved, down and up. */
    int lowest(int base) { return Math.max(-12, LOW - base); }
    int highest(int base) { return Math.min(12, HIGH - base); }
    /** Only one note is listened for. */
    boolean fixed() { return !auto; }
    int gate() { return -68; }
    boolean strong() { return true; }
    void keepPoly() { set.poly = poly; }

    Notes.Name name(int midi) { return Notes.name(midi, set.naming, set.signs); }
    /** What is written on a string, and the big note. */
    Notes.Name nameOf(int i) { return name(midi(i)); }
    Notes.Name shownName() { return name(midi); }

    // ---- what the strings are to be ----

    boolean chromatic() { return preset.strings.length == 0; }

    /**
     * Poly without strings: every tone that sounds is listened for, whatever makes it. A screen then asks for the places i from 0 to TONES - 1:
     * polySide(i) is 2 where no tone is, 3 where one sounds but how high is only about known, else -1, 0, 1 for too low, in tune, too high;
     * toneName(i) and toneMidi[i] are the note it goes by, polyCents[i] how far beside it (56 at most), toneHz(i) the frequency.
     * A tone keeps its place while it sounds and finds it again within half a second. The places are in no order: sort by toneHz.
     * As with strings nothing is told by heard, shown, needle and midi.
     */
    boolean everyTone() { return poly && chromatic(); }

    int shift(int i) { int[] s = steps.get(preset.id); return s == null ? 0 : s[i]; }

    int midi(int i) { return preset.strings[i].midi + shift(i); }

    double hz(int i) { return Notes.hz(midi(i), a4(), preset.strings[i].cents); }

    /** One string or note was chosen by hand, and only that one is listened for. */
    boolean picked() { return !auto; }

    boolean canStep() { return !chromatic() && !auto && !poly; }

    boolean marked(int i) { Map<Integer, Double> m = marks.get(preset.id); return showsMarks() && m != null && m.containsKey(i); }

    boolean anyMark() { Map<Integer, Double> m = marks.get(preset.id); return showsMarks() && m != null && !m.isEmpty(); }

    boolean anyStep() {
        int[] s = steps.get(preset.id);
        if (s != null) for (int v : s) if (v != 0) return true;
        return false;
    }

    /** There is something to put back: moved strings or tuned marks. */
    boolean canReset() { return !chromatic() && (anyStep() || anyMark()); }

    // ---- what the user does ----

    void choose(Preset p) {
        preset = p;
        set.preset = p.id;
        poly = set.poly && p.poly;
        set.poly = poly;
        silence();
        release();
    }

    void setPoly(boolean on) {
        poly = on && preset.poly;
        keepPoly();
        if (poly) auto = true;
        silence();
        aim();
    }

    /** What Poly showed is no longer true: other strings, or none, are listened for. */
    void silence() { Arrays.fill(polyStatus, Frame.MISSING); }

    /** A tap on a string: only this one from now on; the same tap again: all of them. */
    void pick(int i) {
        if (sel == i && !auto && !poly) auto = true;
        else { sel = i; auto = false; leavePoly(); }
        aim();
    }

    /** One note was chosen by hand: only that one is listened for. */
    void leavePoly() { if (poly) { poly = false; keepPoly(); } }

    /** Listens for every string again. */
    void letGo() { if (!auto) { auto = true; aim(); } }

    /** Moves the picked string by semitones. */
    int step(int by) {
        if (!canStep()) return PICK_FIRST;
        if (!move(sel, by)) return AT_LIMIT;
        aim();
        return STEPPED;
    }

    /** Moves string i by semitones, if it may go there. */
    boolean move(int i, int by) {
        int base = preset.strings[i].midi, to = shift(i) + by;
        if (to < lowest(base) || to > highest(base)) return false;
        int[] s = steps.get(preset.id);
        if (s == null) steps.put(preset.id, s = new int[preset.strings.length]);
        s[i] = to;
        return true;
    }

    /** Puts moved strings back and clears the marks. Answers whether there were only marks. */
    boolean reset() {
        boolean onlyMarks = !anyStep();
        unmark();
        steps.remove(preset.id);
        aim();
        return onlyMarks;
    }

    void dropMarks() { marks.remove(preset.id); steady = 0; }

    /** Clears the marks by hand: a string that sounds has to sound anew to earn one. */
    void unmark() {
        dropMarks();
        waits = heard ? sel : -1;
    }

    // ---- the twelve notes of Chromatic ----

    private int octave = 4;                                        // the one they stand for, as it is written
    private double stays;                                          // until then: the user has just chosen it and is about to choose a note

    /** So many semitones above what is written they sound. */
    int key() { return 0; }
    int octave() { return octave; }
    int octaveOf(int m) { return Math.floorDiv(m - key(), 12) - 1; }
    /** It goes along with the note that is held or sounds. */
    private void alongOctave() { if (!auto || !(last < stays)) octave = octaveOf(midi); }
    /** The sounding note number pc of this octave, or -1 where it is out of reach; in Poly, where they stand for every octave, the nearest that is not. */
    int note(int pc) {
        int m = (octave + 1) * 12 + pc + key();
        if (poly) m += m > HIGH ? -12 : m < LOW ? 12 : 0;
        return m < LOW || m > HIGH ? -1 : m;
    }
    boolean canOctave(int by) { int o = octave + by; return !poly && o >= octaveOf(LOW) && o <= octaveOf(HIGH); }

    void octave(int by) {
        if (!canOctave(by)) return;
        if (!auto || !heard) midi = Math.max(LOW, Math.min(HIGH, midi + 12 * by));      // what sounds stays where it is
        octave += by;
        stays = last + 5000;
        aim();
    }

    /** A tap on one of the twelve notes: only this one from now on; the same tap again: all of them. */
    void pickNote(int m) {
        if (m < 0) return;
        if (!auto && midi == m) auto = true;
        else { midi = m; auto = false; leavePoly(); }
        stays = 0;
        aim();
    }

    /** The places at which Poly has tones of this name, in whatever octaves they sound, the lowest first. Answers how many. */
    int tonesOf(int pc, int[] to) {
        int n = 0;
        for (int i = 0; i < TONES; i++) if (polySide(i) != 2 && Math.floorMod(toneMidi[i] - key() - pc, 12) == 0) {
            int k = n++;
            for (; k > 0 && toneMidi[to[k - 1]] > toneMidi[i]; k--) to[k] = to[k - 1];
            to[k] = i;
        }
        return n;
    }

    void setMuted(boolean on) {
        muted = on;
        if (on) { quiet(); silence(); }
        fresh = true;
        listener.changed();
    }

    void setListening(boolean on) {
        listening = on;
        quiet();
        cents = shown = 0;
        silence();
        fresh = true;
    }

    /** After a change in the settings. */
    void refresh() { aim(); }

    void clearMarks() { marks.clear(); }

    /** Another instrument or other strings: listens for all of them again. */
    void release() { sel = Math.max(0, preset.first); auto = true; stays = 0; aim(); }

    private void quiet() {
        heard = false;
        clarity = 0;
        targetHz = goal();                                         // the last report may have aimed at a string of another instrument
        for (int k = 0; k < 4; k++) partial[k] = -1;
    }

    void aim() { settle(); listener.changed(); }

    private double goal() { return chromatic() ? Notes.hz(midi, a4(), 0) : hz(sel); }

    /** Settles the note to aim at. The target may move, the sound that is heard does not. */
    void settle() {
        double before = targetHz;
        dropStaleMarks();
        if (chromatic()) midi = Math.max(LOW, Math.min(HIGH, midi));
        else { sel = Math.max(0, Math.min(sel, preset.strings.length - 1)); midi = midi(sel); }
        alongOctave();
        targetHz = goal();
        if (heard) {
            double moved = Notes.cents(before, targetHz);
            cents += moved;
            shown += moved;
            for (int k = 0; k < 4; k++) partialCents[k] += moved;
            follow(moved);
        } else cents = 0;
        fresh = true;
    }

    /** The number on the display goes along when the target moves; it is set at once when another note sounds. */
    void follow(double by) {}
    void jump(double to) {}

    /** Marks belong to one sitting with one preset, and a mark holds the pitch its string was tuned to: it goes when either changes. */
    private void dropStaleMarks() {
        if (!seen.isEmpty() && !seen.equals(preset.id)) { marks.remove(seen); steady = 0; }
        seen = preset.id;
        Map<Integer, Double> m = marks.get(preset.id);
        if (m != null) m.entrySet().removeIf(e -> e.getValue() != hz(e.getKey()));
    }

    /** What the engine has to know. */
    String config(boolean pickup) {
        StringBuilder t = new StringBuilder();
        for (int i = 0; i < preset.strings.length; i++) t.append(i == 0 ? "" : ",").append(number(hz(i)));
        double locked = poly || !fixed() ? 0 : chromatic() ? Notes.hz(midi, a4(), 0) : hz(sel);
        return "{\"mode\":\"" + (poly ? "poly" : "mono") + "\",\"inputProfile\":\"" + (pickup ? "pickup" : "mic")
            + "\",\"noiseSuppression\":\"" + (pickup || !strong() ? "standard" : "strong") + "\",\"responseMode\":\"standard\",\"referenceHz\":" + number(a4())
            + ",\"gateDbfs\":" + gate() + ",\"lockedTargetHz\":" + number(locked) + ",\"targetsHz\":[" + t + "]}";
    }

    private static String number(double v) { return String.format(Locale.US, "%.5f", v); }

    // ---- what the engine reports ----

    void report(Frame f, double now) {
        if (!f.ok || f.muted || muted) return;                     // the last word: a report made just before the tap still speaks of sound
        if (f.poly) { polyReport(f, now); return; }
        if (f.status != Frame.TRACKED || Double.isNaN(f.hz)) {
            if (now - lastHeard > patience()) quiet();
            return;
        }
        boolean was = heard;
        double before = targetHz, gap = now - lastHeard;
        heard = true;
        lastHeard = now;
        clarity = Double.isNaN(f.clarity) ? .85 : Math.max(0, Math.min(1, f.clarity));
        for (int k = 0; k < 4; k++) {
            partial[k] = f.partial[k];
            partialCents[k] = f.partialCents[k];
            double sure = f.partialSure[k];
            partialSure[k] = Double.isNaN(sure) ? (f.partial[k] == Frame.TRACKED ? .78 : 0) : Math.max(0, Math.min(1, sure));
        }
        // A target chosen by hand is the screen's: a report made before the tap still aims at another.
        if (!fixed() && f.targetHz > 0) targetHz = f.targetHz;
        double c = !fixed() ? f.cents : Notes.cents(f.hz, targetHz);
        boolean other = !was || Math.abs(targetHz - before) > .05 || targetHz > 1150 && gap > 110 || Math.abs(c - cents) > 50;   // the last: another note on the same string
        if (other) { streak = 1; lastSequence = f.sequence; }
        else if (f.sequence != lastSequence) { lastSequence = f.sequence; streak++; }
        if (!Double.isNaN(c)) {
            cents = c;
            if (other) {
                shown = c;
                jump(c);
                for (int k = 0; k < 4; k++) partialShown[k] = partial[k] == Frame.TRACKED ? partialCents[k] : c;
            }
        }
        if (!chromatic()) {
            if (!fixed() && f.matched >= 0 && f.matched < preset.strings.length && f.matched != sel) { sel = f.matched; listener.changed(); }
            midi = midi(sel);
        } else if (!fixed()) {
            int m = noteAt(f.targetHz > 0 ? f.targetHz : f.hz);
            if (m != midi) { midi = m; listener.changed(); }
        }
    }

    /** Strings of the preset, or places for tones. */
    private int lanes() { return chromatic() ? TONES : preset.strings.length; }

    private void polyReport(Frame f, double now) {
        lastPoly = now;
        for (int i = 0; i < lanes(); i++) {
            int n = f.find(i, chromatic()), st = n < 0 ? Frame.MISSING : f.stringStatus[n];
            if (chromatic()) {
                if (st == Frame.MISSING && now - toneSeen[i] < Math.min(HOLD, toneSeen[i] - toneSince[i])) continue;
                if (st != Frame.MISSING) { if (polyStatus[i] == Frame.MISSING) toneSince[i] = now; toneSeen[i] = now; }
            }
            boolean known = measured(i);
            if (st != polyStatus[i]) fresh = true;
            polyStatus[i] = st;
            if (st == Frame.MISSING || Double.isNaN(f.stringCents[n])) continue;
            double to = f.stringCents[n];
            if (chromatic()) {
                int m = noteAt(f.stringTarget[n]);
                known &= m == toneMidi[i];                         // another note is written at once
                toneMidi[i] = m;
            } else to = Math.max(-50, Math.min(50, to));
            double from = known ? polyCents[i] : to;
            polyCents[i] = from + (to - from) * .78;
            fresh = true;
        }
    }

    private int noteAt(double hz) { return (int) Math.max(LOW, Math.min(HIGH, Math.round(69 + 12 * Math.log(hz / a4()) / Math.log(2)))); }

    /** Does the string sound, and is it known how high? */
    boolean measured(int i) { return polyStatus[i] == Frame.TRACKED || polyStatus[i] == Frame.AMBIGUOUS; }

    /** Hertz of the tone at place i; while it is not measured only about right. */
    double toneHz(int i) { return Notes.hz(toneMidi[i], a4(), polyCents[i]); }
    Notes.Name toneName(int i) { return name(toneMidi[i]); }

    /** Side a string is off in POLY: -1 too low, 1 too high, 0 in tune; 2: it does not sound, 3: it does, but how high cannot be told. */
    int polySide(int i) { return !measured(i) ? polyStatus[i] == Frame.UNMEASURED ? 3 : 2 : polyInTune[i] ? 0 : polyCents[i] < 0 ? -1 : 1; }

    /** Milliseconds a note may be missing before it counts as gone: high ones die away and come back. */
    private double patience() { return targetHz > 1150 ? streak >= 2 ? 950 : 280 : 360; }

    // ---- what moves by itself, once for every picture ----

    /** Answers whether the picture has to be drawn again. */
    boolean tick(double now) {
        double dt = Double.isNaN(last) ? 0 : Math.max(0, Math.min(.05, (now - last) / 1000)), f = dt * 60;    // the shares below were chosen at 60 pictures a second
        last = now;
        if (heard && now - lastHeard > patience()) { quiet(); fresh = true; }
        if (poly && now - lastPoly > 500) { silence(); fresh = true; lastPoly = now; }       // the reports have stopped
        int o = octave;
        alongOctave();
        if (o != octave) listener.changed();
        boolean idle = !(listening && heard), draw = fresh || !resting(idle);
        fresh = false;

        double goal = idle ? SHOWN_IDLE : Math.min(1, .56 + .44 * (clarity == 0 ? .8 : clarity));
        glow += (goal - glow) * ease(goal > glow ? .44 : .11, f);
        shown += ((idle ? 0 : cents) - shown) * ease(idle ? .18 : .72, f);
        turnStrobe(idle, dt, f);
        lock(idle, dt);
        for (int i = 0; i < lanes(); i++) {
            double a = Math.abs(polyCents[i]);
            if (!measured(i)) polyInTune[i] = false;
            else if (window() == 0) polyInTune[i] = false;
            else if (a <= window()) polyInTune[i] = true;
            else if (a > window() + polySlack()) polyInTune[i] = false;
        }
        return draw;
    }

    private boolean resting(boolean idle) {
        if (!idle || Math.abs(glow - SHOWN_IDLE) > .003 || Math.abs(shown) > .005 || Math.abs(needle) > .005 || pull > .003) return false;
        for (double g : barGlow) if (Math.abs(g - SHOWN_IDLE) > .003) return false;
        return true;
    }

    /** Part of the way to go in this picture, when it would be `share` at 60 pictures a second. */
    private static double ease(double share, double f) { return f == 1 ? share : 1 - Math.pow(1 - share, f); }

    /** About 0.22 bars a second for each cent on the first harmonic, k times that on the k-th; nearly still is still. */
    private void turnStrobe(boolean idle, double dt, double f) {
        for (int k = 0; k < 4; k++) {
            double speed, bright = SHOWN_IDLE;
            if (idle) { partialShown[k] *= Math.pow(.88, f); speed = 0; }
            else {
                boolean tracked = partial[k] == Frame.TRACKED;
                bright = partial[k] >= 0 && (tracked || partialSure[k] > .08) ? .26 + .74 * partialSure[k] : .26;
                partialShown[k] += ((tracked ? partialCents[k] : shown) - partialShown[k]) * ease(.74, f);
                speed = calm(tracked ? partialShown[k] : shown) * .22 * (k + 1);
            }
            barGlow[k] += (bright - barGlow[k]) * ease(.22, f);
            bars[k] = (bars[k] + 13.5 * Math.tanh(speed / 13.5) * dt) % 1;
        }
    }

    private static double calm(double c) { double a = Math.abs(c); return a < .09 ? 0 : a < .24 ? c * (a - .09) / .15 : c; }

    private void lock(boolean idle, double dt) {
        if (idle || Math.abs(targetHz - lockedHz) > .05) { latched = false; steady = 0; lockedHz = targetHz; }
        double off = Math.abs(shown), wide = markWindow();
        if (idle) latched = false;
        else if (off <= wide) latched = true;
        else if (off > wide + slack()) latched = false;
        inTune = latched && window() > 0;

        boolean pulls = snaps() && inTune;                     // the needle is drawn to the middle within a tenth of a second
        double way = 1 - Math.exp(-Math.max(.004, dt) / (pulls ? .036 : .042));
        needle += ((pulls || idle ? 0 : Math.max(-50, Math.min(50, shown))) - needle) * way;
        pull += ((pulls ? 1 : 0) - pull) * way;

        if (idle || !latched || sel != waits) waits = -1;
        if (chromatic() || poly || idle) return;
        Map<Integer, Double> m = marks.get(preset.id);
        if (latched) {
            steady = steadyOn == sel ? steady + dt : dt;
            steadyOn = sel;
            if (steady >= .4 && waits < 0) {                                  // held in tune for so long: done
                if (m == null) marks.put(preset.id, m = new HashMap<>());
                Double was = m.put(sel, hz(sel));
                if (was == null) listener.changed();
            }
        } else {
            steady = 0;
            if (off > wide + 1.5 && off < 150 && m != null && m.remove(sel) != null) listener.changed();     // farther off it is another sound
        }
    }
}
