#pragma once
// Gehirne zwischen Formaten uebertragen ("Weiterbildung").
//
// Das neue Format enthaelt alle Eingaenge und Ausgaenge des alten - nur ergaenzt.
// Darum laesst sich ein Gehirn verlustfrei uebertragen:
//   * gelernte Gewichte werden uebernommen,
//   * neue Eingaenge (z.B. Teamspeicher) bekommen Gewicht 0 -> anfangs ignoriert,
//   * neue Speicher-Ventile starten geschlossen -> es wird nichts geschrieben.
// Ein uebertragenes Gehirn spielt darum anfangs exakt wie das Original.
#include "core/Config.h"
#include "io/BrainIO.h"
#include "sim/World.h"

#include <string>
#include <vector>

namespace hp {

// Bias, mit dem neue Ventile starten: tanh(-1.5) -> Ventil ca. 0.05, also unter der Schwelle (0.1).
constexpr float kClosedGateBias = -1.5f;

bool convertBrain(const Config& cfg, Team team, const BrainFile& src, const BrainSpec& dst,
                  std::vector<float>& out, std::string& error);

// Fuer frisch zufaellig erzeugte Gehirne: Ventile schliessen (Bias negativ, Gewichte klein),
// damit der Teamspeicher am Anfang kein Zufallsrauschen enthaelt.
void closeMemoryGates(std::vector<float>& weights, const std::vector<int>& layers, const BrainSpec& spec);

} // namespace hp
