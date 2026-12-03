#include "nn/NeuralNet.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace hp {

NeuralNet::NeuralNet(std::vector<int> layers) : layers_(std::move(layers)) {
    weights_.assign(weightCount(layers_), 0.0f);
    wT_.assign(weights_.size(), 0.0f);
    int widest = 0;
    for (int n : layers_) widest = std::max(widest, n);
    bufA_.assign(static_cast<size_t>(widest), 0.0f);
    bufB_.assign(static_cast<size_t>(widest), 0.0f);
}

size_t NeuralNet::weightCount(const std::vector<int>& layers) {
    size_t n = 0;
    for (size_t l = 0; l + 1 < layers.size(); ++l)
        n += static_cast<size_t>(layers[l + 1]) * static_cast<size_t>(layers[l] + 1);
    return n;
}

void NeuralNet::setWeights(const std::vector<float>& w) {
    if (w.size() != weights_.size())
        throw std::runtime_error("NeuralNet::setWeights: falsche Anzahl Gewichte");
    weights_ = w;
    // Transponieren: [out][1+in] -> [1+in][out]
    size_t off = 0;
    for (size_t l = 0; l + 1 < layers_.size(); ++l) {
        const int in = layers_[l], out = layers_[l + 1];
        for (int j = 0; j < out; ++j)
            for (int i = 0; i <= in; ++i)
                wT_[off + static_cast<size_t>(i) * out + j] = weights_[off + static_cast<size_t>(j) * (in + 1) + i];
        off += static_cast<size_t>(out) * (in + 1);
    }
}

namespace {
bool gFastTanh = true;

// Rationale Naeherung (Zaehler Grad 13, Nenner Grad 6), max. Abweichung 4e-7, |y| < 1.
// Ohne Verzweigungen -> der Compiler vektorisiert die Schleife.
inline float tanhApprox(float x) {
    const float c = 7.90531110763549805f;
    x = x < -c ? -c : (x > c ? c : x);
    const float x2 = x * x;
    float p = -2.76076847742355e-16f;
    p = p * x2 + 2.00018790482477e-13f;
    p = p * x2 + -8.60467152213735e-11f;
    p = p * x2 + 5.12229709037114e-08f;
    p = p * x2 + 1.48572235717979e-05f;
    p = p * x2 + 6.37261928875436e-04f;
    p = p * x2 + 4.89352455891786e-03f;
    p = p * x;
    float q = 1.19825839466702e-06f;
    q = q * x2 + 1.18534705686654e-04f;
    q = q * x2 + 2.26843463243900e-03f;
    q = q * x2 + 4.89352518554385e-03f;
    return p / q;
}
}  // namespace

void NeuralNet::setFastTanh(bool on) { gFastTanh = on; }
bool NeuralNet::fastTanh() { return gFastTanh; }

void NeuralNet::forward(const float* input, float* output, float* hiddenOut) const {
    const int nIn = inputSize();
    std::copy(input, input + nIn, bufA_.begin());
    float* cur = bufA_.data();
    float* nxt = bufB_.data();
    const float* w = wT_.data();
    for (size_t l = 0; l + 1 < layers_.size(); ++l) {
        const int in = layers_[l];
        const int out = layers_[l + 1];
        // Summe je Ausgang: Bias + w0*x0 + w1*x1 + ... (gleiche Reihenfolge wie bisher -> bit-genau)
        for (int j = 0; j < out; ++j) nxt[j] = w[j];
        w += out;
        for (int i = 0; i < in; ++i) {
            const float x = cur[i];
            for (int j = 0; j < out; ++j) nxt[j] += w[j] * x;
            w += out;
        }
        if (gFastTanh)
            for (int j = 0; j < out; ++j) nxt[j] = tanhApprox(nxt[j]);
        else
            for (int j = 0; j < out; ++j) nxt[j] = std::tanh(nxt[j]);
        if (l == 0 && hiddenOut && layers_.size() > 2) std::copy(nxt, nxt + out, hiddenOut);
        std::swap(cur, nxt);
    }
    std::copy(cur, cur + outputSize(), output);
}

} // namespace hp
