#include "train/Benchmark.h"

#include "core/Parallel.h"
#include "core/Random.h"
#include "io/BrainIO.h"
#include "sim/Match.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>

namespace hp {

namespace fs = std::filesystem;

// Vergleichbarkeit haengt nur an den Pruefungs-Gegnern. Anzahl Spiele (n=) und Karten-Seed
// aendern nur die Genauigkeit, nicht den Erwartungswert -> gehoeren nicht zur Kennung.
std::string panelKey(const std::string& id) {
    const size_t p = id.find(" n=");
    return p == std::string::npos ? id : id.substr(0, p);
}


namespace {

std::string flatName(const std::string& entry) {
    std::string s = entry;
    if (s.rfind("benchmark/", 0) == 0) s = s.substr(10);
    for (char& c : s)
        if (c == '/' || c == '\\') c = '_';
    return s;
}

bool loadSide(const Config& cfg, const Paths& paths, Team team, const std::vector<std::string>& entries,
              std::vector<BenchmarkOpponent>& out, std::vector<std::string>& msgs) {
    const fs::path benchDir = paths.brains / "benchmark";
    std::error_code ec;
    fs::create_directories(benchDir, ec);
    for (const auto& e : entries) {
        const std::string flat = flatName(e);
        const fs::path frozen = benchDir / flat;
        if (!fs::exists(frozen, ec)) {
            const fs::path src = paths.brains / e;
            if (!fs::exists(src, ec)) {
                msgs.push_back("Pruefungs-Gegner nicht gefunden (wird uebersprungen): " + e);
                continue;
            }
            fs::copy_file(src, frozen, fs::copy_options::skip_existing, ec);
            if (ec) {
                msgs.push_back("Konnte " + e + " nicht nach brains/benchmark kopieren: " + ec.message());
                continue;
            }
            msgs.push_back("Pruefungs-Gegner eingefroren: " + e + " -> benchmark/" + flat);
        }
        BrainFile bf;
        std::string err;
        if (!loadBrain(frozen, bf, &err)) { msgs.push_back(err); continue; }
        if (bf.species != cfg.species(team).name) {
            msgs.push_back(flat + " ist kein " + std::string(team == Team::Hunter ? "Jaeger" : "Gejagten") + "-Gehirn - uebersprungen");
            continue;
        }
        if (!World::compatible(cfg, team, bf.layers, bf.spec)) {
            msgs.push_back(flat + " passt nicht zur config.ini (Sehstrahlen) - uebersprungen");
            continue;
        }
        BenchmarkOpponent o;
        o.name = flat;
        o.net = NeuralNet(bf.layers);
        o.net.setWeights(bf.weights);
        o.spec = bf.spec;
        out.push_back(std::move(o));
    }
    return !out.empty();
}

// Frueher (wegen zu strenger Regel) beiseitegelegte Messreihen mit denselben Gegnern zurueckholen
void mergeArchived(const fs::path& runDir, const std::string& panelId) {
    std::error_code ec;
    if (!fs::is_directory(runDir, ec)) return;
    const fs::path main = runDir / "benchmark.csv";
    std::string mainId;
    std::vector<BenchmarkScore> scores = readBenchmarkCsv(main, mainId);
    if (!scores.empty() && panelKey(mainId) != panelKey(panelId)) return;   // aktuelle Datei gehoert zu anderen Gegnern
    bool changed = false;
    for (const auto& e : fs::directory_iterator(runDir, ec)) {
        const std::string n = e.path().filename().string();
        if (n.rfind("benchmark_alt", 0) != 0 || e.path().extension() != ".csv") continue;
        std::string altId;
        auto alt = readBenchmarkCsv(e.path(), altId);
        if (alt.empty() || panelKey(altId) != panelKey(panelId)) continue;
        for (const auto& a : alt)
            if (std::none_of(scores.begin(), scores.end(), [&](const BenchmarkScore& x) { return x.generation == a.generation; }))
                scores.push_back(a);
        fs::rename(e.path(), e.path().string() + ".zusammengefuehrt", ec);
        changed = true;
    }
    if (!changed) return;
    std::sort(scores.begin(), scores.end(),
              [](const BenchmarkScore& a, const BenchmarkScore& b) { return a.generation < b.generation; });
    writeBenchmarkCsv(main, panelId, scores);
}

} // namespace

bool loadBenchmarkPanel(const Config& cfg, const Paths& paths, BenchmarkPanel& panel, std::vector<std::string>& msgs) {
    panel = BenchmarkPanel{};
    if (cfg.benchmark.hunters.empty() || cfg.benchmark.prey.empty()) {
        msgs.push_back("Kein Benchmark eingestellt ([benchmark] hunters/prey in config.ini).");
        return false;
    }
    loadSide(cfg, paths, Team::Hunter, cfg.benchmark.hunters, panel.hunters, msgs);
    loadSide(cfg, paths, Team::Prey, cfg.benchmark.prey, panel.prey, msgs);
    std::string id = "J:";
    for (const auto& o : panel.hunters) id += o.name + ";";
    id += " G:";
    for (const auto& o : panel.prey) id += o.name + ";";
    id += " n=" + std::to_string(cfg.benchmark.matches) + " seed=" + std::to_string(cfg.benchmark.seed);
    panel.id = id;
    return panel.usable();
}

BenchmarkScore runBenchmark(const Config& cfg, const BenchmarkPanel& panel,
                            const NeuralNet& hunter, const BrainSpec& hunterSpec,
                            const NeuralNet& prey, const BrainSpec& preySpec, unsigned threads) {
    const int N = cfg.benchmark.matches;
    const size_t nPrey = panel.prey.size(), nHunt = panel.hunters.size();
    // Jobs: zuerst Jaeger gegen jede Pruefungs-Gejagten, dann Gejagte gegen jede Pruefungs-Jaeger
    const size_t jobsH = nPrey * static_cast<size_t>(N), jobsP = nHunt * static_cast<size_t>(N);
    std::vector<MatchResult> res(jobsH + jobsP);
    parallelFor(jobsH + jobsP, threads, [&](size_t job) {
        const bool testHunter = job < jobsH;
        const size_t k = testHunter ? job : job - jobsH;
        const size_t opp = k / static_cast<size_t>(N), j = k % static_cast<size_t>(N);
        const uint64_t seed = hashCombine(cfg.benchmark.seed, j);   // gleiche Karten fuer alle Gegner und Tests
        if (testHunter) {
            NeuralNet h = hunter, p = panel.prey[opp].net;
            res[job] = runMatch(cfg, Brain{&h, hunterSpec}, Brain{&p, panel.prey[opp].spec}, seed);
        } else {
            NeuralNet h = panel.hunters[opp].net, p = prey;
            res[job] = runMatch(cfg, Brain{&h, panel.hunters[opp].spec}, Brain{&p, preySpec}, seed);
        }
    });
    BenchmarkScore s;
    // Jeder Gegner zaehlt gleich (Mittel ueber Gegner = Mittel ueber alle Spiele, da gleich viele)
    for (size_t i = 0; i < jobsH; ++i) {
        if (res[i].huntersWon()) s.hunterWin += 1.0f;
        s.hunterCaught += static_cast<float>(res[i].preyCaught);
    }
    for (size_t i = jobsH; i < jobsH + jobsP; ++i) {
        if (!res[i].huntersWon()) s.preyWin += 1.0f;
        s.preyRescued += static_cast<float>(res[i].preyRescued);
    }
    if (jobsH) { s.hunterWin /= static_cast<float>(jobsH); s.hunterCaught /= static_cast<float>(jobsH); }
    if (jobsP) { s.preyWin /= static_cast<float>(jobsP); s.preyRescued /= static_cast<float>(jobsP); }
    return s;
}

BenchmarkDetail runBenchmarkDetail(const Config& cfg, const BenchmarkPanel& panel,
                                   const NeuralNet& hunter, const BrainSpec& hunterSpec,
                                   const NeuralNet& prey, const BrainSpec& preySpec, unsigned threads) {
    const size_t N = static_cast<size_t>(cfg.benchmark.matches);
    const size_t nPrey = panel.prey.size(), nHunt = panel.hunters.size();
    const size_t jobsH = nPrey * N, jobsP = nHunt * N;
    std::vector<MatchResult> res(jobsH + jobsP);
    parallelFor(jobsH + jobsP, threads, [&](size_t job) {
        const bool testHunter = job < jobsH;
        const size_t k = testHunter ? job : job - jobsH;
        const size_t opp = k / N, j = k % N;
        const uint64_t seed = hashCombine(cfg.benchmark.seed, j);   // identisch zu runBenchmark
        if (testHunter) {
            NeuralNet h = hunter, p = panel.prey[opp].net;
            res[job] = runMatch(cfg, Brain{&h, hunterSpec}, Brain{&p, panel.prey[opp].spec}, seed);
        } else {
            NeuralNet h = panel.hunters[opp].net, p = prey;
            res[job] = runMatch(cfg, Brain{&h, panel.hunters[opp].spec}, Brain{&p, preySpec}, seed);
        }
    });
    BenchmarkDetail d;
    d.hunterTest.assign(nPrey, std::vector<MatchResult>(N));
    d.preyTest.assign(nHunt, std::vector<MatchResult>(N));
    for (size_t i = 0; i < jobsH; ++i) d.hunterTest[i / N][i % N] = res[i];
    for (size_t i = 0; i < jobsP; ++i) d.preyTest[i / N][i % N] = res[jobsH + i];
    return d;
}

std::vector<BenchmarkScore> readBenchmarkCsv(const fs::path& file, std::string& panelId) {
    std::vector<BenchmarkScore> out;
    panelId.clear();
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("# panel: ", 0) == 0) { panelId = line.substr(9); continue; }
        if (line.empty() || line[0] == '#' || line[0] == 'g') continue;   // Kommentar / Kopfzeile
        BenchmarkScore s;
        char sep;
        std::istringstream ls(line);
        if (ls >> s.generation >> sep >> s.hunterWin >> sep >> s.hunterCaught >> sep >> s.preyWin >> sep >> s.preyRescued)
            out.push_back(s);
    }
    return out;
}

bool writeBenchmarkCsv(const fs::path& file, const std::string& panelId, const std::vector<BenchmarkScore>& scores) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path tmp = file.string() + ".tmp";
    {
        std::ofstream o(tmp, std::ios::trunc);
        if (!o) return false;
        o << "# panel: " << panelId << "\n";
        o << "generation,jaeger_siege,jaeger_gefressen,gejagte_siege,gejagte_gerettet\n";
        char buf[160];
        for (const auto& s : scores) {
            std::snprintf(buf, sizeof(buf), "%d,%.4f,%.4f,%.4f,%.4f\n", s.generation, s.hunterWin, s.hunterCaught,
                          s.preyWin, s.preyRescued);
            o << buf;
        }
        if (!o) return false;
    }
    fs::rename(tmp, file, ec);
    if (ec) { fs::remove(file, ec); fs::rename(tmp, file, ec); }
    return !ec;
}

bool storeBenchmarkScore(const fs::path& runDir, const std::string& panelId, const BenchmarkScore& s) {
    mergeArchived(runDir, panelId);
    const fs::path file = runDir / "benchmark.csv";
    std::string oldId;
    std::vector<BenchmarkScore> scores = readBenchmarkCsv(file, oldId);
    std::error_code ec;
    if (!scores.empty() && panelKey(oldId) != panelKey(panelId)) {
        // andere Gegner-Auswahl -> alte Werte nicht vergleichbar, aufheben
        int k = 1;
        while (fs::exists(runDir / ("benchmark_alt" + std::to_string(k) + ".csv"), ec)) ++k;
        fs::rename(file, runDir / ("benchmark_alt" + std::to_string(k) + ".csv"), ec);
        scores.clear();
    }
    scores.erase(std::remove_if(scores.begin(), scores.end(),
                                [&](const BenchmarkScore& x) { return x.generation == s.generation; }), scores.end());
    scores.push_back(s);
    std::sort(scores.begin(), scores.end(),
              [](const BenchmarkScore& a, const BenchmarkScore& b) { return a.generation < b.generation; });
    return writeBenchmarkCsv(file, panelId, scores);
}

bool writeBenchmarkJs(const Paths& paths, const BenchmarkPanel& panel) {
    std::error_code ec;
    std::vector<std::pair<std::string, std::vector<BenchmarkScore>>> runs;
    if (fs::is_directory(paths.brains, ec)) {
        for (const auto& e : fs::directory_iterator(paths.brains, ec)) {
            if (!e.is_directory()) continue;
            mergeArchived(e.path(), panel.id);
            const fs::path f = e.path() / "benchmark.csv";
            if (!fs::exists(f, ec)) continue;
            std::string id;
            auto sc = readBenchmarkCsv(f, id);
            if (sc.empty() || panelKey(id) != panelKey(panel.id)) continue;   // nur Werte mit denselben Gegnern zeigen
            runs.push_back({e.path().filename().string(), sc});
        }
    }
    std::sort(runs.begin(), runs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::string s = "// Automatisch erzeugt - absolute Staerke gegen feste Pruefungs-Gegner\nwindow.BENCHMARK_DATA = {";
    auto str = [](const std::string& v) {
        std::string o = "\"";
        for (char c : v) { if (c == '"' || c == '\\') o += '\\'; o += c; }
        return o + "\"";
    };
    s += "\"hunters\":[";
    for (size_t i = 0; i < panel.hunters.size(); ++i) s += (i ? "," : "") + str(panel.hunters[i].name);
    s += "],\"prey\":[";
    for (size_t i = 0; i < panel.prey.size(); ++i) s += (i ? "," : "") + str(panel.prey[i].name);
    s += "],\"runs\":{";
    char buf[64];
    for (size_t r = 0; r < runs.size(); ++r) {
        if (r) s += ",";
        s += str(runs[r].first) + ":{";
        auto arr = [&](const char* key, auto get, const char* fmt) {
            s += std::string("\"") + key + "\":[";
            for (size_t i = 0; i < runs[r].second.size(); ++i) {
                std::snprintf(buf, sizeof(buf), fmt, get(runs[r].second[i]));
                s += (i ? "," : "") + std::string(buf);
            }
            s += "]";
        };
        arr("g", [](const BenchmarkScore& x) { return static_cast<double>(x.generation); }, "%.0f"); s += ",";
        arr("hWin", [](const BenchmarkScore& x) { return static_cast<double>(x.hunterWin); }, "%.4f"); s += ",";
        arr("hCaught", [](const BenchmarkScore& x) { return static_cast<double>(x.hunterCaught); }, "%.3f"); s += ",";
        arr("pWin", [](const BenchmarkScore& x) { return static_cast<double>(x.preyWin); }, "%.4f"); s += ",";
        arr("pRescued", [](const BenchmarkScore& x) { return static_cast<double>(x.preyRescued); }, "%.3f");
        s += "}";
    }
    s += "}};\n";
    const fs::path file = paths.webData / "benchmark.js";
    fs::create_directories(file.parent_path(), ec);
    const fs::path tmp = file.string() + ".tmp";
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        if (!o) return false;
        o << s;
    }
    fs::rename(tmp, file, ec);
    if (ec) { fs::remove(file, ec); fs::rename(tmp, file, ec); }
    return !ec;
}

std::string formatScore(const BenchmarkScore& s) {
    char buf[200];
    std::snprintf(buf, sizeof(buf), "Jaeger %5.1f%% Siege (%.2f gefressen) | Gejagte %5.1f%% Siege (%.2f gerettet)",
                  s.hunterWin * 100.0f, s.hunterCaught, s.preyWin * 100.0f, s.preyRescued);
    return buf;
}

} // namespace hp
