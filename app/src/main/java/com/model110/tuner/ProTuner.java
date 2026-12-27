package com.model110.tuner;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Deque;
import java.util.List;

/** The display logic of Pro: any instrument, strings to add, take away and move, a reference pitch to choose, numbers to read, and a guide tone. */
final class ProTuner extends Tuner {
    static final double LOW_NOTE = 55;                             // Hz: a phone's microphone hardly hears what is below
    private static final int[] READ_EVERY = {80, 85, 110};         // ms between two numbers, for 0, 1 and 2 digits
    private static final double[] READ_STEP = {.52, .055, .008};   // cents it must have moved to be written anew

    final Catalog catalog;
    Preset base;                                                   // the tuning from the list; preset is what became of it
    private List<Preset.Str> strings = new ArrayList<>();          // the present ones in the order of the list
    private Deque<Preset.Str> goneLow = new ArrayDeque<>(), goneHigh = new ArrayDeque<>();      // taken away at that end

    double read;                                                   // cents to read
    private double readAt = -1e9;
    boolean guide;                                                 // the guide tone sounds
    double guideHz = 440;
    boolean editing, all;                                          // the pitch editor is open; and moves all strings
    int whole;                                                     // semitones all strings were moved by together
    private Runnable undo;

    ProTuner(Settings set, Listener listener, Catalog catalog) {
        super(set, listener, Catalog.CHROMATIC, false);
        this.catalog = catalog;
        midi = set.pro.note;
        wear(catalog.find(set.pro.tuning));
        boolean p = set.pro.poly;
        arrange(0);
        poly = p && preset.poly;
        keepPoly();
        settle();
    }

    private Settings.Pro my() { return set.pro; }

    // ---- what Pro decides otherwise ----

    @Override double a4() { return my().a4; }
    @Override double window() { return my().window(); }
    @Override double markWindow() { return window() > 0 ? window() : 1; }
    @Override double slack() { return Math.min(.35, .65 * markWindow()); }
    @Override double polySlack() { return Math.min(.35, .6 * window()); }
    @Override boolean showsMarks() { return my().green; }
    @Override boolean snaps() { return false; }
    @Override int lowest(int base) { return LOW - base; }
    @Override int highest(int base) { return HIGH - base; }
    @Override boolean fixed() { return !auto || editing && !all && !chromatic(); }
    @Override int gate() { return my().gate; }
    @Override boolean strong() { return my().strong; }
    @Override void keepPoly() { my().poly = poly; }
    @Override void setPoly(boolean on) { if (on) done(true); super.setPoly(on); }

    @Override Notes.Name name(int midi) { return Notes.name(midi, my().naming, my().signs, my().white); }
    @Override Notes.Name nameOf(int i) {
        String a = preset.strings[i].alias;
        return shift(i) == 0 && !a.isEmpty() ? Notes.written(a, midi(i) / 12 - 1) : name(midi(i));
    }
    @Override Notes.Name shownName() { return chromatic() ? name(midi - key()) : nameOf(sel); }
    @Override Notes.Name toneName(int i) { return name(toneMidi[i] - key()); }

    /** From the written to the sounding note of a wind instrument. */
    int key() { return chromatic() ? Settings.Pro.KEYS[my().key] : 0; }

    /** 1: a C string, 2: an F string, as harps colour them; 0 otherwise. */
    int coloured(int i) {
        if (!my().cf || shift(i) != 0) return 0;
        String a = preset.strings[i].alias;
        char c = a.isEmpty() ? ' ' : Character.toUpperCase(a.charAt(0));
        if (c != 'C' && c != 'F') c = Notes.name(midi(i), Notes.ENGLISH, my().signs, my().white).base.charAt(0);
        return c == 'C' ? 1 : c == 'F' ? 2 : 0;
    }

    boolean outside;                                                // a plugged-in device is listened to
    boolean line() { return outside && my().line; }
    @Override String config(boolean outside) { return super.config(outside && my().line); }
    /** Hundredths of a cent can only be told on a line signal. */
    int digits() { return my().digits == 2 && !line() ? 1 : my().digits; }

    // ---- choosing ----

    /** Takes a tuning from the list, as it is. */
    void open(Preset p) {
        wear(p);
        my().signs = p.signs; my().white = p.white; my().cf = p.cf;
        dropMarks();
        arrange(0);
        poly = my().poly && preset.poly;
        keepPoly();
        silence();
        release();
    }

    private void wear(Preset p) {
        base = p;
        steps.remove(p.id);
        strings = new ArrayList<>(Arrays.asList(p.strings));
        goneLow.clear(); goneHigh.clear();
        whole = 0;
        editing = false;
        undo = null;
        if (p != Catalog.FREE) my().tuning = p.id;                 // strings made up on the spot are not kept
        if (p != Catalog.FREE && p != Catalog.CHROMATIC) my().last = p.id;
    }

    void setChromatic(boolean on) {
        Preset p = catalog.find(my().last);
        open(on ? Catalog.CHROMATIC : p.strings.length > 0 ? p : catalog.find("gtr6_std"));      // the one used last may have been deleted
    }

    /** All settings as they came; the instrument and its strings stay. */
    void defaults() {
        done(true);
        guide = false;
        auto = true;                                                // the twelve notes go, and with them the way to let go of one
        set.resetPro();
        my().signs = base.signs; my().white = base.white; my().cf = base.cf;
        order(false);
    }

    /** Another key for a wind instrument: the note on the paper stays, the sounding one moves. */
    void setKey(int k) {
        if (chromatic()) midi += Settings.Pro.KEYS[k] - key();
        my().key = k;
        aim();
    }

    boolean free() { return base == Catalog.FREE; }

    /** The strings are no longer those of the list. */
    boolean altered() { return !free() && !chromatic() && (preset.id.endsWith("*") || anyStep()); }

    @Override boolean canReset() { return !chromatic() && !free() && (altered() || anyMark()); }

    @Override boolean reset() {
        boolean onlyMarks = !free() && !altered();
        unmark();
        if (free()) { steps.remove(preset.id); whole = 0; aim(); return false; }
        if (!onlyMarks) {
            boolean other = preset.id.endsWith("*"), e = editing, a = all;
            Runnable u = undo;
            int num = number();
            wear(base);
            editing = e; all = a; undo = u;
            arrange(num);
            if (other) { release(); return false; }                // the picked string may be gone
        }
        aim();
        return onlyMarks;
    }

    // ---- the strings ----

    /** Puts the strings into the order wished for. Their shifts go along; so does the string that was pointed at, by its number. */
    private void arrange(int num) {
        int n = strings.size();
        Preset.Str[] s = strings.toArray(new Preset.Str[0]);
        if (base.tines) s = Preset.kalimba(s);
        else if (my().oneFirst && !base.up) for (int i = 0; i < n / 2; i++) { Preset.Str t = s[i]; s[i] = s[n - 1 - i]; s[n - 1 - i] = t; }
        boolean same = n == base.strings.length;
        for (int i = 0; i < n && same; i++) same = strings.get(i).same(base.strings[i]);
        int[] by = new int[n];
        if (moves.length == n) for (int i = 0; i < n; i++) by[i] = moves[strings.indexOf(s[i])];
        Preset was = preset;
        steps.remove(preset.id);
        preset = base.with(same || free() ? base.id : base.id + "*", s);
        steps.put(preset.id, by);
        boolean even = n > 0;
        for (int v : by) even &= v == by[0];
        if (even) whole = by[0];
        poly = poly && preset.poly;
        keepPoly();
        all &= n > 1;
        sel = preset.first;
        for (int i = 0; i < n; i++) if (s[i].num == num) sel = i;
        boolean alike = was.id.equals(preset.id) && was.strings.length == n;
        for (int i = 0; i < n && alike; i++) alike = was.strings[i].num == s[i].num;
        if (!alike) dropMarks();
        moves = NONE;
    }

    private static final int[] NONE = {};
    private int[] moves = NONE;                                     // shifts of the strings in the order of the list, for arrange()

    private int number() { return chromatic() ? 0 : preset.strings[sel].num; }

    private void lift() {
        moves = new int[strings.size()];
        for (int i = 0; i < preset.strings.length; i++) moves[strings.indexOf(preset.strings[i])] = shift(i);
    }

    void order(boolean oneFirst) {
        int num = number();
        lift();
        my().oneFirst = oneFirst;
        arrange(num);
        aim();
    }

    boolean canAdd() { return strings.size() < Catalog.MOST; }
    boolean canRemove() { return strings.size() > 1 || free(); }

    /** The new string stands at the left end of the row. */
    boolean addsLeft() { return base.tines ? strings.size() % 2 == 1 : my().addAtOne == (base.up || my().oneFirst); }

    /** Another string, beside the first or the last one; from Chromatic: a first one with the note shown. Answers its number. */
    int add() {
        if (!canAdd()) return 0;
        if (chromatic()) {
            int note = midi;
            wear(Catalog.FREE);
            strings.set(0, new Preset.Str(1, note));
            arrange(1);
            release();
            return 1;
        }
        lift();
        boolean one = my().addAtOne, below = one == base.up;
        Deque<Preset.Str> gone = below ? goneLow : goneHigh;
        int n = strings.size(), at = one == base.up ? 0 : n;
        int[] now = new int[n];
        for (int i = 0; i < n; i++) now[i] = midi(i);
        Arrays.sort(now);
        Preset.Str s = gone.isEmpty() ? new Preset.Str(0, Catalog.next(now, base, below)) : gone.pop();
        strings.add(at, s);
        int[] m = new int[n + 1];
        for (int i = 0; i <= n; i++) m[i] = i == at ? s.num : moves[i < at ? i : i - 1];
        moves = m;
        count();
        int num = one ? 1 : n + 1;
        arrange(num);
        aim();
        return num;
    }

    /** Takes the string at that end away. The last one of one's own leads back to Chromatic. */
    boolean remove() {
        int n = strings.size();
        if (n == 0) return false;
        if (n == 1) {
            if (!free()) return false;
            midi = midi(0);
            open(Catalog.CHROMATIC);
            return true;
        }
        lift();
        boolean one = my().addAtOne, below = one == base.up;
        int at = one == base.up ? 0 : n - 1, num = number();
        Preset.Str s = strings.remove(at);
        if (!free()) (below ? goneLow : goneHigh).push(new Preset.Str(moves[at], s.midi, s.cents, s.alias));      // in place of the number: how far it was moved
        int[] m = new int[n - 1];
        for (int i = 0; i < n - 1; i++) m[i] = moves[i < at ? i : i + 1];
        moves = m;
        boolean stays = num != s.num;
        count();
        int place = sel;
        arrange(stays ? one ? num - 1 : num : 0);
        if (!stays) { sel = Math.min(place, n - 2); auto = true; }
        aim();
        return true;
    }

    /** Numbers them anew: 1 is the first or the last of the list. The shifts keep their places. */
    private void count() {
        int n = strings.size();
        for (int i = 0; i < n; i++) { Preset.Str s = strings.get(i); strings.set(i, new Preset.Str(base.up ? i + 1 : n - i, s.midi, s.cents, s.alias)); }
    }

    // ---- moving by semitones ----

    @Override boolean canStep() { return chromatic() || preset.strings.length == 1 || !auto || editing; }

    @Override int step(int by) {
        if (chromatic()) {
            if (midi + by < LOW || midi + by > HIGH) return AT_LIMIT;
            midi += by;
            auto = false;
            leavePoly();
            aim();
            return STEPPED;
        }
        if (!canStep()) return PICK_FIRST;
        leavePoly();
        if (editing && all) return stepAll(by);
        auto = false;
        if (!move(sel, by)) return AT_LIMIT;
        boolean even = true;
        for (int i = 0; i < preset.strings.length; i++) even &= shift(i) == shift(0);
        if (even) whole = shift(0);
        bake();
        aim();
        return STEPPED;
    }

    private int stepAll(int by) {
        for (int i = 0; i < preset.strings.length; i++) if (midi(i) + by < LOW || midi(i) + by > HIGH) return AT_LIMIT;
        for (int i = 0; i < preset.strings.length; i++) move(i, by);
        whole += by;
        bake();
        aim();
        return STEPPED;
    }

    /** Strings made up on the spot have no usual note to be off from: a moved one simply has another note, once the editor is closed. */
    private void bake() {
        if (!free() || editing) return;
        for (int i = 0; i < preset.strings.length; i++) { int k = strings.indexOf(preset.strings[i]); strings.set(k, new Preset.Str(strings.get(k).num, midi(i), strings.get(k).cents, "")); }
        whole = 0;
        moves = NONE;
        arrange(number());
    }

    /** How far the string, or all of them, may still go. */
    int room(boolean up) {
        int r = HIGH;
        for (int i = 0; i < preset.strings.length; i++) if (all || i == sel) r = Math.min(r, up ? HIGH - midi(i) : midi(i) - LOW);
        return r;
    }

    void edit() {
        if (chromatic()) return;
        List<Preset.Str> s = new ArrayList<>(strings);
        Deque<Preset.Str> l = new ArrayDeque<>(goneLow), h = new ArrayDeque<>(goneHigh);
        lift();
        int[] m = moves;
        moves = NONE;
        int num = number(), w = whole;
        boolean was = auto, p = poly;
        undo = () -> { strings = s; goneLow = l; goneHigh = h; moves = m; whole = w; arrange(num); auto = was; poly = p && preset.poly; silence(); keepPoly(); };
        editing = true;
        all = false;
        leavePoly();
        refresh();
    }

    /** Closes the pitch editor. */
    void done(boolean keep) {
        if (!editing) return;
        Runnable u = undo;
        editing = false;
        undo = null;
        if (!keep) { u.run(); aim(); } else { bake(); refresh(); }
    }

    void editAll(boolean v) { all = v && preset.strings.length > 1; refresh(); }

    /** In the editor a tap only points at a string; it never lets go of it. */
    @Override void pick(int i) {
        if (!editing) { super.pick(i); return; }
        sel = i;
        all = false;
        auto = false;
        aim();
    }

    // ---- Chromatic ----

    /** Octave of the note as it is written. */
    int octave() { return Math.floorDiv(midi - key(), 12) - 1; }
    /** The sounding note number pc of this octave, or -1 where it is out of reach. */
    int note(int pc) { int m = (octave() + 1) * 12 + pc + key(); return m < LOW || m > HIGH ? -1 : m; }
    boolean canOctave(int by) { int o = octave() + by; return o >= Math.floorDiv(LOW - key(), 12) - 1 && o <= Math.floorDiv(HIGH - key(), 12) - 1; }

    void octave(int by) {
        if (!canOctave(by)) return;
        midi = Math.max(LOW, Math.min(HIGH, midi + 12 * by));
        aim();
    }

    /** A tap on one of the twelve notes: only this one from now on; the same tap again: all of them. */
    void pickNote(int m) {
        if (!auto && midi == m) auto = true;
        else { midi = m; auto = false; leavePoly(); }
        aim();
    }

    void twelve(boolean on) { my().twelve = on; if (!on) auto = true; refresh(); }

    // ---- reference and guide tone ----

    void setA4(double v) {
        double was = my().a4;
        my().a4 = Math.round(Math.max(390, Math.min(490, v)) * 10) / 10.;
        sameTone = guideHz * my().a4 / was;
        aim();
    }

    private double sameTone;                                        // the guide tone keeps its note when the reference moves

    void setGuide(boolean on) {
        if (on && chromatic()) my().twelve = true;
        guide = on;
        guideHz = targetHz;
    }

    @Override void settle() {
        super.settle();
        if (catalog == null) return;                                // still being made
        if (chromatic()) my().note = midi;
        guideHz = sameTone > 0 ? sameTone : targetHz;
        sameTone = 0;
    }

    /** After a change in the settings: the guide tone stays, whatever sounds. */
    @Override void refresh() { sameTone = guideHz; super.refresh(); }

    // ---- numbers to read ----

    /** The frequency that goes with the cents on the display. */
    double readHz() { return targetHz * Math.pow(2, read / 1200); }

    @Override void follow(double by) { read += by; }
    @Override void jump(double to) { read = to; jumped = true; }
    private boolean jumped;                                        // the first number of a note stays as long as any other

    void setDigits(int d) { my().digits = d; if (heard) read = shown; }

    @Override boolean tick(double now) {
        boolean draw = super.tick(now);
        if (jumped) { readAt = now; jumped = false; }
        if (heard && now - readAt >= READ_EVERY[digits()]) {
            double least = READ_STEP[digits()];
            if (Math.abs(shown) < least) read = 0; else if (Math.abs(shown - read) >= least) read = shown;
            readAt = now;
        }
        return draw;
    }

    /** How far off, as written: with a sign, and 0 without one. */
    String cents(double c) {
        double v = Math.abs(c) < .5 * Math.pow(10, -digits()) ? 0 : c;
        return (v > 0 ? "+" : v < 0 ? "−" : "") + String.format(java.util.Locale.ROOT, "%." + digits() + "f", Math.abs(v));
    }
}
