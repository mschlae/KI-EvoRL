#include "core/Config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <sstream>
#include <unordered_map>

namespace hp {

Config::Config() {
    hunter.name = "hunter";
    hunter.count = 2;
    hunter.radius = 9.0f;
    hunter.maxSpeed = 105.0f;
    hunter.turnRate = 3.2f;
    hunter.acceleration = 6.0f;
    hunter.rayCount = 11;
    hunter.fovDeg = 150.0f;
    hunter.viewRange = 300.0f;
    hunter.knowsGoal = true;

    prey.name = "prey";
    prey.count = 4;
    prey.radius = 7.0f;
    prey.maxSpeed = 105.0f;
    prey.turnRate = 4.5f;
    prey.acceleration = 8.0f;
    prey.rayCount = 11;
    prey.fovDeg = 240.0f;
    prey.viewRange = 220.0f;
    prey.knowsGoal = false;
}

float Config::diagonal() const {
    return std::sqrt(world.width * world.width + world.height * world.height);
}

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

using Setter = std::function<bool(const std::string&)>;

Setter bindFloat(float& r) {
    return [&r](const std::string& v) {
        try { size_t p = 0; float x = std::stof(v, &p); if (p != v.size()) return false; r = x; return true; }
        catch (...) { return false; }
    };
}
Setter bindInt(int& r) {
    return [&r](const std::string& v) {
        try { size_t p = 0; int x = std::stoi(v, &p); if (p != v.size()) return false; r = x; return true; }
        catch (...) { return false; }
    };
}
Setter bindU64(uint64_t& r) {
    return [&r](const std::string& v) {
        try { size_t p = 0; unsigned long long x = std::stoull(v, &p); if (p != v.size()) return false; r = x; return true; }
        catch (...) { return false; }
    };
}
Setter bindBool(bool& r) {
    return [&r](const std::string& v) {
        const std::string l = lower(v);
        if (l == "1" || l == "true" || l == "ja" || l == "yes" || l == "on") { r = true; return true; }
        if (l == "0" || l == "false" || l == "nein" || l == "no" || l == "off") { r = false; return true; }
        return false;
    };
}
Setter bindIntList(std::vector<int>& r) {
    return [&r](const std::string& v) {
        std::vector<int> out;
        std::stringstream ss(v);
        std::string item;
        while (std::getline(ss, item, ',')) {
            item = trim(item);
            if (item.empty()) continue;
            try { int x = std::stoi(item); if (x <= 0) return false; out.push_back(x); }
            catch (...) { return false; }
        }
        if (out.empty()) return false;
        r = out;
        return true;
    };
}

Setter bindStringList(std::vector<std::string>& r) {
    return [&r](const std::string& v) {
        std::vector<std::string> out;
        std::stringstream ss(v);
        std::string item;
        while (std::getline(ss, item, ',')) {
            item = trim(item);
            if (!item.empty()) out.push_back(item);
        }
        r = out;
        return true;
    };
}

void addSpecies(std::unordered_map<std::string, Setter>& m, const std::string& p, SpeciesConfig& s) {
    m[p + ".count"] = bindInt(s.count);
    m[p + ".radius"] = bindFloat(s.radius);
    m[p + ".max_speed"] = bindFloat(s.maxSpeed);
    m[p + ".turn_rate"] = bindFloat(s.turnRate);
    m[p + ".acceleration"] = bindFloat(s.acceleration);
    m[p + ".rays"] = bindInt(s.rayCount);
    m[p + ".fov"] = bindFloat(s.fovDeg);
    m[p + ".view_range"] = bindFloat(s.viewRange);
    m[p + ".knows_goal"] = bindBool(s.knowsGoal);
}

} // namespace

bool Config::loadFromFile(const std::string& path, std::vector<std::string>& messages) {
    std::ifstream in(path);
    if (!in) {
        messages.push_back("Konfigurationsdatei nicht gefunden: " + path + " - Standardwerte werden verwendet.");
        return false;
    }

    std::unordered_map<std::string, Setter> m;
    m["world.width"] = bindFloat(world.width);
    m["world.height"] = bindFloat(world.height);
    m["world.obstacles_min"] = bindInt(world.obstacleMin);
    m["world.obstacles_max"] = bindInt(world.obstacleMax);
    m["world.obstacle_min_size"] = bindFloat(world.obstacleMinSize);
    m["world.obstacle_max_size"] = bindFloat(world.obstacleMaxSize);
    m["world.obstacle_padding"] = bindFloat(world.obstaclePadding);
    m["world.goal_radius"] = bindFloat(world.goalRadius);
    m["world.steps_per_second"] = bindFloat(world.stepsPerSecond);
    m["world.time_limit"] = bindFloat(world.timeLimit);
    m["world.min_goal_prey_distance"] = bindFloat(world.minGoalPreyDistance);
    m["world.min_hunter_prey_distance"] = bindFloat(world.minHunterPreyDistance);
    m["world.fair_start"] = bindBool(world.fairStart);
    m["world.hunter_goal_ratio_min"] = bindFloat(world.hunterGoalRatioMin);
    m["world.hunter_goal_ratio_max"] = bindFloat(world.hunterGoalRatioMax);
    m["world.prey_win_threshold"] = bindInt(world.preyWinThreshold);
    m["world.early_decision"] = bindBool(world.earlyDecision);
    m["world.decision_interval"] = bindInt(world.decisionInterval);

    m["senses.near_sense_radius"] = bindFloat(senses.nearSenseRadius);
    m["senses.memory_duration"] = bindFloat(senses.memoryDuration);
    m["senses.communication"] = bindBool(senses.communication);
    m["senses.shared_memory"] = bindInt(senses.sharedMemory);
    m["senses.memory_gate_threshold"] = bindFloat(senses.memoryGateThreshold);
    m["senses.private_memory"] = bindInt(senses.privateMemory);
    m["senses.outbox"] = bindInt(senses.outbox);
    m["senses.ping"] = bindBool(senses.ping);
    m["senses.team_knowledge"] = bindFloat(senses.teamKnowledge);
    m["senses.knowledge_start"] = bindFloat(senses.knowledgeStart);
    m["senses.knowledge_anneal"] = bindInt(senses.knowledgeAnneal);
    m["senses.knowledge_from"] = bindInt(senses.knowledgeFrom);

    addSpecies(m, "hunter", hunter);
    addSpecies(m, "prey", prey);

    m["network.hidden"] = bindIntList(network.hidden);
    m["network.fast_tanh"] = bindBool(network.fastTanh);
    m["network.recurrent"] = bindBool(network.recurrent);

    m["evolution.population"] = bindInt(evolution.populationSize);
    m["evolution.matches_per_genome"] = bindInt(evolution.matchesPerGenome);
    m["evolution.elites"] = bindInt(evolution.elites);
    m["evolution.tournament_size"] = bindInt(evolution.tournamentSize);
    m["evolution.crossover_rate"] = bindFloat(evolution.crossoverRate);
    m["evolution.neuron_crossover"] = bindBool(evolution.neuronCrossover);
    m["evolution.mutation_rate"] = bindFloat(evolution.mutationRate);
    m["evolution.mutation_sigma"] = bindFloat(evolution.mutationSigma);
    m["evolution.reset_rate"] = bindFloat(evolution.resetRate);
    m["evolution.weight_limit"] = bindFloat(evolution.weightLimit);
    m["evolution.hall_of_fame_size"] = bindInt(evolution.hallOfFameSize);
    m["evolution.hall_of_fame_share"] = bindFloat(evolution.hallOfFameShare);
    m["evolution.strong_opponents"] = bindBool(evolution.strongOpponents);
    m["evolution.strong_top"] = bindInt(evolution.strongTop);
    m["evolution.champion_recheck"] = bindInt(evolution.championRecheck);
    m["evolution.champion_recheck_matches"] = bindInt(evolution.championRecheckMatches);
    m["evolution.mutation_mix"] = bindBool(evolution.mutationMix);
    m["evolution.fine_share"] = bindFloat(evolution.fineShare);
    m["evolution.fine_rate"] = bindFloat(evolution.fineRate);
    m["evolution.fine_sigma"] = bindFloat(evolution.fineSigma);
    m["evolution.racing_top"] = bindFloat(evolution.racingTop);
    m["evolution.racing_matches"] = bindInt(evolution.racingMatches);
    m["evolution.scripted_share"] = bindFloat(evolution.scriptedShare);
    m["evolution.hall_of_fame_reservoir"] = bindBool(evolution.hofReservoir);
    m["evolution.recheck_feeds_selection"] = bindBool(evolution.recheckFeedsSelection);
    m["evolution.keep_champion"] = bindBool(evolution.keepChampion);

    m["training.generations"] = bindInt(training.generations);
    m["training.threads"] = bindInt(training.threads);
    m["training.save_every"] = bindInt(training.saveEvery);
    m["training.replay_every"] = bindInt(training.replayEvery);
    m["training.max_replays"] = bindInt(training.maxReplays);
    m["training.duel_matches"] = bindInt(training.duelMatches);
    m["training.comm_test"] = bindBool(training.commTest);
    m["training.comm_test_every"] = bindInt(training.commTestEvery);
    m["senses.role_input"] = bindBool(senses.roleInput);
    m["senses.enemy_velocity"] = bindBool(senses.enemyVelocity);
    m["senses.map_grid"] = bindInt(senses.mapGrid);
    m["senses.map_range"] = bindFloat(senses.mapRange);
    m["training.seed"] = bindU64(training.seed);
    m["training.open_dashboard"] = bindBool(training.openDashboard);
    m["training.run_name"] = [this](const std::string& v) { training.runName = v; return true; };

    m["variation.enabled"] = bindBool(variation.enabled);
    m["league.enabled"] = bindBool(league.enabled);
    m["league.population"] = bindInt(league.population);
    m["league.matches"] = bindInt(league.matches);
    m["league.share"] = bindFloat(league.share);
    m["league.check_every"] = bindInt(league.checkEvery);
    m["league.margin"] = bindFloat(league.margin);
    m["league.reset_every"] = bindInt(league.resetEvery);
    m["variation.speed"] = bindFloat(variation.speed);
    m["variation.turn"] = bindFloat(variation.turn);
    m["variation.view"] = bindFloat(variation.view);
    m["variation.world_size"] = bindFloat(variation.worldSize);
    m["variation.obstacles_extra"] = bindInt(variation.obstaclesExtra);
    m["variation.hunters_min"] = bindInt(variation.huntersMin);
    m["variation.hunters_max"] = bindInt(variation.huntersMax);
    m["variation.prey_min"] = bindInt(variation.preyMin);
    m["variation.prey_max"] = bindInt(variation.preyMax);

    m["benchmark.every"] = bindInt(benchmark.every);
    m["benchmark.matches"] = bindInt(benchmark.matches);
    m["benchmark.seed"] = bindU64(benchmark.seed);
    m["benchmark.hunters"] = bindStringList(benchmark.hunters);
    m["benchmark.prey"] = bindStringList(benchmark.prey);

    m["fitness.win"] = bindFloat(fitness.win);
    m["fitness.speed_bonus"] = bindFloat(fitness.speedBonus);
    m["fitness.timeout_win_factor"] = bindFloat(fitness.timeoutWinFactor);
    m["fitness.prey_survive"] = bindFloat(fitness.preySurvive);
    m["fitness.prey_progress"] = bindFloat(fitness.preyProgress);
    m["fitness.prey_time"] = bindFloat(fitness.preyTime);
    m["fitness.prey_rescue"] = bindFloat(fitness.preyRescue);
    m["fitness.hunter_catch"] = bindFloat(fitness.hunterCatch);
    m["fitness.hunter_defend"] = bindFloat(fitness.hunterDefend);
    m["fitness.hunter_chase"] = bindFloat(fitness.hunterChase);
    m["fitness.shaping_start"] = bindFloat(fitness.shapingStart);
    m["fitness.shaping_end"] = bindFloat(fitness.shapingEnd);
    m["fitness.shaping_anneal"] = bindInt(fitness.shapingAnneal);

    std::string line, section;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        const size_t c = line.find_first_of(";#");
        if (c != std::string::npos) line = line.substr(0, c);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = lower(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            messages.push_back("config.ini Zeile " + std::to_string(lineNo) + ": '=' fehlt");
            continue;
        }
        const std::string key = lower(trim(line.substr(0, eq)));
        const std::string value = trim(line.substr(eq + 1));
        const std::string full = section.empty() ? key : section + "." + key;
        auto it = m.find(full);
        if (it == m.end()) {
            messages.push_back("config.ini Zeile " + std::to_string(lineNo) + ": unbekannter Schluessel '" + full + "'");
            continue;
        }
        if (!it->second(value)) {
            messages.push_back("config.ini Zeile " + std::to_string(lineNo) + ": ungueltiger Wert fuer '" + full + "': " + value);
        }
    }
    validate(messages);
    return true;
}

void Config::validate(std::vector<std::string>& messages) {
    auto fix = [&](bool bad, const std::string& msg, auto action) {
        if (bad) { action(); messages.push_back("Korrigiert: " + msg); }
    };
    for (SpeciesConfig* s : {&hunter, &prey}) {
        fix(s->count < 1, s->name + ".count >= 1", [&] { s->count = 1; });
        fix(s->rayCount < 1, s->name + ".rays >= 1", [&] { s->rayCount = 1; });
        fix(s->radius <= 0, s->name + ".radius > 0", [&] { s->radius = 6.0f; });
        fix(s->fovDeg <= 0 || s->fovDeg > 360, s->name + ".fov in (0,360]", [&] { s->fovDeg = std::clamp(s->fovDeg, 10.0f, 360.0f); });
        fix(s->viewRange <= 0, s->name + ".view_range > 0", [&] { s->viewRange = 200.0f; });
    }
    fix(world.preyWinThreshold < 1, "world.prey_win_threshold >= 1", [&] { world.preyWinThreshold = 1; });
    fix(world.preyWinThreshold > prey.count, "world.prey_win_threshold <= prey.count", [&] { world.preyWinThreshold = prey.count; });
    fix(senses.sharedMemory < 0 || senses.sharedMemory > 16, "senses.shared_memory in [0,16]", [&] { senses.sharedMemory = std::clamp(senses.sharedMemory, 0, 16); });
    fix(senses.privateMemory < 0 || senses.privateMemory > 16, "senses.private_memory in [0,16]",
        [&] { senses.privateMemory = std::clamp(senses.privateMemory, 0, 16); });
    fix(senses.outbox < 0 || senses.outbox > 16, "senses.outbox in [0,16]",
        [&] { senses.outbox = std::clamp(senses.outbox, 0, 16); });
    fix(senses.memoryGateThreshold < 0 || senses.memoryGateThreshold >= 1, "senses.memory_gate_threshold in [0,1)",
        [&] { senses.memoryGateThreshold = std::clamp(senses.memoryGateThreshold, 0.0f, 0.9f); });
    fix(world.stepsPerSecond < 5, "world.steps_per_second >= 5", [&] { world.stepsPerSecond = 5; });
    fix(world.timeLimit < 1, "world.time_limit >= 1", [&] { world.timeLimit = 1; });
    fix(world.obstacleMax < world.obstacleMin, "world.obstacles_max >= obstacles_min", [&] { world.obstacleMax = world.obstacleMin; });
    fix(world.obstacleMin < 0, "world.obstacles_min >= 0", [&] { world.obstacleMin = 0; });
    fix(evolution.populationSize < 4, "evolution.population >= 4", [&] { evolution.populationSize = 4; });
    fix(evolution.elites >= evolution.populationSize, "evolution.elites < population", [&] { evolution.elites = evolution.populationSize / 4; });
    fix(evolution.matchesPerGenome < 1, "evolution.matches_per_genome >= 1", [&] { evolution.matchesPerGenome = 1; });
    fix(evolution.tournamentSize < 1, "evolution.tournament_size >= 1", [&] { evolution.tournamentSize = 1; });
    fix(evolution.strongTop < 1, "evolution.strong_top >= 1", [&] { evolution.strongTop = 1; });
    fix(evolution.championRecheck < 0, "evolution.champion_recheck >= 0", [&] { evolution.championRecheck = 0; });
    fix(evolution.championRecheckMatches < 0, "evolution.champion_recheck_matches >= 0", [&] { evolution.championRecheckMatches = 0; });
    fix(evolution.racingTop < 0.0f || evolution.racingTop > 1.0f, "evolution.racing_top 0..1", [&] { evolution.racingTop = std::clamp(evolution.racingTop, 0.0f, 1.0f); });
    fix(evolution.scriptedShare < 0.0f || evolution.scriptedShare > 0.8f, "evolution.scripted_share 0..0.8", [&] { evolution.scriptedShare = std::clamp(evolution.scriptedShare, 0.0f, 0.8f); });
    fix(senses.teamKnowledge < 0.0f || senses.teamKnowledge > 1.0f, "senses.team_knowledge 0..1", [&] { senses.teamKnowledge = std::clamp(senses.teamKnowledge, 0.0f, 1.0f); });
    fix(senses.knowledgeStart < 0.0f || senses.knowledgeStart > 1.0f, "senses.knowledge_start 0..1", [&] { senses.knowledgeStart = std::clamp(senses.knowledgeStart, 0.0f, 1.0f); });
    fix(senses.knowledgeFrom < 0, "senses.knowledge_from >= 0", [&] { senses.knowledgeFrom = 0; });
    fix(senses.knowledgeAnneal < 0, "senses.knowledge_anneal >= 0", [&] { senses.knowledgeAnneal = 0; });
    fix(world.decisionInterval < 1 || world.decisionInterval > 10, "world.decision_interval 1..10", [&] { world.decisionInterval = std::clamp(world.decisionInterval, 1, 10); });
    fix(evolution.racingMatches < 0, "evolution.racing_matches >= 0", [&] { evolution.racingMatches = 0; });
    fix(fitness.shapingStart < 0.0f || fitness.shapingEnd < 0.0f, "fitness.shaping_start/_end >= 0", [&] { fitness.shapingStart = std::max(0.0f, fitness.shapingStart); fitness.shapingEnd = std::max(0.0f, fitness.shapingEnd); });
    fix(fitness.shapingAnneal < 0, "fitness.shaping_anneal >= 0", [&] { fitness.shapingAnneal = 0; });
    fix(evolution.hallOfFameSize < 1, "evolution.hall_of_fame_size >= 1", [&] { evolution.hallOfFameSize = 1; });
    {
        auto& v = variation;
        fix(v.speed < 0 || v.speed > 0.9f, "variation.speed in [0,0.9]", [&] { v.speed = std::clamp(v.speed, 0.0f, 0.9f); });
        fix(v.turn < 0 || v.turn > 0.9f, "variation.turn in [0,0.9]", [&] { v.turn = std::clamp(v.turn, 0.0f, 0.9f); });
        fix(v.view < 0 || v.view > 0.9f, "variation.view in [0,0.9]", [&] { v.view = std::clamp(v.view, 0.0f, 0.9f); });
        fix(v.worldSize < 0 || v.worldSize > 0.5f, "variation.world_size in [0,0.5]", [&] { v.worldSize = std::clamp(v.worldSize, 0.0f, 0.5f); });
        fix(v.obstaclesExtra < 0, "variation.obstacles_extra >= 0", [&] { v.obstaclesExtra = 0; });
        fix(v.huntersMin < 0 || v.huntersMax < 0 || v.preyMin < 0 || v.preyMax < 0, "Teamgroessen in variation >= 0",
            [&] { v.huntersMin = std::max(0, v.huntersMin); v.huntersMax = std::max(0, v.huntersMax);
                  v.preyMin = std::max(0, v.preyMin); v.preyMax = std::max(0, v.preyMax); });
        fix(v.huntersMax > 8 || v.preyMax > 12, "Teamgroessen in variation zu gross (max 8 Jaeger / 12 Gejagte)",
            [&] { v.huntersMax = std::min(v.huntersMax, 8); v.preyMax = std::min(v.preyMax, 12); });
    }
    fix(benchmark.every < 0, "benchmark.every >= 0", [&] { benchmark.every = 0; });
    fix(benchmark.matches < 1, "benchmark.matches >= 1", [&] { benchmark.matches = 1; });
    fix(training.saveEvery < 1, "training.save_every >= 1", [&] { training.saveEvery = 1; });
    fix(training.replayEvery < 1, "training.replay_every >= 1", [&] { training.replayEvery = 1; });
    fix(training.maxReplays < 1, "training.max_replays >= 1", [&] { training.maxReplays = 1; });
    fix(training.duelMatches < 1, "training.duel_matches >= 1", [&] { training.duelMatches = 1; });
    fix(training.commTestEvery < 1, "training.comm_test_every >= 1", [&] { training.commTestEvery = 1; });
    fix(senses.mapGrid < 0 || senses.mapGrid > 15, "senses.map_grid 0..15", [&] { senses.mapGrid = std::clamp(senses.mapGrid, 0, 15); });
    fix(league.population < 4, "league.population >= 4", [&] { league.population = 4; });
    fix(league.matches < 1, "league.matches >= 1", [&] { league.matches = 1; });
    fix(league.share < 0.0f || league.share > 0.9f, "league.share 0..0.9", [&] { league.share = std::clamp(league.share, 0.0f, 0.9f); });
    fix(league.checkEvery < 1, "league.check_every >= 1", [&] { league.checkEvery = 1; });
    fix(league.resetEvery < 10, "league.reset_every >= 10", [&] { league.resetEvery = 10; });
    fix(senses.mapRange < 20.0f, "senses.map_range >= 20", [&] { senses.mapRange = 20.0f; });
}

} // namespace hp
