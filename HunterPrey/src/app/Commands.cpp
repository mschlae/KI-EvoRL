#include "app/Commands.h"

#include "app/Paths.h"
#include "core/Config.h"
#include "core/Parallel.h"
#include "evo/Evolution.h"
#include "io/BrainIO.h"
#include "io/WebExport.h"
#include "sim/Match.h"
#include "train/Benchmark.h"
#include "train/Trainer.h"
#include "viz/Viewer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace hp {

namespace fs = std::filesystem;

void printUsage() {
    std::cout <<
        "Jaeger & Gejagte - Neuroevolution\n\n"
        "Aufruf: HunterPrey [befehl] [optionen]\n\n"
        "Befehle:\n"
        "  (ohne)       interaktives Menue\n"
        "  train        Training starten          [--run name] [--generations N] [--resume] [--threads N] [--no-dashboard]\n"
        "               Weiterbildung:            --from <lauf>  (startet mit den Gehirnen eines bestehenden Laufs,\n"
        "                                         uebertragen ins aktuelle Format; '.' = alte Gehirne direkt in brains/)\n"
        "  simulate     Simulationsfenster         [--hunter datei] [--prey datei]\n"
        "  tournament   Spiele ohne Grafik         [--hunter datei] [--prey datei] [--rounds N] [--seed S]\n"
        "                                         [--mute hunter|prey|both]  (Abhoer-Test: Kommunikation stumm)\n"
        "                                         [--vary]  (variierte Bedingungen wie im vielfaeltigen Training)\n"
        "                                         [--knowledge 0..1]  (Anteil der Spiele mit gratis geteiltem Teamwissen; 0 = nur Kommunikation)\n"
        "  replay       Wiederholung fuers Dashboard [--hunter datei] [--prey datei] [--seed S]\n"
        "  benchmark    absolute Staerke rueckwirkend berechnen [--run lauf|all] [--every N (Standard 50)]\n"
        "               --detail --run lauf:      Aufschluesselung pro Gegner und Karte (warum stagniert die Kurve?)\n"
        "  balance      Balance-Test: Regel-Teams (ohne Lernen) gegeneinander und gegen die neuesten Gehirne\n"
        "                                         [--rounds N] [--seed S] [--hunter datei] [--prey datei] [--vary]\n"
        "  ladder       Leiter: alle Snapshots eines Laufs gegeneinander (Fortschritt oder Kreislauf?)\n"
        "                                         --run lauf [--every N (Standard 50)] [--rounds N] [--seed S] [--knowledge 0..1]\n"
        "  speedtest    Geschwindigkeitstest: 1 Thread gegen alle Threads (findet Bremsen wie Debug/Debugger/Akku)\n"
        "  dashboard    Dashboard im Browser oeffnen\n\n"
        "Gehirn-Dateien werden relativ zum Ordner brains/ gesucht, z.B.\n"
        "  --hunter hunter_gen00450.brain                 (alte Gehirne direkt in brains/)\n"
        "  --hunter lauf_2026-12-02_1400/hunter_best.brain (Gehirne eines Trainingslaufs)\n\n"
        "Allgemein: --root ordner  --config datei.ini\n";
}

namespace {

void loadConfig(const Paths& paths, Config& cfg) {
    std::vector<std::string> msgs;
    cfg.loadFromFile(paths.config.string(), msgs);
    for (const auto& m : msgs) std::cout << "[config] " << m << "\n";
    NeuralNet::setFastTanh(cfg.network.fastTanh);
}

void openInBrowser(const fs::path& file) {
#ifdef _WIN32
    const std::string cmd = "start \"\" \"" + file.string() + "\"";
#elif defined(__APPLE__)
    const std::string cmd = "open \"" + file.string() + "\"";
#else
    const std::string cmd = "xdg-open \"" + file.string() + "\" >/dev/null 2>&1 &";
#endif
    if (std::system(cmd.c_str()) != 0) std::cout << "Bitte manuell oeffnen: " << file.string() << "\n";
}

std::string specText(const BrainSpec& s) {
    if (s.inputVersion < 2) return "altes Format, ohne Teamspeicher";
    std::string t = s.sharedSlots == 0 ? "ohne Teamspeicher" : "Teamspeicher " + std::to_string(s.sharedSlots);
    if (s.privateSlots > 0) t += ", privat " + std::to_string(s.privateSlots);
    if (s.outboxSlots > 0) t += ", Fach " + std::to_string(s.outboxSlots);
    if (s.roleInput) t += ", Rolle";
    if (s.enemyVelocity) t += ", Bewegung";
    if (s.mapGrid > 0) t += ", Karte " + std::to_string(s.mapGrid) + "x" + std::to_string(s.mapGrid);
    if (s.recurrentUnits > 0) t += ", Rueckkopplung " + std::to_string(s.recurrentUnits);
    if (s.ping) t += ", Ping";
    return t;
}

// Laedt ein Gehirn (altes oder neues Format) und prueft, ob es zur Konfiguration passt.
// Leerer Pfad -> neuestes Gehirn; fehlt eines -> Zufallsgehirn.
bool loadBrainFor(const Config& cfg, const Paths& paths, Team team, const std::string& pathArg,
                  NeuralNet& net, BrainSpec& spec, std::string& label) {
    const std::string species = cfg.species(team).name;
    fs::path p = pathArg.empty() ? latestBrain(paths.brains, species) : fs::path(pathArg);
    std::error_code ec;
    if (!pathArg.empty() && !fs::exists(p, ec) && fs::exists(paths.brains / p, ec)) p = paths.brains / p;

    if (!p.empty()) {
        BrainFile bf;
        std::string err;
        if (!loadBrain(p, bf, &err)) {
            std::cerr << err << "\n";
            return false;
        }
        if (!World::compatible(cfg, team, bf.layers, bf.spec)) {
            std::cerr << "Gehirn " << p.filename().string()
                      << " passt nicht zur aktuellen config.ini (andere Anzahl Sehstrahlen?).\n";
            return false;
        }
        net = NeuralNet(bf.layers);
        net.setWeights(bf.weights);
        spec = bf.spec;
        label = brainDisplayName(paths.brains, p) + " (Gen " + std::to_string(bf.generation) + ", " + specText(spec) + ")";
        return true;
    }
    spec = World::specFromConfig(cfg);
    const auto topo = World::topology(cfg, team, spec);
    Rng rng(team == Team::Hunter ? 11 : 22);
    Genome g;
    initGenome(g, topo, rng);
    net = NeuralNet(topo);
    net.setWeights(g.weights);
    label = "Zufallsgehirn (untrainiert)";
    std::cout << "Hinweis: kein trainiertes Gehirn fuer '" << species << "' gefunden - verwende Zufallsgehirn.\n";
    return true;
}

std::string autoRunName() {
    std::time_t t = std::time(nullptr);
    char buf[64];
    std::strftime(buf, sizeof(buf), "lauf_%Y-%m-%d_%H%M", std::localtime(&t));
    return buf;
}

// Laufordner mit Checkpoint, neuester zuerst
std::vector<fs::path> runsWithCheckpoint(const Paths& paths) {
    std::vector<std::pair<fs::file_time_type, fs::path>> v;
    std::error_code ec;
    if (!fs::is_directory(paths.brains, ec)) return {};
    for (const auto& e : fs::directory_iterator(paths.brains, ec)) {
        if (!e.is_directory()) continue;
        const fs::path cp = e.path() / "checkpoint.bin";
        if (fs::exists(cp, ec)) v.push_back({fs::last_write_time(cp, ec), e.path()});
    }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<fs::path> out;
    for (auto& x : v) out.push_back(x.second);
    return out;
}

int cmdTrain(const CliOptions& o, const Paths& paths, Config& cfg) {
    if (o.threads >= 0) cfg.training.threads = o.threads;
    const int gens = o.generations >= 0 ? o.generations : cfg.training.generations;
    const unsigned threads = resolveThreadCount(cfg.training.threads);

    fs::path runDir;
    std::error_code ec;
    if (o.resume) {
        if (!o.run.empty()) {
            runDir = paths.brains / o.run;
        } else {
            auto runs = runsWithCheckpoint(paths);
            if (runs.empty()) {
                std::cerr << "Kein Trainingslauf zum Fortsetzen gefunden (brains/<lauf>/checkpoint.bin).\n";
                return 1;
            }
            runDir = runs.front();
        }
    } else {
        std::string name = !o.run.empty() ? o.run : (!cfg.training.runName.empty() ? cfg.training.runName : autoRunName());
        runDir = paths.brains / name;
        if (fs::exists(runDir / "checkpoint.bin", ec)) {
            // Nie einen bestehenden Lauf ueberschreiben
            int k = 2;
            while (fs::exists(paths.brains / (name + "_" + std::to_string(k)), ec)) ++k;
            name += "_" + std::to_string(k);
            runDir = paths.brains / name;
            std::cout << "Lauf existiert schon - neuer Name: " << name << "\n";
        }
    }

    fs::path fromDir;
    if (!o.resume && !o.from.empty()) {
        fromDir = o.from == "." ? paths.brains : paths.brains / o.from;
        if (!fs::is_directory(fromDir, ec)) {
            std::cerr << "Lauf zum Weiterbilden nicht gefunden: " << fromDir.string() << "\n";
            return 1;
        }
    }
    Trainer trainer(cfg, paths, runDir, threads);
    if (cfg.training.openDashboard && !o.noDashboard) {
        if (!o.resume) {
            ExportInfo info;
            info.running = true;
            info.threads = threads;
            info.runName = runDir.filename().string();
            info.sharedSlots = cfg.senses.sharedMemory;
            info.privateSlots = cfg.senses.privateMemory;
            info.outboxSlots = cfg.senses.outbox;
            const BrainSpec spec = World::specFromConfig(cfg);
            info.topologyHunter = World::topology(cfg, Team::Hunter, spec);
            info.topologyPrey = World::topology(cfg, Team::Prey, spec);
            writeTrainingJs(paths.webData / "training.js", cfg, info, {}, {});
        }
        openInBrowser(paths.web / "dashboard.html");
    }
    return trainer.run(o.resume, gens, fromDir);
}

int cmdSimulate(const CliOptions& o, const Paths& paths, const Config& cfg) {
#ifdef HP_WITH_VIEWER
    return runViewer(cfg, paths, o.hunter, o.prey);
#else
    (void)o; (void)paths; (void)cfg;
    std::cerr << "Dieses Programm wurde ohne Simulationsfenster gebaut (HP_WITH_VIEWER=OFF).\n"
                 "Alternative: 'HunterPrey replay' erzeugt eine Wiederholung fuer das Browser-Dashboard.\n";
    return 1;
#endif
}

int cmdTournament(const CliOptions& o, const Paths& paths, const Config& cfg) {
    NeuralNet hn, pn;
    BrainSpec hs, ps;
    std::string hl, pl;
    if (!loadBrainFor(cfg, paths, Team::Hunter, o.hunter, hn, hs, hl)) return 1;
    if (!loadBrainFor(cfg, paths, Team::Prey, o.prey, pn, ps, pl)) return 1;
    const int N = std::max(1, o.rounds);
    const bool muteH = o.mute == "hunter" || o.mute == "both" || o.mute == "jaeger";
    const bool muteP = o.mute == "prey" || o.mute == "both" || o.mute == "gejagte";
    if (!o.mute.empty() && !muteH && !muteP) {
        std::cerr << "--mute erwartet hunter, prey oder both\n";
        return 1;
    }
    Config tcfg = cfg;
    tcfg.variation.enabled = o.vary;   // Turniere standardmaessig unter Standardbedingungen
    std::cout << "Turnier (" << N << " Runden, Gejagte gewinnen ab " << cfg.world.preyWinThreshold
              << " von " << cfg.prey.count << " Geretteten" << (o.vary ? ", VARIIERTE Bedingungen" : "") << ")\n"
              << "  Jaeger:  " << hl << (muteH ? "   [Kommunikation STUMM]" : "") << "\n"
              << "  Gejagte: " << pl << (muteP ? "   [Kommunikation STUMM]" : "") << "\n";

    std::vector<MatchResult> res(static_cast<size_t>(N));
    const uint64_t base = o.hasSeed ? o.seed
        : static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto t0 = std::chrono::steady_clock::now();
    parallelFor(static_cast<size_t>(N), resolveThreadCount(cfg.training.threads), [&](size_t i) {
        NeuralNet h = hn, p = pn;   // eigene Kopie pro Thread (interne Puffer)
        res[i] = runMatchVaried(tcfg, Brain{&h, hs, muteH}, Brain{&p, ps, muteP}, hashCombine(base, i));
    });
    const float secs = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();

    int caughtAll = 0, timeout = 0, tooFew = 0, goal = 0, found = 0;
    double dur = 0, caught = 0, rescued = 0;
    for (const auto& r : res) {
        if (r.outcome == Outcome::HuntersCaughtAll) ++caughtAll;
        else if (r.outcome == Outcome::HuntersTimeout) ++timeout;
        else if (r.outcome == Outcome::HuntersTooFewRescued) ++tooFew;
        else if (r.outcome == Outcome::PreyReachedGoal) ++goal;
        if (r.preyFoundGoal) ++found;
        dur += r.duration;
        caught += r.preyCaught;
        rescued += r.preyRescued;
    }
    auto pc = [&](int v) { return 100.0 * v / N; };
    std::printf("\nErgebnis nach %d Runden (%.1fs):\n", N, secs);
    std::printf("  Jaeger gewinnen:   %5.1f%%  (alle gefressen %.1f%%, zu wenige gerettet %.1f%%, Zeit abgelaufen %.1f%%)\n",
                pc(caughtAll + timeout + tooFew), pc(caughtAll), pc(tooFew), pc(timeout));
    std::printf("  Gejagte gewinnen:  %5.1f%%\n", pc(goal));
    std::printf("  Ziel entdeckt:     %5.1f%%\n", pc(found));
    std::printf("  Rundendauer:       %5.1fs im Schnitt\n", dur / N);
    std::printf("  Gefressen:         %5.2f von %d Gejagten im Schnitt\n", caught / N, cfg.prey.count);
    std::printf("  Gerettet:          %5.2f von %d Gejagten im Schnitt\n", rescued / N, cfg.prey.count);
    return 0;
}

// Balance-Test: Ist die Welt fuer eine Seite von Haus aus im Vorteil? Zwei einfache Regel-Teams (ohne Lernen)
// spielen gegeneinander und - falls vorhanden - gegen die trainierten Gehirne. Eine Welt, in der schon die
// Regel-Gejagten fast immer oder fast nie gewinnen, laesst der Evolution kaum Spielraum.
int cmdBalance(const CliOptions& o, const Paths& paths, const Config& cfg) {
    const int N = std::max(1, o.rounds);
    const uint64_t base = o.hasSeed ? o.seed : 1ull;
    Config tcfg = cfg;
    tcfg.variation.enabled = o.vary;

    struct Side { bool scripted = true; NeuralNet net; BrainSpec spec; std::string label; };
    auto loadLearned = [&](Team t, const std::string& arg, Side& s) {
        if (arg.empty() && latestBrain(paths.brains, cfg.species(t).name).empty()) return false;
        std::string label;
        if (!loadBrainFor(cfg, paths, t, arg, s.net, s.spec, label)) return false;
        s.scripted = false;
        s.label = label;
        return true;
    };
    Side ruleH, ruleP, learnH, learnP;
    ruleH.label = "Regel-Jaeger";
    ruleP.label = "Regel-Gejagte";
    const bool haveH = loadLearned(Team::Hunter, o.hunter, learnH);
    const bool haveP = loadLearned(Team::Prey, o.prey, learnP);

    std::cout << "Balance-Test (" << N << " Runden je Paarung, gleiche Karten" << (o.vary ? ", variierte Bedingungen" : "")
              << ", Gejagte gewinnen ab " << cfg.world.preyWinThreshold << " von " << cfg.prey.count << " Geretteten)\n"
              << "  Regel-Jaeger:  laufen zur bekannten Beute, sonst bewachen sie die Zone\n"
              << "  Regel-Gejagte: laufen direkt zur Zone (kennen sie von Anfang an = Orakelwissen)\n"
              << "  Beide weichen Hindernissen aus, haben aber sonst keine Intelligenz.\n";
    if (haveH) std::cout << "  gelernte Jaeger:  " << learnH.label << "\n";
    if (haveP) std::cout << "  gelernte Gejagte: " << learnP.label << "\n";
    std::cout << "\n";

    auto play = [&](const char* title, const Side& h, const Side& p) {
        std::vector<MatchResult> res(static_cast<size_t>(N));
        parallelFor(static_cast<size_t>(N), resolveThreadCount(cfg.training.threads), [&](size_t i) {
            NeuralNet hn = h.net, pn = p.net;
            Brain hb{h.scripted ? nullptr : &hn, h.spec}, pb{p.scripted ? nullptr : &pn, p.spec};
            hb.scripted = h.scripted;
            pb.scripted = p.scripted;
            res[i] = runMatchVaried(tcfg, hb, pb, hashCombine(base, i));
        });
        int hw = 0;
        double caught = 0, rescued = 0, dur = 0;
        for (const auto& r : res) {
            if (r.huntersWon()) ++hw;
            caught += r.preyCaught;
            rescued += r.preyRescued;
            dur += r.duration;
        }
        const double rate = 100.0 * hw / N;
        std::printf("  %-32s Jaeger gewinnen %5.1f%% | gefressen %.2f, gerettet %.2f von %d | %.1fs\n", title, rate,
                    caught / N, rescued / N, cfg.prey.count, dur / N);
        return rate;
    };
    const double rr = play("Regel-Jaeger : Regel-Gejagte", ruleH, ruleP);
    if (haveP) play("Regel-Jaeger : gelernte Gejagte", ruleH, learnP);
    if (haveH) play("gelernte Jaeger : Regel-Gejagte", learnH, ruleP);
    if (haveH && haveP) play("gelernte Jaeger : gelernte Gejagte", learnH, learnP);

    std::cout << "\nEinordnung:\n";
    if (rr < 15.0)
        std::cout << "  Schon einfache Regel-Gejagte gewinnen fast immer -> die Gejagten sind strukturell im Vorteil.\n"
                     "  Die Jaeger haben es dann sehr schwer, ein Lernsignal zu bekommen. Gegenmittel: goal_radius\n"
                     "  kleiner, prey_win_threshold hoeher, Jaeger schneller/wendiger oder weiteres Sichtfeld.\n";
    else if (rr > 85.0)
        std::cout << "  Schon einfache Regel-Jaeger gewinnen fast immer -> die Jaeger sind strukturell im Vorteil.\n"
                     "  Gegenmittel: goal_radius groesser, prey_win_threshold niedriger, Gejagte schneller/wendiger.\n";
    else
        std::cout << "  Regel gegen Regel liegt im Mittelfeld -> beide Seiten haben von Haus aus eine Chance.\n"
                     "  Kippt das Duell im Training trotzdem einseitig, liegt es am Lernen, nicht an der Welt.\n";
    std::cout << "  Faustregel: Regel-Teams sind keine Obergrenze. Gute gelernte Teams sollten sie deutlich schlagen.\n";
    return 0;
}

// Geschwindigkeitstest: Wo geht die Rechenzeit verloren? Ein Thread allein gegen alle Threads zusammen.
int cmdSpeedtest(const CliOptions& o, const Paths& paths, const Config& cfg) {
    (void)paths;
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    const unsigned all = resolveThreadCount(cfg.training.threads);
    std::cout << "Geschwindigkeitstest\n";
#ifdef NDEBUG
    std::cout << "  Build:            optimiert (Release)\n";
#else
    std::cout << "  Build:            DEBUG (nicht optimiert) -> 10-30x langsamer! In Visual Studio 'x64-release' waehlen.\n";
#endif
#ifdef _WIN32
    std::cout << "  Debugger:         " << (IsDebuggerPresent() ? "ANGEHAENGT (F5) -> langsamer, besser Strg+F5 oder Start aus der Konsole" : "nein") << "\n";
    SYSTEM_POWER_STATUS ps{};
    if (GetSystemPowerStatus(&ps))
        std::cout << "  Stromversorgung:  " << (ps.ACLineStatus == 1 ? "Netzteil" : ps.ACLineStatus == 0 ? "AKKU -> Laptops drosseln oft stark!" : "unbekannt") << "\n";
#endif
    std::cout << "  Threads:          " << all << " (Rechner meldet " << hw << ")\n\n";

    const BrainSpec spec = World::specFromConfig(cfg);
    const auto th = World::topology(cfg, Team::Hunter, spec), tp = World::topology(cfg, Team::Prey, spec);
    Rng rng(3);
    Genome gh, gp;
    initGenome(gh, th, rng);
    initGenome(gp, tp, rng);
    Config tcfg = cfg;
    tcfg.variation.enabled = false;
    const int perThread = std::max(4, o.rounds / 25);   // Standard 200 Runden -> 8 Spiele je Thread

    auto measure = [&](unsigned threads) {
        const size_t jobs = static_cast<size_t>(perThread) * threads;
        std::vector<double> steps(jobs, 0.0);
        const auto t0 = std::chrono::steady_clock::now();
        parallelFor(jobs, threads, [&](size_t i) {
            NeuralNet hn(th), pn(tp);
            hn.setWeights(gh.weights);
            pn.setWeights(gp.weights);
            const MatchResult r = runMatch(tcfg, Brain{&hn, spec}, Brain{&pn, spec}, hashCombine(77, i));
            steps[i] = static_cast<double>(r.duration) * cfg.world.stepsPerSecond;
        });
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        double total = 0;
        for (double s : steps) total += s;
        return total / secs / threads;   // Schritte pro Sekunde und Thread
    };
    const double single = measure(1);
    std::printf("  1 Thread:          %7.0f Schritte/s\n", single);
    double half = 0;
    if (all >= 4) { half = measure(std::max(1u, all / 2)); std::printf("  %2u Threads (halb):  %7.0f Schritte/s je Thread\n", std::max(1u, all / 2), half); }
    const double full = measure(all);
    std::printf("  %2u Threads (alle):  %7.0f Schritte/s je Thread\n\n", all, full);
    const unsigned halfN = std::max(1u, all / 2);
    const double totalSingle = single, totalHalf = half * halfN, totalFull = full * all;
    std::printf("  Gesamtleistung:    1 Thread %.0f | %u Threads %.0f | %u Threads %.0f Schritte/s\n\n", totalSingle, halfN, totalHalf, all, totalFull);

    std::cout << "Einordnung (ein normaler Rechner schafft im Release-Build etwa 100.000 Schritte/s je Thread):\n";
    if (single < 40000.0)
        std::cout << "  Schon ein einzelner Thread ist langsam -> Debug-Build, Debugger, Akku/Energiesparmodus oder Hitze-Drosselung.\n"
                     "  Pruefe die Hinweise oben (Build, Debugger, Stromversorgung) und die Energieeinstellungen von Windows.\n";
    else if (all >= 4 && totalFull < 1.05 * totalHalf)
        std::cout << "  Mehr Threads bringen kaum noch Gesamtleistung (Effizienzkerne, Hyperthreading, Hitze).\n"
                     "  Setze in config.ini [training] threads auf " << halfN << " und vergleiche - dann bleibt der Rechner auch bedienbarer.\n";
    else
        std::cout << "  Sieht gut aus. Dass die Leistung je Thread sinkt, ist bei Hyperthreading/Effizienzkernen normal -\n"
                     "  entscheidend ist die Gesamtleistung, und die steigt mit mehr Threads. 'threads = 0' (alle) beibehalten.\n"
                     "  Soll der Rechner nebenbei bedienbar bleiben: threads = " << std::max(1u, all - 2) << ".\n";
    return 0;
}

// Absolute Staerke rueckwirkend fuer die Snapshots eines oder aller Laeufe
// benchmark --detail: Aufschluesselung der absoluten Staerke pro Pruefungs-Gegner und pro Karte.
// Beantwortet "warum stagniert die Kurve?": Mittel ueber die Gegner versteckt, ob einzelne Gegner
// gar nicht mehr zu schlagen sind, ob es Karten gibt, die nie jemand gewinnt (Obergrenze), und
// wie die verlorenen Spiele enden.
int cmdBenchmarkDetail(const CliOptions& o, const Paths& paths, const Config& cfg, const BenchmarkPanel& panel) {
    if (o.run.empty() || o.run == "all") { std::cerr << "benchmark --detail braucht --run <lauf>.\n"; return 1; }
    const fs::path dir = paths.brains / o.run;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) { std::cerr << "Lauf nicht gefunden: " << dir.string() << "\n"; return 1; }
    const int every = o.every > 0 ? o.every : 50;
    const unsigned threads = resolveThreadCount(cfg.training.threads);
    std::vector<int> gens;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        int g = 0;
        if (std::sscanf(e.path().filename().string().c_str(), "hunter_gen%d.brain", &g) == 1 && (g % every == 0 || g == 1) &&
            fs::exists(dir / brainFileName("prey", g), ec))
            gens.push_back(g);
    }
    std::sort(gens.begin(), gens.end());
    if (gens.empty()) { std::cerr << "Keine Snapshots mit --every " << every << " gefunden.\n"; return 1; }

    const size_t nP = panel.prey.size(), nH = panel.hunters.size(), N = static_cast<size_t>(cfg.benchmark.matches);
    std::cout << "\nDetail-Auswertung Lauf " << o.run << ": " << N << " Karten pro Gegner (Seed " << cfg.benchmark.seed
              << "), Teamwissen gratis: " << static_cast<int>(cfg.senses.teamKnowledge * 100.0f + 0.5f) << " %\n";
    std::cout << "Pruefungs-Gejagte (Gegner der Jaeger): ";
    for (size_t i = 0; i < nP; ++i) std::cout << "J" << i + 1 << "=" << panel.prey[i].name << "  ";
    std::cout << "\nPruefungs-Jaeger  (Gegner der Gejagten): ";
    for (size_t i = 0; i < nH; ++i) std::cout << "G" << i + 1 << "=" << panel.hunters[i].name << "  ";
    std::cout << "\n\n";

    // gewonnen[seite][gegner][karte] ueber alle Snapshots
    struct Side { std::vector<std::vector<int>> wins; std::vector<std::vector<int>> outcomes; };   // wins: Anzahl Snapshots, die die Karte gewinnen
    Side hs, ps;
    hs.wins.assign(nP, std::vector<int>(N, 0));
    ps.wins.assign(nH, std::vector<int>(N, 0));
    BenchmarkDetail last;
    std::vector<std::vector<float>> rowsH, rowsP;
    int used = 0;
    for (int g : gens) {
        BrainFile hb, pb;
        std::string err;
        if (!loadBrain(dir / brainFileName("hunter", g), hb, &err) || !loadBrain(dir / brainFileName("prey", g), pb, &err)) { std::cerr << err << "\n"; continue; }
        if (!World::compatible(cfg, Team::Hunter, hb.layers, hb.spec) || !World::compatible(cfg, Team::Prey, pb.layers, pb.spec)) continue;
        NeuralNet hn(hb.layers), pn(pb.layers);
        hn.setWeights(hb.weights);
        pn.setWeights(pb.weights);
        BenchmarkDetail d = runBenchmarkDetail(cfg, panel, hn, hb.spec, pn, pb.spec, threads);
        std::vector<float> rh, rp;
        float sumH = 0, sumP = 0;
        for (size_t i = 0; i < nP; ++i) {
            int w = 0;
            for (size_t j = 0; j < N; ++j) if (d.hunterTest[i][j].huntersWon()) { ++w; ++hs.wins[i][j]; }
            rh.push_back(100.0f * static_cast<float>(w) / static_cast<float>(N));
            sumH += static_cast<float>(w);
        }
        for (size_t i = 0; i < nH; ++i) {
            int w = 0;
            for (size_t j = 0; j < N; ++j) if (!d.preyTest[i][j].huntersWon()) { ++w; ++ps.wins[i][j]; }
            rp.push_back(100.0f * static_cast<float>(w) / static_cast<float>(N));
            sumP += static_cast<float>(w);
        }
        rh.push_back(100.0f * sumH / static_cast<float>(N * nP));
        rp.push_back(100.0f * sumP / static_cast<float>(N * nH));
        rowsH.push_back(rh); rowsP.push_back(rp);
        used = static_cast<int>(rowsH.size());
        last = std::move(d);
        std::printf("Gen %5d  Jaeger: ", g);
        for (size_t i = 0; i + 1 < rh.size(); ++i) std::printf("J%zu %5.1f  ", i + 1, rh[i]);
        std::printf("| Mittel %5.1f    Gejagte: ", rh.back());
        for (size_t i = 0; i + 1 < rp.size(); ++i) std::printf("G%zu %5.1f  ", i + 1, rp[i]);
        std::printf("| Mittel %5.1f\n", rp.back());
        std::cout << std::flush;
    }
    if (used == 0) { std::cerr << "Kein Snapshot passt zur config.ini.\n"; return 1; }

    auto ci = [&](float meanPct, size_t n) { const float p = meanPct / 100.0f; return 196.0f * std::sqrt(std::max(0.0f, p * (1.0f - p)) / static_cast<float>(n)); };
    std::printf("\nRauschen: bei %zu Spielen pro Mittelwert liegt die 95%%-Schwankung bei etwa +-%.1f Punkten (Jaeger) bzw. +-%.1f (Gejagte) - Unterschiede darunter sind Zufall.\n",
                N * nP, ci(rowsH.back().back(), N * nP), ci(rowsP.back().back(), N * nH));

    auto analyse = [&](const char* title, const char* tag, const Side& sd, size_t nOpp, bool hunterSide) {
        std::cout << "\n" << title << " (" << used << " Snapshots)\n";
        std::cout << "  Gegner    nie gewonnen   immer gewonnen   wechselnd   |  letzter Snapshot: Ausgang der verlorenen Spiele\n";
        float ceiling = 0.0f;
        for (size_t i = 0; i < nOpp; ++i) {
            int never = 0, always = 0, mixed = 0;
            for (size_t j = 0; j < N; ++j) {
                const int w = sd.wins[i][j];
                if (w == 0) ++never; else if (w == used) ++always; else ++mixed;
            }
            ceiling += 100.0f * static_cast<float>(N - static_cast<size_t>(never)) / static_cast<float>(N);
            int lost = 0, a = 0, b = 0, c = 0, d2 = 0;
            const auto& row = hunterSide ? last.hunterTest[i] : last.preyTest[i];
            for (size_t j = 0; j < N; ++j) {
                const Outcome oc = row[j].outcome;
                const bool won = hunterSide ? huntersWin(oc) : !huntersWin(oc);
                if (won) continue;
                ++lost;
                if (oc == Outcome::PreyReachedGoal) ++a;
                else if (oc == Outcome::HuntersCaughtAll) ++b;
                else if (oc == Outcome::HuntersTimeout) ++c;
                else ++d2;
            }
            std::printf("  %s%zu     %4d (%3.0f%%)     %4d (%3.0f%%)    %4d       |  %d verloren", tag, i + 1,
                        never, 100.0 * never / N, always, 100.0 * always / N, mixed, lost);
            if (hunterSide) std::printf(": %d Gejagte retten sich\n", a);
            else std::printf(": %d alle gefressen, %d Zeit abgelaufen, %d zu wenige gerettet (Fruehabbruch)\n", b, c, d2);
        }
        std::printf("  -> Obergrenze (Karten, die irgendein Snapshot gewinnt): Mittel %.1f %%\n", ceiling / static_cast<float>(nOpp));
    };
    analyse("Jaeger-Test: Karten pro Pruefungs-Gejagtem", "J", hs, nP, true);
    analyse("Gejagten-Test: Karten pro Pruefungs-Jaeger", "G", ps, nH, false);
    std::cout << "\nLesehilfe: 'nie gewonnen' = kein einziger Snapshot schafft diese Karte gegen diesen Gegner (Obergrenze durch Karte/Spielregeln\n"
                 "oder durch den Gegner). 'wechselnd' = Karten, an denen die Snapshots mal gewinnen, mal verlieren (hier steckt das Lernpotenzial).\n"
                 "Kleine Mittelwerte bei einzelnen Gegnern, aber ~100 % bei anderen = das Plateau ist ein Gegner-Effekt, kein Lernstopp.\n";
    return 0;
}

int cmdBenchmark(const CliOptions& o, const Paths& paths, const Config& cfg) {
    BenchmarkPanel panel;
    std::vector<std::string> msgs;
    const bool ok = loadBenchmarkPanel(cfg, paths, panel, msgs);
    for (const auto& m : msgs) std::cout << "[benchmark] " << m << "\n";
    if (!ok) { std::cerr << "Benchmark nicht moeglich - [benchmark] in config.ini pruefen.\n"; return 1; }
    if (o.detail) return cmdBenchmarkDetail(o, paths, cfg, panel);
    std::cout << "Pruefungs-Jaeger:  ";
    for (const auto& h : panel.hunters) std::cout << h.name << "  ";
    std::cout << "\nPruefungs-Gejagte: ";
    for (const auto& p : panel.prey) std::cout << p.name << "  ";
    std::cout << "\n";

    std::vector<fs::path> runs;
    std::error_code ec;
    if (o.run.empty() || o.run == "all") {
        for (const auto& e : fs::directory_iterator(paths.brains, ec))
            if (e.is_directory() && e.path().filename() != "benchmark") runs.push_back(e.path());
        std::sort(runs.begin(), runs.end());
    } else {
        runs.push_back(paths.brains / o.run);
    }
    const int every = o.every > 0 ? o.every : 50;
    const unsigned threads = resolveThreadCount(cfg.training.threads);

    for (const auto& dir : runs) {
        if (!fs::is_directory(dir, ec)) { std::cerr << "Lauf nicht gefunden: " << dir.string() << "\n"; continue; }
        // Generationen mit Jaeger- UND Gejagten-Snapshot
        std::vector<int> gens;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            const std::string n = e.path().filename().string();
            int g = 0;
            if (std::sscanf(n.c_str(), "hunter_gen%d.brain", &g) == 1 && (g % every == 0 || g == 1) &&
                fs::exists(dir / brainFileName("prey", g), ec))
                gens.push_back(g);
        }
        std::sort(gens.begin(), gens.end());
        if (gens.empty()) continue;
        std::string oldId;
        auto existing = readBenchmarkCsv(dir / "benchmark.csv", oldId);
        std::cout << "\n== " << dir.filename().string() << " (" << gens.size() << " Snapshots)\n";
        for (int g : gens) {
            if (panelKey(oldId) == panelKey(panel.id) && std::any_of(existing.begin(), existing.end(),
                                                 [&](const BenchmarkScore& s) { return s.generation == g; })) {
                std::cout << "  Gen " << g << ": schon berechnet\n";
                continue;
            }
            BrainFile hb, pb;
            std::string err;
            if (!loadBrain(dir / brainFileName("hunter", g), hb, &err) || !loadBrain(dir / brainFileName("prey", g), pb, &err)) {
                std::cerr << "  " << err << "\n";
                continue;
            }
            if (!World::compatible(cfg, Team::Hunter, hb.layers, hb.spec) || !World::compatible(cfg, Team::Prey, pb.layers, pb.spec)) {
                std::cerr << "  Gen " << g << ": passt nicht zur config.ini (Sehstrahlen) - uebersprungen\n";
                continue;
            }
            NeuralNet hn(hb.layers), pn(pb.layers);
            hn.setWeights(hb.weights);
            pn.setWeights(pb.weights);
            BenchmarkScore s = runBenchmark(cfg, panel, hn, hb.spec, pn, pb.spec, threads);
            s.generation = g;
            storeBenchmarkScore(dir, panel.id, s);
            std::cout << "  Gen " << g << ": " << formatScore(s) << "\n" << std::flush;
        }
    }
    writeBenchmarkJs(paths, panel);
    std::cout << "\nFertig. Ergebnisse in brains/<lauf>/benchmark.csv und im Dashboard (Absolute Staerke).\n";
    return 0;
}


// Leiter (v11): alle Snapshots eines Laufs treten in einer Kreuztabelle gegeneinander an (plus ein Regel-Team als Fixpunkt).
// Zeigt Fortschritt gegen Kreislauf: Wird ein Jaeger-Snapshot gegen JEDEN Gejagten-Snapshot besser, ist es echter Fortschritt;
// schlaegt er nur die alten und verliert gegen die neuen, laeuft das Wettruesten im Kreis.
int cmdLadder(const CliOptions& o, const Paths& paths, const Config& cfg) {
    if (o.run.empty()) {
        std::cerr << "ladder braucht --run <lauf> (Ordner unter brains/), z.B. HunterPrey ladder --run Gen21 --every 50\n";
        return 1;
    }
    const fs::path dir = paths.brains / o.run;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) { std::cerr << "Lauf nicht gefunden: " << dir.string() << "\n"; return 1; }
    const int every = o.every > 0 ? o.every : 50;
    const int N = std::max(1, o.rounds);

    // Generationen mit Jaeger- UND Gejagten-Snapshot
    std::vector<int> all;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        int g = 0;
        if (std::sscanf(e.path().filename().string().c_str(), "hunter_gen%d.brain", &g) == 1 &&
            fs::exists(dir / brainFileName("prey", g), ec))
            all.push_back(g);
    }
    std::sort(all.begin(), all.end());
    std::vector<int> gens;
    for (int g : all)
        if (g % every == 0 || g == all.front()) gens.push_back(g);
    constexpr size_t kMaxSnapshots = 11;   // sonst wird die Tabelle zu gross (und das Rechnen zu lang)
    while (gens.size() > kMaxSnapshots) {   // gleichmaessig ausduennen, erster und letzter bleiben
        const double step = static_cast<double>(gens.size() - 1) / static_cast<double>(kMaxSnapshots - 1);
        std::vector<int> thin;
        for (size_t k = 0; k < kMaxSnapshots; ++k) thin.push_back(gens[static_cast<size_t>(std::lround(step * static_cast<double>(k)))]);
        gens = thin;
    }

    struct Entry { std::string label; NeuralNet net; BrainSpec spec; bool scripted = false; };
    std::vector<Entry> hs, ps;
    hs.push_back(Entry{"Regel", NeuralNet(), BrainSpec{}, true});
    ps.push_back(Entry{"Regel", NeuralNet(), BrainSpec{}, true});
    auto add = [&](std::vector<Entry>& v, Team t, const fs::path& file, const std::string& label) {
        BrainFile bf;
        std::string err;
        if (!loadBrain(file, bf, &err)) { std::cerr << err << "\n"; return; }
        if (!World::compatible(cfg, t, bf.layers, bf.spec)) {
            std::cerr << file.filename().string() << " passt nicht zur config.ini (Sehstrahlen) - uebersprungen\n";
            return;
        }
        Entry e{label, NeuralNet(bf.layers), bf.spec, false};
        e.net.setWeights(bf.weights);
        v.push_back(std::move(e));
    };
    for (int g : gens) {
        add(hs, Team::Hunter, dir / brainFileName("hunter", g), "G" + std::to_string(g));
        add(ps, Team::Prey, dir / brainFileName("prey", g), "G" + std::to_string(g));
    }
    // aktueller Champion, falls neuer als der letzte Snapshot
    {
        BrainFile hb, pb;
        if (loadBrain(dir / "hunter_best.brain", hb, nullptr) && loadBrain(dir / "prey_best.brain", pb, nullptr) &&
            (gens.empty() || hb.generation > gens.back())) {
            add(hs, Team::Hunter, dir / "hunter_best.brain", "G" + std::to_string(hb.generation));
            add(ps, Team::Prey, dir / "prey_best.brain", "G" + std::to_string(pb.generation));
        }
    }
    if (hs.size() < 2 || ps.size() < 2) { std::cerr << "Keine Snapshots (hunter_genNNNNN.brain / prey_genNNNNN.brain) in " << dir.string() << "\n"; return 1; }
    const size_t KH = hs.size(), KP = ps.size();

    Config tcfg = cfg;
    tcfg.variation.enabled = false;
    std::cout << "Leiter: " << o.run << " - " << (KH - 1) << " Snapshots (alle " << every << " Generationen) + Regel-Team, "
              << N << " Runden je Paarung, gleiche Karten, Teamwissen gratis in " << std::lround(cfg.senses.teamKnowledge * 100.0f) << " % der Spiele\n"
              << "Rechne " << KH * KP * static_cast<size_t>(N) << " Spiele ...\n" << std::flush;

    std::vector<unsigned char> hunterWon(KH * KP * static_cast<size_t>(N), 0);
    const uint64_t base = o.hasSeed ? o.seed : 1ull;
    const auto t0 = std::chrono::steady_clock::now();
    parallelFor(hunterWon.size(), resolveThreadCount(cfg.training.threads), [&](size_t job) {
        const size_t m = job % static_cast<size_t>(N);
        const size_t cell = job / static_cast<size_t>(N);
        const Entry& h = hs[cell / KP];
        const Entry& p = ps[cell % KP];
        NeuralNet hn = h.net, pn = p.net;
        Brain hb{h.scripted ? nullptr : &hn, h.spec}, pb{p.scripted ? nullptr : &pn, p.spec};
        hb.scripted = h.scripted;
        pb.scripted = p.scripted;
        hunterWon[job] = runMatchVaried(tcfg, hb, pb, hashCombine(base, m)).huntersWon() ? 1 : 0;
    });
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    std::vector<double> rate(KH * KP, 0.0);
    for (size_t c = 0; c < rate.size(); ++c) {
        int w = 0;
        for (int m = 0; m < N; ++m) w += hunterWon[c * static_cast<size_t>(N) + static_cast<size_t>(m)];
        rate[c] = 100.0 * w / N;
    }
    std::printf("\nJaeger-Siegquote in %% (Zeile = Jaeger, Spalte = Gejagte), %.0f s gerechnet:\n\n          ", secs);
    for (size_t j = 0; j < KP; ++j) std::printf("%7s", ps[j].label.c_str());
    std::printf("  | Staerke\n");
    for (size_t i = 0; i < KH; ++i) {
        std::printf("  J %-6s", hs[i].label.c_str());
        double sum = 0;
        for (size_t j = 0; j < KP; ++j) { std::printf("%7.1f", rate[i * KP + j]); sum += rate[i * KP + j]; }
        std::printf("  | %5.1f\n", sum / static_cast<double>(KP));
    }
    std::printf("  Gejagte   ");
    for (size_t j = 0; j < KP; ++j) {
        double sum = 0;
        for (size_t i = 0; i < KH; ++i) sum += 100.0 - rate[i * KP + j];
        std::printf("%7.1f", sum / static_cast<double>(KH));
    }
    std::printf("\n\nStaerke = mittlere Siegquote gegen alle Snapshots der Gegenseite (Jaeger: Zeilenmittel, Gejagte: 100 - Spaltenmittel).\n"
                "Lesen: Steigt die Staerke mit der Generation, ist es echter Fortschritt. Schlaegt ein Snapshot nur Aeltere und\n"
                "verliert gegen Neuere, laeuft das Wettruesten im Kreis. Die Diagonale ist das Duell Gleichalter.\n");

    const fs::path csv = dir / "ladder.csv";
    std::ofstream out(csv, std::ios::trunc);
    if (out) {
        out << "jaeger_gejagte";
        for (size_t j = 0; j < KP; ++j) out << ";" << ps[j].label;
        out << "\n";
        for (size_t i = 0; i < KH; ++i) {
            out << hs[i].label;
            for (size_t j = 0; j < KP; ++j) out << ";" << rate[i * KP + j];
            out << "\n";
        }
        std::cout << "Tabelle gespeichert: " << csv.string() << "\n";
    }
    return 0;
}

int cmdReplay(const CliOptions& o, const Paths& paths, const Config& cfg) {
    NeuralNet hn, pn;
    BrainSpec hs, ps;
    std::string hl, pl;
    if (!loadBrainFor(cfg, paths, Team::Hunter, o.hunter, hn, hs, hl)) return 1;
    if (!loadBrainFor(cfg, paths, Team::Prey, o.prey, pn, ps, pl)) return 1;
    const uint64_t seed = o.hasSeed ? o.seed
        : static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    Replay rep;
    rep.generation = -1;
    rep.title = "Eigene Wiederholung: " + hl + " gegen " + pl;
    MatchResult r = runMatch(cfg, Brain{&hn, hs}, Brain{&pn, ps}, seed, &rep, 2);
    const fs::path file = paths.webData / "custom_replay.js";
    if (!writeCustomReplayJs(file, rep)) {
        std::cerr << "Konnte " << file.string() << " nicht schreiben.\n";
        return 1;
    }
    std::cout << "Wiederholung gespeichert (" << outcomeName(r.outcome) << ", " << r.duration
              << "s). Im Dashboard unter 'Eigene Wiederholung' auswaehlen.\n";
    openInBrowser(paths.web / "dashboard.html");
    return 0;
}

} // namespace

int runCommand(const CliOptions& o) {
    const Paths paths = Paths::resolve(o.root, o.configPath);
    Config cfg;
    loadConfig(paths, cfg);
    if (o.threads >= 0) cfg.training.threads = o.threads;
    if (o.knowledge >= 0.0f) cfg.senses.teamKnowledge = std::min(1.0f, o.knowledge);

    try {
        if (o.command == "train") return cmdTrain(o, paths, cfg);
        if (o.command == "simulate" || o.command == "sim") return cmdSimulate(o, paths, cfg);
        if (o.command == "tournament") return cmdTournament(o, paths, cfg);
        if (o.command == "replay") return cmdReplay(o, paths, cfg);
        if (o.command == "benchmark") return cmdBenchmark(o, paths, cfg);
        if (o.command == "balance") return cmdBalance(o, paths, cfg);
        if (o.command == "ladder") return cmdLadder(o, paths, cfg);
        if (o.command == "speedtest") return cmdSpeedtest(o, paths, cfg);
        if (o.command == "dashboard") { openInBrowser(paths.web / "dashboard.html"); return 0; }
    } catch (const std::exception& e) {
        std::cerr << "Fehler: " << e.what() << "\n";
        return 1;
    }
    std::cerr << "Unbekannter Befehl: " << o.command << "\n\n";
    printUsage();
    return 1;
}

namespace {

// Laufordner mit Gehirnen (fuer Auswahl im Menue). "." = alte Gehirne direkt in brains/
std::vector<std::string> runsWithBrains(const Paths& paths) {
    std::vector<std::string> out;
    std::error_code ec;
    if (fs::exists(paths.brains / "hunter_best.brain", ec)) out.push_back(".");
    std::vector<std::string> dirs;
    if (fs::is_directory(paths.brains, ec))
        for (const auto& e : fs::directory_iterator(paths.brains, ec))
            if (e.is_directory() && fs::exists(e.path() / "hunter_best.brain", ec) && fs::exists(e.path() / "prey_best.brain", ec))
                dirs.push_back(e.path().filename().string());
    std::sort(dirs.begin(), dirs.end());
    out.insert(out.end(), dirs.begin(), dirs.end());
    return out;
}

std::string runLabel(const std::string& r) { return r == "." ? "(alte Gehirne direkt in brains/)" : r; }

std::string askLine(const std::string& prompt) {
    std::cout << prompt << std::flush;
    std::string s;
    std::getline(std::cin, s);
    return s;
}

// Liste anzeigen und Nummer abfragen. Rueckgabe -1 = abgebrochen.
int askChoice(const std::string& title, const std::vector<std::string>& items, int defaultIdx) {
    std::cout << title << "\n";
    for (size_t i = 0; i < items.size(); ++i)
        std::cout << "  " << (i + 1) << ") " << items[i] << (static_cast<int>(i) == defaultIdx ? "   (Enter)" : "") << "\n";
    const std::string r = askLine("Nummer: ");
    if (r.empty()) return defaultIdx;
    try {
        const int k = std::stoi(r) - 1;
        if (k >= 0 && k < static_cast<int>(items.size())) return k;
    } catch (...) {}
    std::cout << "Ungueltige Auswahl.\n";
    return -1;
}

std::string sanitizeName(std::string n) {
    n.erase(std::remove_if(n.begin(), n.end(), [](char c) {
        return c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
    }), n.end());
    return n;
}

void askGenerations(CliOptions& o) {
    const std::string g = askLine("Wie viele Generationen? (Enter = Wert aus config.ini, 0 = endlos): ");
    if (!g.empty()) {
        try { o.generations = std::stoi(g); } catch (...) { std::cout << "Ungueltig - nehme config.ini.\n"; }
    }
}

} // namespace

int runInteractiveMenu(const CliOptions& base) {
    for (;;) {
        std::cout <<
            "\n========================================\n"
            "   Jaeger & Gejagte - Neuroevolution\n"
            "========================================\n"
            "  1) Neues Training starten\n"
            "  2) Weiterbildung: neues Training mit den Gehirnen eines bestehenden Laufs\n"
            "  3) Training fortsetzen\n"
            "  4) Simulation ansehen (Fenster)\n"
            "  5) Turnier: Laeufe gegeneinander antreten lassen\n"
            "  6) Wiederholung fuers Browser-Dashboard erzeugen\n"
            "  7) Dashboard im Browser oeffnen\n"
            "  8) Benchmark: absolute Staerke eines Laufs berechnen (rueckwirkend)\n"
            "  9) Balance-Test: ist die Welt fuer eine Seite von Haus aus im Vorteil?\n"
            "  10) Leiter: Snapshots eines Laufs gegeneinander (Fortschritt oder Kreislauf?)\n"
            "  0) Beenden\n"
            "Auswahl: " << std::flush;
        std::string line;
        if (!std::getline(std::cin, line)) {
            if (std::cin.eof()) return 0;
            std::cin.clear();
            continue;
        }
        CliOptions o = base;
        const Paths paths = Paths::resolve(o.root, o.configPath);
        if (line == "1") {
            o.command = "train";
            o.run = sanitizeName(askLine("Name fuer den Lauf (Enter = automatisch mit Datum/Uhrzeit): "));
            askGenerations(o);
        } else if (line == "2") {
            auto runs = runsWithBrains(paths);
            if (runs.empty()) { std::cout << "Keine Laeufe mit Gehirnen gefunden.\n"; continue; }
            std::vector<std::string> labels;
            for (const auto& r : runs) labels.push_back(runLabel(r));
            const int k = askChoice("Aus welchem Lauf weiterbilden? (die neuesten Gehirne werden ins aktuelle Format uebertragen)", labels, 0);
            if (k < 0) continue;
            o.command = "train";
            o.from = runs[static_cast<size_t>(k)];
            o.run = sanitizeName(askLine("Name fuer den neuen Lauf (Enter = automatisch): "));
            askGenerations(o);
        } else if (line == "3") {
            auto runs = runsWithCheckpoint(paths);
            if (runs.empty()) { std::cout << "Kein Lauf zum Fortsetzen gefunden.\n"; continue; }
            std::vector<std::string> labels;
            for (size_t i = 0; i < runs.size(); ++i)
                labels.push_back(runs[i].filename().string() + (i == 0 ? "   (neuester)" : ""));
            const int k = askChoice("Welchen Lauf fortsetzen?", labels, 0);
            if (k < 0) continue;
            o.command = "train";
            o.resume = true;
            o.run = runs[static_cast<size_t>(k)].filename().string();
            askGenerations(o);
        } else if (line == "4") {
            o.command = "simulate";
        } else if (line == "5") {
            auto runs = runsWithBrains(paths);
            if (runs.empty()) { std::cout << "Keine Laeufe mit Gehirnen gefunden.\n"; continue; }
            std::vector<std::string> labels;
            for (const auto& r : runs) labels.push_back(runLabel(r));
            const int h = askChoice("Jaeger aus welchem Lauf?", labels, static_cast<int>(runs.size()) - 1);
            if (h < 0) continue;
            const int p = askChoice("Gejagte aus welchem Lauf?", labels, static_cast<int>(runs.size()) - 1);
            if (p < 0) continue;
            auto file = [](const std::string& r, const char* sp) {
                return r == "." ? std::string(sp) + "_best.brain" : r + "/" + sp + "_best.brain";
            };
            o.command = "tournament";
            o.hunter = file(runs[static_cast<size_t>(h)], "hunter");
            o.prey = file(runs[static_cast<size_t>(p)], "prey");
            const std::string r = askLine("Runden (Enter = 500): ");
            o.rounds = 500;
            if (!r.empty()) { try { o.rounds = std::stoi(r); } catch (...) {} }
            o.hasSeed = true;
            o.seed = 1;   // immer dieselben Karten -> Turniere sind vergleichbar
            const std::string m = askLine("Abhoer-Test? (Enter = nein, j = Jaeger stumm, g = Gejagte stumm, b = beide): ");
            if (m == "j") o.mute = "hunter";
            else if (m == "g") o.mute = "prey";
            else if (m == "b") o.mute = "both";
        } else if (line == "6") o.command = "replay";
        else if (line == "7") o.command = "dashboard";
        else if (line == "8") {
            auto runs = runsWithBrains(paths);
            std::vector<std::string> names{"alle Laeufe"};
            std::vector<std::string> keys{"all"};
            for (const auto& r : runs) if (r != "." && r != "benchmark") { names.push_back(r); keys.push_back(r); }
            const int k = askChoice("Fuer welchen Lauf?", names, 0);
            if (k < 0) continue;
            o.command = "benchmark";
            o.run = keys[static_cast<size_t>(k)];
        }
        else if (line == "9") { o.command = "balance"; o.rounds = 300; }
        else if (line == "10") {
            auto runs = runsWithBrains(paths);
            std::vector<std::string> names, keys;
            for (const auto& r : runs) if (r != "." && r != "benchmark") { names.push_back(r); keys.push_back(r); }
            if (names.empty()) { std::cout << "Keine Laeufe mit Gehirnen gefunden.\n"; continue; }
            const int k = askChoice("Fuer welchen Lauf?", names, static_cast<int>(names.size()) - 1);
            if (k < 0) continue;
            o.command = "ladder";
            o.run = keys[static_cast<size_t>(k)];
            o.rounds = 200;
            o.hasSeed = true;
            o.seed = 1;
        }
        else if (line == "0" || line == "q") return 0;
        else continue;
        runCommand(o);
        std::cin.clear();
    }
}

} // namespace hp
