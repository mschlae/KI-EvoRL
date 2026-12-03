#pragma once
// Die Simulationswelt: 2D-Map mit Hindernissen, einer Rettungszone (Ziel),
// Jaegern und Gejagten.
//
// Wahrnehmung:
//  * Sehstrahlen: jede Kreatur schickt N Strahlen in ihr Sichtfeld. Ein Strahl stoppt
//    am ersten Hindernis/Rand/Koerper -> nichts hinter einem Hindernis ist sichtbar.
//  * Sichtpruefung (Sichtfeld + Reichweite + freie Sichtlinie) fuer das Teamwissen.
//  * Teamwissen: Sieht EIN Teammitglied einen Gegner (oder das Ziel), kennt das ganze
//    Team dessen Position. Erinnerungen verblassen nach senses.memoryDuration Sekunden.
//  * Teamsignal: ein Wert pro Kreatur, den die Teammitglieder im naechsten Schritt lesen.
//  * Geteilter Teamspeicher (nur Gehirne im neuen Format): einige Zellen pro Team, die alle
//    Teammitglieder lesen und - mit einem "Schreib-Ventil" - beschreiben koennen.
//
// Regeln:
//  * Ein Gejagter, der das Ziel erreicht, ist GERETTET und verlaesst das Spielfeld.
//  * Sind world.preyWinThreshold Gejagte gerettet -> Gejagte gewinnen.
//  * Ist kein Gejagter mehr auf dem Feld (gefressen/gerettet) und zu wenige gerettet,
//    oder laeuft die Zeit ab -> Jaeger gewinnen.
#include "core/Config.h"
#include "core/Math.h"
#include "core/Random.h"
#include "nn/NeuralNet.h"

#include <cstdint>
#include <vector>

namespace hp {

enum class HitType : uint8_t { None = 0, Wall, Obstacle, Hunter, Prey };

// Beschreibt, welche Eingaben/Ausgaben ein Gehirn erwartet.
//  inputVersion 1 = altes Format (vor Teamspeicher/Rettungszone): 4*Strahlen + 22 Eingaben, 3 Ausgaben
//  inputVersion 2 = neues Format: zusaetzlich "Anteil gerettet" + Teamspeicher lesen,
//                   Ausgaben zusaetzlich pro Speicherzelle: Wert + Schreib-Ventil
//  gateThreshold: Schreib-Ventile unter dieser Schwelle schreiben gar nichts (0 = alte Regel,
//                 bei der auch ein fast geschlossenes Ventil den Speicher langsam veraendert).
//  privateSlots: privater Speicher (nur die Kreatur selbst liest/schreibt)
//  outboxSlots:  eigenes Fach (die Kreatur schreibt, das naechste Teammitglied liest)
//  ownGateThreshold: Ventil-Schwelle fuer privaten Speicher und Fach
//  Zusatz-Eingaben (ab v9, nur Format 2, jeweils hinten angehaengt):
//  roleInput:     eigene Nummer im Team (0..1) -> feste Arbeitsteilung moeglich
//  enemyVelocity: beobachtete Bewegung der 2 naechsten bekannten Gegner (2 x 2 Werte)
//  mapGrid:       Kartenraster N x N um die Kreatur (Hindernis-Anteil je Feld), mapRange = halbe Kantenlaenge
//  recurrentUnits (v10): so viele Neuronen der ersten versteckten Schicht werden im naechsten Schritt als Eingabe
//                 zurueckgespeist (Elman-Rueckkopplung = echtes Kurzzeitgedaechtnis ohne Ventile). Immer ganz hinten.
//  ping (v11):    Ping-Kanal. Ausgaben (hinter allen anderen): Ventil, x, y, Entfernung - ein Weltpunkt, den die Kreatur dem
//                 Team zeigt (Richtung/Entfernung kodiert wie die Eingaben "Gegner/Ziel relativ"). Eingaben (vor der
//                 Rueckkopplung): neuester Ping eines Teammitglieds in den Koordinaten des Empfaengers (gueltig, cos, sin,
//                 Entfernung, Alter).
struct BrainSpec {
    int inputVersion = 2;
    int sharedSlots = 0;
    float gateThreshold = 0.0f;
    int privateSlots = 0;
    int outboxSlots = 0;
    float ownGateThreshold = 0.1f;
    bool roleInput = false;
    bool enemyVelocity = false;
    int mapGrid = 0;
    float mapRange = 150.0f;
    int recurrentUnits = 0;
    bool ping = false;
    bool hasExtras() const { return roleInput || enemyVelocity || mapGrid > 0 || recurrentUnits > 0 || ping; }
};

struct Brain {
    const NeuralNet* net = nullptr;
    BrainSpec spec;
    bool muted = false;   // Abhoer-Test: Teamsignal und Teamspeicher kommen bei diesem Team als 0 an
    bool scripted = false; // Balance-Test: das Team folgt einer einfachen festen Regel, net darf dann null sein
};

struct RayHit {
    float relAngle = 0.0f;   // relativ zur Blickrichtung
    float dist = 0.0f;       // Distanz bis zum ersten blockierenden Treffer (oder Reichweite)
    HitType type = HitType::None;
    float goalDist = -1.0f;  // >= 0 wenn das Ziel vor dem Blocker auf dem Strahl liegt
};

struct Obstacle {
    Vec2 min;
    Vec2 max;
};

struct Agent {
    Team team = Team::Hunter;
    int indexInTeam = 0;
    Vec2 pos;
    float heading = 0.0f;
    float speed = 0.0f;
    float radius = 8.0f;
    bool alive = true;        // auf dem Spielfeld aktiv
    bool rescued = false;     // Gejagter hat die Rettungszone erreicht

    float signal = 0.0f;
    std::vector<float> privMem;        // privater Speicher
    std::vector<float> recur;          // Rueckkopplung (v10): letzte Aktivierung der ersten versteckten Schicht
    std::vector<float> outbox;         // eigenes Fach (vom naechsten Teammitglied lesbar)
    std::vector<float> pendingOutbox;
    float turnCmd = 0.0f;
    float thrustCmd = 0.0f;
    float pendingSignal = 0.0f;
    // Ping-Kanal (v11): zuletzt gezeigter Weltpunkt; erst nach allen Entscheidungen des Schritts sichtbar
    bool pingValid = false;
    Vec2 pingPos;
    float pingTime = -1.0f;
    bool pendPing = false;
    Vec2 pendPingPos;

    std::vector<RayHit> rays;

    // Statistik / Fitness
    float deathTime = -1.0f;
    float rescueTime = -1.0f;
    int kills = 0;
    float startGoalDist = 0.0f;
    float minGoalDist = 0.0f;
};

struct MemoryEntry {
    bool valid = false;
    bool seenNow = false;
    Vec2 pos;
    Vec2 vel;          // beobachtete Bewegung (aus zwei aufeinanderfolgenden Sichtungen), bleibt nach Sichtverlust
    float time = 0.0f;
    int spotter = -1;
};

struct TeamKnowledge {
    std::vector<MemoryEntry> enemies;
    bool goalKnown = false;
    float goalFoundTime = -1.0f;
    std::vector<float> shared;      // geteilter Teamspeicher
};

enum class Outcome : uint8_t { Running = 0, HuntersCaughtAll, HuntersTimeout, PreyReachedGoal, HuntersTooFewRescued };
const char* outcomeName(Outcome o);
const char* outcomeKey(Outcome o);
inline bool huntersWin(Outcome o) {
    return o == Outcome::HuntersCaughtAll || o == Outcome::HuntersTimeout || o == Outcome::HuntersTooFewRescued;
}

class World {
public:
    static constexpr int kRayChannels = 4;   // Wand, Gegner, Partner, Ziel
    static constexpr int kExtraInputsV1 = 22;
    static constexpr int kBaseOutputs = 3;   // Drehung, Schub, Signal
    static constexpr int kPingInputs = 5;    // gueltig, cos, sin, Entfernung, Alter
    static constexpr int kPingOutputs = 4;   // Ventil, x, y, Entfernung

    explicit World(const Config& cfg);

    static BrainSpec specFromConfig(const Config& cfg);
    static int inputCount(const SpeciesConfig& sc, const BrainSpec& spec);
    static int outputCount(const BrainSpec& spec) {
        return kBaseOutputs + 2 * (spec.sharedSlots + spec.privateSlots + spec.outboxSlots) + (spec.ping ? kPingOutputs : 0);
    }
    int nearestAlly(int agentIndex) const;   // -1 wenn keiner mehr auf dem Feld
    static std::vector<int> topology(const Config& cfg, Team team, const BrainSpec& spec);
    // Leitet das Profil aus einer Netz-Topologie ab (fuer alte Gehirn-Dateien). false = passt nicht.
    static bool compatible(const Config& cfg, Team team, const std::vector<int>& layers, const BrainSpec& spec);

    void reset(uint64_t seed);
    void step(const Brain& hunter, const Brain& prey);

    // Menschen-Modus: diese Kreatur wird von Hand gesteuert statt vom Gehirn (-1 = keine)
    void setHumanControl(int agentIndex) { human_ = agentIndex; }
    void setHumanInput(float turn, float thrust) { humanTurn_ = turn; humanThrust_ = thrust; }
    int humanControl() const { return human_; }

    bool finished() const { return outcome_ != Outcome::Running; }
    Outcome outcome() const { return outcome_; }
    float time() const { return time_; }
    int stepCount() const { return steps_; }

    const Config& config() const { return cfg_; }
    const std::vector<Agent>& agents() const { return agents_; }
    const std::vector<Obstacle>& obstacles() const { return obstacles_; }
    Vec2 goal() const { return goal_; }
    float goalRadius() const { return cfg_.world.goalRadius; }
    const TeamKnowledge& knowledge(Team t) const { return know_[teamIndex(t)]; }
    bool freeKnowledge() const { return freeKnowledge_; }

    int teamSize(Team t) const { return cfg_.species(t).count; }
    int firstIndex(Team t) const { return t == Team::Hunter ? 0 : cfg_.hunter.count; }
    int aliveCount(Team t) const;          // noch auf dem Feld
    int rescuedCount() const { return rescued_; }
    int caughtCount() const;
    int winThreshold() const;
    float hunterClosenessAvg() const;

    bool canSee(const Agent& a, Vec2 target, float targetRadius) const;
    bool lineBlocked(Vec2 a, Vec2 b) const;
    bool isSpotted(int agentIndex) const;
    void buildInputs(int agentIndex, const Brain& brain, float* out) const;
    // Kartenraster um eine Kreatur (Zeilen von vorne nach hinten, Spalten von links nach rechts)
    void mapGrid(const Agent& a, int n, float range, float* out) const;

private:
    void generateLayout(Rng& rng);
    bool circleFree(Vec2 p, float r) const;
    RayHit castRay(int agentIndex, float relAngle, const std::vector<int>& obstacles,
                   const std::vector<int>& others) const;
    void perceive();
    void updateRays();
    void updateKnowledge();
    void decide(const Brain& hunter, const Brain& prey);
    void scriptedControl(Agent& a);
    void updateMemory(TeamKnowledge& k, Team t, int obsFirst, int obsCount, bool withGoal);
    // Wissen, das diese Kreatur in ihre Eingaben bekommt: Teamwissen oder (ohne Gratis-Teilen) nur das eigene
    const TeamKnowledge& knowledgeFor(int agentIndex) const {
        return freeKnowledge_ ? know_[teamIndex(agents_[static_cast<size_t>(agentIndex)].team)] : own_[static_cast<size_t>(agentIndex)];
    }
    void move();
    void resolveStatic(Agent& a) const;
    void separateTeams();
    void checkEvents();

    const Config& cfg_;
    std::vector<Agent> agents_;
    std::vector<Obstacle> obstacles_;
    Vec2 goal_;
    float time_ = 0.0f;
    int steps_ = 0;
    int rescued_ = 0;
    Outcome outcome_ = Outcome::Running;
    TeamKnowledge know_[2];
    std::vector<TeamKnowledge> own_;   // nur bei freeKnowledge_ == false: Wissen je Kreatur
    bool freeKnowledge_ = true;        // Sichtungen werden im Team gratis geteilt (Standard)
    double closenessSum_ = 0.0;
    int closenessSamples_ = 0;
    std::vector<float> inBuf_;
    std::vector<float> outBuf_;
    std::vector<float> memAcc_;   // Hilfspuffer fuer Speicher-Schreiben
    std::vector<float> hidBuf_;   // Aktivierung der ersten versteckten Schicht (Rueckkopplung)
    int human_ = -1;
    float humanTurn_ = 0.0f, humanThrust_ = 0.0f;
    // Kartenraster: Summentabelle der Hindernisflaeche auf einem feinen 5er-Raster (pro Runde einmal,
    // nur bei Bedarf). Damit kostet die Hindernisflaeche eines beliebigen Rechtecks 4 Nachschlagungen.
    static constexpr float kOccCell = 5.0f;
    mutable std::vector<double> sat_;
    mutable int occW_ = 0, occH_ = 0;
    mutable bool occValid_ = false;
    void buildOccupancy() const;
    float blockedFraction(Vec2 c, float half) const;
    std::vector<int> candObs_;    // Vorfilter fuer Sehstrahlen (in Reichweite)
    std::vector<int> candAgents_;
};

} // namespace hp
