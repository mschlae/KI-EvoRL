// Jaeger & Gejagte - Simulation mit neuronalen Netzen (Neuroevolution)
#include "app/Commands.h"

#include <cstdlib>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// Windows 11 drosselt Programme, deren Fenster im Hintergrund liegt ("Power Throttling" /
// Effizienzmodus): sie laufen dann langsam oder nur auf Effizienzkernen. Fuer ein Training,
// das stundenlang im Hintergrund rechnet, schalten wir das fuer diesen Prozess aus.
static void disableWindowsThrottling() {
    struct PowerThrottlingState { ULONG Version; ULONG ControlMask; ULONG StateMask; };
    PowerThrottlingState st{1 /*Version*/, 0x1 /*EXECUTION_SPEED*/, 0 /*aus*/};
    using SetInfoFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto fn = k32 ? reinterpret_cast<SetInfoFn>(reinterpret_cast<void*>(GetProcAddress(k32, "SetProcessInformation"))) : nullptr;
    const bool ok = fn && fn(GetCurrentProcess(), 4 /*ProcessPowerThrottling*/, &st, sizeof(st));
    if (!ok) std::cout << "Hinweis: Windows-Energiedrosselung konnte nicht abgeschaltet werden.\n";
}
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    std::system("chcp 65001 > nul");   // UTF-8 in der Konsole
    disableWindowsThrottling();
    if (IsDebuggerPresent())   // Debugger (F5) macht auch Release-Builds ca. 10-20x langsamer (Debug-Heap)
        std::cerr << "\n*** ACHTUNG: Ein Debugger ist angehaengt (Start mit F5)! Das Training laeuft dadurch ca. 10-20x langsamer. ***\n"
                     "    Besser: Strg+F5 (Menue 'Debuggen' -> 'Starten ohne Debugging'). Normal sind ca. 100.000 Schritte/s je Thread.\n\n";
#endif
    hp::CliOptions o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](std::string& out) {
            if (i + 1 >= argc) { std::cerr << "Wert fehlt nach " << a << "\n"; std::exit(1); }
            out = argv[++i];
        };
        auto nextInt = [&](int& out) {
            std::string v;
            next(v);
            try { out = std::stoi(v); } catch (...) { std::cerr << "Zahl erwartet nach " << a << "\n"; std::exit(1); }
        };
        if (a == "-h" || a == "--help" || a == "help") { hp::printUsage(); return 0; }
        else if (a == "--root") next(o.root);
        else if (a == "--config") next(o.configPath);
        else if (a == "--hunter") next(o.hunter);
        else if (a == "--prey") next(o.prey);
        else if (a == "--run") next(o.run);
        else if (a == "--from") next(o.from);
        else if (a == "--mute") next(o.mute);
        else if (a == "--generations" || a == "-g") nextInt(o.generations);
        else if (a == "--rounds") nextInt(o.rounds);
        else if (a == "--every") nextInt(o.every);
        else if (a == "--threads") nextInt(o.threads);
        else if (a == "--resume") o.resume = true;
        else if (a == "--no-dashboard") o.noDashboard = true;
        else if (a == "--vary") o.vary = true;
        else if (a == "--detail") o.detail = true;
        else if (a == "--knowledge") {
            std::string v;
            next(v);
            try { o.knowledge = std::stof(v); } catch (...) { std::cerr << "Zahl (0..1) erwartet nach --knowledge\n"; return 1; }
        }
        else if (a == "--seed") {
            std::string v;
            next(v);
            try { o.seed = std::stoull(v); o.hasSeed = true; } catch (...) { std::cerr << "Zahl erwartet nach --seed\n"; return 1; }
        } else if (!a.empty() && a[0] != '-' && o.command.empty()) o.command = a;
        else { std::cerr << "Unbekannte Option: " << a << "\n"; hp::printUsage(); return 1; }
    }
#ifndef NDEBUG
    // Ohne Optimierung (Debug) rechnet das Training etwa 10-30x langsamer - Rechner ausgelastet, aber kaum Fortschritt.
    std::cerr << "\n*** ACHTUNG: Dies ist ein DEBUG-Build und rechnet 10-30x langsamer! ***\n"
                 "    In Visual Studio oben die Konfiguration 'x64 Release (fuer Training empfohlen)' waehlen\n"
                 "    und neu starten. Normal sind etwa 100.000 Schritte/s je Thread (Zeile 'Zeit ...' im Training).\n\n";
#endif
    if (o.command.empty() || o.command == "menu") return hp::runInteractiveMenu(o);
    return hp::runCommand(o);
}
