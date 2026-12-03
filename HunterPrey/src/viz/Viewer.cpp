// Simulationsfenster mit raylib: Hier zeigen die trainierten Gehirne, was sie gelernt haben.
#include "viz/Viewer.h"

#include "app/Paths.h"
#include "core/Config.h"
#include "core/Random.h"
#include "evo/Evolution.h"
#include "io/BrainIO.h"
#include "sim/World.h"

#include "raylib.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace hp {

namespace {

namespace fs = std::filesystem;

const Color kBg{14, 16, 22, 255};
const Color kField{24, 28, 36, 255};
const Color kGrid{32, 37, 47, 255};
const Color kObstacle{70, 78, 94, 255};
const Color kObstacleEdge{110, 120, 140, 255};
const Color kGoal{250, 204, 21, 255};
const Color kHunter{239, 68, 68, 255};
const Color kPrey{34, 197, 94, 255};
const Color kText{226, 232, 240, 255};
const Color kMuted{148, 163, 184, 255};
const Color kPanel{20, 23, 30, 255};
const Color kAccent{96, 165, 250, 255};

Color teamColor(Team t) { return t == Team::Hunter ? kHunter : kPrey; }

struct BrainSlot {
    Team team = Team::Hunter;
    std::vector<fs::path> files;
    int index = -1;
    NeuralNet net;
    BrainSpec spec;
    std::string label;
    std::string error;

    void refresh(const fs::path& dir, const std::string& species, const std::string& preferred) {
        std::error_code ec;
        files = listBrains(dir, species);
        index = -1;
        const fs::path latest = latestBrain(dir, species);
        for (size_t i = 0; i < files.size(); ++i)
            if (!latest.empty() && fs::equivalent(files[i], latest, ec)) index = static_cast<int>(i);
        if (index < 0 && !files.empty()) index = static_cast<int>(files.size()) - 1;
        if (!preferred.empty()) {
            fs::path p(preferred);
            if (!fs::exists(p, ec) && fs::exists(dir / p, ec)) p = dir / p;
            bool found = false;
            for (size_t i = 0; i < files.size(); ++i)
                if (fs::equivalent(files[i], p, ec)) { index = static_cast<int>(i); found = true; }
            if (!found && fs::exists(p, ec)) {
                files.push_back(p);
                index = static_cast<int>(files.size()) - 1;
            }
        }
    }

    void makeRandom(const Config& cfg) {
        spec = World::specFromConfig(cfg);
        const auto topo = World::topology(cfg, team, spec);
        Rng rng(team == Team::Hunter ? 11 : 22);
        Genome g;
        initGenome(g, topo, rng);
        net = NeuralNet(topo);
        net.setWeights(g.weights);
        label = "Zufallsgehirn (untrainiert)";
    }

    void load(const Config& cfg, const fs::path& brainsDir) {
        error.clear();
        if (index < 0 || index >= static_cast<int>(files.size())) { makeRandom(cfg); return; }
        BrainFile bf;
        std::string err;
        const fs::path& p = files[static_cast<size_t>(index)];
        if (!loadBrain(p, bf, &err)) { error = err; makeRandom(cfg); return; }
        if (!World::compatible(cfg, team, bf.layers, bf.spec)) {
            error = p.filename().string() + " passt nicht zur config.ini";
            makeRandom(cfg);
            return;
        }
        net = NeuralNet(bf.layers);
        net.setWeights(bf.weights);
        spec = bf.spec;
        label = brainDisplayName(brainsDir, p) + "  (Gen " + std::to_string(bf.generation) + ")";
    }

    std::string specText() const {
        if (spec.inputVersion < 2) return "altes Format, ohne Teamspeicher";
        std::string t = spec.sharedSlots == 0 ? "ohne Teamspeicher" : "Team " + std::to_string(spec.sharedSlots);
        if (spec.privateSlots > 0) t += ", privat " + std::to_string(spec.privateSlots);
        if (spec.outboxSlots > 0) t += ", Fach " + std::to_string(spec.outboxSlots);
        return t;
    }
    std::string extrasText() const {   // Zusatz-Eingaben (eigene Zeile, sonst zu breit)
        std::string t;
        auto add = [&](const std::string& x) { t += (t.empty() ? "+ " : ", ") + x; };
        if (spec.roleInput) add("Rolle");
        if (spec.enemyVelocity) add("Gegnerbewegung");
        if (spec.mapGrid > 0) add("Karte " + std::to_string(spec.mapGrid) + "x" + std::to_string(spec.mapGrid));
        if (spec.recurrentUnits > 0) add("Rueckkopplung " + std::to_string(spec.recurrentUnits));
        if (spec.ping) add("Ping");
        return t;
    }

    bool step(int delta) {
        if (files.empty()) return false;
        const int n = static_cast<int>(files.size());
        const int ni = std::clamp(index + delta, 0, n - 1);
        if (ni == index) return false;
        index = ni;
        return true;
    }
};

struct View {
    float scale = 1.0f;
    float ox = 0.0f, oy = 0.0f;
    Vector2 toScreen(Vec2 p) const { return {ox + p.x * scale, oy + p.y * scale}; }
    Vec2 toWorld(Vector2 s) const { return {(s.x - ox) / scale, (s.y - oy) / scale}; }
};

Color rayColor(HitType t) {
    switch (t) {
        case HitType::Wall:
        case HitType::Obstacle: return Fade(kMuted, 0.55f);
        case HitType::Hunter: return Fade(kHunter, 0.85f);
        case HitType::Prey: return Fade(kPrey, 0.85f);
        default: return Fade(kMuted, 0.18f);
    }
}

void drawAgentRays(const World& w, const View& v, const Agent& a) {
    for (const RayHit& r : a.rays) {
        const Vec2 dir = Vec2::fromAngle(a.heading + r.relAngle);
        const Vec2 end = a.pos + dir * r.dist;
        DrawLineEx(v.toScreen(a.pos), v.toScreen(end), 1.0f, rayColor(r.type));
        if (r.type != HitType::None) DrawCircleV(v.toScreen(end), 2.5f, rayColor(r.type));
        if (r.goalDist >= 0.0f) DrawCircleV(v.toScreen(a.pos + dir * r.goalDist), 3.0f, kGoal);
    }
    (void)w;
}

void drawCone(const World& w, const View& v, const Agent& a) {
    const SpeciesConfig& sc = w.config().species(a.team);
    const float start = (a.heading * kRadToDeg) - sc.fovDeg * 0.5f;
    const float end = (a.heading * kRadToDeg) + sc.fovDeg * 0.5f;
    DrawCircleSector(v.toScreen(a.pos), sc.viewRange * v.scale, start, end, 48, Fade(teamColor(a.team), 0.07f));
    DrawCircleLines(static_cast<int>(v.toScreen(a.pos).x), static_cast<int>(v.toScreen(a.pos).y),
                    w.config().senses.nearSenseRadius * v.scale, Fade(teamColor(a.team), 0.25f));
}

} // namespace

int runViewer(const Config& cfg, const Paths& paths, const std::string& hunterPath, const std::string& preyPath) {
    BrainSlot hs, ps;
    hs.team = Team::Hunter;
    ps.team = Team::Prey;
    hs.refresh(paths.brains, cfg.hunter.name, hunterPath);
    ps.refresh(paths.brains, cfg.prey.name, preyPath);
    hs.load(cfg, paths.brains);
    ps.load(cfg, paths.brains);

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1440, 860, "Jaeger & Gejagte - Simulation");
    SetWindowMinSize(960, 600);
    SetTargetFPS(60);
    SetExitKey(KEY_ESCAPE);

    World world(cfg);
    const uint64_t baseSeed = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    uint64_t round = 0;
    int hunterWins = 0, preyWins = 0;
    bool paused = false, autoNext = true, showMemory = true, showCone = true, showHelp = true;
    int rayMode = 1;          // 0 aus, 1 ausgewaehlte Kreatur, 2 alle
    int muteMode = 0;         // Abhoer-Test: 0 keiner, 1 Jaeger stumm, 2 Gejagte stumm, 3 beide
    // Menschen-Modus
    int human = -1;           // Index der selbst gesteuerten Kreatur (-1 = keine)
    int fogMode = 0;          // 0 alles sichtbar, 1 nur was dein Team sieht, 2 nur was du selbst siehst
    float speedBeforeHuman = 1.0f;
    struct HumanStats { int rounds = 0, wins = 0, caught = 0, rescued = 0, kills = 0; };
    HumanStats hstats[2];     // [0] als Jaeger, [1] als Gejagter
    int selected = 0;
    float speed = 1.0f;
    double acc = 0.0;
    float endTimer = 0.0f;
    bool counted = false;
    const float dt = cfg.dt();

    auto newRound = [&]() {
        world.reset(hashCombine(baseSeed, round++));
        if (human >= static_cast<int>(world.agents().size())) human = -1;
        world.setHumanControl(human);
        counted = false;
        endTimer = 0.0f;
        acc = 0.0;
        if (selected >= static_cast<int>(world.agents().size())) selected = 0;
    };
    auto resetScore = [&]() { hunterWins = 0; preyWins = 0; };
    newRound();

    while (!WindowShouldClose()) {
        const float frameDt = GetFrameTime();
        const int sw = GetScreenWidth(), sh = GetScreenHeight();
        const float panelW = 330.0f, margin = 16.0f;

        View view;
        {
            const float areaW = static_cast<float>(sw) - panelW - 2.0f * margin;
            const float areaH = static_cast<float>(sh) - 2.0f * margin;
            view.scale = std::max(0.05f, std::min(areaW / cfg.world.width, areaH / cfg.world.height));
            view.ox = margin + (areaW - cfg.world.width * view.scale) * 0.5f;
            view.oy = margin + (areaH - cfg.world.height * view.scale) * 0.5f;
        }

        // ---------------- Eingabe
        if (IsKeyPressed(KEY_SPACE)) paused = !paused;
        // P: ausgewaehlte Kreatur selbst steuern / wieder abgeben
        if (IsKeyPressed(KEY_P)) {
            if (human >= 0) {
                human = -1;
                speed = speedBeforeHuman;
            } else {
                human = selected;
                speedBeforeHuman = speed;
                speed = 1.0f;   // Echtzeit
            }
            world.setHumanControl(human);
        }
        if (IsKeyPressed(KEY_F)) fogMode = (fogMode + 1) % 3;
        const bool humanActive = human >= 0;
        if (!humanActive && IsKeyPressed(KEY_UP)) speed = std::min(64.0f, speed * 2.0f);
        if (!humanActive && IsKeyPressed(KEY_DOWN)) speed = std::max(0.125f, speed * 0.5f);
        if (humanActive) {
            // Steuerung: W/Pfeil hoch = laufen, A/D bzw. Pfeil links/rechts = drehen
            const float turn = ((IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) ? 1.0f : 0.0f) -
                               ((IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) ? 1.0f : 0.0f);
            const float thrust = (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) ? 1.0f : 0.0f;
            world.setHumanInput(turn, thrust);
        }
        if (IsKeyPressed(KEY_N)) newRound();
        if (IsKeyPressed(KEY_R)) rayMode = (rayMode + 1) % 3;
        if (IsKeyPressed(KEY_M)) showMemory = !showMemory;
        if (IsKeyPressed(KEY_V)) showCone = !showCone;
        if (IsKeyPressed(KEY_H)) showHelp = !showHelp;
        if (IsKeyPressed(KEY_K)) muteMode = (muteMode + 1) % 4;
        if (IsKeyPressed(KEY_ENTER)) autoNext = !autoNext;
        if (IsKeyPressed(KEY_TAB)) {
            const int n = static_cast<int>(world.agents().size());
            for (int k = 1; k <= n; ++k) {
                const int c = (selected + k) % n;
                if (world.agents()[static_cast<size_t>(c)].alive) { selected = c; break; }
            }
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            const Vec2 m = view.toWorld(GetMousePosition());
            float best = 30.0f / view.scale;
            for (size_t i = 0; i < world.agents().size(); ++i) {
                const float d = distance(world.agents()[i].pos, m);
                if (d < best) { best = d; selected = static_cast<int>(i); }
            }
        }
        bool brainChanged = false;
        if (IsKeyPressed(KEY_Q)) brainChanged |= hs.step(-1);
        if (IsKeyPressed(KEY_E)) brainChanged |= hs.step(+1);
        if (!humanActive && IsKeyPressed(KEY_A)) brainChanged |= ps.step(-1);
        if (!humanActive && IsKeyPressed(KEY_D)) brainChanged |= ps.step(+1);
        if (IsKeyPressed(KEY_L)) {   // Liste neu einlesen, neueste Gehirne waehlen
            hs.refresh(paths.brains, cfg.hunter.name, "");
            ps.refresh(paths.brains, cfg.prey.name, "");
            brainChanged = true;
        }
        if (brainChanged) {
            hs.load(cfg, paths.brains);
            ps.load(cfg, paths.brains);
            resetScore();
            newRound();
        }

        // ---------------- Simulation
        if (!world.finished()) {
            bool singleStep = paused && !humanActive && IsKeyPressed(KEY_RIGHT);
            if (!paused) acc += static_cast<double>(frameDt) * speed;
            int steps = 0;
            const Brain hb{&hs.net, hs.spec, (muteMode & 1) != 0}, pb{&ps.net, ps.spec, (muteMode & 2) != 0};
            if (singleStep) { world.step(hb, pb); }
            while (!paused && acc >= dt && steps < 4000 && !world.finished()) {
                world.step(hb, pb);
                acc -= dt;
                ++steps;
            }
            if (steps >= 4000) acc = 0.0;
        }
        if (world.finished()) {
            if (!counted) {
                if (world.outcome() == Outcome::PreyReachedGoal) ++preyWins;
                else ++hunterWins;
                if (human >= 0) {
                    const Agent& me = world.agents()[static_cast<size_t>(human)];
                    HumanStats& hs2 = hstats[teamIndex(me.team)];
                    ++hs2.rounds;
                    const bool preyWon = world.outcome() == Outcome::PreyReachedGoal;
                    if ((me.team == Team::Prey) == preyWon) ++hs2.wins;
                    if (me.deathTime >= 0.0f) ++hs2.caught;
                    if (me.rescued) ++hs2.rescued;
                    hs2.kills += me.kills;
                }
                counted = true;
            }
            if (!paused) endTimer += frameDt;
            const float delay = speed >= 8.0f ? 0.4f : 2.0f;
            if (autoNext && endTimer > delay) newRound();
        }

        // ---------------- Zeichnen
        BeginDrawing();
        ClearBackground(kBg);

        const Vector2 fieldPos = view.toScreen({0, 0});
        const Rectangle field{fieldPos.x, fieldPos.y, cfg.world.width * view.scale, cfg.world.height * view.scale};
        DrawRectangleRec(field, kField);
        for (float x = 50.0f; x < cfg.world.width; x += 50.0f)
            DrawLineV(view.toScreen({x, 0}), view.toScreen({x, cfg.world.height}), kGrid);
        for (float y = 50.0f; y < cfg.world.height; y += 50.0f)
            DrawLineV(view.toScreen({0, y}), view.toScreen({cfg.world.width, y}), kGrid);
        DrawRectangleLinesEx(field, 2.0f, kObstacleEdge);

        // Ziel (im Nebel fuer menschliche Gejagte erst sichtbar, wenn das Team es entdeckt hat)
        const bool hideZone = human >= 0 && fogMode > 0 &&
                              world.agents()[static_cast<size_t>(human)].team == Team::Prey &&
                              !world.knowledge(Team::Prey).goalKnown;
        if (!hideZone) {
            const bool preyKnows = world.knowledge(Team::Prey).goalKnown;
            const Vector2 g = view.toScreen(world.goal());
            const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTime()) * 3.0f);
            const float r = world.goalRadius() * view.scale;
            DrawCircleV(g, r * (1.0f + 0.25f * pulse), Fade(kGoal, 0.10f));
            DrawCircleV(g, r, Fade(kGoal, preyKnows ? 0.55f : 0.18f));
            DrawCircleLines(static_cast<int>(g.x), static_cast<int>(g.y), r, kGoal);
            const char* txt = preyKnows ? "RETTUNGSZONE (entdeckt)" : "RETTUNGSZONE (unbekannt)";
            DrawText(txt, static_cast<int>(g.x - MeasureText(txt, 12) / 2), static_cast<int>(g.y + r + 4), 12, kGoal);
        }

        // Hindernisse
        for (const auto& o : world.obstacles()) {
            const Vector2 a = view.toScreen(o.min);
            const Rectangle rr{a.x, a.y, (o.max.x - o.min.x) * view.scale, (o.max.y - o.min.y) * view.scale};
            DrawRectangleRec(rr, kObstacle);
            DrawRectangleLinesEx(rr, 1.5f, kObstacleEdge);
        }

        const auto& agents = world.agents();
        if (selected >= static_cast<int>(agents.size())) selected = 0;

        // Nebel: Was darf der Mensch sehen? (gleiche Informationen wie die KI an seiner Stelle)
        const bool fog = human >= 0 && fogMode > 0;
        const Team myTeam = human >= 0 ? agents[static_cast<size_t>(human)].team : Team::Hunter;
        auto visible = [&](size_t i) {
            if (!fog) return true;
            const Agent& a = agents[i];
            if (a.team == myTeam) return true;                       // eigenes Team immer
            const TeamKnowledge& k = world.knowledge(myTeam);
            if (fogMode == 1)                                        // Team-Sicht (geteiltes Teamwissen)
                return k.enemies[static_cast<size_t>(a.indexInTeam)].seenNow;
            const Agent& me = agents[static_cast<size_t>(human)];    // nur eigene Augen
            return me.alive && world.canSee(me, a.pos, a.radius);
        };

        BeginScissorMode(static_cast<int>(field.x), static_cast<int>(field.y),
                         static_cast<int>(field.width), static_cast<int>(field.height));
        if (showCone && agents[static_cast<size_t>(selected)].alive && (!fog || agents[static_cast<size_t>(selected)].team == myTeam))
            drawCone(world, view, agents[static_cast<size_t>(selected)]);

        // Sehstrahlen
        for (size_t i = 0; i < agents.size(); ++i) {
            const Agent& a = agents[i];
            if (!a.alive || (fog && a.team != myTeam)) continue;
            if (rayMode == 2 || (rayMode == 1 && static_cast<int>(i) == selected)) drawAgentRays(world, view, a);
        }

        // Teamwissen: Sichtlinien der Spotter und erinnerte Positionen
        if (showMemory) {
            for (Team t : {Team::Hunter, Team::Prey}) {
                if (fog && t != myTeam) continue;   // im Nebel nur das Wissen des eigenen Teams
                const TeamKnowledge& k = world.knowledge(t);
                const Team e = enemyOf(t);
                const Color c = teamColor(t);
                for (size_t j = 0; j < k.enemies.size(); ++j) {
                    const MemoryEntry& m = k.enemies[j];
                    if (!m.valid) continue;
                    const Vector2 p = view.toScreen(m.pos);
                    const float rr = (cfg.species(e).radius + 6.0f) * view.scale;
                    if (m.vel.length() > 1.0f) {   // beobachtete Bewegung (0,6 s voraus)
                        const Vector2 tip = view.toScreen(m.pos + m.vel * 0.6f);
                        DrawLineEx(p, tip, 1.5f, Fade(c, 0.6f));
                        DrawCircleV(tip, 2.5f, Fade(c, 0.6f));
                    }
                    if (m.seenNow && m.spotter >= 0) {
                        DrawLineEx(view.toScreen(agents[static_cast<size_t>(m.spotter)].pos), p, 1.2f, Fade(c, 0.35f));
                        DrawCircleLines(static_cast<int>(p.x), static_cast<int>(p.y), rr, Fade(c, 0.9f));
                    } else {
                        const float fresh = clamp01(1.0f - (world.time() - m.time) / cfg.senses.memoryDuration);
                        DrawCircleLines(static_cast<int>(p.x), static_cast<int>(p.y), rr, Fade(c, 0.25f + 0.5f * fresh));
                        DrawText("?", static_cast<int>(p.x - 3), static_cast<int>(p.y - 6), 12, Fade(c, 0.3f + 0.6f * fresh));
                    }
                }
            }
        }

        // Kreaturen
        for (size_t i = 0; i < agents.size(); ++i) {
            const Agent& a = agents[i];
            const Vector2 p = view.toScreen(a.pos);
            const float r = a.radius * view.scale;
            const Color c = teamColor(a.team);
            if (!visible(i)) continue;
            if (static_cast<int>(i) == human) {   // Markierung "DU"
                DrawCircleLines(static_cast<int>(p.x), static_cast<int>(p.y), r + 9.0f, kGoal);
                DrawText("DU", static_cast<int>(p.x - 8), static_cast<int>(p.y - r - 24), 14, kGoal);
            }
            if (a.rescued) {   // gerettet: Ring an der Stelle, an der die Zone erreicht wurde
                DrawCircleLines(static_cast<int>(p.x), static_cast<int>(p.y), r + 2.0f, Fade(c, 0.9f));
                DrawCircleV(p, r * 0.5f, Fade(c, 0.6f));
                continue;
            }
            if (!a.alive) {
                const float s = r * 0.8f;
                DrawLineEx({p.x - s, p.y - s}, {p.x + s, p.y + s}, 2.0f, Fade(c, 0.35f));
                DrawLineEx({p.x - s, p.y + s}, {p.x + s, p.y - s}, 2.0f, Fade(c, 0.35f));
                continue;
            }
            if (static_cast<int>(i) == selected) DrawCircleV(p, r + 5.0f, Fade(kText, 0.25f));
            DrawCircleV(p, r, c);
            const Vec2 tip = a.pos + Vec2::fromAngle(a.heading) * (a.radius * 1.9f);
            DrawLineEx(p, view.toScreen(tip), 2.5f, kText);
            // Teamsignal als kleiner Punkt (blau negativ, weiss positiv)
            if (cfg.senses.communication) {
                const float s = std::clamp(a.signal, -1.0f, 1.0f);
                const Color sc = s >= 0 ? Fade(WHITE, 0.2f + 0.8f * s) : Fade(kAccent, 0.2f - 0.8f * s);
                DrawCircleV(p, std::max(1.5f, r * 0.35f), sc);
            }
        }

        EndScissorMode();

        // Ergebnis-Banner
        if (world.finished()) {
            const char* txt = outcomeName(world.outcome());
            const int fs = 30;
            const int tw = MeasureText(txt, fs);
            const float cx = field.x + field.width * 0.5f, cy = field.y + 40.0f;
            DrawRectangleRounded({cx - tw / 2.0f - 20, cy - 10, tw + 40.0f, fs + 20.0f}, 0.3f, 8, Fade(BLACK, 0.7f));
            DrawText(txt, static_cast<int>(cx - tw / 2.0f), static_cast<int>(cy), fs,
                     world.outcome() == Outcome::PreyReachedGoal ? kPrey : kHunter);
        }
        if (paused) DrawText("PAUSE", static_cast<int>(field.x + 12), static_cast<int>(field.y + 10), 24, kGoal);
        if (human >= 0) {
            const Agent& me = agents[static_cast<size_t>(human)];
            const char* st = me.rescued ? "Du bist gerettet!" : (!me.alive ? "Du wurdest gefressen" : nullptr);
            if (st) DrawText(st, static_cast<int>(field.x + 12), static_cast<int>(field.y + field.height - 34), 24, kGoal);
        }

        // ---------------- Seitenleiste
        const float px = static_cast<float>(sw) - panelW;
        DrawRectangle(static_cast<int>(px), 0, static_cast<int>(panelW), sh, kPanel);
        int y = 18;
        const int x = static_cast<int>(px) + 18;
        auto text = [&](const std::string& s, int size, Color c, int gap = 6) {
            DrawText(s.c_str(), x, y, size, c);
            y += size + gap;
        };
        char buf[256];
        text("JAEGER & GEJAGTE", 22, kText, 12);

        text("Jaeger-Gehirn  [Q/E]", 14, kHunter, 2);
        text(hs.label, 14, kText, 2);
        text(hs.specText(), 12, kMuted, 2);
        if (!hs.extrasText().empty()) text(hs.extrasText(), 12, kMuted, 2);
        if (!hs.error.empty()) text(hs.error, 12, kGoal, 2);
        y += 8;
        text("Gejagten-Gehirn  [A/D]", 14, kPrey, 2);
        text(ps.label, 14, kText, 2);
        text(ps.specText(), 12, kMuted, 2);
        if (!ps.extrasText().empty()) text(ps.extrasText(), 12, kMuted, 2);
        if (!ps.error.empty()) text(ps.error, 12, kGoal, 2);
        y += 12;

        std::snprintf(buf, sizeof(buf), "Stand  Jaeger %d : %d Gejagte", hunterWins, preyWins);
        text(buf, 18, kText, 4);
        std::snprintf(buf, sizeof(buf), "Runde %llu", static_cast<unsigned long long>(round));
        text(buf, 14, kMuted, 10);

        // Menschen-Modus
        if (human >= 0) {
            const Agent& me = agents[static_cast<size_t>(human)];
            std::snprintf(buf, sizeof(buf), "DU steuerst: %s %d   [P = abgeben]",
                          me.team == Team::Hunter ? "Jaeger" : "Gejagter", me.indexInTeam + 1);
            text(buf, 16, kGoal, 3);
            const char* fm[] = {"Nebel aus (du siehst alles)", "Nebel: Team-Sicht", "Nebel: nur eigene Augen"};
            text(std::string(fm[fogMode]) + "  [F]", 13, kMuted, 3);
            text("W/Pfeil hoch laufen, A/D bzw. Pfeile drehen", 12, kMuted, 6);
        } else {
            text("P = ausgewaehlte Kreatur selbst steuern", 13, kGoal, 6);
        }
        for (int t = 0; t < 2; ++t) {
            const HumanStats& h = hstats[t];
            if (h.rounds == 0) continue;
            if (t == 0)
                std::snprintf(buf, sizeof(buf), "Du als Jaeger: %d/%d Siege, %d gefressen", h.wins, h.rounds, h.kills);
            else
                std::snprintf(buf, sizeof(buf), "Du als Gejagter: %d/%d Siege, %d gerettet, %d gefressen",
                              h.wins, h.rounds, h.rescued, h.caught);
            text(buf, 13, kText, 3);
        }
        y += 8;

        std::snprintf(buf, sizeof(buf), "Zeit      %5.1f / %.0f s", world.time(), cfg.world.timeLimit);
        text(buf, 16, kText);
        std::snprintf(buf, sizeof(buf), "Gerettet  %d  (Sieg ab %d)", world.rescuedCount(), world.winThreshold());
        text(buf, 16, kPrey);
        std::snprintf(buf, sizeof(buf), "Gefressen %d   auf dem Feld %d", world.caughtCount(), world.aliveCount(Team::Prey));
        text(buf, 16, kText);
        std::snprintf(buf, sizeof(buf), "Tempo     %gx%s", static_cast<double>(speed), paused ? "  (Pause)" : "");
        text(buf, 16, kText);
        if (muteMode != 0) {
            const char* mt[] = {"", "Jaeger STUMM", "Gejagte STUMM", "beide Teams STUMM"};
            text(std::string("Abhoer-Test: ") + mt[muteMode], 14, kGoal, 4);
        }
        text(std::string("Ziel fuer Gejagte: ") + (world.knowledge(Team::Prey).goalKnown ? "entdeckt" : "unbekannt"), 14,
             world.knowledge(Team::Prey).goalKnown ? kGoal : kMuted, 12);

        // Ausgewaehlte Kreatur
        {
            const Agent& a = agents[static_cast<size_t>(selected)];
            text(std::string("Auswahl: ") + (a.team == Team::Hunter ? "Jaeger " : "Gejagter ") +
                 std::to_string(a.indexInTeam + 1) + (a.alive ? "" : " (gefressen)"), 16, teamColor(a.team), 4);
            std::snprintf(buf, sizeof(buf), "Tempo %.0f   Drehung %+.2f   Schub %.2f", a.speed, a.turnCmd, a.thrustCmd);
            text(buf, 13, kMuted, 3);
            std::snprintf(buf, sizeof(buf), "Signal %+.2f   %s", a.signal,
                          a.team == Team::Hunter ? (std::string("Beute: ") + std::to_string(a.kills)).c_str() : "");
            text(buf, 13, kMuted, 3);
            int known = 0;
            for (const auto& m : world.knowledge(a.team).enemies) known += m.valid ? 1 : 0;
            std::snprintf(buf, sizeof(buf), "Team kennt %d Gegner-Position(en)", known);
            text(buf, 13, kMuted, 6);
            // Speicher als Balken (-1 .. +1): Team, privat, eigenes Fach
            auto bars = [&](const char* title, const std::vector<float>& mem) {
                if (mem.empty()) return;
                DrawText(title, x, y + 1, 13, kMuted);
                const int bw = 30, bh = 14, bx0 = x + 86;
                for (size_t m = 0; m < mem.size(); ++m) {
                    const int bx = bx0 + static_cast<int>(m) * (bw + 5);
                    DrawRectangleLines(bx, y, bw, bh, Fade(kMuted, 0.6f));
                    const float v = std::clamp(mem[m], -1.0f, 1.0f);
                    const int mid = bx + bw / 2;
                    const int len = static_cast<int>(std::fabs(v) * (bw / 2 - 1));
                    DrawRectangle(v >= 0 ? mid : mid - len, y + 2, len, bh - 4, v >= 0 ? kText : kAccent);
                }
                y += bh + 6;
            };
            bars("Teamspeicher", world.knowledge(a.team).shared);
            bars("Privat", a.privMem);
            bars("Eigenes Fach", a.outbox);
            // Zusatz-Eingaben (v9): Rolle und Kartenraster, so wie das Gehirn sie bekommt
            const BrainSpec& asp = a.team == Team::Hunter ? hs.spec : ps.spec;
            if (asp.roleInput) {
                const int cnt = world.teamSize(a.team);
                std::snprintf(buf, sizeof(buf), "Rolle %d von %d", a.indexInTeam + 1, cnt);
                text(buf, 13, kMuted, 3);
            }
            if (asp.mapGrid > 0 && a.alive) {
                const int n = asp.mapGrid;
                std::vector<float> grid(static_cast<size_t>(n * n));
                world.mapGrid(a, n, asp.mapRange, grid.data());
                DrawText("Karte", x, y + 1, 13, kMuted);
                DrawText("(vorne oben)", x, y + 16, 11, Fade(kMuted, 0.7f));
                const int cs = std::max(6, 60 / n), gx0 = x + 86;
                for (int r = 0; r < n; ++r)
                    for (int c = 0; c < n; ++c) {
                        const float v = grid[static_cast<size_t>(r * n + c)];
                        const int gx = gx0 + c * (cs + 1), gy = y + r * (cs + 1);
                        DrawRectangle(gx, gy, cs, cs, v > 0 ? Fade(kObstacleEdge, 0.25f + 0.75f * v) : Fade(kField, 1.0f));
                        DrawRectangleLines(gx, gy, cs, cs, Fade(kMuted, 0.3f));
                    }
                const int mid = gx0 + (n / 2) * (cs + 1) + cs / 2, midY = y + (n / 2) * (cs + 1) + cs / 2;
                DrawCircle(mid, midY, 3.0f, teamColor(a.team));
                DrawLine(mid, midY, mid, midY - cs, teamColor(a.team));
                y += n * (cs + 1) + 6;
            }
            y += 8;
        }

        // Legende
        text("Legende", 15, kText, 4);
        text("Ring + Linie: Gegner gerade gesichtet", 12, kMuted, 2);
        text("Ring + ?: erinnerte Position (Teamwissen)", 12, kMuted, 2);
        text("Punkt im Koerper: Teamsignal", 12, kMuted, 12);

        if (showHelp) {
            text("Steuerung", 15, kText, 4);
            const char* help[] = {
                "Leertaste  Pause      Pfeil rechts  1 Schritt",
                "Pfeil hoch/runter     Tempo",
                "N  neue Runde         Enter  Auto-Weiter",
                "R  Strahlen (aus/Auswahl/alle)",
                "M  Teamwissen         V  Sichtfeld",
                "Tab / Klick  Kreatur auswaehlen",
                "Q/E  Jaeger-Gehirn    A/D  Gejagten-Gehirn",
                "L  neueste Gehirne laden   H  Hilfe",
                "K  Kommunikation stumm (Abhoer-Test)",
                "P  selbst steuern (WASD/Pfeile)   F  Nebel",
            };
            for (const char* h : help) text(h, 12, kMuted, 3);
            std::snprintf(buf, sizeof(buf), "Auto-Weiter: %s", autoNext ? "an" : "aus");
            text(buf, 12, kMuted, 3);
        }

        EndDrawing();
    }

    CloseWindow();
    return 0;
}

} // namespace hp
