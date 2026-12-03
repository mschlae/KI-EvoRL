#include "evo/Evolution.h"

#include "nn/NeuralNet.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace hp {

void initGenome(Genome& g, const std::vector<int>& layers, Rng& rng) {
    g.weights.clear();
    g.weights.reserve(NeuralNet::weightCount(layers));
    for (size_t l = 0; l + 1 < layers.size(); ++l) {
        const int in = layers[l];
        const int out = layers[l + 1];
        const float sd = 1.0f / std::sqrt(static_cast<float>(in));
        for (int j = 0; j < out; ++j) {
            g.weights.push_back(rng.normal(0.0f, 0.1f));           // Bias
            for (int i = 0; i < in; ++i) g.weights.push_back(rng.normal(0.0f, sd));
        }
    }
    g.fitness = 0.0f;
    g.wins = 0;
    g.games = 0;
}

void mutateGenome(Genome& g, const EvolutionConfig& cfg, Rng& rng) {
    for (float& w : g.weights) {
        if (rng.chance(cfg.resetRate)) {
            w = rng.normal(0.0f, 0.5f);
        } else if (rng.chance(cfg.mutationRate)) {
            w += rng.normal(0.0f, cfg.mutationSigma);
        }
        w = std::clamp(w, -cfg.weightLimit, cfg.weightLimit);
    }
}

void Population::init(int size, const std::vector<int>& l, Rng& rng) {
    layers = l;
    genomes.assign(static_cast<size_t>(size), Genome{});
    for (auto& g : genomes) initGenome(g, layers, rng);
}

int Population::bestIndex() const {
    int best = 0;
    for (int i = 1; i < static_cast<int>(genomes.size()); ++i)
        if (genomes[i].fitness > genomes[best].fitness) best = i;
    return best;
}

float Population::averageFitness() const {
    if (genomes.empty()) return 0.0f;
    double s = 0.0;
    for (const auto& g : genomes) s += g.fitness;
    return static_cast<float>(s / static_cast<double>(genomes.size()));
}

int Population::tournament(int k, Rng& rng) const {
    const int n = static_cast<int>(genomes.size());
    int best = rng.range(0, n - 1);
    for (int i = 1; i < k; ++i) {
        const int c = rng.range(0, n - 1);
        if (genomes[c].fitness > genomes[best].fitness) best = c;
    }
    return best;
}

void Population::nextGeneration(const EvolutionConfig& cfg, Rng& rng) {
    const int n = static_cast<int>(genomes.size());
    std::vector<int> order(static_cast<size_t>(n));
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
                     [&](int a, int b) { return genomes[a].fitness > genomes[b].fitness; });

    std::vector<Genome> next;
    next.reserve(static_cast<size_t>(n));
    const int elites = std::min(cfg.elites, n);
    // Feine Mutation fuer einen Teil der Kinder (Feinschliff statt nur grober Spruenge)
    EvolutionConfig fine = cfg;
    fine.mutationRate = cfg.fineRate;
    fine.mutationSigma = cfg.fineSigma;
    fine.resetRate = 0.0f;
    std::vector<int> eliteIdx;
    for (int e = 0; e < elites; ++e) eliteIdx.push_back(order[static_cast<size_t>(e)]);
    // v11: der gewaehlte Champion geht nie verloren (er kann sonst knapp ausserhalb der Elite landen)
    if (cfg.keepChampion && keepIndex >= 0 && keepIndex < n &&
        std::find(eliteIdx.begin(), eliteIdx.end(), keepIndex) == eliteIdx.end()) {
        if (eliteIdx.empty()) eliteIdx.push_back(keepIndex);
        else eliteIdx.back() = keepIndex;
    }
    for (int idx : eliteIdx) {
        Genome g;
        g.weights = genomes[static_cast<size_t>(idx)].weights;
        next.push_back(std::move(g));
    }
    while (static_cast<int>(next.size()) < n) {
        const Genome& a = genomes[tournament(cfg.tournamentSize, rng)];
        Genome child;
        child.weights = a.weights;
        if (rng.chance(cfg.crossoverRate)) {
            const Genome& b = genomes[tournament(cfg.tournamentSize, rng)];
            if (cfg.neuronCrossover && layers.size() >= 2) {
                // Neuronen-Crossover (v10): Bias und alle Eingangsgewichte eines Neurons bleiben zusammen
                // und kommen vom selben Elternteil. Einzelne Gewichte zu mischen zerreisst dagegen, was ein
                // Neuron gelernt hat (es ist ein Zusammenspiel aller seiner Eingaenge).
                size_t off = 0;
                for (size_t l = 0; l + 1 < layers.size(); ++l) {
                    const size_t row = static_cast<size_t>(layers[l]) + 1;
                    for (int j = 0; j < layers[l + 1]; ++j, off += row)
                        if (rng.chance(0.5f))
                            std::copy(b.weights.begin() + static_cast<std::ptrdiff_t>(off),
                                      b.weights.begin() + static_cast<std::ptrdiff_t>(off + row),
                                      child.weights.begin() + static_cast<std::ptrdiff_t>(off));
                }
            } else {
                // Uniform-Crossover (bis v9)
                for (size_t i = 0; i < child.weights.size(); ++i)
                    if (rng.chance(0.5f)) child.weights[i] = b.weights[i];
            }
        }
        if (cfg.mutationMix && rng.chance(cfg.fineShare)) mutateGenome(child, fine, rng);
        else mutateGenome(child, cfg, rng);
        next.push_back(std::move(child));
    }
    genomes = std::move(next);
}

void HallOfFame::add(const std::vector<float>& w, int generation, Rng& rng) {
    Entry e{w, generation};
    ++seen_;
    if (static_cast<int>(entries_.size()) < capacity_) {
        entries_.push_back(std::move(e));
    } else if (reservoir_) {
        // Reservoir-Sampling: der n-te Champion ersetzt mit Wahrscheinlichkeit Kapazitaet/n einen zufaelligen Eintrag
        const int hi = static_cast<int>(std::min<uint64_t>(seen_ - 1, 1000000000ull));
        const int j = rng.range(0, hi);
        if (j < capacity_) entries_[static_cast<size_t>(j)] = std::move(e);
    } else {
        // Zufaellig ersetzen: alte Champions bleiben mit abnehmender Wahrscheinlichkeit erhalten.
        entries_[static_cast<size_t>(rng.range(0, capacity_ - 1))] = std::move(e);
    }
}

const std::vector<float>& HallOfFame::sample(Rng& rng) const {
    return entries_[static_cast<size_t>(rng.range(0, static_cast<int>(entries_.size()) - 1))].weights;
}

} // namespace hp
