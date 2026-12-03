#include "sim/World.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace hp {

const char* outcomeName(Outcome o) {
    switch (o) {
        case Outcome::Running: return "laeuft";
        case Outcome::HuntersCaughtAll: return "Jaeger gewinnen (alle gefressen)";
        case Outcome::HuntersTimeout: return "Jaeger gewinnen (Zeit abgelaufen)";
        case Outcome::PreyReachedGoal: return "Gejagte gewinnen (genug gerettet)";
        case Outcome::HuntersTooFewRescued: return "Jaeger gewinnen (zu wenige gerettet)";
    }
    return "?";
}

const char* outcomeKey(Outcome o) {
    switch (o) {
        case Outcome::Running: return "running";
        case Outcome::HuntersCaughtAll: return "caught";
        case Outcome::HuntersTimeout: return "timeout";
        case Outcome::PreyReachedGoal: return "goal";
        case Outcome::HuntersTooFewRescued: return "toofew";
    }
    return "?";
}

namespace {

constexpr float kInf = std::numeric_limits<float>::max();

// Strahl (o + t*d, |d|=1) gegen Kreis. Liefert t in [0, maxT].
bool rayCircle(Vec2 o, Vec2 d, Vec2 c, float r, float maxT, float& outT) {
    const Vec2 m = o - c;
    const float b = m.dot(d);
    const float cc = m.dot(m) - r * r;
    if (cc > 0.0f && b > 0.0f) return false;
    const float disc = b * b - cc;
    if (disc < 0.0f) return false;
    float t = -b - std::sqrt(disc);
    if (t < 0.0f) t = 0.0f;   // Ursprung im Kreis
    if (t > maxT) return false;
    outT = t;
    return true;
}

// Strahl gegen achsenparalleles Rechteck (Slab-Methode).
bool rayAabb(Vec2 o, Vec2 d, Vec2 mn, Vec2 mx, float maxT, float& outT) {
    float tmin = 0.0f, tmax = maxT;
    const float od[2] = {o.x, o.y};
    const float dd[2] = {d.x, d.y};
    const float lo[2] = {mn.x, mn.y};
    const float hi[2] = {mx.x, mx.y};
    for (int a = 0; a < 2; ++a) {
        if (std::fabs(dd[a]) < 1e-8f) {
            if (od[a] < lo[a] || od[a] > hi[a]) return false;
        } else {
            const float inv = 1.0f / dd[a];
            float t1 = (lo[a] - od[a]) * inv;
            float t2 = (hi[a] - od[a]) * inv;
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }
    outT = tmin;
    return true;
}

float circleRectDistance(Vec2 p, const Obstacle& o) {
    const Vec2 q{std::clamp(p.x, o.min.x, o.max.x), std::clamp(p.y, o.min.y, o.max.y)};
    return distance(p, q);
}

} // namespace

World::World(const Config& cfg) : cfg_(cfg) {}

BrainSpec World::specFromConfig(const Config& cfg) {
    BrainSpec s;
    s.inputVersion = 2;
    s.sharedSlots = cfg.senses.sharedMemory;
    s.gateThreshold = cfg.senses.memoryGateThreshold;
    s.privateSlots = cfg.senses.privateMemory;
    s.outboxSlots = cfg.senses.outbox;
    s.ownGateThreshold = cfg.senses.memoryGateThreshold;
    s.roleInput = cfg.senses.roleInput;
    s.enemyVelocity = cfg.senses.enemyVelocity;
    s.mapGrid = cfg.senses.mapGrid;
    s.mapRange = cfg.senses.mapRange;
    s.recurrentUnits = (cfg.network.recurrent && !cfg.network.hidden.empty()) ? cfg.network.hidden.front() : 0;
    s.ping = cfg.senses.ping;
    return s;
}

int World::inputCount(const SpeciesConfig& sc, const BrainSpec& spec) {
    int n = sc.rayCount * kRayChannels + kExtraInputsV1;
    if (spec.inputVersion >= 2)   // Anteil gerettet + Teamspeicher + privater Speicher + Fach des Naechsten
        n += 1 + spec.sharedSlots + spec.privateSlots + spec.outboxSlots +
             (spec.roleInput ? 1 : 0) + (spec.enemyVelocity ? 4 : 0) + spec.mapGrid * spec.mapGrid +
             (spec.ping ? kPingInputs : 0) + spec.recurrentUnits;
    return n;
}

std::vector<int> World::topology(const Config& cfg, Team team, const BrainSpec& spec) {
    std::vector<int> t;
    t.push_back(inputCount(cfg.species(team), spec));
    for (int h : cfg.network.hidden) t.push_back(h);
    t.push_back(outputCount(spec));
    return t;
}

bool World::compatible(const Config& cfg, Team team, const std::vector<int>& layers, const BrainSpec& spec) {
    // Versteckte Schichten duerfen beliebig sein - nur Ein- und Ausgaenge muessen passen.
    return layers.size() >= 2 &&
           layers.front() == inputCount(cfg.species(team), spec) &&
           layers.back() == outputCount(spec);
}

int World::nearestAlly(int agentIndex) const {
    const Agent& a = agents_[static_cast<size_t>(agentIndex)];
    const int first = firstIndex(a.team), count = teamSize(a.team);
    int best = -1;
    float bestD = std::numeric_limits<float>::max();
    for (int i = 0; i < count; ++i) {
        const int gi = first + i;
        if (gi == agentIndex || !agents_[static_cast<size_t>(gi)].alive) continue;
        const float d = distanceSq(agents_[static_cast<size_t>(gi)].pos, a.pos);
        if (d < bestD) { bestD = d; best = gi; }
    }
    return best;
}

int World::caughtCount() const {
    int n = 0;
    const int first = firstIndex(Team::Prey);
    for (int i = 0; i < teamSize(Team::Prey); ++i)
        if (agents_[static_cast<size_t>(first + i)].deathTime >= 0.0f) ++n;
    return n;
}

int World::winThreshold() const {
    return std::clamp(cfg_.world.preyWinThreshold, 1, std::max(1, cfg_.prey.count));
}

int World::aliveCount(Team t) const {
    int n = 0;
    const int first = firstIndex(t);
    for (int i = 0; i < teamSize(t); ++i)
        if (agents_[static_cast<size_t>(first + i)].alive) ++n;
    return n;
}

float World::hunterClosenessAvg() const {
    return closenessSamples_ > 0 ? static_cast<float>(closenessSum_ / closenessSamples_) : 0.0f;
}

// ---------------------------------------------------------------- Aufbau

bool World::circleFree(Vec2 p, float r) const {
    const auto& w = cfg_.world;
    if (p.x - r < 0.0f || p.y - r < 0.0f || p.x + r > w.width || p.y + r > w.height) return false;
    for (const auto& o : obstacles_)
        if (circleRectDistance(p, o) < r) return false;
    return true;
}

void World::generateLayout(Rng& rng) {
    const auto& w = cfg_.world;

    // Hindernisse
    const int target = rng.range(w.obstacleMin, w.obstacleMax);
    int attempts = 0;
    while (static_cast<int>(obstacles_.size()) < target && attempts < target * 60) {
        ++attempts;
        float sw = rng.uniform(w.obstacleMinSize, w.obstacleMaxSize);
        float sh = rng.uniform(w.obstacleMinSize, w.obstacleMaxSize);
        if (rng.chance(0.4f)) {   // schmale Mauern
            if (rng.chance(0.5f)) sw = rng.uniform(14.0f, 26.0f);
            else sh = rng.uniform(14.0f, 26.0f);
        }
        const float margin = 30.0f;
        if (w.width - 2 * margin - sw <= 0 || w.height - 2 * margin - sh <= 0) continue;
        const Vec2 mn{rng.uniform(margin, w.width - margin - sw), rng.uniform(margin, w.height - margin - sh)};
        const Obstacle o{mn, mn + Vec2{sw, sh}};
        bool ok = true;
        const float pad = w.obstaclePadding;
        for (const auto& e : obstacles_) {
            if (o.min.x < e.max.x + pad && o.max.x > e.min.x - pad &&
                o.min.y < e.max.y + pad && o.max.y > e.min.y - pad) { ok = false; break; }
        }
        if (ok) obstacles_.push_back(o);
    }

    // Ziel
    const float gr = w.goalRadius;
    goal_ = {w.width * 0.5f, w.height * 0.5f};
    for (int i = 0; i < 500; ++i) {
        const Vec2 p{rng.uniform(gr + 40.0f, w.width - gr - 40.0f), rng.uniform(gr + 40.0f, w.height - gr - 40.0f)};
        if (circleFree(p, gr + 15.0f)) { goal_ = p; break; }
    }

    const SpeciesConfig& hc = cfg_.hunter;
    const SpeciesConfig& pc = cfg_.prey;

    auto overlapsAgent = [&](Vec2 p, float r) {
        for (const auto& a : agents_)
            if (distance(a.pos, p) < a.radius + r + 4.0f) return true;
        return false;
    };

    // Startgebiet der Gejagten: weit weg vom Ziel
    Vec2 center{w.width * 0.5f, w.height * 0.5f};
    float minGoal = w.minGoalPreyDistance;
    for (int i = 0; i < 600; ++i) {
        if (i > 0 && i % 40 == 0) minGoal *= 0.92f;
        const Vec2 c{rng.uniform(60.0f, w.width - 60.0f), rng.uniform(60.0f, w.height - 60.0f)};
        if (distance(c, goal_) >= minGoal && circleFree(c, pc.radius + 4.0f)) { center = c; break; }
    }

    auto makeAgent = [&](Team t, int idx, Vec2 p, const SpeciesConfig& sc) {
        Agent a;
        a.team = t;
        a.indexInTeam = idx;
        a.pos = p;
        a.heading = rng.uniform(-kPi, kPi);
        a.radius = sc.radius;
        a.rays.resize(static_cast<size_t>(sc.rayCount));
        return a;
    };

    // Jaeger zuerst im Vektor (Index 0..H-1), Gejagte danach. Positionen der Gejagten zuerst bestimmen.
    std::vector<Vec2> preyPos;
    for (int k = 0; k < pc.count; ++k) {
        Vec2 chosen = center;
        bool found = false;
        for (int i = 0; i < 400 && !found; ++i) {
            const float rad = 30.0f + 60.0f * (static_cast<float>(i) / 400.0f) * 3.0f;
            const Vec2 p = center + Vec2::fromAngle(rng.uniform(-kPi, kPi)) * rng.uniform(0.0f, rad);
            bool clash = false;
            for (const Vec2& q : preyPos) if (distance(p, q) < 2.0f * pc.radius + 4.0f) clash = true;
            if (!clash && circleFree(p, pc.radius + 1.0f)) { chosen = p; found = true; }
        }
        preyPos.push_back(chosen);
    }

    float minHunter = w.minHunterPreyDistance;
    // Fairer Start: Jaeger nie weiter vom Ziel entfernt als die Gejagten (sie sollen es bewachen koennen),
    // aber auch nicht direkt darauf. Fenster relativ zur Zieldistanz der Gejagten.
    const float preyGoalDist = distance(center, goal_);
    float ratioMin = w.hunterGoalRatioMin, ratioMax = w.hunterGoalRatioMax;
    for (int k = 0; k < hc.count; ++k) {
        Vec2 chosen{rng.uniform(hc.radius, w.width - hc.radius), rng.uniform(hc.radius, w.height - hc.radius)};
        for (int i = 0; i < 600; ++i) {
            if (i > 0 && i % 50 == 0) {
                minHunter *= 0.9f;
                if (w.fairStart) { ratioMin *= 0.9f; ratioMax *= 1.1f; }   // eng: Fenster schrittweise weiten
            }
            const Vec2 p{rng.uniform(hc.radius + 10.0f, w.width - hc.radius - 10.0f),
                         rng.uniform(hc.radius + 10.0f, w.height - hc.radius - 10.0f)};
            if (!circleFree(p, hc.radius + 1.0f) || overlapsAgent(p, hc.radius)) continue;
            bool farEnough = true;
            for (const Vec2& q : preyPos) if (distance(p, q) < minHunter) farEnough = false;
            if (!farEnough) continue;
            if (w.fairStart) {
                const float dg = distance(p, goal_);
                if (dg < ratioMin * preyGoalDist || dg > ratioMax * preyGoalDist) continue;
            }
            chosen = p;
            break;
        }
        agents_.push_back(makeAgent(Team::Hunter, k, chosen, hc));
    }
    for (int k = 0; k < pc.count; ++k) {
        Agent a = makeAgent(Team::Prey, k, preyPos[static_cast<size_t>(k)], pc);
        a.startGoalDist = std::max(0.0f, distance(a.pos, goal_) - gr - a.radius);
        a.minGoalDist = a.startGoalDist;
        agents_.push_back(a);
    }
}

void World::reset(uint64_t seed) {
    Rng rng(seed);
    agents_.clear();
    obstacles_.clear();
    time_ = 0.0f;
    steps_ = 0;
    rescued_ = 0;
    outcome_ = Outcome::Running;
    closenessSum_ = 0.0;
    closenessSamples_ = 0;
    generateLayout(rng);

    occValid_ = false;
    know_[0] = TeamKnowledge{};
    know_[1] = TeamKnowledge{};
    know_[teamIndex(Team::Hunter)].enemies.resize(static_cast<size_t>(cfg_.prey.count));
    know_[teamIndex(Team::Prey)].enemies.resize(static_cast<size_t>(cfg_.hunter.count));
    know_[teamIndex(Team::Hunter)].goalKnown = cfg_.hunter.knowsGoal;
    know_[teamIndex(Team::Prey)].goalKnown = cfg_.prey.knowsGoal;
    if (cfg_.hunter.knowsGoal) know_[teamIndex(Team::Hunter)].goalFoundTime = 0.0f;
    if (cfg_.prey.knowsGoal) know_[teamIndex(Team::Prey)].goalFoundTime = 0.0f;

    // Teamwissen gratis teilen? Bei Anteil < 1 wuerfelt jedes Spiel (aus dem Seed, eigener Zufallsstrom -> Karten bleiben gleich)
    freeKnowledge_ = true;
    own_.clear();
    if (cfg_.senses.teamKnowledge < 1.0f) {
        Rng kr(hashCombine(seed, 0x4B4E4F57ull));
        freeKnowledge_ = kr.chance(cfg_.senses.teamKnowledge);
    }
    if (!freeKnowledge_) {
        own_.resize(agents_.size());
        for (size_t i = 0; i < agents_.size(); ++i) {
            const Team t = agents_[i].team;
            own_[i].enemies.resize(static_cast<size_t>(cfg_.species(enemyOf(t)).count));
            own_[i].goalKnown = cfg_.species(t).knowsGoal;
            if (own_[i].goalKnown) own_[i].goalFoundTime = 0.0f;
        }
    }

    perceive();
}

// ---------------------------------------------------------------- Wahrnehmung

RayHit World::castRay(int agentIndex, float relAngle, const std::vector<int>& obstacles,
                      const std::vector<int>& others) const {
    const Agent& self = agents_[static_cast<size_t>(agentIndex)];
    const SpeciesConfig& sc = cfg_.species(self.team);
    const float range = sc.viewRange;
    const Vec2 o = self.pos;
    const Vec2 d = Vec2::fromAngle(self.heading + relAngle);

    float best = range;
    HitType type = HitType::None;

    // Kartenrand
    {
        float tx = kInf, ty = kInf;
        if (d.x > 1e-6f) tx = (cfg_.world.width - o.x) / d.x;
        else if (d.x < -1e-6f) tx = -o.x / d.x;
        if (d.y > 1e-6f) ty = (cfg_.world.height - o.y) / d.y;
        else if (d.y < -1e-6f) ty = -o.y / d.y;
        const float t = std::max(0.0f, std::min(tx, ty));
        if (t < best) { best = t; type = HitType::Wall; }
    }
    // Hindernisse (nur die in Reichweite - Vorfilter, gleiche Reihenfolge -> identisches Ergebnis)
    for (int oi : obstacles) {
        const Obstacle& ob = obstacles_[static_cast<size_t>(oi)];
        float t;
        if (rayAabb(o, d, ob.min, ob.max, best, t)) { best = t; type = HitType::Obstacle; }
    }
    // Andere Kreaturen (blockieren ebenfalls die Sicht)
    for (int j : others) {
        const Agent& b = agents_[static_cast<size_t>(j)];
        float t;
        if (rayCircle(o, d, b.pos, b.radius, best, t)) {
            best = t;
            type = b.team == Team::Hunter ? HitType::Hunter : HitType::Prey;
        }
    }

    RayHit h;
    h.relAngle = relAngle;
    h.dist = best;
    h.type = type;
    // Das Ziel ist eine Bodenmarkierung: blockiert nicht, ist aber nur vor dem Blocker sichtbar.
    float tg;
    if (rayCircle(o, d, goal_, cfg_.world.goalRadius, best, tg)) h.goalDist = tg;
    return h;
}

bool World::lineBlocked(Vec2 a, Vec2 b) const {
    const Vec2 diff = b - a;
    const float len = diff.length();
    if (len < 1e-5f) return false;
    const Vec2 d = diff / len;
    for (const auto& ob : obstacles_) {
        float t;
        if (rayAabb(a, d, ob.min, ob.max, len, t)) return true;
    }
    return false;
}

bool World::canSee(const Agent& a, Vec2 target, float targetRadius) const {
    const SpeciesConfig& sc = cfg_.species(a.team);
    const Vec2 d = target - a.pos;
    const float dist = d.length();
    const float surface = dist - targetRadius;
    if (surface > sc.viewRange) return false;
    const bool near = surface <= cfg_.senses.nearSenseRadius;
    if (!near) {
        const float rel = std::fabs(wrapAngle(d.angle() - a.heading));
        const float angularRadius = dist > targetRadius ? std::asin(std::min(1.0f, targetRadius / dist)) : kPi;
        if (rel > sc.fovDeg * kDegToRad * 0.5f + angularRadius) return false;
    }
    return !lineBlocked(a.pos, target);
}

bool World::isSpotted(int agentIndex) const {
    const Agent& a = agents_[static_cast<size_t>(agentIndex)];
    const TeamKnowledge& k = know_[teamIndex(enemyOf(a.team))];
    return k.enemies[static_cast<size_t>(a.indexInTeam)].seenNow;
}

void World::updateRays() {
    for (size_t i = 0; i < agents_.size(); ++i) {
        Agent& a = agents_[i];
        if (!a.alive) continue;
        const SpeciesConfig& sc = cfg_.species(a.team);
        // Vorfilter: Was weiter als die Sichtweite entfernt ist, kann kein Strahl treffen.
        // (+1 Sicherheitsabstand gegen Rundung -> die Ergebnisse bleiben bit-genau gleich)
        const float reach = sc.viewRange + 1.0f;
        candObs_.clear();
        for (size_t k = 0; k < obstacles_.size(); ++k)
            if (circleRectDistance(a.pos, obstacles_[k]) <= reach) candObs_.push_back(static_cast<int>(k));
        candAgents_.clear();
        for (size_t j = 0; j < agents_.size(); ++j) {
            if (j == i || !agents_[j].alive) continue;
            if (distance(a.pos, agents_[j].pos) - agents_[j].radius <= reach) candAgents_.push_back(static_cast<int>(j));
        }
        const float fov = sc.fovDeg * kDegToRad;
        const int n = sc.rayCount;
        for (int r = 0; r < n; ++r) {
            const float rel = n > 1 ? -fov * 0.5f + fov * static_cast<float>(r) / static_cast<float>(n - 1) : 0.0f;
            a.rays[static_cast<size_t>(r)] = castRay(static_cast<int>(i), rel, candObs_, candAgents_);
        }
    }
}

// Gedaechtnis aktualisieren: Beobachter sind die Kreaturen [obsFirst, obsFirst + obsCount) des Teams t.
// Fuer das Teamwissen sind das alle Teammitglieder, fuer das eigene Wissen (ohne Gratis-Teilen) nur eine Kreatur.
void World::updateMemory(TeamKnowledge& k, Team t, int obsFirst, int obsCount, bool withGoal) {
    (void)t;
    const Team e = enemyOf(t);
    const int enFirst = firstIndex(e), enCount = teamSize(e);
    for (int j = 0; j < enCount; ++j) {
        MemoryEntry& m = k.enemies[static_cast<size_t>(j)];
        const Agent& en = agents_[static_cast<size_t>(enFirst + j)];
        const bool wasSeen = m.seenNow && m.valid;
        const Vec2 prevPos = m.pos;
        m.seenNow = false;
        m.spotter = -1;
        if (!en.alive) { m.valid = false; m.vel = {}; continue; }
        for (int i = 0; i < obsCount; ++i) {
            const Agent& me = agents_[static_cast<size_t>(obsFirst + i)];
            if (!me.alive) continue;
            if (canSee(me, en.pos, en.radius)) {
                m.valid = true;
                m.seenNow = true;
                // Bewegung nur aus Beobachtung: Verschiebung seit der letzten Sichtung
                m.vel = wasSeen ? (en.pos - prevPos) * (1.0f / cfg_.dt()) : Vec2{};
                m.pos = en.pos;
                m.time = time_;
                m.spotter = obsFirst + i;
                break;
            }
        }
        if (m.valid && !m.seenNow && time_ - m.time > cfg_.senses.memoryDuration) { m.valid = false; m.vel = {}; }
    }

    if (withGoal && !k.goalKnown) {
        for (int i = 0; i < obsCount; ++i) {
            const Agent& me = agents_[static_cast<size_t>(obsFirst + i)];
            if (me.alive && canSee(me, goal_, cfg_.world.goalRadius)) {
                k.goalKnown = true;
                k.goalFoundTime = time_;
                break;
            }
        }
    }
}

void World::updateKnowledge() {
    // Teamwissen (immer gefuehrt: Statistik, Anzeige, "wird gesehen"-Markierung)
    for (Team t : {Team::Hunter, Team::Prey})
        updateMemory(know_[teamIndex(t)], t, firstIndex(t), teamSize(t), true);
    // Eigenes Wissen je Kreatur (nur wenn das Team Sichtungen nicht gratis teilt)
    if (!freeKnowledge_) {
        for (size_t i = 0; i < agents_.size(); ++i)
            if (agents_[i].alive) updateMemory(own_[i], agents_[i].team, static_cast<int>(i), 1, true);
    }
}

void World::perceive() {
    updateRays();
    updateKnowledge();
}

void World::buildInputs(int agentIndex, const Brain& brain, float* out) const {
    const BrainSpec& spec = brain.spec;
    const Agent& a = agents_[static_cast<size_t>(agentIndex)];
    const SpeciesConfig& sc = cfg_.species(a.team);
    const float range = sc.viewRange;
    const float diag = cfg_.inputDiagonal();
    const HitType enemyHit = a.team == Team::Hunter ? HitType::Prey : HitType::Hunter;
    const HitType allyHit = a.team == Team::Hunter ? HitType::Hunter : HitType::Prey;
    int k = 0;

    // 1) Sehstrahlen: Naehe (1 = direkt davor, 0 = nichts) pro Kanal
    for (const RayHit& r : a.rays) {
        const float prox = clamp01(1.0f - r.dist / range);
        out[k++] = (r.type == HitType::Wall || r.type == HitType::Obstacle) ? prox : 0.0f;
        out[k++] = r.type == enemyHit ? prox : 0.0f;
        out[k++] = r.type == allyHit ? prox : 0.0f;
        out[k++] = r.goalDist >= 0.0f ? clamp01(1.0f - r.goalDist / range) : 0.0f;
    }

    // 2) Eigene Geschwindigkeit
    out[k++] = a.speed / sc.maxSpeed;

    // 3) Teamsignal (Mittel der anderen)
    const int first = firstIndex(a.team), count = teamSize(a.team);
    {
        float sum = 0.0f;
        int n = 0;
        if (cfg_.senses.communication && !brain.muted) {
            for (int i = 0; i < count; ++i) {
                const int gi = first + i;
                if (gi == agentIndex || !agents_[static_cast<size_t>(gi)].alive) continue;
                sum += agents_[static_cast<size_t>(gi)].signal;
                ++n;
            }
        }
        out[k++] = n > 0 ? sum / static_cast<float>(n) : 0.0f;
    }

    auto relative = [&](Vec2 p, float* o) {
        const Vec2 d = p - a.pos;
        const float ang = wrapAngle(d.angle() - a.heading);
        o[0] = std::cos(ang);
        o[1] = std::sin(ang);
        o[2] = std::min(1.0f, d.length() / diag);
    };

    // 4) Naechster Partner (Teampositionen sind dem Team immer bekannt)
    const int ally = nearestAlly(agentIndex);
    {
        const int best = ally;
        if (best >= 0) relative(agents_[static_cast<size_t>(best)].pos, out + k);
        else { out[k] = 0.0f; out[k + 1] = 0.0f; out[k + 2] = 1.0f; }
        k += 3;
    }

    // 5) Die zwei naechsten Gegner laut Teamwissen
    int nearestEnemy[2] = {-1, -1};
    const TeamKnowledge& know = knowledgeFor(agentIndex);   // Teamwissen oder (ohne Gratis-Teilen) nur das eigene
    {
        const TeamKnowledge& kn = know;
        struct Cand { float d; int idx; };
        Cand c[64];
        int nc = 0;
        for (size_t j = 0; j < kn.enemies.size() && nc < 64; ++j) {
            if (!kn.enemies[j].valid) continue;
            c[nc++] = {distanceSq(kn.enemies[j].pos, a.pos), static_cast<int>(j)};
        }
        std::sort(c, c + nc, [](const Cand& x, const Cand& y) { return x.d < y.d; });
        for (int s = 0; s < 2; ++s) {
            if (s < nc) {
                const MemoryEntry& m = kn.enemies[static_cast<size_t>(c[s].idx)];
                nearestEnemy[s] = c[s].idx;
                out[k] = 1.0f;
                relative(m.pos, out + k + 1);
                out[k + 4] = clamp01(1.0f - (time_ - m.time) / std::max(0.001f, cfg_.senses.memoryDuration));
            } else {
                out[k] = 0.0f; out[k + 1] = 0.0f; out[k + 2] = 0.0f; out[k + 3] = 1.0f; out[k + 4] = 0.0f;
            }
            k += 5;
        }
    }

    // 6) Ziel (falls dem Team bekannt)
    if (know.goalKnown) {
        out[k] = 1.0f;
        relative(goal_, out + k + 1);
    } else {
        out[k] = 0.0f; out[k + 1] = 0.0f; out[k + 2] = 0.0f; out[k + 3] = 1.0f;
    }
    k += 4;

    // 7) Globale Lage
    out[k++] = clamp01(time_ / cfg_.world.timeLimit);
    out[k++] = static_cast<float>(aliveCount(a.team)) / static_cast<float>(count);
    out[k++] = static_cast<float>(aliveCount(enemyOf(a.team))) / static_cast<float>(teamSize(enemyOf(a.team)));

    // 8) Neues Format: Anteil Geretteter + geteilter Teamspeicher
    if (spec.inputVersion >= 2) {
        out[k++] = static_cast<float>(rescued_) / static_cast<float>(teamSize(Team::Prey));
        const std::vector<float>& mem = know_[teamIndex(a.team)].shared;
        for (int s = 0; s < spec.sharedSlots; ++s)
            out[k++] = (!brain.muted && s < static_cast<int>(mem.size())) ? mem[static_cast<size_t>(s)] : 0.0f;
        // privater Speicher (gehoert der Kreatur selbst - wird beim Abhoer-Test NICHT stummgeschaltet)
        for (int s = 0; s < spec.privateSlots; ++s)
            out[k++] = s < static_cast<int>(a.privMem.size()) ? a.privMem[static_cast<size_t>(s)] : 0.0f;
        // Fach des naechsten Teammitglieds
        const std::vector<float>* box = (ally >= 0 && !brain.muted) ? &agents_[static_cast<size_t>(ally)].outbox : nullptr;
        for (int s = 0; s < spec.outboxSlots; ++s)
            out[k++] = (box && s < static_cast<int>(box->size())) ? (*box)[static_cast<size_t>(s)] : 0.0f;

        // 9) Zusatz-Eingaben (v9)
        if (spec.roleInput)   // eigene Nummer im Team: 0 = erste, 1 = letzte
            out[k++] = count > 1 ? static_cast<float>(a.indexInTeam) / static_cast<float>(count - 1) : 0.0f;
        if (spec.enemyVelocity) {   // beobachtete Bewegung der beiden naechsten Gegner, in Blickrichtung gedreht
            const TeamKnowledge& kn = know;
            const float inv = 1.0f / std::max(1.0f, cfg_.species(enemyOf(a.team)).maxSpeed);
            const float ch = std::cos(a.heading), sh = std::sin(a.heading);
            for (int s = 0; s < 2; ++s) {
                if (nearestEnemy[s] >= 0) {
                    const Vec2 v = kn.enemies[static_cast<size_t>(nearestEnemy[s])].vel;
                    out[k] = std::clamp((v.x * ch + v.y * sh) * inv, -1.5f, 1.5f);    // vorwaerts
                    out[k + 1] = std::clamp((-v.x * sh + v.y * ch) * inv, -1.5f, 1.5f); // seitwaerts
                } else {
                    out[k] = 0.0f; out[k + 1] = 0.0f;
                }
                k += 2;
            }
        }
        if (spec.mapGrid > 0) {
            mapGrid(a, spec.mapGrid, spec.mapRange, out + k);
            k += spec.mapGrid * spec.mapGrid;
        }
        // 10) Ping-Kanal (v11): neuester Ping eines Teammitglieds, in den Koordinaten dieser Kreatur
        if (spec.ping) {
            int best = -1;
            float bestT = -1.0f;
            if (!brain.muted) {
                for (int i = 0; i < count; ++i) {
                    const int gi = first + i;
                    if (gi == agentIndex) continue;
                    const Agent& m = agents_[static_cast<size_t>(gi)];
                    if (!m.pingValid || time_ - m.pingTime > cfg_.senses.memoryDuration) continue;
                    if (m.pingTime > bestT) { bestT = m.pingTime; best = gi; }
                }
            }
            if (best >= 0) {
                out[k] = 1.0f;
                relative(agents_[static_cast<size_t>(best)].pingPos, out + k + 1);
                out[k + 4] = clamp01(1.0f - (time_ - bestT) / std::max(0.001f, cfg_.senses.memoryDuration));
            } else {
                out[k] = 0.0f; out[k + 1] = 0.0f; out[k + 2] = 0.0f; out[k + 3] = 1.0f; out[k + 4] = 0.0f;
            }
            k += kPingInputs;
        }
        // 11) Rueckkopplung (v10): letzte Aktivierung der ersten versteckten Schicht
        for (int s = 0; s < spec.recurrentUnits; ++s)
            out[k++] = s < static_cast<int>(a.recur.size()) ? a.recur[static_cast<size_t>(s)] : 0.0f;
    }
}

void World::buildOccupancy() const {
    const float g = kOccCell;
    occW_ = std::max(1, static_cast<int>(std::ceil(cfg_.world.width / g)));
    occH_ = std::max(1, static_cast<int>(std::ceil(cfg_.world.height / g)));
    const size_t W1 = static_cast<size_t>(occW_) + 1;
    std::vector<double> area(static_cast<size_t>(occW_) * static_cast<size_t>(occH_), 0.0);
    for (const Obstacle& ob : obstacles_) {   // exakte Ueberlappungsflaeche je feiner Zelle
        const int x0 = std::clamp(static_cast<int>(std::floor(ob.min.x / g)), 0, occW_ - 1);
        const int x1 = std::clamp(static_cast<int>(std::floor(ob.max.x / g)), 0, occW_ - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(ob.min.y / g)), 0, occH_ - 1);
        const int y1 = std::clamp(static_cast<int>(std::floor(ob.max.y / g)), 0, occH_ - 1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const double ox = std::min<double>(ob.max.x, (x + 1) * g) - std::max<double>(ob.min.x, x * g);
                const double oy = std::min<double>(ob.max.y, (y + 1) * g) - std::max<double>(ob.min.y, y * g);
                if (ox > 0 && oy > 0) area[static_cast<size_t>(y) * static_cast<size_t>(occW_) + static_cast<size_t>(x)] += ox * oy;
            }
    }
    sat_.assign(W1 * (static_cast<size_t>(occH_) + 1), 0.0);   // sat_[y][x] = Flaeche im Rechteck [0,x) x [0,y)
    for (int y = 0; y < occH_; ++y) {
        double row = 0.0;
        for (int x = 0; x < occW_; ++x) {
            row += area[static_cast<size_t>(y) * static_cast<size_t>(occW_) + static_cast<size_t>(x)];
            sat_[(static_cast<size_t>(y) + 1) * W1 + static_cast<size_t>(x) + 1] =
                sat_[static_cast<size_t>(y) * W1 + static_cast<size_t>(x) + 1] + row;
        }
    }
    occValid_ = true;
}

float World::blockedFraction(Vec2 c, float half) const {
    // Anteil blockiert (Hindernis oder ausserhalb der Karte) im Quadrat um c, Kanten auf das 5er-Raster gerundet
    const float g = kOccCell;
    // Runden per +0,5 und Abschneiden (negative Werte landen ohnehin bei 0) - lround waere eine teure Bibliotheksfunktion
    const float inv = 1.0f / g;
    auto gx = [&](float v) { return std::clamp(static_cast<int>(v * inv + 0.5f), 0, occW_); };
    auto gy = [&](float v) { return std::clamp(static_cast<int>(v * inv + 0.5f), 0, occH_); };
    const int x0 = gx(c.x - half), x1 = gx(c.x + half), y0 = gy(c.y - half), y1 = gy(c.y + half);
    const double box = 4.0 * static_cast<double>(half) * static_cast<double>(half);
    const double inside = static_cast<double>(x1 - x0) * static_cast<double>(y1 - y0) * g * g;
    const size_t W1 = static_cast<size_t>(occW_) + 1;
    auto S = [&](int x, int y) { return sat_[static_cast<size_t>(y) * W1 + static_cast<size_t>(x)]; };
    const double obstacle = S(x1, y1) - S(x0, y1) - S(x1, y0) + S(x0, y0);
    const double blocked = obstacle + std::max(0.0, box - inside);
    return static_cast<float>(std::clamp(blocked / box, 0.0, 1.0));
}

void World::mapGrid(const Agent& a, int n, float range, float* out) const {
    // Die Karte (Hindernisse und Rand) ist kein Geheimnis - ein Mensch sieht sie auch.
    // Je Feld: Anteil Hindernis/Kartenrand (0 = frei, 1 = voll). Zeilen von vorne nach hinten.
    if (!occValid_) buildOccupancy();
    const Vec2 fwd = Vec2::fromAngle(a.heading);
    const Vec2 right{-fwd.y, fwd.x};
    const float cell = 2.0f * range / static_cast<float>(n);
    for (int r = 0; r < n; ++r) {
        const float f = range - (static_cast<float>(r) + 0.5f) * cell;
        for (int c = 0; c < n; ++c) {
            const float s = -range + (static_cast<float>(c) + 0.5f) * cell;
            out[r * n + c] = blockedFraction(a.pos + fwd * f + right * s, 0.5f * cell);
        }
    }
}

// ---------------------------------------------------------------- Schritt

void World::decide(const Brain& hunter, const Brain& prey) {
    const Brain* brains[2] = {&hunter, &prey};
    for (Team t : {Team::Hunter, Team::Prey}) {
        const Brain& b = *brains[teamIndex(t)];
        const SpeciesConfig& sc = cfg_.species(t);
        if (b.scripted) continue;   // feste Regel: kein Netz noetig
        if (!b.net || b.net->inputSize() != inputCount(sc, b.spec) || b.net->outputSize() != outputCount(b.spec))
            throw std::runtime_error("Gehirn passt nicht zur aktuellen Konfiguration (Netz-Topologie)");
        std::vector<float>& mem = know_[teamIndex(t)].shared;
        if (static_cast<int>(mem.size()) != b.spec.sharedSlots) mem.assign(static_cast<size_t>(b.spec.sharedSlots), 0.0f);
    }

    // Privater Speicher und Fach in passender Groesse (neu = leer)
    for (auto& a : agents_) {
        const BrainSpec& sp = brains[teamIndex(a.team)]->spec;
        if (static_cast<int>(a.privMem.size()) != sp.privateSlots) a.privMem.assign(static_cast<size_t>(sp.privateSlots), 0.0f);
        if (static_cast<int>(a.outbox.size()) != sp.outboxSlots) a.outbox.assign(static_cast<size_t>(sp.outboxSlots), 0.0f);
        if (static_cast<int>(a.recur.size()) != sp.recurrentUnits) a.recur.assign(static_cast<size_t>(sp.recurrentUnits), 0.0f);
    }

    // Pro Team: Summe(Ventil), Summe(Ventil*Wert), max(Ventil) je Speicherzelle
    const int slotsH = hunter.spec.sharedSlots, slotsP = prey.spec.sharedSlots;
    memAcc_.assign(static_cast<size_t>(3 * (slotsH + slotsP)), 0.0f);

    for (size_t i = 0; i < agents_.size(); ++i) {
        Agent& a = agents_[i];
        if (!a.alive) continue;
        if (static_cast<int>(i) == human_) {
            // Von Hand gesteuert: Mensch gibt Drehung und Schub vor, sendet kein Signal, schreibt keinen Speicher
            a.turnCmd = std::clamp(humanTurn_, -1.0f, 1.0f);
            a.thrustCmd = clamp01(humanThrust_);
            a.pendingSignal = 0.0f;
            a.pendingOutbox = a.outbox;
            continue;
        }
        const Brain& b = *brains[teamIndex(a.team)];
        if (b.scripted) {
            scriptedControl(a);
            a.pendingSignal = 0.0f;
            a.pendingOutbox = a.outbox;
            continue;
        }
        inBuf_.resize(static_cast<size_t>(b.net->inputSize()));
        outBuf_.resize(static_cast<size_t>(b.net->outputSize()));
        buildInputs(static_cast<int>(i), b, inBuf_.data());
        if (b.spec.recurrentUnits > 0) {
            hidBuf_.resize(static_cast<size_t>(b.spec.recurrentUnits));
            b.net->forward(inBuf_.data(), outBuf_.data(), hidBuf_.data());
            a.recur = hidBuf_;   // gleiche Groesse -> kein Neuanlegen
        } else {
            b.net->forward(inBuf_.data(), outBuf_.data());
        }
        a.turnCmd = outBuf_[0];
        a.thrustCmd = clamp01((outBuf_[1] + 1.0f) * 0.5f);
        a.pendingSignal = cfg_.senses.communication ? outBuf_[2] : 0.0f;

        const int slots = b.spec.sharedSlots;
        const float thr = b.spec.gateThreshold;
        float* acc = memAcc_.data() + (a.team == Team::Hunter ? 0 : 3 * slotsH);
        for (int s = 0; s < slots; ++s) {
            const float value = outBuf_[static_cast<size_t>(kBaseOutputs + 2 * s)];
            float gate = clamp01((outBuf_[static_cast<size_t>(kBaseOutputs + 2 * s + 1)] + 1.0f) * 0.5f);
            if (thr > 0.0f) {
                // Unter der Schwelle: Ventil zu, es wird nichts geschrieben. Darueber stufenlos.
                if (gate < thr) continue;
                gate = (gate - thr) / (1.0f - thr);
            }
            acc[3 * s + 0] += gate;
            acc[3 * s + 1] += gate * value;
            acc[3 * s + 2] = std::max(acc[3 * s + 2], gate);
        }

        // Privater Speicher und eigenes Fach: je Zelle Wert + Ventil, nur ein Schreiber
        const float othr = b.spec.ownGateThreshold;
        auto ownGate = [othr](float raw) {
            float g = clamp01((raw + 1.0f) * 0.5f);
            if (othr > 0.0f) {
                if (g < othr) return 0.0f;
                g = (g - othr) / (1.0f - othr);
            }
            return g;
        };
        size_t o = static_cast<size_t>(kBaseOutputs + 2 * slots);
        for (int s = 0; s < b.spec.privateSlots; ++s, o += 2) {
            const float g = ownGate(outBuf_[o + 1]);
            if (g > 0.0f) a.privMem[static_cast<size_t>(s)] += (outBuf_[o] - a.privMem[static_cast<size_t>(s)]) * g;
        }
        a.pendingOutbox = a.outbox;   // Fach erst nach allen Entscheidungen sichtbar (fair fuer alle)
        for (int s = 0; s < b.spec.outboxSlots; ++s, o += 2) {
            const float g = ownGate(outBuf_[o + 1]);
            if (g > 0.0f) a.pendingOutbox[static_cast<size_t>(s)] += (outBuf_[o] - a.pendingOutbox[static_cast<size_t>(s)]) * g;
        }

        // Ping (v11): Ventil offen und eine erkennbare Richtung -> der Weltpunkt wird dem Team gezeigt. Die Kodierung
        // (x, y = Richtung relativ zur Blickrichtung, Entfernung in Karten-Diagonalen) ist dieselbe wie bei den Eingaben
        // "Gegner/Ziel relativ": ein Gehirn kann einen bekannten Punkt also einfach durchreichen.
        a.pendPing = false;
        if (b.spec.ping) {
            const float px = outBuf_[o + 1], py = outBuf_[o + 2];
            if (outBuf_[o] > 0.2f && px * px + py * py > 0.04f) {
                const float dist = clamp01(outBuf_[o + 3]) * cfg_.inputDiagonal();
                Vec2 p = a.pos + Vec2::fromAngle(a.heading + std::atan2(py, px)) * dist;
                p.x = std::clamp(p.x, 0.0f, cfg_.world.width);
                p.y = std::clamp(p.y, 0.0f, cfg_.world.height);
                a.pendPing = true;
                a.pendPingPos = p;
            }
        }
    }
    for (auto& a : agents_) {
        if (!a.alive) continue;
        a.signal = a.pendingSignal;
        a.outbox = a.pendingOutbox;
        if (a.pendPing) {
            a.pingValid = true;
            a.pingPos = a.pendPingPos;
            a.pingTime = time_;
            a.pendPing = false;
        }
    }

    // Teamspeicher aktualisieren: Wer staerker schreiben will, setzt sich staerker durch.
    // Neuer Wert = gewichtetes Mittel der Schreibwuensche, eingemischt mit Staerke max(Ventil).
    for (Team t : {Team::Hunter, Team::Prey}) {
        std::vector<float>& mem = know_[teamIndex(t)].shared;
        const float* acc = memAcc_.data() + (t == Team::Hunter ? 0 : 3 * slotsH);
        for (size_t s = 0; s < mem.size(); ++s) {
            const float sumG = acc[3 * s + 0];
            if (sumG <= 1e-6f) continue;
            const float target = acc[3 * s + 1] / sumG;
            const float strength = acc[3 * s + 2];
            mem[s] += (target - mem[s]) * strength;
        }
    }
}

void World::resolveStatic(Agent& a) const {
    const auto& w = cfg_.world;
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& o : obstacles_) {
            const Vec2 q{std::clamp(a.pos.x, o.min.x, o.max.x), std::clamp(a.pos.y, o.min.y, o.max.y)};
            const Vec2 d = a.pos - q;
            const float dsq = d.lengthSq();
            if (dsq >= a.radius * a.radius) continue;
            if (dsq > 1e-8f) {
                const float len = std::sqrt(dsq);
                a.pos = q + d / len * a.radius;
            } else {
                // Mittelpunkt im Rechteck: zur naechsten Kante hinausschieben
                const float left = a.pos.x - o.min.x, right = o.max.x - a.pos.x;
                const float top = a.pos.y - o.min.y, bottom = o.max.y - a.pos.y;
                const float m = std::min({left, right, top, bottom});
                if (m == left) a.pos.x = o.min.x - a.radius;
                else if (m == right) a.pos.x = o.max.x + a.radius;
                else if (m == top) a.pos.y = o.min.y - a.radius;
                else a.pos.y = o.max.y + a.radius;
            }
        }
        a.pos.x = std::clamp(a.pos.x, a.radius, w.width - a.radius);
        a.pos.y = std::clamp(a.pos.y, a.radius, w.height - a.radius);
    }
}

void World::separateTeams() {
    // Teammitglieder ueberlappen nicht (weiche Trennung)
    for (size_t i = 0; i < agents_.size(); ++i) {
        Agent& a = agents_[i];
        if (!a.alive) continue;
        for (size_t j = i + 1; j < agents_.size(); ++j) {
            Agent& b = agents_[j];
            if (!b.alive || b.team != a.team) continue;
            const Vec2 d = b.pos - a.pos;
            const float minD = a.radius + b.radius;
            const float dsq = d.lengthSq();
            if (dsq >= minD * minD || dsq < 1e-8f) continue;
            const float len = std::sqrt(dsq);
            const Vec2 push = d / len * ((minD - len) * 0.5f);
            a.pos -= push;
            b.pos += push;
        }
    }
}

// Feste Regel fuer den Balance-Test (kein Lernen): Jaeger laufen auf die naechste dem Team bekannte Beute zu,
// sonst bewachen sie die Rettungszone. Gejagte laufen (mit Orakelwissen) direkt zur Rettungszone.
// Beide weichen Hindernissen mit Hilfe ihrer Sehstrahlen aus. Das ist bewusst einfach: es misst, wie weit man
// OHNE jede Intelligenz kommt - und damit, ob die Welt fuer eine Seite von Haus aus bevorzugt ist.
void World::scriptedControl(Agent& a) {
    Vec2 target = goal_;
    if (a.team == Team::Hunter) {
        float best = std::numeric_limits<float>::max();
        for (const MemoryEntry& e : know_[teamIndex(Team::Hunter)].enemies) {
            if (!e.valid) continue;
            const float d = distanceSq(a.pos, e.pos);
            if (d < best) { best = d; target = e.pos; }
        }
    }
    const Vec2 delta = target - a.pos;
    const float dist = std::sqrt(delta.x * delta.x + delta.y * delta.y);
    const float rel = wrapAngle(std::atan2(delta.y, delta.x) - a.heading);
    const HitType enemyHit = a.team == Team::Hunter ? HitType::Prey : HitType::Hunter;
    const float range = cfg_.species(a.team).viewRange;
    const float look = 70.0f;   // so weit vorausschauen
    float bestScore = -1e9f, bestRel = rel, bestClear = 1.0f;
    for (const RayHit& r : a.rays) {
        float clear = 1.0f;
        if (r.type == HitType::Wall || r.type == HitType::Obstacle) clear = clamp01(std::min(r.dist, look) / look);
        else if (r.type != HitType::None && r.type != enemyHit) clear = 0.5f + 0.5f * clamp01(r.dist / range);
        const float off = std::fabs(wrapAngle(r.relAngle - rel));
        const float score = 1.6f * clear - off;
        if (score > bestScore) { bestScore = score; bestRel = r.relAngle; bestClear = clear; }
    }
    // Ziel liegt ausserhalb des Sichtfelds oder frei vor uns: direkt hindrehen
    if (a.rays.empty() || (bestClear > 0.99f && std::fabs(rel) < 0.35f)) bestRel = rel;
    a.turnCmd = std::clamp(bestRel * 2.5f, -1.0f, 1.0f);
    float thrust = bestClear < 0.35f ? 0.4f : 1.0f;
    if (std::fabs(bestRel) > 1.2f) thrust = std::min(thrust, 0.35f);
    // Jaeger bremsen am Ziel (bewachen), wenn sie keine Beute kennen
    if (a.team == Team::Hunter && dist < cfg_.world.goalRadius * 0.8f && target.x == goal_.x && target.y == goal_.y) thrust = 0.0f;
    a.thrustCmd = thrust;
}

void World::move() {
    const float dt = cfg_.dt();
    for (auto& a : agents_) {
        if (!a.alive) continue;
        const SpeciesConfig& sc = cfg_.species(a.team);
        a.heading = wrapAngle(a.heading + a.turnCmd * sc.turnRate * dt);
        const float target = a.thrustCmd * sc.maxSpeed;
        a.speed += (target - a.speed) * std::min(1.0f, sc.acceleration * dt);
        a.pos += Vec2::fromAngle(a.heading) * (a.speed * dt);
        resolveStatic(a);
    }
    separateTeams();
    for (auto& a : agents_)
        if (a.alive) resolveStatic(a);
}

void World::checkEvents() {
    const int hFirst = firstIndex(Team::Hunter), hCount = teamSize(Team::Hunter);
    const int pFirst = firstIndex(Team::Prey), pCount = teamSize(Team::Prey);

    // Fressen
    for (int h = 0; h < hCount; ++h) {
        Agent& hunter = agents_[static_cast<size_t>(hFirst + h)];
        if (!hunter.alive) continue;
        for (int p = 0; p < pCount; ++p) {
            Agent& prey = agents_[static_cast<size_t>(pFirst + p)];
            if (!prey.alive) continue;
            const float r = hunter.radius + prey.radius;
            if (distanceSq(hunter.pos, prey.pos) <= r * r) {
                prey.alive = false;
                prey.deathTime = time_;
                prey.speed = 0.0f;
                hunter.kills++;
            }
        }
    }
    // Rettungszone erreicht? -> gerettet, verlaesst das Spielfeld
    const float gr = cfg_.world.goalRadius;
    for (int p = 0; p < pCount; ++p) {
        Agent& prey = agents_[static_cast<size_t>(pFirst + p)];
        if (!prey.alive) continue;
        const float d = distance(prey.pos, goal_);
        prey.minGoalDist = std::min(prey.minGoalDist, std::max(0.0f, d - gr - prey.radius));
        if (d <= gr + prey.radius) {
            prey.alive = false;
            prey.rescued = true;
            prey.rescueTime = time_;
            prey.speed = 0.0f;
            ++rescued_;
        }
    }
    if (rescued_ >= winThreshold()) {
        outcome_ = Outcome::PreyReachedGoal;
        return;
    }
    if (aliveCount(Team::Prey) == 0) {
        outcome_ = rescued_ > 0 ? Outcome::HuntersTooFewRescued : Outcome::HuntersCaughtAll;
        return;
    }
    // Frueh entschieden (v11): selbst wenn alle uebrigen Gejagten durchkommen, reicht es nicht mehr -> die Jaeger haben gewonnen
    if (cfg_.world.earlyDecision && rescued_ + aliveCount(Team::Prey) < winThreshold()) {
        outcome_ = Outcome::HuntersTooFewRescued;
        return;
    }

    // Shaping-Statistik: wie nah sind die Jaeger an der naechsten Beute?
    const float diag = cfg_.diagonal();
    for (int h = 0; h < hCount; ++h) {
        const Agent& hunter = agents_[static_cast<size_t>(hFirst + h)];
        float best = kInf;
        for (int p = 0; p < pCount; ++p) {
            const Agent& prey = agents_[static_cast<size_t>(pFirst + p)];
            if (prey.alive) best = std::min(best, distance(hunter.pos, prey.pos));
        }
        if (best < kInf) {
            closenessSum_ += 1.0 - std::min(1.0f, best / diag);
            ++closenessSamples_;
        }
    }
}

void World::step(const Brain& hunter, const Brain& prey) {
    if (finished()) return;
    // Entscheidung nur jeden N-ten Schritt (v11, world.decision_interval); bei Handsteuerung immer
    if (human_ >= 0 || steps_ % std::max(1, cfg_.world.decisionInterval) == 0) decide(hunter, prey);
    move();
    time_ += cfg_.dt();
    ++steps_;
    checkEvents();
    if (!finished() && time_ >= cfg_.world.timeLimit) outcome_ = Outcome::HuntersTimeout;
    perceive();
}

} // namespace hp
