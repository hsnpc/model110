package com.model110.tuner;

/** Poly without an instrument: the tones that sound stand side by side, from low to high. When one joins in or ends, the others glide aside. */
final class Tones {
    private static final double SAME = 1.012;                     // about 20 cents: two tones nearer than that keep their order, however their pitch wavers
    final int[] place = new int[Tuner.TONES];                     // the tuner's places of those that sound, the lowest first
    int count;
    private final float[] x = new float[Tuner.TONES];
    private final boolean[] there = new boolean[Tuner.TONES];     // stood there in the picture before

    /** For every picture: which ones sound, and where they stand now. @param most room for one when they are few; answers the room for one */
    float put(Tuner t, float middle, float width, float most) {
        count = 0;
        for (int i = 0; i < Tuner.TONES; i++) {
            if (t.muted || !t.listening || t.polySide(i) == 2) { there[i] = false; continue; }
            int k = count++;
            for (; k > 0 && above(t, place[k - 1], i); k--) place[k] = place[k - 1];
            place[k] = i;
        }
        float step = Math.min(most, width / Math.max(1, count));
        for (int k = 0; k < count; k++) {
            int i = place[k];
            float to = middle + step * (k - (count - 1) / 2f);
            x[i] = there[i] ? x[i] + (to - x[i]) * .22f : to;
            there[i] = true;
        }
        return step;
    }

    float x(int i) { return x[i]; }

    private boolean above(Tuner t, int a, int b) {
        double r = t.toneHz(a) / t.toneHz(b);
        return there[a] && there[b] && r < SAME && r > 1 / SAME ? x[a] > x[b] : r > 1;
    }
}
