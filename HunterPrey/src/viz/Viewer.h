#pragma once
#include <string>

namespace hp {

struct Config;
struct Paths;

// Oeffnet das Simulationsfenster (raylib). Leere Pfade = neueste Gehirne.
int runViewer(const Config& cfg, const Paths& paths, const std::string& hunterPath, const std::string& preyPath);

} // namespace hp
