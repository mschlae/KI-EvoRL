#include "io/BrainIO.h"

#include "nn/NeuralNet.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace hp {

namespace fs = std::filesystem;

std::string brainFileName(const std::string& species, int generation) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s_gen%05d.brain", species.c_str(), generation);
    return buf;
}

bool saveBrain(const fs::path& path, const BrainFile& b, std::string* error) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    const fs::path tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) {
            if (error) *error = "Kann nicht schreiben: " + tmp.string();
            return false;
        }
        out << "HUNTERPREY_BRAIN 2\n";
        out << "species " << b.species << "\n";
        out << "input_version " << b.spec.inputVersion << "\n";
        out << "shared_slots " << b.spec.sharedSlots << "\n";
        out << "gate_threshold " << b.spec.gateThreshold << "\n";
        out << "private_slots " << b.spec.privateSlots << "\n";
        out << "outbox_slots " << b.spec.outboxSlots << "\n";
        out << "own_gate_threshold " << b.spec.ownGateThreshold << "\n";
        if (b.spec.hasExtras()) {   // nur wenn genutzt -> aeltere Dateien bleiben Byte fuer Byte gleich
            out << "role_input " << (b.spec.roleInput ? 1 : 0) << "\n";
            out << "enemy_velocity " << (b.spec.enemyVelocity ? 1 : 0) << "\n";
            out << "map_grid " << b.spec.mapGrid << "\n";
            out << "map_range " << b.spec.mapRange << "\n";
            if (b.spec.recurrentUnits > 0)   // v10: nur wenn genutzt -> aeltere Dateien bleiben Byte fuer Byte gleich
                out << "recurrent_units " << b.spec.recurrentUnits << "\n";
            if (b.spec.ping)   // v11: nur wenn genutzt
                out << "ping 1\n";
        }
        out << "generation " << b.generation << "\n";
        out << "fitness " << b.fitness << "\n";
        out << "layers";
        for (int l : b.layers) out << ' ' << l;
        out << "\nweights " << b.weights.size() << "\n";
        out.precision(9);
        for (size_t i = 0; i < b.weights.size(); ++i) {
            out << b.weights[i] << ((i % 16 == 15) ? '\n' : ' ');
        }
        out << "\n";
        if (!out) {
            if (error) *error = "Schreibfehler: " + tmp.string();
            return false;
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(path, ec);
        fs::rename(tmp, path, ec);
        if (ec) {
            if (error) *error = "Umbenennen fehlgeschlagen: " + ec.message();
            return false;
        }
    }
    return true;
}

bool loadBrain(const fs::path& path, BrainFile& b, std::string* error) {
    std::ifstream in(path);
    if (!in) {
        if (error) *error = "Datei nicht gefunden: " + path.string();
        return false;
    }
    std::string magic;
    int version = 0;
    in >> magic >> version;
    if (magic != "HUNTERPREY_BRAIN" || (version != 1 && version != 2)) {
        if (error) *error = "Kein gueltiges Gehirn: " + path.string();
        return false;
    }
    b = BrainFile{};
    b.spec.inputVersion = version == 1 ? 1 : 2;   // Version-1-Dateien stammen aus der ersten Programmversion
    b.spec.sharedSlots = 0;
    b.spec.gateThreshold = 0.0f;   // fehlt in aelteren Dateien -> alte Schreibregel
    b.spec.privateSlots = 0;       // aeltere Dateien: kein privater Speicher, kein Fach
    b.spec.outboxSlots = 0;
    std::string key;
    size_t count = 0;
    while (in >> key) {
        if (key == "species") in >> b.species;
        else if (key == "generation") in >> b.generation;
        else if (key == "fitness") in >> b.fitness;
        else if (key == "input_version") in >> b.spec.inputVersion;
        else if (key == "shared_slots") in >> b.spec.sharedSlots;
        else if (key == "gate_threshold") in >> b.spec.gateThreshold;
        else if (key == "private_slots") in >> b.spec.privateSlots;
        else if (key == "outbox_slots") in >> b.spec.outboxSlots;
        else if (key == "own_gate_threshold") in >> b.spec.ownGateThreshold;
        else if (key == "role_input") { int v = 0; in >> v; b.spec.roleInput = v != 0; }
        else if (key == "enemy_velocity") { int v = 0; in >> v; b.spec.enemyVelocity = v != 0; }
        else if (key == "map_grid") in >> b.spec.mapGrid;
        else if (key == "map_range") in >> b.spec.mapRange;
        else if (key == "recurrent_units") in >> b.spec.recurrentUnits;
        else if (key == "ping") { int v = 0; in >> v; b.spec.ping = v != 0; }
        else if (key == "layers") {
            std::string rest;
            std::getline(in, rest);
            std::istringstream ls(rest);
            int v;
            while (ls >> v) b.layers.push_back(v);
        } else if (key == "weights") {
            in >> count;
            b.weights.resize(count);
            for (size_t i = 0; i < count; ++i) in >> b.weights[i];
            break;
        }
    }
    if (!in || b.layers.size() < 2 || b.weights.size() != NeuralNet::weightCount(b.layers)) {
        if (error) *error = "Gehirndatei beschaedigt oder unvollstaendig: " + path.string();
        return false;
    }
    return true;
}

namespace {
void collectBrains(const fs::path& dir, const std::string& species, std::vector<fs::path>& out) {
    std::error_code ec;
    std::vector<fs::path> gens;
    fs::path best;
    const std::string prefix = species + "_gen";
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_regular_file()) continue;
        const std::string name = e.path().filename().string();
        if (e.path().extension() != ".brain") continue;
        if (name.rfind(prefix, 0) == 0 || name.rfind(species + "_exploit_gen", 0) == 0) gens.push_back(e.path());   // inkl. Liga-Ausbeuter
        else if (name == species + "_best.brain") best = e.path();
    }
    std::sort(gens.begin(), gens.end());
    out.insert(out.end(), gens.begin(), gens.end());
    if (!best.empty()) out.push_back(best);
}
} // namespace

std::vector<fs::path> listBrains(const fs::path& dir, const std::string& species) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return out;
    collectBrains(dir, species, out);              // alte Gehirne direkt in brains/
    std::vector<fs::path> runs;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.is_directory()) runs.push_back(e.path());
    std::sort(runs.begin(), runs.end());
    for (const auto& r : runs) collectBrains(r, species, out);
    return out;
}

fs::path latestBrain(const fs::path& dir, const std::string& species) {
    std::error_code ec;
    fs::path bestPath;
    fs::file_time_type bestTime{};
    auto consider = [&](const fs::path& p) {
        if (!fs::exists(p, ec)) return;
        const auto t = fs::last_write_time(p, ec);
        if (ec) return;
        if (bestPath.empty() || t > bestTime) { bestPath = p; bestTime = t; }
    };
    consider(dir / (species + "_best.brain"));
    if (fs::is_directory(dir, ec))
        for (const auto& e : fs::directory_iterator(dir, ec))
            if (e.is_directory()) consider(e.path() / (species + "_best.brain"));
    if (!bestPath.empty()) return bestPath;
    auto list = listBrains(dir, species);
    return list.empty() ? fs::path{} : list.back();
}

std::string brainDisplayName(const fs::path& brainsDir, const fs::path& file) {
    std::error_code ec;
    const fs::path rel = fs::relative(file, brainsDir, ec);
    if (ec || rel.empty() || rel.native().front() == '.') return file.filename().string();
    return rel.generic_string();
}

} // namespace hp
