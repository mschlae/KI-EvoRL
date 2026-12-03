#pragma once
// Absolute Staerke-Messung gegen feste Pruefungs-Gegner.
//
// Problem der Ko-Evolution: Werden beide Seiten besser, bleibt die Siegquote gleich und
// Fortschritt ist unsichtbar. Loesung: der Champion spielt regelmaessig gegen eine feste,
// nie veraenderte Gruppe von Gegnern. Steigt seine Siegquote dort, ist er wirklich besser.
//
// Die Pruefungs-Gegner werden beim ersten Gebrauch nach brains/benchmark/ kopiert, damit sie
// sich nie mehr aendern (z.B. wenn ein *_best.brain spaeter ueberschrieben wuerde).
// Ergebnisse landen pro Lauf in brains/<lauf>/benchmark.csv.
#include "app/Paths.h"
#include "core/Config.h"
#include "nn/NeuralNet.h"
#include "sim/Match.h"
#include "sim/World.h"

#include <filesystem>
#include <string>
#include <vector>

namespace hp {

struct BenchmarkOpponent {
    std::string name;     // Dateiname in brains/benchmark/
    NeuralNet net;
    BrainSpec spec;
};

struct BenchmarkPanel {
    std::vector<BenchmarkOpponent> hunters;   // pruefen die Gejagten
    std::vector<BenchmarkOpponent> prey;      // pruefen die Jaeger
    std::string id;                           // Kennung der Gegner-Auswahl
    bool usable() const { return !hunters.empty() && !prey.empty(); }
};

struct BenchmarkScore {
    int generation = 0;
    float hunterWin = 0;      // Siegquote der Jaeger gegen die Pruefungs-Gejagten
    float hunterCaught = 0;   // gefressene Gejagte pro Spiel
    float preyWin = 0;        // Siegquote der Gejagten gegen die Pruefungs-Jaeger
    float preyRescued = 0;    // gerettete Gejagte pro Spiel
};

// Laedt die Pruefungs-Gegner (kopiert sie beim ersten Mal nach brains/benchmark/).
// Meldungen (fehlende Dateien usw.) landen in messages.
bool loadBenchmarkPanel(const Config& cfg, const Paths& paths, BenchmarkPanel& panel,
                        std::vector<std::string>& messages);

BenchmarkScore runBenchmark(const Config& cfg, const BenchmarkPanel& panel,
                            const NeuralNet& hunter, const BrainSpec& hunterSpec,
                            const NeuralNet& prey, const BrainSpec& preySpec, unsigned threads);

// Wie runBenchmark, aber ohne Mittelung: Ergebnis jedes einzelnen Spiels (Gegner x Karte).
// Dieselben Karten und Seeds wie runBenchmark -> Mittelwerte stimmen exakt ueberein.
struct BenchmarkDetail {
    std::vector<std::vector<MatchResult>> hunterTest;   // [Pruefungs-Gejagter][Karte]
    std::vector<std::vector<MatchResult>> preyTest;     // [Pruefungs-Jaeger][Karte]
};
BenchmarkDetail runBenchmarkDetail(const Config& cfg, const BenchmarkPanel& panel,
                                   const NeuralNet& hunter, const BrainSpec& hunterSpec,
                                   const NeuralNet& prey, const BrainSpec& preySpec, unsigned threads);

// CSV pro Lauf lesen/schreiben (sortiert nach Generation, eine Zeile pro Generation)
std::vector<BenchmarkScore> readBenchmarkCsv(const std::filesystem::path& file, std::string& panelId);
bool writeBenchmarkCsv(const std::filesystem::path& file, const std::string& panelId,
                       const std::vector<BenchmarkScore>& scores);
// Ergebnis eintragen. Wurde die Gegner-Auswahl geaendert, wird die alte Datei umbenannt
// (Werte waeren sonst nicht vergleichbar).
bool storeBenchmarkScore(const std::filesystem::path& runDir, const std::string& panelId, const BenchmarkScore& s);

// Alle Laeufe mit benchmark.csv fuers Dashboard exportieren (web/data/benchmark.js)
bool writeBenchmarkJs(const Paths& paths, const BenchmarkPanel& panel);

std::string formatScore(const BenchmarkScore& s);

// Kennung ohne Spielanzahl/Seed: nur die Gegner entscheiden ueber Vergleichbarkeit
std::string panelKey(const std::string& id);

} // namespace hp
