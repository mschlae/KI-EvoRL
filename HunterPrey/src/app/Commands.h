#pragma once
#include <string>

namespace hp {

struct CliOptions {
    std::string command;          // train | simulate | tournament | replay | dashboard | menu
    std::string root;
    std::string configPath;
    std::string hunter;
    std::string prey;
    std::string run;              // Name des Trainingslaufs (Ordner unter brains/)
    std::string from;             // Weiterbildung: aus diesem Laufordner starten
    std::string mute;             // Abhoer-Test im Turnier: hunter | prey | both
    int generations = -1;         // -1 = aus config
    int rounds = 200;
    int every = 0;                // benchmark: nur Snapshots, deren Generation durch N teilbar ist
    int threads = -1;
    bool resume = false;
    bool noDashboard = false;
    float knowledge = -1.0f;      // --knowledge 0..1: Anteil der Spiele mit gratis geteiltem Teamwissen (-1 = aus config)
    bool detail = false;          // benchmark --detail: Aufschluesselung pro Gegner und Karte
    bool vary = false;            // Turnier unter variierten Bedingungen (Robustheit)
    bool hasSeed = false;
    unsigned long long seed = 0;
};

int runCommand(const CliOptions& opts);
int runInteractiveMenu(const CliOptions& base);
void printUsage();

} // namespace hp
