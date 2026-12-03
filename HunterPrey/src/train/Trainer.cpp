#include "train/Trainer.h"

#include "core/Parallel.h"
#include "evo/BrainTransfer.h"
#include "io/BrainIO.h"
#include "nn/NeuralNet.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>

namespace hp {

std::atomic<bool> g_stopRequested{false};

namespace {
extern "C" void onSigint(int) {
    g_stopRequested = true;
    std::signal(SIGINT, SIG_DFL);   // zweites Strg+C beendet sofort
}

// ----- kleine Binaer-Hilfen fuer den Checkpoint
template <class T> void put(std::ofstream& o, const T& v) { o.write(reinterpret_cast<const char*>(&v), sizeof(T)); }
template <class T> bool get(std::ifstream& i, T& v) { i.read(reinterpret_cast<char*>(&v), sizeof(T)); return static_cast<bool>(i); }
void putVec(std::ofstream& o, const std::vector<float>& v) {
    put<uint64_t>(o, v.size());
    if (!v.empty()) o.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(float)));
}
bool getVec(std::ifstream& i, std::vector<float>& v) {
    uint64_t n = 0;
    if (!get(i, n) || n > (1ull << 28)) return false;
    v.resize(static_cast<size_t>(n));
    if (n) i.read(reinterpret_cast<char*>(v.data()), static_cast<std::streamsize>(n * sizeof(float)));
    return static_cast<bool>(i);
}
void putInts(std::ofstream& o, const std::vector<int>& v) {
    put<uint64_t>(o, v.size());
    for (int x : v) put<int32_t>(o, x);
}
bool getInts(std::ifstream& i, std::vector<int>& v) {
    uint64_t n = 0;
    if (!get(i, n) || n > 64) return false;
    v.resize(static_cast<size_t>(n));
    for (auto& x : v) { int32_t t; if (!get(i, t)) return false; x = t; }
    return true;
}
void putPop(std::ofstream& o, const Population& p) {
    put<uint64_t>(o, p.genomes.size());
    for (const auto& g : p.genomes) putVec(o, g.weights);
}
bool getPop(std::ifstream& i, Population& p, const std::vector<int>& layers) {
    uint64_t n = 0;
    if (!get(i, n) || n > 100000) return false;
    p.layers = layers;
    p.genomes.assign(static_cast<size_t>(n), Genome{});
    const size_t expected = NeuralNet::weightCount(layers);
    for (auto& g : p.genomes)
        if (!getVec(i, g.weights) || g.weights.size() != expected) return false;
    return true;
}
void putHof(std::ofstream& o, const HallOfFame& h) {
    put<uint64_t>(o, h.entries().size());
    for (const auto& e : h.entries()) { put<int32_t>(o, e.generation); putVec(o, e.weights); }
}
bool getHof(std::ifstream& i, HallOfFame& h, size_t expected) {
    uint64_t n = 0;
    if (!get(i, n) || n > 100000) return false;
    h.entries().clear();
    for (uint64_t k = 0; k < n; ++k) {
        HallOfFame::Entry e;
        int32_t g;
        if (!get(i, g) || !getVec(i, e.weights) || e.weights.size() != expected) return false;
        e.generation = g;
        h.entries().push_back(std::move(e));
    }
    return true;
}

constexpr uint32_t kMagic = 0x4B435048;   // "HPCK"
constexpr uint32_t kVersion = 8;

// Statistik-Layout von Checkpoint-Version 2 (zum Fortsetzen aelterer Laeufe)
struct GenerationStatsV2 {
    int generation;
    float hunterBest, hunterAvg, preyBest, preyAvg;
    float trainHunterWinRate, duelHunterWinRate, duelAvgDuration, duelCaughtRate, duelGoalFoundRate, duelRescuedRate;
    float seconds;
};

std::string topoText(const std::vector<int>& t) {
    std::string s;
    for (size_t i = 0; i < t.size(); ++i) s += (i ? "-" : "") + std::to_string(t[i]);
    return s;
}

std::string pct(float v) {
    char b[16];
    std::snprintf(b, sizeof(b), "%3.0f%%", v * 100.0f);
    return b;
}
} // namespace

void installStopHandler() {
    g_stopRequested = false;
    std::signal(SIGINT, onSigint);
}

Trainer::Trainer(const Config& cfg, const Paths& paths, const std::filesystem::path& runDir, unsigned threads)
    : cfg_(cfg), paths_(paths), runDir_(runDir), checkpointPath_(runDir / "checkpoint.bin"), threads_(threads),
      hofH_(cfg.evolution.hallOfFameSize, cfg.evolution.hofReservoir), hofP_(cfg.evolution.hallOfFameSize, cfg.evolution.hofReservoir),
      rng_(cfg.training.seed) {
    shaped_ = cfg;
    spec_ = World::specFromConfig(cfg_);
    topoH_ = World::topology(cfg_, Team::Hunter, spec_);
    topoP_ = World::topology(cfg_, Team::Prey, spec_);
}

float Trainer::shapingFor(int gen) const {
    const FitnessConfig& f = cfg_.fitness;
    if (f.shapingAnneal <= 0) return f.shapingStart;
    const float t = std::min(1.0f, static_cast<float>(std::max(0, gen - 1)) / static_cast<float>(f.shapingAnneal));
    return f.shapingStart + (f.shapingEnd - f.shapingStart) * t;
}

// Anteil der Spiele mit gratis geteiltem Teamwissen in dieser Generation: von knowledgeStart auf teamKnowledge
float Trainer::knowledgeFor(int gen) const {
    const SenseConfig& s = cfg_.senses;
    if (s.knowledgeAnneal <= 0) return s.teamKnowledge;
    // Ausblenden beginnt bei knowledgeFrom (Standard 0 = Lauf-Anfang); davor gilt knowledgeStart
    const float t = std::clamp(static_cast<float>(gen - 1 - s.knowledgeFrom) / static_cast<float>(s.knowledgeAnneal), 0.0f, 1.0f);
    return s.knowledgeStart + (s.teamKnowledge - s.knowledgeStart) * t;
}

void Trainer::initFresh() {
    rng_.reseed(cfg_.training.seed);
    hunters_.init(cfg_.evolution.populationSize, topoH_, rng_);
    prey_.init(cfg_.evolution.populationSize, topoP_, rng_);
    // Teamspeicher anfangs geschlossen -> kein Zufallsrauschen im Speicher
    if (spec_.gateThreshold > 0.0f || spec_.ownGateThreshold > 0.0f) {
        for (auto& g : hunters_.genomes) closeMemoryGates(g.weights, topoH_, spec_);
        for (auto& g : prey_.genomes) closeMemoryGates(g.weights, topoP_, spec_);
    }
    hofH_ = HallOfFame(cfg_.evolution.hallOfFameSize, cfg_.evolution.hofReservoir);
    hofP_ = HallOfFame(cfg_.evolution.hallOfFameSize, cfg_.evolution.hofReservoir);
    champH_.clear();
    champP_.clear();
    strongH_.clear();
    strongP_.clear();
    exH_ = Exploiters{};
    exP_ = Exploiters{};
    history_.clear();
    replays_.clear();
    generation_ = 0;
}

bool Trainer::seedFrom(const std::filesystem::path& dir, std::string& err) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) { err = "Ordner nicht gefunden: " + dir.string(); return false; }
    fromName_ = dir.filename().string();
    constexpr size_t kSnapshots = 10;   // so viele der neuesten Snapshots bilden die Startpopulation

    // Nutzt der Ursprungslauf schon einen Teamspeicher, behaelt der neue Lauf dessen Schreibregel.
    // Sonst wuerde sich das Verhalten der uebernommenen Gehirne aendern.
    {
        BrainFile probe;
        fs::path pf = dir / (cfg_.hunter.name + "_best.brain");
        if (!fs::exists(pf, ec)) {
            for (const auto& e : fs::directory_iterator(dir, ec))
                if (e.path().extension() == ".brain") { pf = e.path(); break; }
        }
        if (loadBrain(pf, probe, nullptr) && probe.spec.inputVersion >= 2 && probe.spec.sharedSlots > 0 &&
            probe.spec.gateThreshold != spec_.gateThreshold) {
            std::cout << "Hinweis: " << fromName_ << " nutzt den Teamspeicher bereits mit Ventil-Schwelle "
                      << probe.spec.gateThreshold << " - der neue Lauf uebernimmt diese Regel, "
                      << "damit die Gehirne unveraendert weiterspielen.\n";
            spec_.gateThreshold = probe.spec.gateThreshold;
        }
    }

    for (Team t : {Team::Hunter, Team::Prey}) {
        const std::string sp = cfg_.species(t).name;
        std::vector<fs::path> gens;
        fs::path best;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (!e.is_regular_file() || e.path().extension() != ".brain") continue;
            const std::string name = e.path().filename().string();
            if (name.rfind(sp + "_gen", 0) == 0) gens.push_back(e.path());
            else if (name == sp + "_best.brain") best = e.path();
        }
        std::sort(gens.begin(), gens.end());
        std::vector<fs::path> files;
        const size_t startIdx = gens.size() > kSnapshots ? gens.size() - kSnapshots : 0;
        for (size_t k = startIdx; k < gens.size(); ++k) files.push_back(gens[k]);
        if (!best.empty()) files.push_back(best);   // zuletzt = neuester Champion
        if (files.empty()) { err = "Keine Gehirne fuer '" + sp + "' in " + dir.string(); return false; }

        const std::vector<int>& topo = t == Team::Hunter ? topoH_ : topoP_;
        Population& pop = t == Team::Hunter ? hunters_ : prey_;
        HallOfFame& hof = t == Team::Hunter ? hofH_ : hofP_;
        std::vector<std::vector<float>> conv;
        std::cout << (t == Team::Hunter ? "Jaeger" : "Gejagte") << ": ";
        for (const auto& f : files) {
            BrainFile bf;
            std::string e;
            if (!loadBrain(f, bf, &e)) { err = e; return false; }
            std::vector<float> w;
            if (!convertBrain(cfg_, t, bf, spec_, w, e)) { err = f.filename().string() + ": " + e; return false; }
            conv.push_back(w);
            hof.add(w, bf.generation, rng_);
            std::cout << bf.generation << " ";
        }
        std::cout << "(" << conv.size() << " Gehirne uebernommen)\n";

        pop.layers = topo;
        pop.genomes.clear();
        const int want = cfg_.evolution.populationSize;
        // Originale (unveraendert) + mutierte Kopien fuer genug Vielfalt
        for (size_t k = 0; k < conv.size() && static_cast<int>(pop.genomes.size()) < want; ++k) {
            Genome g;
            g.weights = conv[conv.size() - 1 - k];
            pop.genomes.push_back(std::move(g));
        }
        while (static_cast<int>(pop.genomes.size()) < want) {
            Genome g;
            g.weights = conv[static_cast<size_t>(rng_.range(0, static_cast<int>(conv.size()) - 1))];
            mutateGenome(g, cfg_.evolution, rng_);
            pop.genomes.push_back(std::move(g));
        }
        (t == Team::Hunter ? champH_ : champP_) = conv.back();
        if (cfg_.evolution.strongOpponents) (t == Team::Hunter ? strongH_ : strongP_) = conv;   // uebernommene Gehirne als erste starke Gegner
    }
    return true;
}

bool Trainer::saveCheckpoint(std::string& err) const {
    const std::filesystem::path tmp = checkpointPath_.string() + ".tmp";
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        if (!o) { err = "Kann Checkpoint nicht schreiben: " + tmp.string(); return false; }
        put(o, kMagic);
        put(o, kVersion);
        put<int32_t>(o, generation_);
        for (uint64_t s : rng_.state()) put(o, s);
        putInts(o, topoH_);
        putInts(o, topoP_);
        put<int32_t>(o, spec_.inputVersion);
        put<int32_t>(o, spec_.sharedSlots);
        put<float>(o, spec_.gateThreshold);
        put<int32_t>(o, spec_.privateSlots);
        put<int32_t>(o, spec_.outboxSlots);
        put<float>(o, spec_.ownGateThreshold);
        // ab Version 6: Zusatz-Eingaben
        put<int32_t>(o, spec_.roleInput ? 1 : 0);
        put<int32_t>(o, spec_.enemyVelocity ? 1 : 0);
        put<int32_t>(o, spec_.mapGrid);
        put<float>(o, spec_.mapRange);
        // ab Version 7: Rueckkopplung
        put<int32_t>(o, spec_.recurrentUnits);
        // ab Version 8: Ping-Kanal
        put<int32_t>(o, spec_.ping ? 1 : 0);
        putPop(o, hunters_);
        putPop(o, prey_);
        putHof(o, hofH_);
        putHof(o, hofP_);
        putVec(o, champH_);
        putVec(o, champP_);
        put(o, champHFit_);
        put(o, champPFit_);
        put<uint64_t>(o, history_.size());
        for (const auto& s : history_) put(o, s);   // POD-Struktur
        // ab Version 5: Gegner-Pool (Beste der letzten Generation)
        for (const auto* pool : {&strongH_, &strongP_}) {
            put<uint64_t>(o, pool->size());
            for (const auto& w : *pool) putVec(o, w);
        }
        // ab Version 6: Ausbeuter-Liga
        for (const Exploiters* ex : {&exH_, &exP_}) {
            putPop(o, ex->pop);
            putVec(o, ex->best);
            put<int32_t>(o, ex->age);
            put<int32_t>(o, ex->found);
        }
        // ab Version 8: wie viele Champions der Hall of Fame insgesamt angeboten wurden (Reservoir-Sampling)
        put<uint64_t>(o, hofH_.seen());
        put<uint64_t>(o, hofP_.seen());
        if (!o) { err = "Schreibfehler beim Checkpoint"; return false; }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, checkpointPath_, ec);
    if (ec) {
        std::filesystem::remove(checkpointPath_, ec);
        std::filesystem::rename(tmp, checkpointPath_, ec);
    }
    if (ec) { err = "Checkpoint umbenennen fehlgeschlagen: " + ec.message(); return false; }
    return true;
}

bool Trainer::loadCheckpoint(std::string& err) {
    std::ifstream i(checkpointPath_, std::ios::binary);
    if (!i) { err = "Kein Checkpoint gefunden (" + checkpointPath_.string() + ")"; return false; }
    uint32_t magic = 0, version = 0;
    int32_t gen = 0;
    if (!get(i, magic) || !get(i, version) || magic != kMagic || version < 2 || version > kVersion) {
        err = version == 1 ? "Checkpoint stammt aus der alten Programmversion (vor Teamspeicher/Rettungszone) "
                             "und kann nicht fortgesetzt werden. Bitte ein neues Training starten - "
                             "die alten Gehirne bleiben fuer Vergleiche nutzbar."
                           : "Checkpoint hat ein unbekanntes Format";
        return false;
    }
    get(i, gen);
    std::array<uint64_t, 4> st{};
    for (auto& s : st) get(i, s);
    std::vector<int> th, tp;
    if (!getInts(i, th) || !getInts(i, tp)) { err = "Checkpoint beschaedigt"; return false; }
    // Kanal-Einstellungen kommen aus dem Checkpoint, nicht aus config.ini:
    // ein Lauf behaelt beim Fortsetzen immer sein eigenes Gehirn-Format.
    BrainSpec ck;
    if (version >= 4) {
        int32_t iv = 0, ss = 0, ps = 0, os = 0;
        float gt = 0, ot = 0;
        if (!get(i, iv) || !get(i, ss) || !get(i, gt) || !get(i, ps) || !get(i, os) || !get(i, ot)) {
            err = "Checkpoint beschaedigt";
            return false;
        }
        ck.inputVersion = iv; ck.sharedSlots = ss; ck.gateThreshold = gt;
        ck.privateSlots = ps; ck.outboxSlots = os; ck.ownGateThreshold = ot;
        if (version >= 6) {
            int32_t ri = 0, ev = 0, mg = 0;
            float mr = 0;
            if (!get(i, ri) || !get(i, ev) || !get(i, mg) || !get(i, mr) || mg < 0 || mg > 64) {
                err = "Checkpoint beschaedigt";
                return false;
            }
            ck.roleInput = ri != 0; ck.enemyVelocity = ev != 0; ck.mapGrid = mg; ck.mapRange = mr;
            if (version >= 7) {
                int32_t ru = 0;
                if (!get(i, ru) || ru < 0 || ru > 4096) { err = "Checkpoint beschaedigt"; return false; }
                ck.recurrentUnits = ru;
                if (version >= 8) {
                    int32_t pg = 0;
                    if (!get(i, pg)) { err = "Checkpoint beschaedigt"; return false; }
                    ck.ping = pg != 0;
                }
            }
        }
    } else if (version == 3) {
        int32_t iv = 0, ss = 0;
        float gt = 0;
        if (!get(i, iv) || !get(i, ss) || !get(i, gt)) { err = "Checkpoint beschaedigt"; return false; }
        ck.inputVersion = iv; ck.sharedSlots = ss; ck.gateThreshold = gt;
        ck.privateSlots = 0; ck.outboxSlots = 0;
    } else {
        // Version 2: Format aus der Netzgroesse ableiten, alte Schreibregel
        ck.inputVersion = 2;
        ck.sharedSlots = th.empty() ? 0 : (th.back() - World::kBaseOutputs) / 2;
        ck.gateThreshold = 0.0f;
        ck.privateSlots = 0; ck.outboxSlots = 0;
    }
    if (!World::compatible(cfg_, Team::Hunter, th, ck) || !World::compatible(cfg_, Team::Prey, tp, ck)) {
        err = "Checkpoint passt nicht zur aktuellen config.ini.\n"
              "  Netz im Checkpoint: Jaeger " + topoText(th) + ", Gejagte " + topoText(tp) + "\n"
              "  Die Anzahl Sehstrahlen (rays) in config.ini passt nicht zu diesem Lauf.\n"
              "  Tipp: Die Einstellungen dieses Laufs stehen in seinem Ordner in config_used.ini.";
        return false;
    }
    if (th != topoH_ || tp != topoP_) {
        std::cout << "Hinweis: Dieser Lauf nutzt sein eigenes Gehirn-Format aus dem Checkpoint "
                  << "(Jaeger " << topoText(th) << ", Gejagte " << topoText(tp) << ").\n"
                  << "         Abweichende Speicher-/Netzeinstellungen in config.ini gelten nur fuer neue Laeufe.\n";
    }
    spec_ = ck;
    topoH_ = th;
    topoP_ = tp;
    if (!getPop(i, hunters_, topoH_) || !getPop(i, prey_, topoP_) ||
        !getHof(i, hofH_, NeuralNet::weightCount(topoH_)) || !getHof(i, hofP_, NeuralNet::weightCount(topoP_)) ||
        !getVec(i, champH_) || !getVec(i, champP_) || !get(i, champHFit_) || !get(i, champPFit_)) {
        err = "Checkpoint beschaedigt";
        return false;
    }
    uint64_t hn = 0;
    if (!get(i, hn) || hn > 10000000) { err = "Checkpoint beschaedigt"; return false; }
    history_.resize(static_cast<size_t>(hn));
    for (auto& s : history_) {
        if (version >= 6) {
            if (!get(i, s)) { err = "Checkpoint beschaedigt"; return false; }
        } else if (version >= 3) {
            GenerationStatsV5 o5{};
            if (!get(i, o5)) { err = "Checkpoint beschaedigt"; return false; }
            s = GenerationStats{};
            s.generation = o5.generation;
            s.hunterBest = o5.hunterBest; s.hunterAvg = o5.hunterAvg;
            s.preyBest = o5.preyBest; s.preyAvg = o5.preyAvg;
            s.trainHunterWinRate = o5.trainHunterWinRate; s.duelHunterWinRate = o5.duelHunterWinRate;
            s.duelAvgDuration = o5.duelAvgDuration; s.duelCaughtRate = o5.duelCaughtRate;
            s.duelGoalFoundRate = o5.duelGoalFoundRate; s.duelRescuedRate = o5.duelRescuedRate;
            s.seconds = o5.seconds;
            s.commTested = o5.commTested; s.commBenefitHunter = o5.commBenefitHunter; s.commBenefitPrey = o5.commBenefitPrey;
        } else {
            GenerationStatsV2 o2{};
            if (!get(i, o2)) { err = "Checkpoint beschaedigt"; return false; }
            s = GenerationStats{};
            s.generation = o2.generation;
            s.hunterBest = o2.hunterBest; s.hunterAvg = o2.hunterAvg;
            s.preyBest = o2.preyBest; s.preyAvg = o2.preyAvg;
            s.trainHunterWinRate = o2.trainHunterWinRate; s.duelHunterWinRate = o2.duelHunterWinRate;
            s.duelAvgDuration = o2.duelAvgDuration; s.duelCaughtRate = o2.duelCaughtRate;
            s.duelGoalFoundRate = o2.duelGoalFoundRate; s.duelRescuedRate = o2.duelRescuedRate;
            s.seconds = o2.seconds;
        }
    }

    strongH_.clear();
    strongP_.clear();
    if (version >= 5) {
        for (auto* pool : {&strongH_, &strongP_}) {
            uint64_t n = 0;
            if (!get(i, n) || n > 10000) { err = "Checkpoint beschaedigt"; return false; }
            const size_t expected = NeuralNet::weightCount(pool == &strongH_ ? topoH_ : topoP_);
            pool->resize(static_cast<size_t>(n));
            for (auto& w : *pool)
                if (!getVec(i, w) || w.size() != expected) { err = "Checkpoint beschaedigt"; return false; }
        }
    }
    exH_ = Exploiters{};
    exP_ = Exploiters{};
    if (version >= 6) {
        for (Exploiters* ex : {&exH_, &exP_}) {
            const std::vector<int>& topo = ex == &exH_ ? topoH_ : topoP_;
            if (!getPop(i, ex->pop, topo) || !getVec(i, ex->best) || !get(i, ex->age) || !get(i, ex->found) ||
                (!ex->best.empty() && ex->best.size() != NeuralNet::weightCount(topo))) {
                err = "Checkpoint beschaedigt";
                return false;
            }
        }
    }

    {
        // Ab Version 8 steht die Zahl der angebotenen Champions im Checkpoint; sonst naeherungsweise: so viele wie Generationen
        uint64_t sh = 0, sp = 0;
        if (version >= 8) {
            if (!get(i, sh) || !get(i, sp)) { err = "Checkpoint beschaedigt"; return false; }
        } else {
            sh = sp = static_cast<uint64_t>(std::max<int32_t>(gen, 0));
        }
        hofH_.setSeen(std::max<uint64_t>(sh, hofH_.size()));
        hofP_.setSeen(std::max<uint64_t>(sp, hofP_.size()));
    }

    // Populationsgroesse ggf. an config anpassen
    const int want = cfg_.evolution.populationSize;
    for (Population* p : {&hunters_, &prey_}) {
        while (static_cast<int>(p->genomes.size()) < want) {
            Genome g = p->genomes[static_cast<size_t>(rng_.range(0, static_cast<int>(p->genomes.size()) - 1))];
            mutateGenome(g, cfg_.evolution, rng_);
            p->genomes.push_back(std::move(g));
        }
        if (static_cast<int>(p->genomes.size()) > want) p->genomes.resize(static_cast<size_t>(want));
    }
    hofH_.setCapacity(cfg_.evolution.hallOfFameSize);
    hofP_.setCapacity(cfg_.evolution.hallOfFameSize);
    rng_.setState(st);
    generation_ = gen;
    return true;
}

template <class F>
void Trainer::runPhase(PhaseClock& pc, size_t n, F&& fn) {
    const auto t0 = std::chrono::steady_clock::now();
    parallelFor(n, threads_, [&](size_t job) {
        const auto s0 = std::chrono::steady_clock::now();
        fn(job);
        pc.busyNs += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - s0).count();
    });
    pc.wall += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

namespace {
// Gegner-Gewichte leer = einfaches Regel-Team (siehe World::scriptedControl), sonst das Netz
const std::vector<float> kScriptedOpponent;
Brain opponentBrain(NeuralNet& net, const std::vector<float>& w, const BrainSpec& spec) {
    if (w.empty()) { Brain b{nullptr, BrainSpec{}}; b.scripted = true; return b; }
    net.setWeights(w);
    return Brain{&net, spec};
}

long long stepsOf(const std::vector<MatchResult>& v, float sps) {
    double s = 0;
    for (const auto& r : v) s += r.duration;
    return static_cast<long long>(s * sps);
}
} // namespace

void Trainer::evaluateGeneration(int gen, GenerationStats& st) {
    const int M = cfg_.evolution.matchesPerGenome;
    const int nH = static_cast<int>(hunters_.genomes.size());
    const int nP = static_cast<int>(prey_.genomes.size());
    const float hofShare = cfg_.evolution.hallOfFameShare;

    // Gemeinsame Gegner + Karten fuer alle Genome einer Art -> faire Vergleichbarkeit
    const bool strong = cfg_.evolution.strongOpponents;
    const bool league = cfg_.league.enabled;
    auto pickOpponent = [&](const Population& other, const HallOfFame& hof, const std::vector<float>& champ,
                            const std::vector<std::vector<float>>& pool, const std::vector<float>& exploiter,
                            int j) -> const std::vector<float>* {
        if (j == 0 && !champ.empty()) return &champ;
        // Anker (v10): ein Teil der Spiele gegen ein einfaches Regel-Team. Wer dagegen verliert, hat etwas verlernt;
        // und der schwaechere Teil des Wettruestens bekommt auch dann ein Lernsignal, wenn die Gegenseite davonzieht.
        if (cfg_.evolution.scriptedShare > 0.0f && rng_.chance(cfg_.evolution.scriptedShare)) return &kScriptedOpponent;
        // Liga: ein Teil der Spiele gegen den besten Ausbeuter, der gezielt Schwaechen sucht
        if (league && !exploiter.empty() && rng_.chance(cfg_.league.share)) return &exploiter;
        if (!hof.empty() && rng_.chance(hofShare)) return &hof.sample(rng_);
        // Starke Gegner: einer der Besten der letzten Generation statt eines zufaelligen (oft schwachen) Mutanten
        if (strong && !pool.empty()) return &pool[static_cast<size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))];
        return &other.genomes[static_cast<size_t>(rng_.range(0, static_cast<int>(other.genomes.size()) - 1))].weights;
    };
    std::vector<const std::vector<float>*> oppForH(static_cast<size_t>(M)), oppForP(static_cast<size_t>(M));
    std::vector<uint64_t> seeds(static_cast<size_t>(M));
    for (int j = 0; j < M; ++j) {
        seeds[static_cast<size_t>(j)] = hashCombine(cfg_.training.seed, static_cast<uint64_t>(gen) * 1000ull + static_cast<uint64_t>(j));
        oppForH[static_cast<size_t>(j)] = pickOpponent(prey_, hofP_, champP_, strongP_, exP_.best, j);
        oppForP[static_cast<size_t>(j)] = pickOpponent(hunters_, hofH_, champH_, strongH_, exH_.best, j);
    }

    const size_t jobsH = static_cast<size_t>(nH) * static_cast<size_t>(M);
    const size_t jobsP = static_cast<size_t>(nP) * static_cast<size_t>(M);
    std::vector<MatchResult> resH(jobsH), resP(jobsP);

    runPhase(phTrain_, jobsH + jobsP, [&](size_t job) {
        NeuralNet hn(topoH_), pn(topoP_);
        if (job < jobsH) {
            const size_t i = job / static_cast<size_t>(M), j = job % static_cast<size_t>(M);
            hn.setWeights(hunters_.genomes[i].weights);
            const Brain hb{&hn, spec_}, pb = opponentBrain(pn, *oppForH[j], spec_);
            resH[job] = runMatchVaried(shaped_, hb, pb, seeds[j]);
        } else {
            const size_t k = job - jobsH;
            const size_t i = k / static_cast<size_t>(M), j = k % static_cast<size_t>(M);
            const Brain hb = opponentBrain(hn, *oppForP[j], spec_);
            pn.setWeights(prey_.genomes[i].weights);
            const Brain pb{&pn, spec_};
            resP[k] = runMatchVaried(shaped_, hb, pb, seeds[j]);
        }
    });

    phTrain_.steps += stepsOf(resH, cfg_.world.stepsPerSecond) + stepsOf(resP, cfg_.world.stepsPerSecond);
    int hunterWins = 0;
    for (int i = 0; i < nH; ++i) {
        Genome& g = hunters_.genomes[static_cast<size_t>(i)];
        double f = 0.0;
        g.wins = 0;
        g.games = M;
        for (int j = 0; j < M; ++j) {
            const MatchResult& r = resH[static_cast<size_t>(i * M + j)];
            f += r.hunterFitness;
            if (r.huntersWon()) { ++g.wins; ++hunterWins; }
        }
        g.fitness = static_cast<float>(f / M);
    }
    for (int i = 0; i < nP; ++i) {
        Genome& g = prey_.genomes[static_cast<size_t>(i)];
        double f = 0.0;
        g.wins = 0;
        g.games = M;
        for (int j = 0; j < M; ++j) {
            const MatchResult& r = resP[static_cast<size_t>(i * M + j)];
            f += r.preyFitness;
            if (!r.huntersWon()) ++g.wins;
            else ++hunterWins;
        }
        g.fitness = static_cast<float>(f / M);
    }

    st.trainHunterWinRate = static_cast<float>(hunterWins) / static_cast<float>(jobsH + jobsP);

    // Weniger Auswahl-Rauschen (v10): die Besten spielen Zusatzspiele, bevor selektiert wird.
    // Alle Nachgespielten treffen auf dieselben Gegner und Karten -> der Vergleich bleibt fair.
    const int X = cfg_.evolution.racingMatches;
    if (cfg_.evolution.racingTop > 0.0f && X > 0) {
        auto topIdx = [&](const Population& p) {
            std::vector<int> idx(p.genomes.size());
            for (size_t k = 0; k < idx.size(); ++k) idx[k] = static_cast<int>(k);
            std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return p.genomes[a].fitness > p.genomes[b].fitness; });
            const int n = static_cast<int>(idx.size());
            const int keep = std::clamp(static_cast<int>(std::lround(cfg_.evolution.racingTop * n)), 2, n);
            idx.resize(static_cast<size_t>(keep));
            return idx;
        };
        const std::vector<int> topH = topIdx(hunters_), topP = topIdx(prey_);
        std::vector<const std::vector<float>*> oppH2(static_cast<size_t>(X)), oppP2(static_cast<size_t>(X));
        std::vector<uint64_t> seeds2(static_cast<size_t>(X));
        for (int j = 0; j < X; ++j) {
            seeds2[static_cast<size_t>(j)] = hashCombine(cfg_.training.seed ^ 0x52ACEull, static_cast<uint64_t>(gen) * 1000ull + static_cast<uint64_t>(j));
            oppH2[static_cast<size_t>(j)] = pickOpponent(prey_, hofP_, champP_, strongP_, exP_.best, j);
            oppP2[static_cast<size_t>(j)] = pickOpponent(hunters_, hofH_, champH_, strongH_, exH_.best, j);
        }
        const size_t xs = static_cast<size_t>(X);
        const size_t rH = topH.size() * xs, rP = topP.size() * xs;
        std::vector<MatchResult> raceH(rH), raceP(rP);
        runPhase(phTrain_, rH + rP, [&](size_t job) {
            NeuralNet hn(topoH_), pn(topoP_);
            if (job < rH) {
                const size_t i = job / xs, j = job % xs;
                hn.setWeights(hunters_.genomes[static_cast<size_t>(topH[i])].weights);
                const Brain hb{&hn, spec_}, pb = opponentBrain(pn, *oppH2[j], spec_);
                raceH[job] = runMatchVaried(shaped_, hb, pb, seeds2[j]);
            } else {
                const size_t k = job - rH;
                const size_t i = k / xs, j = k % xs;
                const Brain hb = opponentBrain(hn, *oppP2[j], spec_);
                pn.setWeights(prey_.genomes[static_cast<size_t>(topP[i])].weights);
                const Brain pb{&pn, spec_};
                raceP[k] = runMatchVaried(shaped_, hb, pb, seeds2[j]);
            }
        });
        phTrain_.steps += stepsOf(raceH, cfg_.world.stepsPerSecond) + stepsOf(raceP, cfg_.world.stepsPerSecond);
        for (size_t i = 0; i < topH.size(); ++i) {
            Genome& g = hunters_.genomes[static_cast<size_t>(topH[i])];
            double f = 0.0;
            for (size_t j = 0; j < xs; ++j) {
                const MatchResult& r = raceH[i * xs + j];
                f += r.hunterFitness;
                if (r.huntersWon()) ++g.wins;
            }
            g.fitness = static_cast<float>((static_cast<double>(g.fitness) * g.games + f) / (g.games + X));
            g.games += X;
        }
        for (size_t i = 0; i < topP.size(); ++i) {
            Genome& g = prey_.genomes[static_cast<size_t>(topP[i])];
            double f = 0.0;
            for (size_t j = 0; j < xs; ++j) {
                const MatchResult& r = raceP[i * xs + j];
                f += r.preyFitness;
                if (!r.huntersWon()) ++g.wins;
            }
            g.fitness = static_cast<float>((static_cast<double>(g.fitness) * g.games + f) / (g.games + X));
            g.games += X;
        }
    }

    int bh = hunters_.bestIndex(), bp = prey_.bestIndex();
    st.hunterBest = hunters_.genomes[static_cast<size_t>(bh)].fitness;
    st.preyBest = prey_.genomes[static_cast<size_t>(bp)].fitness;
    recheckChampions(gen, st, bh, bp);   // aendert bh/bp (und die Champion-Fitness in st) nur, wenn die Nachpruefung aktiv ist
    st.generation = gen;
    st.hunterAvg = hunters_.averageFitness();
    st.preyAvg = prey_.averageFitness();
    hunters_.keepIndex = bh;   // fuer evolution.keep_champion
    prey_.keepIndex = bp;

    champH_ = hunters_.genomes[static_cast<size_t>(bh)].weights;
    champP_ = prey_.genomes[static_cast<size_t>(bp)].weights;
    champHFit_ = st.hunterBest;
    champPFit_ = st.preyBest;
    hofH_.add(champH_, gen, rng_);
    hofP_.add(champP_, gen, rng_);

    // Gegner-Pool fuer die naechste Generation: die Besten dieser Generation
    if (cfg_.evolution.strongOpponents) {
        auto top = [&](const Population& p, std::vector<std::vector<float>>& out) {
            std::vector<int> idx(p.genomes.size());
            for (size_t k = 0; k < idx.size(); ++k) idx[k] = static_cast<int>(k);
            std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return p.genomes[a].fitness > p.genomes[b].fitness; });
            out.clear();
            for (int k = 0; k < static_cast<int>(idx.size()) && k < cfg_.evolution.strongTop; ++k)
                out.push_back(p.genomes[static_cast<size_t>(idx[static_cast<size_t>(k)])].weights);
        };
        top(hunters_, strongH_);
        top(prey_, strongP_);
    }
}

void Trainer::recheckChampions(int gen, GenerationStats& st, int& bestH, int& bestP) {
    const int C = cfg_.evolution.championRecheck, R = cfg_.evolution.championRecheckMatches;
    if (C <= 0 || R <= 0) return;
    auto topIdx = [&](const Population& p) {
        std::vector<int> idx(p.genomes.size());
        for (size_t k = 0; k < idx.size(); ++k) idx[k] = static_cast<int>(k);
        std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return p.genomes[a].fitness > p.genomes[b].fitness; });
        idx.resize(std::min<size_t>(idx.size(), static_cast<size_t>(C)));
        return idx;
    };
    const std::vector<int> candH = topIdx(hunters_), candP = topIdx(prey_);
    const size_t cH = candH.size(), cP = candP.size(), r = static_cast<size_t>(R);
    // Jeder Jaeger-Kandidat spielt R Spiele gegen die Gejagten-Kandidaten (reihum) und umgekehrt
    std::vector<MatchResult> res((cH + cP) * r);
    runPhase(phRecheck_, res.size(), [&](size_t job) {
        NeuralNet hn(topoH_), pn(topoP_);
        const bool hunterSide = job < cH * r;
        const size_t k = hunterSide ? job : job - cH * r;
        const size_t cand = k / r, m = k % r;
        const uint64_t seed = hashCombine(cfg_.training.seed ^ 0xC4ECull, static_cast<uint64_t>(gen) * 1000ull + m);
        if (hunterSide) {
            hn.setWeights(hunters_.genomes[static_cast<size_t>(candH[cand])].weights);
            pn.setWeights(prey_.genomes[static_cast<size_t>(candP[m % cP])].weights);
        } else {
            hn.setWeights(hunters_.genomes[static_cast<size_t>(candH[m % cH])].weights);
            pn.setWeights(prey_.genomes[static_cast<size_t>(candP[cand])].weights);
        }
        res[job] = runMatchVaried(shaped_, Brain{&hn, spec_}, Brain{&pn, spec_}, seed);
    });
    phRecheck_.steps += stepsOf(res, cfg_.world.stepsPerSecond);
    // Fitness der Kandidaten = gewichtetes Mittel aus normaler Bewertung und Nachpruefung
    float bestFH = -1e30f, bestFP = -1e30f;
    for (size_t c = 0; c < cH; ++c) {
        double f = 0;
        for (size_t m = 0; m < r; ++m) f += res[c * r + m].hunterFitness;
        Genome& g = hunters_.genomes[static_cast<size_t>(candH[c])];
        // Gewichtetes Mittel aus normaler Bewertung und Nachpruefung. Die Nachpruefung laeuft gegen die Top 5 der Gegenseite
        // (haerter als der Trainingsmix): schreibt man sie in die Fitness zurueck, verlieren genau die besten Kandidaten gegenueber
        // Rang 6-20 (v10-Verhalten, recheck_feeds_selection = true). Mit false zaehlt sie nur fuer die Champion-Wahl.
        const float blended = static_cast<float>((g.fitness * g.games + f) / (g.games + R));
        if (cfg_.evolution.recheckFeedsSelection) { g.fitness = blended; g.games += R; }
        if (blended > bestFH) { bestFH = blended; bestH = candH[c]; }
    }
    for (size_t c = 0; c < cP; ++c) {
        double f = 0;
        for (size_t m = 0; m < r; ++m) f += res[cH * r + c * r + m].preyFitness;
        Genome& g = prey_.genomes[static_cast<size_t>(candP[c])];
        const float blended = static_cast<float>((g.fitness * g.games + f) / (g.games + R));
        if (cfg_.evolution.recheckFeedsSelection) { g.fitness = blended; g.games += R; }
        if (blended > bestFP) { bestFP = blended; bestP = candP[c]; }
    }
    st.hunterBest = bestFH;   // Champion-Fitness = Mittel aus Bewertung und Nachpruefung (wie bisher)
    st.preyBest = bestFP;
}

void Trainer::runDuel(int gen, GenerationStats& st) {
    // Champion gegen Champion auf immer denselben Karten -> vergleichbare Kurve
    const int N = cfg_.training.duelMatches;
    std::vector<MatchResult> res(static_cast<size_t>(N));
    runPhase(phDuel_, static_cast<size_t>(N), [&](size_t j) {
        NeuralNet hn(topoH_), pn(topoP_);
        hn.setWeights(champH_);
        pn.setWeights(champP_);
        res[j] = runMatch(shaped_, Brain{&hn, spec_}, Brain{&pn, spec_}, hashCombine(cfg_.training.seed ^ 0xD0E1ull, j));
    });
    phDuel_.steps += stepsOf(res, cfg_.world.stepsPerSecond);
    int hw = 0, goalFound = 0;
    double dur = 0, caught = 0, rescued = 0;
    for (const auto& r : res) {
        if (r.huntersWon()) ++hw;
        if (r.preyFoundGoal) ++goalFound;
        dur += r.duration;
        caught += static_cast<double>(r.preyCaught) / std::max(1, r.preyTotal);
        rescued += static_cast<double>(r.preyRescued) / std::max(1, r.preyTotal);
    }
    st.duelRescuedRate = static_cast<float>(rescued / N);

    // Abhoer-Test: dieselben Champions auf denselben Karten, einmal mit stummen Gejagten,
    // einmal mit stummen Jaegern. Unterschied zur normalen Siegquote = Nutzen der Kommunikation.
    const bool hasComm = cfg_.senses.communication || spec_.sharedSlots > 0 || spec_.ping;
    const bool commDue = gen == 1 || gen % cfg_.training.commTestEvery == 0;
    if (cfg_.training.commTest && hasComm && commDue) {
        std::vector<MatchResult> mutedP(static_cast<size_t>(N)), mutedH(static_cast<size_t>(N));
        runPhase(phDuel_, static_cast<size_t>(2 * N), [&](size_t k) {
            NeuralNet hn(topoH_), pn(topoP_);
            hn.setWeights(champH_);
            pn.setWeights(champP_);
            const size_t j = k % static_cast<size_t>(N);
            const bool muteHunters = k >= static_cast<size_t>(N);
            const Brain hb{&hn, spec_, muteHunters}, pb{&pn, spec_, !muteHunters};
            (muteHunters ? mutedH : mutedP)[j] = runMatch(shaped_, hb, pb, hashCombine(cfg_.training.seed ^ 0xD0E1ull, j));
        });
        phDuel_.steps += stepsOf(mutedP, cfg_.world.stepsPerSecond) + stepsOf(mutedH, cfg_.world.stepsPerSecond);
        int hwMutedP = 0, hwMutedH = 0;
        for (int j = 0; j < N; ++j) {
            if (mutedP[static_cast<size_t>(j)].huntersWon()) ++hwMutedP;
            if (mutedH[static_cast<size_t>(j)].huntersWon()) ++hwMutedH;
        }
        st.commTested = 1.0f;
        // Gejagte: Siegquote normal - Siegquote stumm = (1-hw) - (1-hwMutedP)
        st.commBenefitPrey = static_cast<float>(hwMutedP - hw) / static_cast<float>(N);
        st.commBenefitHunter = static_cast<float>(hw - hwMutedH) / static_cast<float>(N);
    }
    st.duelHunterWinRate = static_cast<float>(hw) / static_cast<float>(N);
    st.duelAvgDuration = static_cast<float>(dur / N);
    st.duelCaughtRate = static_cast<float>(caught / N);
    st.duelGoalFoundRate = static_cast<float>(goalFound) / static_cast<float>(N);

    if (gen == 1 || gen % cfg_.training.replayEvery == 0) {
        NeuralNet hn(topoH_), pn(topoP_);
        hn.setWeights(champH_);
        pn.setWeights(champP_);
        Replay rep;
        rep.generation = gen;
        rep.title = "Generation " + std::to_string(gen) + ": Champion gegen Champion";
        runMatch(shaped_, Brain{&hn, spec_}, Brain{&pn, spec_},
                 hashCombine(cfg_.training.seed ^ 0xABCDull, static_cast<uint64_t>(gen)), &rep, 2);
        replays_.push_back(std::move(rep));
        while (static_cast<int>(replays_.size()) > cfg_.training.maxReplays) replays_.pop_front();
    }
}

void Trainer::resetExploiters(Exploiters& ex, const std::vector<float>& from, const std::vector<int>& topo) {
    // Neustart: Kopien des eigenen Champions (eine unveraendert, der Rest mutiert)
    ex.pop.layers = topo;
    ex.pop.genomes.assign(static_cast<size_t>(cfg_.league.population), Genome{});
    for (size_t k = 0; k < ex.pop.genomes.size(); ++k) {
        ex.pop.genomes[k].weights = from;
        if (k > 0) mutateGenome(ex.pop.genomes[k], cfg_.evolution, rng_);
    }
    ex.best.clear();
    ex.age = 0;
}

void Trainer::runLeague(int gen, GenerationStats& st) {
    if (!cfg_.league.enabled || champH_.empty() || champP_.empty()) return;
    const LeagueConfig& L = cfg_.league;
    if (exH_.pop.genomes.empty()) resetExploiters(exH_, champH_, topoH_);
    if (exP_.pop.genomes.empty()) resetExploiters(exP_, champP_, topoP_);

    // 1) Ausbeuter spielen NUR gegen den aktuellen Champion der Gegenseite (gleiche Karten fuer alle)
    const int M = L.matches;
    const size_t nH = exH_.pop.genomes.size(), nP = exP_.pop.genomes.size();
    const size_t jobsH = nH * static_cast<size_t>(M), jobsP = nP * static_cast<size_t>(M);
    std::vector<MatchResult> res(jobsH + jobsP);
    runPhase(phLeague_, jobsH + jobsP, [&](size_t job) {
        NeuralNet hn(topoH_), pn(topoP_);
        const bool hunterSide = job < jobsH;
        const size_t k = hunterSide ? job : job - jobsH;
        const size_t i = k / static_cast<size_t>(M), j = k % static_cast<size_t>(M);
        hn.setWeights(hunterSide ? exH_.pop.genomes[i].weights : champH_);
        pn.setWeights(hunterSide ? champP_ : exP_.pop.genomes[i].weights);
        const uint64_t seed = hashCombine(cfg_.training.seed ^ 0x1EA6E5ull, static_cast<uint64_t>(gen) * 1000ull + j);
        res[job] = runMatchVaried(shaped_, Brain{&hn, spec_}, Brain{&pn, spec_}, seed);
    });
    phLeague_.steps += stepsOf(res, cfg_.world.stepsPerSecond);
    for (size_t i = 0; i < nH; ++i) {
        double f = 0;
        for (int j = 0; j < M; ++j) f += res[i * static_cast<size_t>(M) + static_cast<size_t>(j)].hunterFitness;
        exH_.pop.genomes[i].fitness = static_cast<float>(f / M);
    }
    for (size_t i = 0; i < nP; ++i) {
        double f = 0;
        for (int j = 0; j < M; ++j) f += res[jobsH + i * static_cast<size_t>(M) + static_cast<size_t>(j)].preyFitness;
        exP_.pop.genomes[i].fitness = static_cast<float>(f / M);
    }
    exH_.best = exH_.pop.genomes[static_cast<size_t>(exH_.pop.bestIndex())].weights;
    exP_.best = exP_.pop.genomes[static_cast<size_t>(exP_.pop.bestIndex())].weights;
    ++exH_.age;
    ++exP_.age;

    // 2) Pruefung: bester Ausbeuter auf den Duell-Karten gegen den Champion. Vergleich mit dem
    //    Champion-Duell auf genau denselben Karten -> Vorsprung = gefundene Schwaeche.
    bool resetH = false, resetP = false;
    if (gen % L.checkEvery == 0) {
        const int N = cfg_.training.duelMatches;
        std::vector<MatchResult> ch(static_cast<size_t>(2 * N));
        runPhase(phLeague_, ch.size(), [&](size_t k) {
            NeuralNet hn(topoH_), pn(topoP_);
            const bool hunterSide = k < static_cast<size_t>(N);
            const size_t j = k % static_cast<size_t>(N);
            hn.setWeights(hunterSide ? exH_.best : champH_);
            pn.setWeights(hunterSide ? champP_ : exP_.best);
            ch[k] = runMatch(shaped_, Brain{&hn, spec_}, Brain{&pn, spec_}, hashCombine(cfg_.training.seed ^ 0xD0E1ull, j));
        });
        phLeague_.steps += stepsOf(ch, cfg_.world.stepsPerSecond);
        int hwExH = 0, hwExP = 0;
        for (int j = 0; j < N; ++j) {
            if (ch[static_cast<size_t>(j)].huntersWon()) ++hwExH;
            if (ch[static_cast<size_t>(N + j)].huntersWon()) ++hwExP;
        }
        const float base = st.duelHunterWinRate;
        st.leagueTested = 1.0f;
        st.exploitAdvH = static_cast<float>(hwExH) / static_cast<float>(N) - base;          // Jaeger-Siegquote hoeher
        st.exploitAdvP = base - static_cast<float>(hwExP) / static_cast<float>(N);          // Gejagten-Siegquote hoeher
        auto admit = [&](Exploiters& ex, HallOfFame& hof, const char* species, const std::vector<int>& topo, float adv) {
            ++ex.found;
            hof.add(ex.best, gen, rng_);   // bleibt dauerhaft Trainingsgegner der Hauptpopulation
            char name[64];
            std::snprintf(name, sizeof(name), "%s_exploit_gen%05d.brain", species, gen);
            std::string err;
            BrainFile bf{species, gen, adv, topo, ex.best, spec_};
            if (!saveBrain(runDir_ / name, bf, &err)) std::cerr << err << "\n";
            std::printf("  >> Liga: Ausbeuter-%s findet eine Schwaeche (%+.0f Punkte) -> Hall of Fame, gespeichert als %s\n",
                        std::strcmp(species, "hunter") == 0 ? "Jaeger" : "Gejagte", adv * 100.0f, name);
        };
        if (st.exploitAdvH > L.margin) { admit(exH_, hofH_, "hunter", topoH_, st.exploitAdvH); resetH = true; }
        if (st.exploitAdvP > L.margin) { admit(exP_, hofP_, "prey", topoP_, st.exploitAdvP); resetP = true; }
    }
    st.exploitFoundH = static_cast<float>(exH_.found);
    st.exploitFoundP = static_cast<float>(exP_.found);

    // 3) Neustart (nach Erfolg oder zu langer Suche) oder normal weiter-evolvieren
    if (resetH || exH_.age >= L.resetEvery) resetExploiters(exH_, champH_, topoH_);
    else exH_.pop.nextGeneration(cfg_.evolution, rng_);
    if (resetP || exP_.age >= L.resetEvery) resetExploiters(exP_, champP_, topoP_);
    else exP_.pop.nextGeneration(cfg_.evolution, rng_);
}

void Trainer::saveBrains(int gen) const {
    std::string err;
    BrainFile h{"hunter", gen, champHFit_, topoH_, champH_, spec_};
    BrainFile p{"prey", gen, champPFit_, topoP_, champP_, spec_};
    if (!saveBrain(runDir_ / "hunter_best.brain", h, &err)) std::cerr << err << "\n";
    if (!saveBrain(runDir_ / "prey_best.brain", p, &err)) std::cerr << err << "\n";
    if (gen == 1 || gen % cfg_.training.saveEvery == 0) {
        if (!saveBrain(runDir_ / brainFileName("hunter", gen), h, &err)) std::cerr << err << "\n";
        if (!saveBrain(runDir_ / brainFileName("prey", gen), p, &err)) std::cerr << err << "\n";
    }
}

void Trainer::exportWeb(bool running) const {
    ExportInfo info;
    info.running = running;
    info.threads = threads_;
    info.runName = runDir_.filename().string();
    info.from = fromName_;
    info.sharedSlots = spec_.sharedSlots;
    info.privateSlots = spec_.privateSlots;
    info.outboxSlots = spec_.outboxSlots;
    {
        std::string e;
        auto add = [&](const std::string& x) { e += (e.empty() ? "" : ", ") + x; };
        if (spec_.roleInput) add("Rolle");
        if (spec_.enemyVelocity) add("Bewegung");
        if (spec_.mapGrid > 0) add("Karte " + std::to_string(spec_.mapGrid) + "x" + std::to_string(spec_.mapGrid));
        if (spec_.recurrentUnits > 0) add("Rueckkopplung " + std::to_string(spec_.recurrentUnits));
        if (spec_.ping) add("Ping");
        info.extras = e;
    }
    info.league = cfg_.league.enabled;
    info.topologyHunter = topoH_;
    info.topologyPrey = topoP_;
    if (!writeTrainingJs(paths_.webData / "training.js", cfg_, info, history_, replays_))
        std::cerr << "Warnung: Dashboard-Daten konnten nicht geschrieben werden.\n";
}

int Trainer::run(bool resume, int generations, const std::filesystem::path& fromDir) {
    std::error_code ec0;
    if (resume) {
        std::string err;
        if (!loadCheckpoint(err)) {
            std::cerr << "Fortsetzen nicht moeglich: " << err << "\n";
            return 1;
        }
        std::cout << "Checkpoint geladen: " << generation_ << " Generationen bereits trainiert.\n";
        std::ifstream hf(runDir_ / "herkunft.txt");
        if (hf) std::getline(hf, fromName_);
    } else if (!fromDir.empty()) {
        initFresh();
        std::string err;
        if (!seedFrom(fromDir, err)) {
            std::cerr << "Weiterbildung nicht moeglich: " << err << "\n";
            return 1;
        }
        std::filesystem::create_directories(runDir_, ec0);
        std::ofstream hf(runDir_ / "herkunft.txt");
        hf << fromName_ << "\n";
    } else {
        initFresh();
    }
    {
        std::error_code ec;
        std::filesystem::create_directories(runDir_, ec);
        // Verwendete Einstellungen zum Lauf dazulegen (Nachvollziehbarkeit, spaetere Liga)
        if (std::filesystem::exists(paths_.config, ec))
            std::filesystem::copy_file(paths_.config, runDir_ / "config_used.ini",
                                       std::filesystem::copy_options::overwrite_existing, ec);
    }

    auto topoStr = [](const std::vector<int>& t) {
        std::string s;
        for (size_t i = 0; i < t.size(); ++i) s += (i ? "-" : "") + std::to_string(t[i]);
        return s;
    };
    std::cout << "\n=== Training (Ko-Evolution) ===\n"
              << "Jaeger: " << cfg_.hunter.count << "  Gejagte: " << cfg_.prey.count
              << "  Population: " << cfg_.evolution.populationSize << " je Art"
              << "  Spiele/Genom: " << cfg_.evolution.matchesPerGenome << "\n"
              << "Netz Jaeger: " << topoStr(topoH_) << "   Netz Gejagte: " << topoStr(topoP_) << "\n"
              << "Teamspeicher: " << spec_.sharedSlots << "   privat: " << spec_.privateSlots
              << "   Fach: " << spec_.outboxSlots << "   Rettung: "
              << cfg_.world.preyWinThreshold << " von " << cfg_.prey.count << " Gejagten\n"
              << (fromName_.empty() ? "" : "Weiterbildung aus: " + fromName_ + "\n")
              << (spec_.hasExtras() ? std::string("Zusatz-Eingaben: ") + (spec_.roleInput ? "Rolle " : "") +
                                          (spec_.enemyVelocity ? "Gegnerbewegung " : "") +
                                          (spec_.mapGrid > 0 ? "Karte " + std::to_string(spec_.mapGrid) + "x" + std::to_string(spec_.mapGrid) + " " : "") +
                                          (spec_.recurrentUnits > 0 ? "Rueckkopplung " + std::to_string(spec_.recurrentUnits) + " " : "") +
                                          (spec_.ping ? "Ping" : "") + "\n"
                                    : "")
              << (cfg_.world.fairStart ? "Fairer Start: AN (Jaeger nie weiter vom Ziel als die Gejagten)\n" : "")
              << (cfg_.senses.teamKnowledge < 1.0f || (cfg_.senses.knowledgeAnneal > 0 && cfg_.senses.knowledgeStart < 1.0f)
                      ? "Teamwissen gratis teilen: " + std::to_string(static_cast<int>(cfg_.senses.knowledgeStart * 100.0f + 0.5f)) + " % -> " +
                            std::to_string(static_cast<int>(cfg_.senses.teamKnowledge * 100.0f + 0.5f)) + " % der Spiele ueber " +
                            std::to_string(cfg_.senses.knowledgeAnneal) + " Generationen ab Generation " +
                            std::to_string(cfg_.senses.knowledgeFrom) + " (Rest: nur eigene Sicht + Kommunikation)\n" : "")
              << (cfg_.evolution.scriptedShare > 0.0f ? "Regel-Gegner als Anker: " + std::to_string(static_cast<int>(cfg_.evolution.scriptedShare * 100.0f + 0.5f)) + " % der Trainingsspiele\n" : "")
              << (cfg_.evolution.neuronCrossover ? "Crossover: ganze Neuronen\n" : "")
              << (cfg_.evolution.hofReservoir ? "Hall of Fame: gleichmaessige Stichprobe ueber die ganze Geschichte (Reservoir)\n" : "")
              << (!cfg_.evolution.recheckFeedsSelection && cfg_.evolution.championRecheck > 0
                      ? "Champion-Nachpruefung: nur fuer die Champion-Wahl (Fitness der Kandidaten bleibt unveraendert)\n" : "")
              << (cfg_.evolution.keepChampion ? "Champion wird immer in die naechste Generation uebernommen\n" : "")
              << (cfg_.world.earlyDecision ? "Fruehabbruch: Spiel endet, sobald die Gejagten nicht mehr gewinnen koennen\n" : "")
              << (cfg_.world.decisionInterval > 1 ? "Entscheidung nur jeden " + std::to_string(cfg_.world.decisionInterval) + ". Schritt\n" : "")
              << (cfg_.evolution.racingTop > 0.0f && cfg_.evolution.racingMatches > 0
                      ? "Nachspielen der Besten: " + std::to_string(static_cast<int>(cfg_.evolution.racingTop * 100.0f + 0.5f)) + " % der Population, +" +
                            std::to_string(cfg_.evolution.racingMatches) + " Spiele\n" : "")
              << (cfg_.fitness.shapingStart != 1.0f || cfg_.fitness.shapingEnd != 1.0f
                      ? "Hilfsbelohnungen: Faktor " + std::to_string(cfg_.fitness.shapingStart).substr(0, 4) + " -> " +
                            std::to_string(cfg_.fitness.shapingEnd).substr(0, 4) + " ueber " + std::to_string(cfg_.fitness.shapingAnneal) + " Generationen\n" : "")
              << (cfg_.league.enabled ? "Ausbeuter-Liga: AN (" + std::to_string(cfg_.league.population) + " je Seite)\n" : "")
              << (cfg_.variation.enabled ? "Vielfaeltiges Training: AN (Duell/Abhoer-Test/Benchmark unter Standardbedingungen)\n" : "")
              << "Threads: " << threads_ << "\n"
              << "Lauf:      " << runDir_.filename().string() << "\n"
              << "Gehirne:   " << runDir_.string() << "\n"
              << "Dashboard: " << (paths_.web / "dashboard.html").string() << "\n"
              << "Strg+C beendet das Training sauber nach der laufenden Generation.\n\n";

    // Pruefungs-Gegner fuer die absolute Staerke-Messung
    if (cfg_.benchmark.every > 0) {
        std::vector<std::string> msgs;
        benchOk_ = loadBenchmarkPanel(cfg_, paths_, bench_, msgs);
        for (const auto& m : msgs) std::cout << "[benchmark] " << m << "\n";
        if (benchOk_)
            std::cout << "[benchmark] alle " << cfg_.benchmark.every << " Generationen gegen " << bench_.prey.size()
                      << " Pruefungs-Gejagte und " << bench_.hunters.size() << " Pruefungs-Jaeger, je "
                      << cfg_.benchmark.matches << " Spiele\n";
    }

    installStopHandler();
    const int startGen = generation_;
    exportWeb(true);

    while (!g_stopRequested && (generations <= 0 || generation_ - startGen < generations)) {
        const int gen = generation_ + 1;
        const auto t0 = std::chrono::steady_clock::now();
        phTrain_.reset();
        phRecheck_.reset();
        phDuel_.reset();
        phLeague_.reset();
        shaped_.fitness.shaping = shapingFor(gen);
        shaped_.senses.teamKnowledge = knowledgeFor(gen);
        GenerationStats st;
        evaluateGeneration(gen, st);
        runDuel(gen, st);
        runLeague(gen, st);
        st.seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();
        history_.push_back(st);
        generation_ = gen;

        saveBrains(gen);

        // Absolute Staerke: Champion gegen feste Pruefungs-Gegner
        if (benchOk_ && (gen % cfg_.benchmark.every == 0 || gen == 1)) {
            NeuralNet hn(topoH_), pn(topoP_);
            hn.setWeights(champH_);
            pn.setWeights(champP_);
            BenchmarkScore bs = runBenchmark(cfg_, bench_, hn, spec_, pn, spec_, threads_);
            bs.generation = gen;
            storeBenchmarkScore(runDir_, bench_.id, bs);
            writeBenchmarkJs(paths_, bench_);
            std::cout << "  >> Benchmark Gen " << gen << ": " << formatScore(bs) << "\n";
        }

        hunters_.nextGeneration(cfg_.evolution, rng_);
        prey_.nextGeneration(cfg_.evolution, rng_);

        const bool last = g_stopRequested || (generations > 0 && generation_ - startGen >= generations);
        exportWeb(!last);
        if (gen % cfg_.training.saveEvery == 0 || last) {
            std::string err;
            if (!saveCheckpoint(err)) std::cerr << "Warnung: " << err << "\n";
        }

        char comm[64] = "";
        if (st.commTested > 0.5f)
            std::snprintf(comm, sizeof(comm), " | Komm.-Nutzen J %+3.0f G %+3.0f",
                          st.commBenefitHunter * 100.0f, st.commBenefitPrey * 100.0f);
        if (st.leagueTested > 0.5f) {
            char lg[256];
            std::snprintf(lg, sizeof(lg), "          Liga: Ausbeuter-Jaeger %+3.0f Pkt, Ausbeuter-Gejagte %+3.0f Pkt "
                          "gegenueber dem Champion (Schwaeche ab %+.0f) | gefunden J %d G %d\n",
                          st.exploitAdvH * 100.0f, st.exploitAdvP * 100.0f, cfg_.league.margin * 100.0f,
                          exH_.found, exP_.found);
            pendingLeagueLine_ = lg;
        }
        char line[400];
        std::snprintf(line, sizeof(line),
                      "Gen %5d | Jaeger Fit %7.1f (Avg %7.1f) | Gejagte Fit %7.1f (Avg %7.1f) | "
                      "Training J-Siege %s | Duell J-Siege %s, gerettet %s, %4.1fs%s | %5.2fs\n",
                      gen, st.hunterBest, st.hunterAvg, st.preyBest, st.preyAvg,
                      pct(st.trainHunterWinRate).c_str(), pct(st.duelHunterWinRate).c_str(),
                      pct(st.duelRescuedRate).c_str(), st.duelAvgDuration, comm, st.seconds);
        std::cout << line;
        if (!pendingLeagueLine_.empty()) { std::cout << pendingLeagueLine_; pendingLeagueLine_.clear(); }
        {
            // Diagnose: Zeit je Phase, Auslastung der Threads, Rechentempo je Thread
            const double total = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            auto util = [&](const PhaseClock& p) {
                return p.wall > 0 ? 100.0 * (p.busyNs.load() * 1e-9) / (p.wall * threads_) : 0.0;
            };
            auto rate = [&](const PhaseClock& p) {
                const double busy = p.busyNs.load() * 1e-9;
                return busy > 0 ? p.steps / busy / 1000.0 : 0.0;
            };
            const double rest = total - phTrain_.wall - phRecheck_.wall - phDuel_.wall - phLeague_.wall;
            char lgz[48] = "";
            if (cfg_.league.enabled) std::snprintf(lgz, sizeof(lgz), " | Liga %.1fs", phLeague_.wall);
            char diag[360];
            std::snprintf(diag, sizeof(diag),
                          "          Zeit %.1fs: Training %.1fs [Auslastung %3.0f%%, %.0fk Schritte/s je Thread] | "
                          "Nachpruefung %.1fs [%3.0f%%] | Duell+Abhoer %.1fs [%3.0f%%]%s | Rest %.1fs\n",
                          total, phTrain_.wall, util(phTrain_), rate(phTrain_), phRecheck_.wall, util(phRecheck_),
                          phDuel_.wall, util(phDuel_), lgz, rest);
            std::cout << diag << std::flush;
        }
    }

    std::signal(SIGINT, SIG_DFL);
    std::cout << "\nTraining beendet nach Generation " << generation_ << ". Checkpoint und Gehirne sind gespeichert.\n";
    return 0;
}

} // namespace hp
