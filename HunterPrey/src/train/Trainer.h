#pragma once
// Ko-Evolution: zwei Populationen (Jaeger, Gejagte) trainieren gegeneinander.
// Pro Generation spielt jedes Genom mehrere Runden gegen Gegner aus
//   - dem Champion der Vorgeneration,
//   - der Hall of Fame (fruehere Champions),
//   - der aktuellen Gegnerpopulation.
// Ein Genom steuert dabei ALLE Kreaturen seines Teams (gemeinsames Gehirn).
#include "app/Paths.h"
#include "core/Config.h"
#include "core/Random.h"
#include "evo/Evolution.h"
#include "io/WebExport.h"
#include "sim/Match.h"
#include "train/Benchmark.h"

#include <atomic>
#include <deque>
#include <string>
#include <vector>

namespace hp {

extern std::atomic<bool> g_stopRequested;
void installStopHandler();

// Zeitmessung pro Phase (Diagnose: rechnen die Threads oder warten sie?)
struct PhaseClock {
    double wall = 0;                       // Sekunden Wanduhr
    std::atomic<long long> busyNs{0};      // Summe der Rechenzeit aller Spiele (alle Threads)
    long long steps = 0;                   // simulierte Schritte
    void reset() { wall = 0; busyNs = 0; steps = 0; }
};

class Trainer {
public:
    // runDir: eigener Ordner dieses Trainingslaufs (brains/<name>)
    Trainer(const Config& cfg, const Paths& paths, const std::filesystem::path& runDir, unsigned threads);
    // generations: Anzahl Generationen fuer diesen Lauf (0 = endlos bis Strg+C)
    // fromDir: bei neuem Training optional ein bestehender Lauf, aus dessen Gehirnen gestartet wird
    int run(bool resume, int generations, const std::filesystem::path& fromDir = {});

private:
    void initFresh();
    bool seedFrom(const std::filesystem::path& dir, std::string& err);
    bool saveCheckpoint(std::string& err) const;
    bool loadCheckpoint(std::string& err);
    void evaluateGeneration(int gen, GenerationStats& st);
    void runDuel(int gen, GenerationStats& st);
    void saveBrains(int gen) const;
    void exportWeb(bool running) const;

    const Config& cfg_;
    Config shaped_;          // Kopie von cfg_ mit dem aktuellen Faktor fuer die Hilfsbelohnungen (nur Training/Liga)
    float shapingFor(int gen) const;
    float knowledgeFor(int gen) const;
    Paths paths_;
    std::filesystem::path runDir_;
    std::filesystem::path checkpointPath_;
    unsigned threads_;
    BrainSpec spec_;
    std::vector<int> topoH_, topoP_;
    Population hunters_, prey_;
    HallOfFame hofH_, hofP_;
    Rng rng_;
    int generation_ = 0;    // Anzahl abgeschlossener Generationen
    std::vector<float> champH_, champP_;
    float champHFit_ = 0, champPFit_ = 0;
    std::vector<GenerationStats> history_;
    std::deque<Replay> replays_;
    std::string fromName_;
    std::vector<std::vector<float>> strongH_, strongP_;   // Beste der letzten Generation (Gegner-Pool)
    void recheckChampions(int gen, GenerationStats& st, int& bestH, int& bestP);
    PhaseClock phTrain_, phRecheck_, phDuel_, phLeague_;

    // Ausbeuter-Liga: exH_ = Jaeger, die den Gejagten-Champion ausnutzen; exP_ umgekehrt
    struct Exploiters {
        Population pop;
        std::vector<float> best;   // bester Ausbeuter der letzten Generation (Trainingsgegner)
        int32_t age = 0;           // Generationen seit dem letzten Neustart
        int32_t found = 0;         // gefundene Schwaechen
    };
    Exploiters exH_, exP_;
    void runLeague(int gen, GenerationStats& st);
    void resetExploiters(Exploiters& ex, const std::vector<float>& from, const std::vector<int>& topo);
    template <class F> void runPhase(PhaseClock& pc, size_t n, F&& fn);
    BenchmarkPanel bench_;
    bool benchOk_ = false;
    std::string pendingLeagueLine_;
};

} // namespace hp
