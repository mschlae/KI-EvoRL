#pragma once
// Ordnerstruktur des Projekts. Standard ist der Quellordner (von CMake eingetragen),
// damit Gehirne und Dashboard-Daten immer am selben Ort landen - egal wo die .exe liegt.
#include <filesystem>
#include <string>

#ifndef HP_PROJECT_DIR
#define HP_PROJECT_DIR "."
#endif

namespace hp {

struct Paths {
    std::filesystem::path root;
    std::filesystem::path brains;
    std::filesystem::path web;
    std::filesystem::path webData;
    std::filesystem::path config;
    std::filesystem::path checkpoint;

    static Paths resolve(const std::string& rootOverride, const std::string& configOverride) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path root;
        if (!rootOverride.empty()) root = rootOverride;
        else if (fs::exists(fs::path(HP_PROJECT_DIR) / "config.ini", ec)) root = HP_PROJECT_DIR;
        else root = fs::current_path(ec);
        root = fs::absolute(root, ec);

        Paths p;
        p.root = root;
        p.brains = root / "brains";
        p.web = root / "web";
        p.webData = root / "web" / "data";
        p.config = configOverride.empty() ? root / "config.ini" : fs::path(configOverride);
        p.checkpoint = p.brains / "checkpoint.bin";
        fs::create_directories(p.brains, ec);
        fs::create_directories(p.webData, ec);
        return p;
    }
};

} // namespace hp
