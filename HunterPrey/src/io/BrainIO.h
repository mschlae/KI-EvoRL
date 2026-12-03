#pragma once
// Speichern/Laden einzelner Gehirne als lesbare Textdatei (.brain).
#include "sim/World.h"

#include <filesystem>
#include <string>
#include <vector>

namespace hp {

struct BrainFile {
    std::string species;        // "hunter" / "prey"
    int generation = 0;
    float fitness = 0.0f;
    std::vector<int> layers;
    std::vector<float> weights;
    BrainSpec spec;             // alte Dateien (Version 1) -> inputVersion 1, kein Teamspeicher
};

bool saveBrain(const std::filesystem::path& path, const BrainFile& brain, std::string* error = nullptr);
bool loadBrain(const std::filesystem::path& path, BrainFile& brain, std::string* error = nullptr);

// Alle Gehirn-Dateien einer Art in dir und allen Laufordnern darunter
// (alte Dateien direkt in brains/ zuerst, dann pro Lauf nach Generation sortiert, *_best zuletzt).
std::vector<std::filesystem::path> listBrains(const std::filesystem::path& dir, const std::string& species);
// Zuletzt geschriebenes <species>_best.brain (in dir oder einem Laufordner), sonst leer.
std::filesystem::path latestBrain(const std::filesystem::path& dir, const std::string& species);
// Anzeigename relativ zum brains-Ordner, z.B. "lauf_2026-12-02_1400/hunter_gen00100.brain"
std::string brainDisplayName(const std::filesystem::path& brainsDir, const std::filesystem::path& file);

std::string brainFileName(const std::string& species, int generation);

} // namespace hp
