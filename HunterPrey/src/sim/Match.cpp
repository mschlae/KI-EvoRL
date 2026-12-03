#include "sim/Match.h"

#include <algorithm>
#include <cmath>

namespace hp {

MatchResult evaluateMatch(const World& w) {
    const Config& c = w.config();
    const FitnessConfig& f = c.fitness;
    MatchResult r;
    r.outcome = w.outcome();
    r.duration = w.time();
    const float T = c.world.timeLimit;
    const float speedFrac = clamp01(1.0f - r.duration / T);

    const int P = w.teamSize(Team::Prey);
    const int first = w.firstIndex(Team::Prey);
    r.preyTotal = P;

    float bestProgress = 0.0f, sumProgress = 0.0f, sumAlive = 0.0f;
    int survivors = 0;   // auf dem Feld oder gerettet
    for (int i = 0; i < P; ++i) {
        const Agent& a = w.agents()[static_cast<size_t>(first + i)];
        float progress = a.startGoalDist > 1.0f
            ? clamp01((a.startGoalDist - a.minGoalDist) / a.startGoalDist) : 1.0f;
        if (a.rescued) progress = 1.0f;
        bestProgress = std::max(bestProgress, progress);
        sumProgress += progress;
        // Gerettete zaehlen als bis zum Ende ueberlebt
        const float aliveTime = a.deathTime < 0.0f ? r.duration : a.deathTime;
        sumAlive += clamp01(aliveTime / T);
        if (a.deathTime < 0.0f) ++survivors;
    }
    r.preyCaught = w.caughtCount();
    r.preyRescued = w.rescuedCount();
    r.preyFoundGoal = w.knowledge(Team::Prey).goalKnown;

    const float survival = static_cast<float>(survivors) / static_cast<float>(P);
    const float avgProgress = sumProgress / static_cast<float>(P);
    const float avgAlive = sumAlive / static_cast<float>(P);
    const float rescuedFrac = static_cast<float>(r.preyRescued) / static_cast<float>(P);
    const float caughtFrac = static_cast<float>(r.preyCaught) / static_cast<float>(P);

    // Gejagte: retten (jeder zaehlt), ueberleben, dem Ziel naeherkommen, gewinnen (schnell)
    // Hilfsbelohnungen (ueberleben, Annaeherung, Zeit) werden mit f.shaping skaliert und im Training
    // ausgeblendet (v10): Sieg und Rettungen zaehlen immer voll. Das verhindert, dass die Evolution
    // Zwischenziele "abmelkt", statt das eigentliche Ziel zu erreichen.
    const float sh = f.shaping;
    // (Bei sh == 1 exakt die alte Rechenreihenfolge, damit aeltere Laeufe bit-genau reproduzierbar bleiben.)
    float pf = sh == 1.0f
        ? rescuedFrac * f.preyRescue + survival * f.preySurvive + bestProgress * f.preyProgress * 0.5f
              + avgProgress * f.preyProgress + avgAlive * f.preyTime
        : rescuedFrac * f.preyRescue
              + sh * (survival * f.preySurvive + bestProgress * f.preyProgress * 0.5f + avgProgress * f.preyProgress
                      + avgAlive * f.preyTime);
    if (r.outcome == Outcome::PreyReachedGoal) pf += f.win + speedFrac * f.speedBonus;

    // Jaeger: fressen, Rettungen verhindern, an der Beute dranbleiben, gewinnen (schnell)
    float hf = sh == 1.0f
        ? caughtFrac * f.hunterCatch + (1.0f - avgProgress) * f.hunterDefend + w.hunterClosenessAvg() * f.hunterChase
        : caughtFrac * f.hunterCatch + sh * ((1.0f - avgProgress) * f.hunterDefend + w.hunterClosenessAvg() * f.hunterChase);
    if (r.outcome == Outcome::HuntersCaughtAll || r.outcome == Outcome::HuntersTooFewRescued)
        hf += f.win + speedFrac * f.speedBonus;
    else if (r.outcome == Outcome::HuntersTimeout)
        hf += f.win * f.timeoutWinFactor;

    r.hunterFitness = hf;
    r.preyFitness = pf;
    return r;
}

namespace {
void recordFrame(const World& w, Replay& rep) {
    const auto& agents = w.agents();
    for (size_t i = 0; i < agents.size(); ++i) {
        const Agent& a = agents[i];
        rep.frames.push_back(a.pos.x);
        rep.frames.push_back(a.pos.y);
        rep.frames.push_back(a.heading);
        rep.frames.push_back(a.alive ? 1.0f : (a.rescued ? 2.0f : 0.0f));
        rep.frames.push_back(a.alive && w.isSpotted(static_cast<int>(i)) ? 1.0f : 0.0f);
    }
}
} // namespace

MatchResult runMatch(const Config& cfg, const Brain& hunter, const Brain& prey,
                     uint64_t seed, Replay* rep, int recordEvery) {
    World w(cfg);
    w.reset(seed);
    recordEvery = std::max(1, recordEvery);

    if (rep) {
        rep->width = cfg.world.width;
        rep->height = cfg.world.height;
        rep->obstacles = w.obstacles();
        rep->goal = w.goal();
        rep->goalRadius = w.goalRadius();
        rep->hunters = cfg.hunter.count;
        rep->prey = cfg.prey.count;
        rep->hunterRadius = cfg.hunter.radius;
        rep->preyRadius = cfg.prey.radius;
        rep->hunterFov = cfg.hunter.fovDeg;
        rep->preyFov = cfg.prey.fovDeg;
        rep->frameDt = cfg.dt() * static_cast<float>(recordEvery);
        rep->frames.clear();
        recordFrame(w, *rep);
    }

    bool lastRecorded = true;
    while (!w.finished()) {
        w.step(hunter, prey);
        lastRecorded = false;
        if (rep && w.stepCount() % recordEvery == 0) {
            recordFrame(w, *rep);
            lastRecorded = true;
        }
    }

    MatchResult r = evaluateMatch(w);
    if (rep) {
        if (!lastRecorded) recordFrame(w, *rep);
        rep->outcome = r.outcome;
        rep->duration = r.duration;
        rep->preyGoalFoundTime = w.knowledge(Team::Prey).goalFoundTime;
        rep->preyCaught = r.preyCaught;
        rep->preyRescued = r.preyRescued;
        rep->winThreshold = w.winThreshold();
    }
    return r;
}

Config variedConfig(const Config& base, uint64_t seed) {
    Config c = base;
    const VariationConfig& v = base.variation;
    Rng r(hashCombine(seed, 0x7A71A7ull));
    auto vary = [&](float x, float amount) { return x * (1.0f + r.uniform(-amount, amount)); };

    c.inputScaleDiagonal = base.inputDiagonal();   // Entfernungen fuers Gehirn in Standard-Einheiten
    c.world.width = vary(base.world.width, v.worldSize);
    c.world.height = vary(base.world.height, v.worldSize);
    const float areaScale = (c.world.width * c.world.height) / (base.world.width * base.world.height);
    c.world.minGoalPreyDistance = base.world.minGoalPreyDistance * std::sqrt(areaScale);
    c.world.minHunterPreyDistance = base.world.minHunterPreyDistance * std::sqrt(areaScale);
    c.world.obstacleMin = std::max(0, base.world.obstacleMin + r.range(-v.obstaclesExtra, v.obstaclesExtra));
    c.world.obstacleMax = std::max(c.world.obstacleMin, base.world.obstacleMax + r.range(-v.obstaclesExtra, v.obstaclesExtra));

    for (SpeciesConfig* sp : {&c.hunter, &c.prey}) {
        sp->maxSpeed = vary(sp->maxSpeed, v.speed);
        sp->turnRate = vary(sp->turnRate, v.turn);
        sp->viewRange = vary(sp->viewRange, v.view);
    }
    const int hMin = v.huntersMin > 0 ? v.huntersMin : base.hunter.count;
    const int hMax = std::max(hMin, v.huntersMax > 0 ? v.huntersMax : base.hunter.count);
    const int pMin = v.preyMin > 0 ? v.preyMin : base.prey.count;
    const int pMax = std::max(pMin, v.preyMax > 0 ? v.preyMax : base.prey.count);
    c.hunter.count = r.range(hMin, hMax);
    c.prey.count = r.range(pMin, pMax);
    // Rettungs-Schwelle im gleichen Verhaeltnis wie im Standardspiel (z.B. 2 von 4 -> 3 von 6)
    const float share = static_cast<float>(base.world.preyWinThreshold) / static_cast<float>(std::max(1, base.prey.count));
    c.world.preyWinThreshold = std::clamp(static_cast<int>(std::lround(share * static_cast<float>(c.prey.count))), 1, c.prey.count);
    return c;
}

MatchResult runMatchVaried(const Config& cfg, const Brain& hunter, const Brain& prey, uint64_t seed) {
    if (!cfg.variation.enabled) return runMatch(cfg, hunter, prey, seed);
    const Config c = variedConfig(cfg, seed);
    return runMatch(c, hunter, prey, seed);
}

} // namespace hp
