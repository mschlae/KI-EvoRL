#pragma once
// Ein komplettes Spiel (Runde) und die Fitnessberechnung fuer beide Teams.
#include "core/Config.h"
#include "nn/NeuralNet.h"
#include "sim/World.h"

#include <string>
#include <vector>

namespace hp {

struct MatchResult {
    Outcome outcome = Outcome::Running;
    float duration = 0.0f;
    int preyTotal = 0;
    int preyCaught = 0;
    int preyRescued = 0;
    bool preyFoundGoal = false;
    float hunterFitness = 0.0f;
    float preyFitness = 0.0f;
    bool huntersWon() const { return huntersWin(outcome); }
};

// Aufzeichnung fuer das Browser-Dashboard.
// Pro Frame und Kreatur: x, y, Blickrichtung, Status (0 gefressen, 1 aktiv, 2 gerettet),
// wird vom Gegnerteam gesehen (0/1)
struct Replay {
    static constexpr int kStride = 5;
    int generation = 0;
    std::string title;
    float width = 0, height = 0;
    std::vector<Obstacle> obstacles;
    Vec2 goal;
    float goalRadius = 0;
    int hunters = 0, prey = 0;
    float hunterRadius = 0, preyRadius = 0;
    float hunterFov = 0, preyFov = 0;
    float frameDt = 0;
    std::vector<float> frames;
    Outcome outcome = Outcome::Running;
    float duration = 0;
    float preyGoalFoundTime = -1;
    int preyCaught = 0;
    int preyRescued = 0;
    int winThreshold = 1;
};

MatchResult evaluateMatch(const World& world);
MatchResult runMatch(const Config& cfg, const Brain& hunter, const Brain& prey,
                     uint64_t seed, Replay* replay = nullptr, int recordEvery = 2);

// Bedingungen fuer ein variiertes Spiel (aus dem Seed abgeleitet -> reproduzierbar)
Config variedConfig(const Config& base, uint64_t seed);
// Wie runMatch, aber mit variierten Bedingungen, falls cfg.variation.enabled
MatchResult runMatchVaried(const Config& cfg, const Brain& hunter, const Brain& prey, uint64_t seed);

} // namespace hp
