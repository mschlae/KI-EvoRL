#pragma once
// Vollverbundenes Feed-Forward-Netz (MLP) mit tanh-Aktivierung.
// Gewichts-Layout pro Schicht: fuer jedes Ausgabeneuron zuerst Bias, dann die Eingangsgewichte.
#include <cstddef>
#include <vector>

namespace hp {

class NeuralNet {
public:
    NeuralNet() = default;
    explicit NeuralNet(std::vector<int> layers);

    static size_t weightCount(const std::vector<int>& layers);

    void setWeights(const std::vector<float>& w);
    const std::vector<float>& weights() const { return weights_; }
    const std::vector<int>& layers() const { return layers_; }
    size_t weightCount() const { return weights_.size(); }
    int inputSize() const { return layers_.empty() ? 0 : layers_.front(); }
    int outputSize() const { return layers_.empty() ? 0 : layers_.back(); }
    bool valid() const { return layers_.size() >= 2 && weights_.size() == weightCount(layers_); }

    // Nicht thread-sicher fuer dasselbe Objekt (interne Puffer); pro Thread eine Kopie verwenden.
    // hiddenOut (optional): bekommt die Aktivierung der ERSTEN versteckten Schicht (fuer die Rueckkopplung, v10).
    void forward(const float* input, float* output, float* hiddenOut = nullptr) const;

    // Aktivierung: schnelles tanh (eigene rationale Naeherung, Fehler < 4e-7, ~4x schneller,
    // auf allen Plattformen identisch) oder std::tanh (bit-genau wie Versionen bis v7).
    // Prozessweit; vor dem Start von Threads setzen.
    static void setFastTanh(bool on);
    static bool fastTanh();

private:
    std::vector<int> layers_;
    std::vector<float> weights_;     // Original-Layout (wie in Genom/Datei)
    std::vector<float> wT_;          // intern transponiert: pro Schicht erst alle Biases, dann je Eingang eine Zeile
                                     // ueber alle Ausgaenge -> vektorisierbar, gleiche Summationsreihenfolge
    mutable std::vector<float> bufA_;
    mutable std::vector<float> bufB_;
};

} // namespace hp
