package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;

import java.util.ArrayList;
import java.util.List;

/** Basic: the picture with the keys on it. Built anew when theme, look, language or instrument change; moved when the window does. */
final class BasicScreen extends Screen {
    static final int[] INSTRUMENTS = {R.string.guitar, R.string.electric, R.string.bass, R.string.ukulele, R.string.kalimba, R.string.chromatic};
    static final int[] PICTURES = {R.drawable.ic_guitar, R.drawable.ic_electric, R.drawable.ic_bass, R.drawable.ic_ukulele, R.drawable.ic_kalimba, R.drawable.ic_chromatic};

    private final Preset built;                                // the instrument this screen shows
    private final Stage stage;
    private final Trays trays;
    private final Key mono, poly, only, tile, down, up, kind, gear, reset;
    private Key octDown, oct, octUp;                           // on the keyboard of Chromatic
    private final List<StringKey> strings = new ArrayList<>();
    private Place place;

    BasicScreen(Context tr, Tuner tuner, Theme theme, Host host) {
        super(tr, tuner, theme, host, false, tuner.set.look != Settings.SMART);
        built = tuner.preset;
        stage = new Stage(tr, tuner);
        stage.flat = tr.getString(R.string.flat); stage.sharp = tr.getString(R.string.sharp); stage.good = tr.getString(R.string.in_tune);
        stage.ready = tr.getString(R.string.ready); stage.hint = tr.getString(tuner.chromatic() ? R.string.tones_hint : low() ? R.string.bass_hint : R.string.poly_hint); stage.paused = tr.getString(R.string.muted); stage.pausedHint = tr.getString(R.string.muted_hint);
        int which = which();
        stage.toolName = tr.getString(INSTRUMENTS[which]);
        addView(stage);
        stage.setOnTouchListener((v, e) -> {                   // a lane of the poly graph picks its string; a tap beside all keys lets go of the string held by hand
            int lane = stage.laneAt(e.getX(), e.getY());
            if (lane < 0 && (!tuner.picked() || missed(e))) return false;
            if (e.getActionMasked() != MotionEvent.ACTION_UP || lane < 0 && e.getEventTime() - e.getDownTime() > ViewConfiguration.getLongPressTimeout()) return true;      // nor does a hand that rests there
            host.click(lane >= 0);
            if (lane < 0) tuner.letGo(); else tuner.pick(lane);
            host.changedSettings();
            return true;
        });
        addView(trays = new Trays(tr));

        addTop();

        boolean clip = set.look != Settings.SMART, wood = !clip && tuner.preset.id.equals(Preset.KALIMBA);
        int top = clip ? Key.PLASTIC : Key.ON_SCENE, low = clip ? Key.PLASTIC : wood ? Key.ON_WOOD : Key.ON_SCENE;
        boolean both = tuner.preset.poly;
        mono = both ? add(new Key(tr).look(theme, top, Key.WEAK, 12, 5, 5, 12).words(tr.getString(R.string.mono), 14, Pen.MEDIUM).icon(Shapes.WAVE, 18).pad(0, 7).radio().does(null, () -> mode(false))) : null;
        poly = both ? add(new Key(tr).look(theme, top, Key.WEAK, 5, 12, 12, 5).words(tr.getString(R.string.poly), 14, Pen.MEDIUM).icon(Shapes.BARS, 17).pad(0, 7).radio().does(null, () -> mode(true))) : null;
        only = both ? null : add(new Key(tr).look(theme, top, Key.WEAK, 12).words(tr.getString(R.string.mono_only), 13.5f, Pen.MEDIUM));
        if (only != null) { only.setClickable(false); only.setFocusable(false); }

        boolean steps = !tuner.chromatic();
        tile = add(new Key(tr).look(theme, low, Key.MAIN, 14).stacked().toggles().does(tr.getString(R.string.mute), this::mute));
        down = steps ? add(new Key(tr).look(theme, low, Key.WEAK, 5, 5, 5, 14).sign(-1).does(tr.getString(R.string.semitone_down), () -> step(-1))) : null;
        up = steps ? add(new Key(tr).look(theme, low, Key.WEAK, 5, 5, 14, 5).sign(1).does(tr.getString(R.string.semitone_up), () -> step(1))) : null;
        kind = add(new Key(tr).look(theme, low, Key.MAIN, 14).stacked().words(tr.getString(INSTRUMENTS[which]), 12.5f, Pen.MEDIUM).picture(tr.getDrawable(PICTURES[which]).mutate(), 27));
        kind.does(tr.getString(R.string.choose_instrument, tr.getString(INSTRUMENTS[which])), () -> { host.click(false); host.pickInstrument(kind); });
        gear = add(new Key(tr).look(theme, low, Key.MAIN, 14).icon(Shapes.GEAR, 21.5f).does(tr.getString(R.string.settings), () -> { host.click(false); host.openSettings(0); }));
        reset = add(new Key(tr).look(theme, low, Key.MAIN, 11).icon(Shapes.RESET, 16).does(tr.getString(R.string.put_back_long), this::putBack));

        for (int i = 0; i < tuner.preset.strings.length; i++) { StringKey k = key(i); strings.add(k); addView(k); }
        if (tuner.chromatic()) keyboard();
        update();
    }

    private void keyboard() {
        for (int i = 0; i < 12; i++) strings.add(noteKey(i));
        for (StringKey k : strings) if (!Notes.black(k.i)) addView(k);
        for (StringKey k : strings) if (Notes.black(k.i)) addView(k);      // these lie upon the others
        oct = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 3).quiet());      // the plates of these three are in the drawing
        oct.setClickable(false);
        oct.setFocusable(false);
        octDown = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 9, 3, 3, 9).quiet().icon(Shapes.MINUS, 19).does(tr.getString(R.string.octave_down), () -> octave(-1)));
        octUp = add(new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 3, 9, 9, 3).quiet().icon(Shapes.PLUS, 19).does(tr.getString(R.string.octave_up), () -> octave(1)));
    }

    private int which() { for (int i = 0; i < Preset.BASIC.length; i++) if (Preset.BASIC[i] == tuner.preset) return i; return 0; }

    // ---- what the keys do ----

    /** Two millimetres beside a key the finger meant the key, not the picture under it. */
    private boolean missed(MotionEvent e) {
        float x = e.getX(), y = e.getY(), m = 12 * dp;
        for (int i = 0; i < getChildCount(); i++) { View k = getChildAt(i); if (k instanceof Key && k.getVisibility() == VISIBLE && k.getWidth() > 0 && x > k.getLeft() - m && x < k.getRight() + m && y > k.getTop() - m && y < k.getBottom() + m) return true; }
        return false;
    }

    private void mode(boolean on) { if (tuner.poly == on) return; host.click(false); tuner.setPoly(on); host.changedSettings(); if (on && low()) host.say(R.string.bass_hint); }

    /** The low strings of a bass are too close to each other to be told apart well when all sound at once. */
    private boolean low() { return tuner.preset.id.equals(Preset.BASS); }

    private void mute() { if (trouble != 0) { host.click(false); host.askMic(); return; } boolean m = !tuner.muted; host.clunk(m); tuner.setMuted(m); host.changedSettings(); }

    private void step(int by) {
        host.click(by > 0);
        int r = tuner.step(by);
        if (r == Tuner.PICK_FIRST) host.say(R.string.say_pick_first);
        else if (r == Tuner.AT_LIMIT) host.say(R.string.say_limit);
        else host.changedSettings();
    }

    @Override int toneAt(int pc, float x, float y) { return stage.toneAt(pc, y); }

    private void putBack() { host.click(true); host.say(tuner.reset() ? R.string.say_marks_cleared : R.string.say_strings_back); host.changedSettings(); }

    // ---- what they show ----

    @Override void update() {
        if (tuner.preset != built) return;                     // another instrument was chosen, its screen is about to replace this one
        if (mono != null) { mono.on(!tuner.poly); poly.on(tuner.poly); }
        tile.on(tuner.muted);
        tile.words(tr.getString(trouble == NO_LEAVE ? R.string.allow_mic : trouble == NO_START ? R.string.try_again : tuner.muted ? R.string.muted : R.string.tuning), 12.5f, Pen.MEDIUM).icon(tuner.muted ? Shapes.FORK_OFF : Shapes.FORK, tuner.chromatic() ? 32 : 23.5f);
        if (down != null) { boolean can = tuner.canStep(); down.dim(!can); up.dim(!can); }
        reset.setVisibility(tuner.canReset() ? VISIBLE : GONE);
        for (StringKey k : strings) k.describe();
        if (oct != null) octaves(octDown, oct, octUp, 13.5f);
        lamp();
        stage.invalidate();
    }

    /** What keeps the app from listening, 0 for nothing. The key for tuning then helps out of it. */
    @Override void trouble(int v) {
        if (trouble == v) return;
        stage.notice = v == 0 ? "" : tr.getString(v == NO_LEAVE ? R.string.need_mic : R.string.no_input);
        tile.setContentDescription(tr.getString(v == NO_LEAVE ? R.string.allow_mic : v == NO_START ? R.string.try_again : R.string.mute));
        super.trouble(v);
    }

    @Override void draw() { if (tuner.preset != built) return; lamp(); stage.invalidate(); tellSoon(); }
    @Override String words() { return stage.words(); }
    @Override View picture() { return stage; }

    private void lamp() {
        if (tuner.muted) { tile.lamp(theme.onInk, true); return; }
        boolean live = tuner.listening && tuner.heard && !tuner.poly;
        tile.lamp(!live ? theme.ink : theme.light ? theme.toneKey(tuner.inTune ? 0 : tuner.shown < 0 ? -1 : 1)[0] : theme.tone(tuner.inTune ? 0 : tuner.shown < 0 ? -1 : 1), !tuner.listening);
    }

    // ---- where they stand ----

    @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
        int fw = r - l, fh = b - t;
        if (fw == 0 || fh == 0) return;
        float w = (fw - bars[0] - bars[2]) / dp, h = (fh - bars[1] - bars[3]) / dp;
        Tool tool = Tool.of(tuner.preset, set.look, theme.light);
        place = Place.basic(w, h, set.look != Settings.SMART, tool, mono == null ? 112 : 188);
        float u = place.u;
        row(place.barLeft, place.barRight, place.barTop, u, place.wide);
        for (int i = 0; i < getChildCount(); i++) if (getChildAt(i) instanceof Key) ((Key) getChildAt(i)).zoom(u);

        if (place.tool == null && tuner.picked()) post(tuner::letGo);              // no room for the instrument: nothing there shows which string is held

        stage.layout(0, 0, fw, fh);
        stage.show(theme, place, bars[0] / dp, bars[1] / dp);
        trays.layout(0, 0, fw, fh);
        trays.invalidate();                                    // it draws by the keys' places, not by its own size
        if (set.look == Settings.SMART && tool.kalimba) for (Key k : new Key[] {tile, down, up, kind, gear, reset}) k.ground(place.tool == null ? Key.ON_SCENE : place.wide || place.tile.l < place.tool.x(14) ? Key.ON_EDGE : Key.ON_WOOD);
        halves(place.tier, basic, pro, 8, u);
        if (mono != null) halves(place.voices, mono, poly, 7, u); else at(only, place.voices.l, place.voices.t, place.voices.r, place.voices.b);
        if (oct != null) { onBoard(oct, place.oct, 0); onBoard(octDown, place.octDown, 44); onBoard(octUp, place.octUp, 44); }
        boolean half = place.shared && reset.getVisibility() == VISIBLE;
        at(tile, half ? new Place.Box(place.tile.l, place.tile.t, place.reset.l - Place.GAP * u - place.tile.l, place.tile.h()) : place.tile); at(down, place.down); at(up, place.up); at(kind, place.kind); at(gear, place.gear);
        Place.Box b0 = place.reset;
        if (b0 == null) at(reset, null);
        else {                                                                      // a low key can be hit above and below it, too
            float more = Math.max(0, 44 - b0.h()) / 2;
            reset.pad(0, more / u);
            at(reset, b0.l, b0.t - more, b0.r, b0.b + more);
        }
        if (place.tiny) { tile.round(14); kind.round(14, 5, 5, 14); gear.round(5, 14, 14, 5); }       // in one row
        else { if (up != null) tile.round(14, half ? 5 : 14, 5, 5); kind.round(14, 14, 5, 5); gear.round(5, 5, 14, 14); }
        if (place.shared) reset.round(5, 14, 5, 5); else reset.round(11);
        gear.words(place.gear.w() > 80 * u ? tr.getString(R.string.settings) : "", 13, Pen.MEDIUM);
        boolean below = place.resetWord == Place.BELOW;
        reset.stacked(below).words(place.resetWord == Place.ICON ? "" : tr.getString(R.string.put_back), below ? 11.5f : 13, Pen.MEDIUM);
        for (int i = 0; i < strings.size(); i++) {
            float[] k = stage.keyAt(i);
            if (k == null) { at(strings.get(i), null); continue; }
            if (!tool.kalimba && !tool.board) roomForAFinger(i, k);
            at(strings.get(i), k[0] - k[2] / 2, k[1] - k[3] / 2, k[0] + k[2] / 2, k[1] + k[3] / 2);
        }
    }

    /** On the keyboard keys are as large as what is drawn there. @param least so large in dp is what can be hit */
    private void onBoard(Key k, Place.Box b, float least) {
        if (b == null) { at(k, null); return; }
        float x = Math.max(0, least - b.w()) / 2, y = Math.max(0, least - b.h()) / 2, s = place.tool.s;
        k.zoom(s);
        k.pad(x / s, y / s);
        at(k, b.l - x, b.t - y, b.r + x, b.b + y);
    }

    /** Small pegs can be hit on 44 dp all the same, as far as the next peg and the keys below leave that room. */
    private void roomForAFinger(int i, float[] k) {
        float next = 44, side = 1.3f * k[2];
        for (int j = 0; j < strings.size(); j++) { float[] o = stage.keyAt(j); if (j != i && Math.abs(o[0] - k[0]) < side) next = Math.min(next, Math.abs(o[1] - k[1])); }
        k[2] = Math.max(k[2], 44);
        k[3] = Math.max(k[3], next);
        for (Place.Box b : new Place.Box[] {place.tile, place.kind, place.reset}) if (b != null && b.t > k[1] && b.l < k[0] + k[2] / 2 && b.r > k[0] - k[2] / 2) k[3] = Math.min(k[3], 2 * (b.t - k[1]));
    }

    @Override boolean wide() { return place != null && place.wide; }

    /** The wells that plastic keys sit in. */
    private final class Trays extends View {
        private final Pen pen = new Pen();
        Trays(Context c) { super(c); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }

        @Override protected void onDraw(Canvas c) {
            if (set.look == Settings.SMART || place == null) return;
            c.scale(dp, dp);
            c.translate(bars[0] / dp, bars[1] / dp);
            tray(c, place.tier, place.tier, 17);
            tray(c, place.voices, place.voices, 15);
            tray(c, place.tile, place.up == null ? place.tile : place.up, 17);
            tray(c, place.kind, place.gear, 17);
        }

        private void tray(Canvas c, Place.Box a, Place.Box b, float r) {
            float m = 3 * place.u;
            r *= place.u;
            RectF q = new RectF(Math.min(a.l, b.l) - m, a.t - m, Math.max(a.r, b.r) + m, b.b + m);
            q.offset(0, 1);
            c.drawPath(Shapes.box(q, r), pen.fill(theme.trayRim));
            q.offset(0, -1);
            Paint p = pen.fill(0xFF000000);
            p.setShader(Pen.down(q.top, q.bottom, theme.tray));
            c.drawPath(Shapes.box(q, r), p);
            p.setShader(null);
        }
    }

    private StringKey key(int i) {
        return new StringKey(tr, i) {
            @Override void tap() { tuner.pick(i); }
            @Override boolean picked() { return tuner.picked() && !tuner.poly && tuner.sel == i; }
            @Override String name() { return tr.getString(tuner.preset.id.equals(Preset.KALIMBA) ? R.string.key_n : R.string.string_n, tuner.preset.strings[i].num, tuner.name(tuner.midi(i)).full()) + moved(i) + (tuner.marked(i) ? ", " + stage.good : ""); }
        };
    }
}
