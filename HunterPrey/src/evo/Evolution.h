#pragma once
// Neuroevolution: Population von Gewichtsvektoren, Turnierselektion,
// Crossover, Mutation, Elitismus und eine "Hall of Fame" frueherer Champions
// (verhindert, dass die Ko-Evolution alte Strategien wieder vergisst).
#include "core/Config.h"
#include "core/Random.h"

#include <cstdint>
#include <vector>

namespace hp {

struct Genome {
    std::vector<float> weights;
    float fitness = 0.0f;
    int wins = 0;
    int games = 0;
};

void initGenome(Genome& g, const std::vector<int>& layers, Rng& rng);
void mutateGenome(Genome& g, const EvolutionConfig& cfg, Rng& rng);

class Population {
public:
    void init(int size, const std::vector<int>& layers, Rng& rng);
    void nextGeneration(const EvolutionConfig& cfg, Rng& rng);
    int bestIndex() const;
    float averageFitness() const;

    std::vector<Genome> genomes;
    std::vector<int> layers;
    int keepIndex = -1;   // v11 (evolution.keep_champion): dieses Genom kommt unveraendert in die naechste Generation

private:
    int tournament(int k, Rng& rng) const;
};

class HallOfFame {
public:
    struct Entry {
        std::vector<float> weights;
        int generation = 0;
    };

    // reservoir (v11): jeder bisher hinzugefuegte Champion ist mit gleicher Wahrscheinlichkeit enthalten (Reservoir-Sampling).
    // Ohne: ein zufaelliger Eintrag wird ersetzt - dann ueberlebt ein Eintrag im Mittel nur ~27 Generationen (bei Groesse 40).
    explicit HallOfFame(int capacity = 40, bool reservoir = false) : capacity_(capacity), reservoir_(reservoir) {}
    void setCapacity(int c) { capacity_ = c; }
    uint64_t seen() const { return seen_; }
    void setSeen(uint64_t n) { seen_ = n; }
    void add(const std::vector<float>& w, int generation, Rng& rng);
    bool empty() const { return entries_.empty(); }
    size_t size() const { return entries_.size(); }
    const std::vector<float>& sample(Rng& rng) const;
    std::vector<Entry>& entries() { return entries_; }
    const std::vector<Entry>& entries() const { return entries_; }

private:
    int capacity_;
    bool reservoir_ = false;
    uint64_t seen_ = 0;   // so viele Champions wurden insgesamt angeboten
    std::vector<Entry> entries_;
};

} // namespace hp
