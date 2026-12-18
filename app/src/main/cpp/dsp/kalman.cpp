#include "dsp/kalman.hpp"

namespace model110::detail {

void KalmanOneEuroTracker::reset() noexcept {
    initialized = false;
    x = 0.0;
    p = 2.2;
    vel = 0.0;
    dirDrift = 0.0;
    envPeak = 0.0;
    peakAmp = 0.0;
    cleanMeas = 0.0;
    trail_.fill(0.0);
    trailHead_ = 0;
    trailCount_ = 0;
    hops = 0;
}

void KalmanOneEuroTracker::seed(double initCents, double initAmp, double initVar) noexcept {
    initialized = true;
    x = initCents;
    p = initVar;
    vel = 0.0;
    dirDrift = 0.0;
    cleanMeas = initCents;
    const double a = std::max(1e-7, initAmp);
    envPeak = a;
    peakAmp = a;
    trail_.fill(initCents);
    trailHead_ = 1;
    trailCount_ = 1;
    hops = 1;
}

void KalmanOneEuroTracker::shiftReference(double offset) noexcept {
    if (!initialized) return;
    x += offset;
    cleanMeas += offset;
    for (double& c : trail_) c += offset;
}

double KalmanOneEuroTracker::step(double measCents,
            double amp,
            double gammaSnr01,
            double dt,
            InputProfile profile,
            double fcMinHz,
            double betaSpeed,
            double extPegSlew01) noexcept {
    if (!initialized) {
        seed(measCents, amp);
        return x;
    }
    if (hops < 10000) ++hops;
    const double safeDt = std::clamp(dt, 0.004, 0.100);
    const double cleanAmp = std::max(1e-8, amp);
    const double snrQ = std::clamp(gammaSnr01, 0.015, 1.0);
    if (hops <= 10 && cleanAmp < peakAmp && snrQ >= 0.62) {
        // Re-anchor high-SNR initial pick-attack burst onto steady post-attack tonal carrier envelope
        peakAmp = 0.80 * peakAmp + 0.20 * cleanAmp;
        envPeak = 0.75 * envPeak + 0.25 * cleanAmp;
    } else {
        peakAmp = std::max(peakAmp, cleanAmp);
        if (cleanAmp >= envPeak) {
            envPeak = cleanAmp;
        } else {
            envPeak *= std::exp(-safeDt / 2.20);
        }
    }
    const double envRatio = std::clamp(cleanAmp / std::max(1e-8, envPeak), 0.04, 1.0);
    const double lifeRatio = std::clamp(cleanAmp / std::max(1e-8, peakAmp), 0.02, 1.0);

    const bool isMic = (profile == InputProfile::mic);
    const double rBase = isMic ? 0.52 : 0.10;
    const double slew01 = std::clamp(extPegSlew01, 0.0, 1.0);

    // 1. Inverse Carrier-to-Noise Power Variance R_k:
    // Keeps 100% of battle-tested stationary beat-node & decay-tail damping when peg is untouched (slew01 == 0),
    // while releasing decay/beat brakes proportionally when multi-harmonic coherent peg slew (slew01 > 0) is active!
    const double effSnrQ = std::max(snrQ, 0.80 * slew01);
    const double snrVarScale = 1.0 / (effSnrQ * effSnrQ);
    const bool attackSettling = (hops <= 26 && fcMinHz >= 0.75 && snrQ >= 0.62);
    const double rawBeatScale = (envRatio < 0.78)
        ? std::pow(0.78 / std::max(0.06, envRatio), 3.4)
        : 1.0;
    const double rawTailScale = (lifeRatio < 0.28)
        ? std::pow(0.28 / std::max(0.025, lifeRatio), 2.4)
        : 1.0;
    double beatNodeScale = attackSettling ? std::min(rawBeatScale, 1.6) : rawBeatScale;
    double tailDecayScale = attackSettling ? 1.0 : rawTailScale;
    if (slew01 > 0.0) {
        const double keepExp = std::clamp(1.0 - slew01, 0.0, 1.0);
        beatNodeScale = std::pow(std::max(1.0, beatNodeScale), keepExp);
        tailDecayScale = std::pow(std::max(1.0, tailDecayScale), keepExp);
    }
    const double R = std::clamp(rBase * snrVarScale * beatNodeScale * tailDecayScale, 0.02, 20000.0);
    const double wTrust = std::clamp((1.15 * rBase) / (rBase + 0.60 * R), 0.0005, 1.0);

    // 2. Smooth Huber soft-saturation clips isolated beating-node phase dipoles
    const double rawInnov = measCents - x;
    const double huberDelta = 1.20 + (18.0 + 10.0 * slew01) * wTrust;
    const double effInnov = rawInnov / std::sqrt(1.0 + (rawInnov / huberDelta) * (rawInnov / huberDelta));

    // 3. Critically-Damped Continuous Hydraulic Slew Law
    const double cleanAlpha = std::clamp((0.52 + 0.34 * slew01) * wTrust, 0.0003, 0.88);
    cleanMeas += cleanAlpha * ((x + effInnov) - cleanMeas);
    trail_[trailHead_] = cleanMeas;
    trailHead_ = (trailHead_ + 1) % kTrailLen;
    if (trailCount_ < kTrailLen) ++trailCount_;

    double straightness = 0.0;
    double netMove = 0.0;
    if (trailCount_ >= 4) {
        const std::size_t span = std::min<std::size_t>(trailCount_, 8);
        const double newest = trail_[(trailHead_ + kTrailLen - 1) % kTrailLen];
        const double oldest = trail_[(trailHead_ + kTrailLen - span) % kTrailLen];
        netMove = newest - oldest;
        double pathLen = 1e-6;
        for (std::size_t i = 1; i < span; ++i) {
            const double p0 = trail_[(trailHead_ + kTrailLen - span + i - 1) % kTrailLen];
            const double p1 = trail_[(trailHead_ + kTrailLen - span + i) % kTrailLen];
            pathLen += std::abs(p1 - p0);
        }
        straightness = std::clamp(std::abs(netMove) / pathLen, 0.0, 1.0);
    }

    double instVel = 0.0;
    if (trailCount_ >= 3) {
        const double prev2 = trail_[(trailHead_ + kTrailLen - 3) % kTrailLen];
        instVel = std::clamp((cleanMeas - prev2) / (2.0 * safeDt), -260.0, 260.0);
    }
    const double alphaVel = (1.0 - std::exp(-tau * 2.40 * safeDt)) * wTrust;
    vel += alphaVel * (instVel - vel);

    const double alphaDrift = (1.0 - std::exp(-safeDt / 0.68)) * (wTrust * wTrust);
    dirDrift += alphaDrift * (effInnov - dirDrift);

    const double dirAlign = (vel * effInnov > 0.0 && netMove * effInnov >= 0.0)
        ? (straightness * straightness)
        : 0.0;
    const double coherentSpeed = dirAlign * std::abs(vel);

    const double d = (dirDrift * effInnov > 0.0) ? std::abs(dirDrift) : 0.0;
    const double d0Sq = isMic ? (0.44 * 0.44) : (0.20 * 0.20);
    const double microRestore = 4.5 * (d * d * d) / (d0Sq + d * d);

    const double vEff = (1.30 * coherentSpeed + microRestore) * wTrust;
    const double pegBoostFc = (slew01 > 0.08)
        ? (slew01 * std::clamp(2.85 + 0.85 * std::abs(effInnov), 2.85, 9.60))
        : 0.0;
    const double fc = std::clamp(fcMinHz + betaSpeed * std::pow(vEff, 1.48) + pegBoostFc, fcMinHz, 12.5);
    const double alpha1E = std::clamp(1.0 - std::exp(-tau * fc * safeDt), 0.0008, 0.86);
    const double Q = rBase * (alpha1E * alpha1E) / std::max(1e-4, 1.0 - alpha1E);

    const double pPrior = p + Q;
    const double K = pPrior / (pPrior + R);
    x += K * effInnov;
    p = (1.0 - K) * pPrior;
    return x;
}

}  // namespace model110::detail
