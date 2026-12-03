#include "evo/BrainTransfer.h"

#include "nn/NeuralNet.h"

namespace hp {

namespace {

// Index jeder Eingabe des Ziel-Formats im Quell-Format (-1 = neu)
std::vector<int> inputMap(const Config& cfg, Team team, const BrainSpec& src, const BrainSpec& dst) {
    const int base = cfg.species(team).rayCount * World::kRayChannels + World::kExtraInputsV1;
    std::vector<int> m;
    for (int i = 0; i < base; ++i) m.push_back(i);           // Strahlen + Grundeingaben: identisch
    if (dst.inputVersion >= 2) {
        const bool v2 = src.inputVersion >= 2;
        const int S = v2 ? src.sharedSlots : 0, P = v2 ? src.privateSlots : 0, O = v2 ? src.outboxSlots : 0;
        m.push_back(v2 ? base : -1);                                         // Anteil gerettet
        for (int s = 0; s < dst.sharedSlots; ++s) m.push_back(s < S ? base + 1 + s : -1);          // Teamspeicher
        for (int s = 0; s < dst.privateSlots; ++s) m.push_back(s < P ? base + 1 + S + s : -1);     // privat
        for (int s = 0; s < dst.outboxSlots; ++s) m.push_back(s < O ? base + 1 + S + P + s : -1);  // Fach
        // Zusatz-Eingaben (v9): im Quell-Format direkt hinter dem Fach, in fester Reihenfolge
        int e = base + 1 + S + P + O;
        const bool sRole = v2 && src.roleInput, sVel = v2 && src.enemyVelocity;
        const int sMap = v2 ? src.mapGrid : 0;
        const int srcRole = sRole ? e : -1;
        e += sRole ? 1 : 0;
        const int srcVel = sVel ? e : -1;
        e += sVel ? 4 : 0;
        const bool sameMap = sMap > 0 && sMap == dst.mapGrid && src.mapRange == dst.mapRange;
        const int srcMap = sameMap ? e : -1;
        if (dst.roleInput) m.push_back(srcRole);
        if (dst.enemyVelocity) for (int q = 0; q < 4; ++q) m.push_back(srcVel >= 0 ? srcVel + q : -1);
        for (int q = 0; q < dst.mapGrid * dst.mapGrid; ++q) m.push_back(srcMap >= 0 ? srcMap + q : -1);
        e += sMap * sMap;
        // Ping-Kanal (v11): steht hinter der Karte, vor der Rueckkopplung
        const int srcPing = (v2 && src.ping) ? e : -1;
        if (dst.ping) for (int q = 0; q < World::kPingInputs; ++q) m.push_back(srcPing >= 0 ? srcPing + q : -1);
        e += (v2 && src.ping) ? World::kPingInputs : 0;
        // Rueckkopplung (v10) steht ganz hinten; sie wird nur uebernommen, wenn die Quelle sie auch hatte
        const int srcRec = (v2 && src.recurrentUnits > 0) ? e : -1;
        for (int q = 0; q < dst.recurrentUnits; ++q) m.push_back(srcRec >= 0 && q < src.recurrentUnits ? srcRec + q : -1);
    }
    return m;
}

// Index jedes Ausgangs des Ziel-Formats im Quell-Format (-1 = neu)
std::vector<int> outputMap(const BrainSpec& src, const BrainSpec& dst) {
    std::vector<int> m;
    for (int o = 0; o < World::kBaseOutputs; ++o) m.push_back(o);
    // Gruppen in fester Reihenfolge: Teamspeicher, privat, Fach - je Zelle (Wert, Ventil)
    const int srcCounts[3] = {src.sharedSlots, src.privateSlots, src.outboxSlots};
    const int dstCounts[3] = {dst.sharedSlots, dst.privateSlots, dst.outboxSlots};
    int srcStart = World::kBaseOutputs;
    for (int g = 0; g < 3; ++g) {
        for (int s = 0; s < dstCounts[g]; ++s) {
            const bool have = s < srcCounts[g];
            m.push_back(have ? srcStart + 2 * s : -1);
            m.push_back(have ? srcStart + 2 * s + 1 : -1);
        }
        srcStart += 2 * srcCounts[g];
    }
    // Ping-Ausgaben (v11) stehen hinter allen Gruppen
    if (dst.ping)
        for (int q = 0; q < World::kPingOutputs; ++q) m.push_back(src.ping ? srcStart + q : -1);
    return m;
}

// Ventil-Ausgaenge: je Zelle das zweite Element eines Paars; beim Ping der erste der vier Ausgaenge
bool isGateOutput(int o, const BrainSpec& dst) {
    if (o < World::kBaseOutputs) return false;
    const int idx = o - World::kBaseOutputs;
    const int pairs = 2 * (dst.sharedSlots + dst.privateSlots + dst.outboxSlots);
    if (idx < pairs) return idx % 2 == 1;
    return dst.ping && idx == pairs;
}

} // namespace

bool convertBrain(const Config& cfg, Team team, const BrainFile& src, const BrainSpec& dst,
                  std::vector<float>& out, std::string& error) {
    if (!World::compatible(cfg, team, src.layers, src.spec)) {
        error = "Quell-Gehirn passt nicht zur config.ini (Anzahl Sehstrahlen?)";
        return false;
    }
    const std::vector<int> dl = World::topology(cfg, team, dst);
    if (src.layers.size() != dl.size()) {
        error = "Andere Anzahl versteckter Schichten als in config.ini (network.hidden)";
        return false;
    }
    for (size_t l = 1; l + 1 < dl.size(); ++l) {
        if (src.layers[l] != dl[l]) {
            error = "Versteckte Schichten unterscheiden sich von config.ini (network.hidden)";
            return false;
        }
    }
    const std::vector<int> inMap = inputMap(cfg, team, src.spec, dst);
    const std::vector<int> outMap = outputMap(src.spec, dst);

    out.clear();
    out.reserve(NeuralNet::weightCount(dl));
    size_t srcOff = 0;
    const size_t last = dl.size() - 2;
    for (size_t l = 0; l + 1 < dl.size(); ++l) {
        const int inD = dl[l], outD = dl[l + 1];
        const int inS = src.layers[l];
        for (int j = 0; j < outD; ++j) {
            const int sj = (l == last) ? outMap[static_cast<size_t>(j)] : j;
            if (sj < 0) {
                // neuer Ausgang: Ventile geschlossen, alles andere 0
                out.push_back(isGateOutput(j, dst) ? kClosedGateBias : 0.0f);
                for (int i = 0; i < inD; ++i) out.push_back(0.0f);
                continue;
            }
            const size_t row = srcOff + static_cast<size_t>(sj) * (inS + 1);
            out.push_back(src.weights[row]);   // Bias
            for (int i = 0; i < inD; ++i) {
                const int si = (l == 0) ? inMap[static_cast<size_t>(i)] : i;
                out.push_back(si < 0 ? 0.0f : src.weights[row + 1 + static_cast<size_t>(si)]);
            }
        }
        srcOff += static_cast<size_t>(src.layers[l + 1]) * (inS + 1);
    }
    return true;
}

void closeMemoryGates(std::vector<float>& w, const std::vector<int>& layers, const BrainSpec& spec) {
    const int pairs = spec.sharedSlots + spec.privateSlots + spec.outboxSlots;
    if ((pairs <= 0 && !spec.ping) || layers.size() < 2) return;
    size_t off = 0;
    for (size_t l = 0; l + 2 < layers.size(); ++l)
        off += static_cast<size_t>(layers[l + 1]) * (layers[l] + 1);
    const int in = layers[layers.size() - 2];
    auto close = [&](int o) {
        const size_t row = off + static_cast<size_t>(o) * (in + 1);
        w[row] = kClosedGateBias;
        for (int i = 0; i < in; ++i) w[row + 1 + static_cast<size_t>(i)] *= 0.1f;
    };
    for (int s = 0; s < pairs; ++s) close(World::kBaseOutputs + 2 * s + 1);
    if (spec.ping) close(World::kBaseOutputs + 2 * pairs);   // Ping-Ventil: anfangs zu (kein Zufalls-Pingen)
}

} // namespace hp
