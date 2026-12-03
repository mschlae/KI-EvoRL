#pragma once
// Schreibt die Trainingsdaten als JavaScript-Datei (web/data/training.js),
// die web/dashboard.html direkt per <script> laedt. So funktioniert das Dashboard
// auch ohne Webserver, einfach per Doppelklick (file://).
#include "core/Config.h"
#include "sim/Match.h"

#include <deque>
#include <filesystem>
#include <string>
#include <vector>

namespace hp {

struct GenerationStats {
    int generation = 0;
    float hunterBest = 0, hunterAvg = 0;
    float preyBest = 0, preyAvg = 0;
    float trainHunterWinRate = 0;    // alle Trainingsspiele dieser Generation
    float duelHunterWinRate = 0;     // Champion gegen Champion
    float duelAvgDuration = 0;
    float duelCaughtRate = 0;        // Anteil gefressener Gejagter im Duell
    float duelGoalFoundRate = 0;     // Anteil Duelle, in denen die Gejagten das Ziel entdeckt haben
    float duelRescuedRate = 0;       // Anteil geretteter Gejagter im Duell
    float seconds = 0;               // Rechenzeit der Generation
    // Abhoer-Test (ab Checkpoint-Version 3): Siegquote normal minus Siegquote mit stummer Kommunikation
    float commTested = 0;            // 1 = Test lief in dieser Generation
    float commBenefitHunter = 0;     // Prozentpunkte/100: wie viel Siegquote die Jaeger durch Kommunikation gewinnen
    float commBenefitPrey = 0;       // dasselbe fuer die Gejagten
    // Ausbeuter-Liga (ab Checkpoint-Version 6)
    float leagueTested = 0;          // 1 = Ausbeuter wurden in dieser Generation geprueft
    float exploitAdvH = 0;           // Vorsprung Ausbeuter-Jaeger gegenueber dem Haupt-Champion (Siegquote, /100)
    float exploitAdvP = 0;           // dasselbe fuer Ausbeuter-Gejagte
    float exploitFoundH = 0;         // bisher gefundene Schwaechen (Summe)
    float exploitFoundP = 0;
};

// Layout bis Checkpoint-Version 5 (zum Einlesen alter Checkpoints)
struct GenerationStatsV5 {
    int generation;
    float hunterBest, hunterAvg, preyBest, preyAvg;
    float trainHunterWinRate, duelHunterWinRate, duelAvgDuration, duelCaughtRate, duelGoalFoundRate, duelRescuedRate;
    float seconds;
    float commTested, commBenefitHunter, commBenefitPrey;
};

struct ExportInfo {
    bool running = true;
    unsigned threads = 0;
    std::string runName;
    std::string from;            // Weiterbildung: Ursprungslauf
    int sharedSlots = 0;
    int privateSlots = 0;
    int outboxSlots = 0;
    std::string extras;          // Zusatz-Eingaben, z.B. "Rolle, Bewegung, Karte 5x5"
    bool league = false;
    std::vector<int> topologyHunter;
    std::vector<int> topologyPrey;
};

bool writeTrainingJs(const std::filesystem::path& file, const Config& cfg, const ExportInfo& info,
                     const std::vector<GenerationStats>& history, const std::deque<Replay>& replays);

bool writeCustomReplayJs(const std::filesystem::path& file, const Replay& replay);

} // namespace hp
