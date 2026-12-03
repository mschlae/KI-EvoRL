#include "io/WebExport.h"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>

namespace hp {

namespace fs = std::filesystem;

namespace {

class Json {
public:
    std::string s;
    void raw(const char* t) { s += t; }
    void raw(const std::string& t) { s += t; }
    void num(double v, const char* fmt = "%.4g") {
        if (!std::isfinite(v)) v = 0.0;
        char buf[48];
        std::snprintf(buf, sizeof(buf), fmt, v);
        s += buf;
    }
    void integer(long long v) { s += std::to_string(v); }
    void str(const std::string& v) {
        s += '"';
        for (char c : v) {
            if (c == '"' || c == '\\') { s += '\\'; s += c; }
            else if (c == '\n') s += "\\n";
            else if (static_cast<unsigned char>(c) < 0x20) s += ' ';
            else s += c;
        }
        s += '"';
    }
    void key(const char* k) { str(k); s += ':'; }
    template <class F>
    void array(const std::vector<GenerationStats>& h, F get, const char* fmt = "%.4g") {
        s += '[';
        for (size_t i = 0; i < h.size(); ++i) {
            if (i) s += ',';
            num(get(h[i]), fmt);
        }
        s += ']';
    }
    void intArray(const std::vector<int>& v) {
        s += '[';
        for (size_t i = 0; i < v.size(); ++i) { if (i) s += ','; integer(v[i]); }
        s += ']';
    }
};

std::string nowString() {
    std::time_t t = std::time(nullptr);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", std::localtime(&t));
    return buf;
}

void writeReplay(Json& j, const Replay& r) {
    j.raw("{");
    j.key("gen"); j.integer(r.generation); j.raw(",");
    j.key("title"); j.str(r.title); j.raw(",");
    j.key("w"); j.num(r.width); j.raw(",");
    j.key("h"); j.num(r.height); j.raw(",");
    j.key("goal"); j.raw("["); j.num(r.goal.x, "%.1f"); j.raw(","); j.num(r.goal.y, "%.1f"); j.raw(","); j.num(r.goalRadius); j.raw("],");
    j.key("obstacles"); j.raw("[");
    for (size_t i = 0; i < r.obstacles.size(); ++i) {
        if (i) j.raw(",");
        const auto& o = r.obstacles[i];
        j.raw("["); j.num(o.min.x, "%.1f"); j.raw(","); j.num(o.min.y, "%.1f"); j.raw(",");
        j.num(o.max.x, "%.1f"); j.raw(","); j.num(o.max.y, "%.1f"); j.raw("]");
    }
    j.raw("],");
    j.key("hunters"); j.integer(r.hunters); j.raw(",");
    j.key("prey"); j.integer(r.prey); j.raw(",");
    j.key("rH"); j.num(r.hunterRadius); j.raw(",");
    j.key("rP"); j.num(r.preyRadius); j.raw(",");
    j.key("fovH"); j.num(r.hunterFov); j.raw(",");
    j.key("fovP"); j.num(r.preyFov); j.raw(",");
    j.key("dt"); j.num(r.frameDt, "%.5f"); j.raw(",");
    j.key("stride"); j.integer(Replay::kStride); j.raw(",");
    j.key("outcome"); j.str(outcomeKey(r.outcome)); j.raw(",");
    j.key("outcomeText"); j.str(outcomeName(r.outcome)); j.raw(",");
    j.key("duration"); j.num(r.duration, "%.2f"); j.raw(",");
    j.key("caught"); j.integer(r.preyCaught); j.raw(",");
    j.key("rescued"); j.integer(r.preyRescued); j.raw(",");
    j.key("threshold"); j.integer(r.winThreshold); j.raw(",");
    j.key("goalFound"); j.num(r.preyGoalFoundTime, "%.2f"); j.raw(",");
    j.key("frames"); j.raw("[");
    for (size_t i = 0; i < r.frames.size(); ++i) {
        if (i) j.raw(",");
        const int field = static_cast<int>(i % Replay::kStride);
        if (field == 2) j.num(r.frames[i], "%.2f");
        else if (field == 3) j.integer(static_cast<long long>(std::lround(r.frames[i])));
        else if (field == 4) j.integer(r.frames[i] > 0.5f ? 1 : 0);
        else j.num(r.frames[i], "%.1f");
    }
    j.raw("]}");
}

bool writeAtomic(const fs::path& file, const std::string& content) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path tmp = file.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << content;
        if (!out) return false;
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(file, ec);
        fs::rename(tmp, file, ec);
    }
    return !ec;
}

} // namespace

bool writeTrainingJs(const fs::path& file, const Config& cfg, const ExportInfo& info,
                     const std::vector<GenerationStats>& h, const std::deque<Replay>& replays) {
    Json j;
    j.raw("// Automatisch erzeugt vom Training - nicht von Hand bearbeiten.\n");
    j.raw("window.TRAINING_DATA = {");
    j.key("updated"); j.str(nowString()); j.raw(",");
    j.key("running"); j.raw(info.running ? "true" : "false"); j.raw(",");
    j.key("generation"); j.integer(h.empty() ? 0 : h.back().generation); j.raw(",");
    j.key("run"); j.str(info.runName); j.raw(",");
    j.key("from"); j.str(info.from); j.raw(",");
    j.key("config"); j.raw("{");
    j.key("hunters"); j.integer(cfg.hunter.count); j.raw(",");
    j.key("prey"); j.integer(cfg.prey.count); j.raw(",");
    j.key("population"); j.integer(cfg.evolution.populationSize); j.raw(",");
    j.key("matches"); j.integer(cfg.evolution.matchesPerGenome); j.raw(",");
    j.key("duelMatches"); j.integer(cfg.training.duelMatches); j.raw(",");
    j.key("timeLimit"); j.num(cfg.world.timeLimit); j.raw(",");
    j.key("threads"); j.integer(info.threads); j.raw(",");
    j.key("sharedSlots"); j.integer(info.sharedSlots); j.raw(",");
    j.key("privateSlots"); j.integer(info.privateSlots); j.raw(",");
    j.key("outboxSlots"); j.integer(info.outboxSlots); j.raw(",");
    j.key("extras"); j.str(info.extras); j.raw(",");
    j.key("league"); j.raw(info.league ? "true" : "false"); j.raw(",");
    j.key("leagueMargin"); j.num(cfg.league.margin); j.raw(",");
    j.key("fairStart"); j.raw(cfg.world.fairStart ? "true" : "false"); j.raw(",");
    j.key("winThreshold"); j.integer(cfg.world.preyWinThreshold); j.raw(","); 
    j.key("topologyHunter"); j.intArray(info.topologyHunter); j.raw(",");
    j.key("topologyPrey"); j.intArray(info.topologyPrey);
    j.raw("},");
    j.key("history"); j.raw("{");
    j.key("g"); j.array(h, [](const GenerationStats& s) { return s.generation; }, "%.0f"); j.raw(",");
    j.key("hBest"); j.array(h, [](const GenerationStats& s) { return s.hunterBest; }, "%.1f"); j.raw(",");
    j.key("hAvg"); j.array(h, [](const GenerationStats& s) { return s.hunterAvg; }, "%.1f"); j.raw(",");
    j.key("pBest"); j.array(h, [](const GenerationStats& s) { return s.preyBest; }, "%.1f"); j.raw(",");
    j.key("pAvg"); j.array(h, [](const GenerationStats& s) { return s.preyAvg; }, "%.1f"); j.raw(",");
    j.key("trainH"); j.array(h, [](const GenerationStats& s) { return s.trainHunterWinRate; }, "%.4f"); j.raw(",");
    j.key("duelH"); j.array(h, [](const GenerationStats& s) { return s.duelHunterWinRate; }, "%.4f"); j.raw(",");
    j.key("dur"); j.array(h, [](const GenerationStats& s) { return s.duelAvgDuration; }, "%.2f"); j.raw(",");
    j.key("caught"); j.array(h, [](const GenerationStats& s) { return s.duelCaughtRate; }, "%.4f"); j.raw(",");
    j.key("goalFound"); j.array(h, [](const GenerationStats& s) { return s.duelGoalFoundRate; }, "%.4f"); j.raw(",");
    j.key("rescued"); j.array(h, [](const GenerationStats& s) { return s.duelRescuedRate; }, "%.4f"); j.raw(",");
    j.key("commTested"); j.array(h, [](const GenerationStats& s) { return s.commTested; }, "%.0f"); j.raw(",");
    j.key("commH"); j.array(h, [](const GenerationStats& s) { return s.commBenefitHunter; }, "%.4f"); j.raw(",");
    j.key("commP"); j.array(h, [](const GenerationStats& s) { return s.commBenefitPrey; }, "%.4f"); j.raw(",");
    j.key("lgT"); j.array(h, [](const GenerationStats& s) { return s.leagueTested; }, "%.0f"); j.raw(",");
    j.key("lgH"); j.array(h, [](const GenerationStats& s) { return s.exploitAdvH; }, "%.4f"); j.raw(",");
    j.key("lgP"); j.array(h, [](const GenerationStats& s) { return s.exploitAdvP; }, "%.4f"); j.raw(",");
    j.key("lgFH"); j.array(h, [](const GenerationStats& s) { return s.exploitFoundH; }, "%.0f"); j.raw(",");
    j.key("lgFP"); j.array(h, [](const GenerationStats& s) { return s.exploitFoundP; }, "%.0f"); j.raw(",");
    j.key("sec"); j.array(h, [](const GenerationStats& s) { return s.seconds; }, "%.2f");
    j.raw("},");
    j.key("replays"); j.raw("[");
    for (size_t i = 0; i < replays.size(); ++i) {
        if (i) j.raw(",");
        writeReplay(j, replays[i]);
    }
    j.raw("]};\n");
    return writeAtomic(file, j.s);
}

bool writeCustomReplayJs(const fs::path& file, const Replay& replay) {
    Json j;
    j.raw("// Erzeugt mit 'HunterPrey replay' - wird vom Dashboard zusaetzlich angezeigt.\n");
    j.raw("window.CUSTOM_REPLAYS = [");
    writeReplay(j, replay);
    j.raw("];\n");
    return writeAtomic(file, j.s);
}

} // namespace hp
