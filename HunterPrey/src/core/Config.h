#pragma once
// Alle einstellbaren Parameter. Standardwerte stehen hier,
// config.ini im Projektordner ueberschreibt sie.
#include <cstdint>
#include <string>
#include <vector>

namespace hp {

enum class Team : uint8_t { Hunter = 0, Prey = 1 };
inline Team enemyOf(Team t) { return t == Team::Hunter ? Team::Prey : Team::Hunter; }
inline int teamIndex(Team t) { return static_cast<int>(t); }

struct SpeciesConfig {
    std::string name;            // "hunter" oder "prey" (Dateinamen)
    int count = 2;               // Anzahl Kreaturen dieser Art pro Runde
    float radius = 8.0f;         // Koerperradius
    float maxSpeed = 100.0f;     // Einheiten pro Sekunde
    float turnRate = 3.0f;       // Radiant pro Sekunde
    float acceleration = 6.0f;   // wie schnell die Zielgeschwindigkeit erreicht wird (1/s)
    int rayCount = 11;           // Anzahl Sehstrahlen
    float fovDeg = 160.0f;       // Sichtfeld in Grad
    float viewRange = 280.0f;    // Sichtweite
    bool knowsGoal = false;      // kennt das Team die Zielposition von Anfang an?
};

struct WorldConfig {
    float width = 1000.0f;
    float height = 700.0f;
    int obstacleMin = 5;
    int obstacleMax = 9;
    float obstacleMinSize = 30.0f;
    float obstacleMaxSize = 140.0f;
    float obstaclePadding = 30.0f;    // Mindestabstand zwischen Hindernissen (Gaenge)
    float goalRadius = 34.0f;
    float stepsPerSecond = 30.0f;     // Simulationsschritte pro Sekunde Spielzeit
    float timeLimit = 45.0f;          // Sekunden; danach gewinnen die Jaeger
    float minGoalPreyDistance = 450.0f;
    float minHunterPreyDistance = 260.0f;
    bool fairStart = false;             // Jaeger starten nie weiter vom Ziel als die Gejagten (v9)
    float hunterGoalRatioMin = 0.5f;    // Zieldistanz Jaeger / Zieldistanz Gejagte: mindestens ...
    float hunterGoalRatioMax = 1.0f;    // ... und hoechstens
    int preyWinThreshold = 2;         // so viele Gejagte muessen gerettet werden (1 = alte Regel)
    // v11: Das Spiel endet sofort, sobald die Gejagten nicht mehr gewinnen koennen (gerettet + noch auf dem Feld < Schwelle).
    // Der Sieger bleibt derselbe, nur die Restzeit entfaellt (spart Rechenzeit). Aus = wie bis v10.
    bool earlyDecision = false;
    // v11: Das Gehirn entscheidet nur in jedem N-ten Schritt, dazwischen bleiben Lenkung/Schub/Signale gehalten.
    // 2 = etwa 1,5x schnelleres Training, aber anderes Verhalten (nur fuer neue Laeufe). 1 = wie bisher.
    int decisionInterval = 1;
};

struct SenseConfig {
    float nearSenseRadius = 45.0f;    // Nahbereich: Wahrnehmung auch ausserhalb des Sichtfelds (aber nicht durch Waende)
    float memoryDuration = 6.0f;      // so lange bleibt eine gesichtete Position im Teamwissen
    bool communication = true;        // Teamsignal-Kanal (gelernte Kommunikation)
    int sharedMemory = 4;             // Zellen im geteilten Teamspeicher (0 = aus)
    float memoryGateThreshold = 0.1f; // Schreib-Ventil unter dieser Schwelle = zu (kein Rauschen)
    int privateMemory = 4;            // privater Speicher pro Kreatur (0 = aus)
    int outbox = 2;                   // eigenes Fach pro Kreatur, das naechste Teammitglied liest es (0 = aus)
    // Zusatz-Eingaben (v9) - im Code aus, damit alte config.ini-Dateien unveraendert rechnen
    bool roleInput = false;           // eigene Nummer im Team
    bool enemyVelocity = false;       // beobachtete Bewegung der bekannten Gegner
    int mapGrid = 0;                  // Kartenraster N x N um die Kreatur (0 = aus)
    float mapRange = 150.0f;          // halbe Kantenlaenge des Rasters
    // v11: Ping-Kanal. Jede Kreatur kann einen Weltpunkt markieren (Ausgabe: Ventil + Richtung/Entfernung in derselben Kodierung
    // wie die Eingaben "Gegner/Ziel relativ"). Die Teammitglieder bekommen den neuesten Ping in IHREN eigenen Koordinaten
    // (Richtung, Entfernung, Alter). So laesst sich "dort ist das Ziel / dort ist ein Gegner" wirklich uebertragen -
    // ueber Speicher/Signal geht das nicht, weil es kein gemeinsames Bezugssystem gibt. Nur neue Laeufe/Weiterbildung.
    bool ping = false;
    // v10: Teamwissen nur per Kommunikation. teamKnowledge = Anteil der Spiele, in denen das Team Sichtungen gratis
    // teilt (1 = immer, wie bis v9; 0 = nie: jede Kreatur kennt nur, was sie selbst gesehen hat - alles andere muss
    // ueber Teamsignal, Teamspeicher oder Fach mitgeteilt werden). Im Training laeuft der Anteil von knowledgeStart
    // auf teamKnowledge zurueck (knowledgeAnneal Generationen), Turnier/Benchmark/Fenster nutzen teamKnowledge.
    float teamKnowledge = 1.0f;
    float knowledgeStart = 1.0f;
    int knowledgeAnneal = 0;
    int knowledgeFrom = 0;            // Generation, ab der das Ausblenden beginnt (beim Fortsetzen: aktuelle Generation eintragen)
};

struct NetworkConfig {
    std::vector<int> hidden{24, 16};
    bool fastTanh = true;   // schnelle tanh-Naeherung (false = bit-genau wie bis v7)
    bool recurrent = false; // v10: Rueckkopplung der ersten versteckten Schicht (echtes Kurzzeitgedaechtnis, nur neue Laeufe)
};

struct EvolutionConfig {
    int populationSize = 80;
    int matchesPerGenome = 5;
    int elites = 4;
    int tournamentSize = 3;
    float crossoverRate = 0.6f;
    bool neuronCrossover = false;     // v10: ganze Neuronen (Bias + alle Eingangsgewichte) vom selben Elternteil statt Einzelgewichte
    float mutationRate = 0.08f;
    float mutationSigma = 0.25f;
    float resetRate = 0.002f;
    float weightLimit = 8.0f;
    int hallOfFameSize = 40;
    float hallOfFameShare = 0.4f;
    // Gegen das Plateau:
    bool strongOpponents = true;      // Trainingsgegner aus den Besten der Gegenpopulation statt Zufallsmitgliedern
    int strongTop = 10;               // so viele der Besten bilden den Gegner-Pool
    int championRecheck = 5;          // so viele Kandidaten werden vor der Champion-Wahl nachgeprueft (0 = aus)
    int championRecheckMatches = 20;  // Zusatzspiele pro Kandidat
    bool mutationMix = true;          // ein Teil der Kinder bekommt nur feine Mutationen (Feinschliff)
    float fineShare = 0.5f;
    float fineRate = 0.15f;
    float fineSigma = 0.03f;
    // v10: weniger Auswahl-Rauschen. Die Besten einer Generation spielen Zusatzspiele (alle auf denselben Karten gegen
    // dieselben Gegner), bevor selektiert wird. 0 = aus (altes Verfahren).
    float racingTop = 0.0f;           // Anteil der Population, der nachgespielt wird (z.B. 0.25)
    int racingMatches = 0;            // Zusatzspiele je Nachgespieltem
    float scriptedShare = 0.0f;       // v10: Anteil der Trainingsspiele gegen ein einfaches Regel-Team (Anker gegen einseitiges Wettruesten)
    // v11
    bool hofReservoir = false;        // Hall of Fame als gleichmaessige Stichprobe ueber die GANZE Geschichte (statt Zufalls-Ersatz,
                                      // der alte Champions mit Halbwertszeit ~27 Generationen vergisst)
    bool recheckFeedsSelection = true; // true = wie bis v10: das Ergebnis der Champion-Nachpruefung ersetzt die Fitness der Kandidaten
                                      // (haerter Gegner-Mix -> die Besten verlieren gegenueber Rang 6-20). false = nur fuer die Champion-Wahl
    bool keepChampion = false;        // der gewaehlte Champion wird immer unveraendert in die naechste Generation uebernommen
};

struct TrainingConfig {
    int generations = 1000;      // Generationen pro Trainingslauf (0 = endlos)
    int threads = 0;             // 0 = automatisch
    int saveEvery = 10;          // alle N Generationen ein Gehirn-Snapshot
    int replayEvery = 5;         // alle N Generationen eine Wiederholung fuers Dashboard
    int maxReplays = 12;
    int duelMatches = 48;        // Champion-gegen-Champion-Spiele pro Generation (Statistik)
    bool commTest = true;        // Abhoer-Test: Champions zusaetzlich mit stummer Kommunikation
    int commTestEvery = 5;       // ... nur jede N. Generation (spart Zeit; 1 = jede)
    uint64_t seed = 12345;
    bool openDashboard = true;
    std::string runName;         // leer = automatisch (Datum/Uhrzeit)
};

// Vielfaeltiges Training: jedes Trainingsspiel bekommt leicht andere Bedingungen.
// Macht die Gehirne robuster gegen ungewohnte Situationen (z.B. menschliche Gegner).
// Duell, Abhoer-Test und Benchmark laufen immer unter den Standardbedingungen.
// Ausbeuter-Liga: kleine Nebenpopulationen suchen gezielt Schwaechen des aktuellen Champions.
struct LeagueConfig {
    bool enabled = false;
    int population = 20;          // Ausbeuter pro Seite
    int matches = 4;              // Spiele pro Ausbeuter und Generation (alle gegen den Champion)
    float share = 0.2f;           // Anteil der Trainingsspiele der Hauptpopulation gegen den besten Ausbeuter
    int checkEvery = 5;           // so oft wird der beste Ausbeuter auf den Duell-Karten geprueft
    float margin = 0.15f;         // Erfolg: so viel besser als der eigene Champion gegen denselben Gegner
    int resetEvery = 150;         // ohne Erfolg nach so vielen Generationen neu anfangen
};

struct VariationConfig {
    bool enabled = false;
    float speed = 0.15f;        // Hoechstgeschwindigkeit +/- 15 % (pro Team unabhaengig)
    float turn = 0.15f;         // Wendigkeit +/- 15 %
    float view = 0.15f;         // Sichtweite +/- 15 %
    float worldSize = 0.15f;    // Kartenbreite und -hoehe je +/- 15 %
    int obstaclesExtra = 3;     // Hindernisanzahl bis zu 3 weniger/mehr als normal
    int huntersMin = 0, huntersMax = 0;   // Teamgroessen; 0 = Standardgroesse aus [hunter]/[prey]
    int preyMin = 0, preyMax = 0;
};

// Feste Pruefungs-Gegner fuer eine absolute Staerke-Messung
struct BenchmarkConfig {
    int every = 25;                    // alle N Generationen im Training (0 = aus)
    int matches = 100;                 // Spiele pro Pruefungs-Gegner
    uint64_t seed = 4242;              // immer dieselben Karten
    std::vector<std::string> hunters; // Jaeger-Gegner (pruefen die Gejagten), Pfade relativ zu brains/
    std::vector<std::string> prey;    // Gejagten-Gegner (pruefen die Jaeger)
};

struct FitnessConfig {
    float win = 1000.0f;
    float speedBonus = 250.0f;
    float timeoutWinFactor = 0.6f;
    float preySurvive = 150.0f;
    float preyProgress = 300.0f;
    float preyTime = 50.0f;
    float preyRescue = 300.0f;
    float hunterCatch = 400.0f;
    float hunterDefend = 150.0f;
    float hunterChase = 100.0f;
    // v10: Hilfsbelohnungen (prey_survive, prey_progress, prey_time, hunter_defend, hunter_chase) werden mit
    // 'shaping' multipliziert und im Training ausgeblendet: von shapingStart auf shapingEnd ueber shapingAnneal
    // Generationen (0 = konstant shapingStart). Sieg, Fangen und Retten bleiben immer voll. Bei 1 / 1 wie bisher.
    float shapingStart = 1.0f;
    float shapingEnd = 1.0f;
    int shapingAnneal = 0;
    float shaping = 1.0f;             // Laufzeitwert (nicht aus der INI): aktueller Faktor
};

struct Config {
    WorldConfig world;
    SenseConfig senses;
    SpeciesConfig hunter;
    SpeciesConfig prey;
    NetworkConfig network;
    EvolutionConfig evolution;
    TrainingConfig training;
    FitnessConfig fitness;
    BenchmarkConfig benchmark;
    VariationConfig variation;
    LeagueConfig league;

    // Laufzeit (nicht aus der INI): Bezugsgroesse fuer Entfernungs-Eingaben. Bei variierter
    // Kartengroesse bleibt so "100 Einheiten entfernt" fuer das Gehirn immer gleich gross.
    float inputScaleDiagonal = 0.0f;
    float inputDiagonal() const { return inputScaleDiagonal > 0.0f ? inputScaleDiagonal : diagonal(); }

    Config();

    // Laedt eine INI-Datei. Meldungen (Warnungen/Fehler) landen in messages.
    bool loadFromFile(const std::string& path, std::vector<std::string>& messages);
    void validate(std::vector<std::string>& messages);

    const SpeciesConfig& species(Team t) const { return t == Team::Hunter ? hunter : prey; }
    float dt() const { return 1.0f / world.stepsPerSecond; }
    float diagonal() const;
};

} // namespace hp
