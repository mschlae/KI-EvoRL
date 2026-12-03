# Jäger & Gejagte – Neuroevolution in C++

Eine kleine 2D-Simulationswelt mit zwei Arten von Kreaturen, die beide von neuronalen Netzen gesteuert werden:

- **Jäger** (rot) müssen die Gejagten fressen.
- **Gejagte** (grün) müssen einen **Zielpunkt** auf der Karte berühren.

**Spielregeln**
- Das Ziel ist eine **Rettungszone**: Ein Gejagter, der sie erreicht, ist gerettet und verlässt das Spielfeld.
- Sind **2 von 4** Gejagten gerettet (`prey_win_threshold`) → **Gejagte gewinnen**.
- Ist kein Gejagter mehr auf dem Feld und es wurden zu wenige gerettet → **Jäger gewinnen**.
- Zeitlimit (Standard 45 s) abgelaufen → **Jäger gewinnen**.
- `prey_win_threshold = 1` entspricht exakt der alten Regel („einer reicht“).

Die Software hat zwei Teile:
1. **Training** (ohne Grafik, auf alle CPU-Kerne verteilt). Den Lernfortschritt zeigt live ein **Dashboard im Browser**.
2. **Simulation** in einem Fenster (raylib). Dort zeigen die trainierten Gehirne, was sie gelernt haben.

---

## 1. Bauen mit Visual Studio 2022 (Windows 11)

Voraussetzungen:
- Visual Studio 2022 mit dem Workload **„Desktopentwicklung mit C++“**. Darin sind CMake und Ninja schon enthalten.
- Internet beim ersten Konfigurieren: raylib wird automatisch als ZIP von GitHub geladen (Git ist nicht nötig).
- Funktioniert auch mit Visual Studio 2026 (CMake 4.x).

Schritte:
1. Visual Studio starten → **„Lokalen Ordner öffnen“** → diesen Projektordner wählen.
2. Visual Studio erkennt `CMakeLists.txt` und `CMakePresets.json` automatisch.
3. Oben in der Symbolleiste die Konfiguration **„x64 Release (für Training empfohlen)“** wählen.
   Debug ist beim Training etwa 10–30× langsamer.
4. Als Startelement **HunterPrey.exe** wählen und **Strg+F5** drücken (*Starten ohne Debugging*).
   **Nicht F5:** Mit angehängtem Debugger läuft das Training auch im Release-Modus etwa 10–20× langsamer (Windows nutzt dann den langsamen Debug-Heap). Normal sind rund 100.000 Schritte/s je Thread, die Zeile „Zeit …“ im Training zeigt den Wert.
5. Es öffnet sich ein Konsolenmenü:

```
  1) Neues Training starten
  2) Weiterbildung: neues Training mit den Gehirnen eines bestehenden Laufs
  3) Training fortsetzen
  4) Simulation ansehen (Fenster)
  5) Turnier: Läufe gegeneinander antreten lassen
  6) Wiederholung fürs Browser-Dashboard erzeugen
  7) Dashboard im Browser öffnen
  8) Benchmark: absolute Stärke eines Laufs berechnen (rückwirkend)
  9) Balance-Test: ist die Welt für eine Seite von Haus aus im Vorteil?
  10) Leiter: Snapshots eines Laufs gegeneinander (Fortschritt oder Kreislauf?)
  0) Beenden
```

**Ohne Internet oder raylib:** Nimm die Konfiguration **„x64 Release ohne Simulationsfenster“**. Training und Dashboard funktionieren dann trotzdem. Alternativ installierst du raylib über vcpkg (`vcpkg install raylib:x64-windows`); CMake findet es dann von selbst.

**Kommandozeile** (Developer PowerShell):

```powershell
cmake --preset x64-release
cmake --build out/build/x64-release
.\out\build\x64-release\HunterPrey.exe
```

---

## 2. Trainingsläufe, alte Gehirne und Vergleiche

Jeder Trainingslauf bekommt einen **eigenen Ordner** `brains/<lauf>/`. Den Namen kannst du im Menü eingeben, ohne Eingabe gilt automatisch `lauf_Datum_Uhrzeit`. Darin liegen die Gehirne, der Checkpoint und eine Kopie der verwendeten `config_used.ini`. Ein Lauf wird nie überschrieben.

**Gehirne aus der ersten Programmversion** (direkt in `brains/`, ohne Teamspeicher) bleiben voll nutzbar. Das Programm erkennt das alte Format und gibt ihnen genau die Eingaben, die sie kennen. So kannst du alt gegen neu antreten lassen:

```powershell
# neue Jäger (mit Teamspeicher) gegen alte Gejagte (ohne)
HunterPrey.exe tournament --hunter lauf_xyz/hunter_best.brain --prey prey_gen00450.brain --rounds 500 --seed 1
# alte Jäger gegen neue Gejagte
HunterPrey.exe tournament --hunter hunter_gen00450.brain --prey lauf_xyz/prey_best.brain --rounds 500 --seed 1
```

Im Simulationsfenster blätterst du mit Q/E bzw. A/D durch **alle** Gehirne, alte und neue gemischt. Die Seitenleiste zeigt, welches Format ein Gehirn hat.

**Fairer Vergleich mit/ohne Teamspeicher:** Die alten Gehirne wurden mit der alten Regel trainiert. Wenn du nur die Wirkung des Teamspeichers messen willst, trainiere zwei Läufe mit den gleichen neuen Regeln: einen mit `shared_memory = 4` und einen mit `shared_memory = 0`. Dann lässt du die beiden gegeneinander antreten.

Ein Checkpoint aus der alten Version (`brains/checkpoint.bin`) kann nicht fortgesetzt werden, weil sich die Netzgröße geändert hat. Die alten Gehirne selbst funktionieren aber weiter.

### Weiterbildung: mit den Gehirnen eines bestehenden Laufs starten

```powershell
HunterPrey.exe train --from Gen1 --run Gen1_mit_Speicher
```
Oder im Menü über Punkt 2 (Weiterbildung). Die neuesten Gehirne des Laufs (die letzten 10 Snapshots und der Champion) werden **verlustfrei** ins aktuelle Format übertragen:
- Gelernte Gewichte bleiben erhalten.
- Neue Eingänge starten mit Gewicht 0.
- Neue Speicher-Ventile starten geschlossen.

Ein übertragenes Gehirn spielt darum anfangs exakt wie das Original. Das ist getestet: 200 von 200 Spielen identisch. Nutzt der Ursprungslauf bereits einen Teamspeicher, übernimmt der neue Lauf dessen Schreibregel, damit sich nichts verändert.

### Abhör-Test: Nutzen die Teams ihre Kommunikation?

```powershell
HunterPrey.exe tournament --hunter Gen4/hunter_best.brain --prey Gen4/prey_best.brain --rounds 500 --seed 1
HunterPrey.exe tournament --hunter Gen4/hunter_best.brain --prey Gen4/prey_best.brain --rounds 500 --seed 1 --mute prey
HunterPrey.exe tournament --hunter Gen4/hunter_best.brain --prey Gen4/prey_best.brain --rounds 500 --seed 1 --mute hunter
```

`--mute` schaltet für ein Team das Teamsignal und den Teamspeicher stumm, sie liefern dann immer 0. Bricht ein Team stumm deutlich ein, verlässt es sich auf seine Kommunikation. Im Training läuft dieser Test automatisch für die Champions, siehe die Kurve „Nutzen der Kommunikation“ im Dashboard. Seit v8 läuft er nur jede 5. Generation (`comm_test_every`), das spart rund 7 % Zeit. Im Simulationsfenster schaltet die Taste **K** stumm.

Ein Vorbehalt: Stummschalten bedeutet „plötzlich immer 0“. Ein Einbruch zeigt also sicher, dass ein Team diese Eingänge *verwendet*. Ein Teil des Einbruchs kann aber auch Verwirrung durch ungewohnte Werte sein und nicht nur fehlende Information.

### Absolute Stärke: Benchmark gegen feste Prüfungs-Gegner

Bei Ko-Evolution werden beide Seiten gleichzeitig besser. Die Siegquote bleibt dann um 50 %, und echter Fortschritt ist unsichtbar. Darum spielt der Champion regelmäßig gegen eine **feste Gruppe von Prüfungs-Gegnern**, die sich nie ändert. Steigt seine Siegquote dort, ist er wirklich besser geworden.

- Die Gegner stehen in `config.ini` unter `[benchmark]` (Standard: je 4 Gehirne aus Gen1, Gen4 und Gen5).
- Beim ersten Gebrauch werden sie nach `brains/benchmark/` kopiert und danach **nie mehr verändert**.
- Im Training läuft der Test alle 25 Generationen (`every`) mit je 100 Spielen pro Gegner, das kostet etwa 2 % Rechenzeit.
- Ergebnisse stehen pro Lauf in `brains/<lauf>/benchmark.csv` und im Dashboard („Absolute Stärke“). Dort sind **alle Läufe auf derselben Skala** zu sehen.

Für bestehende Läufe rückwirkend (nutzt die gespeicherten Snapshots):
```powershell
HunterPrey.exe benchmark --run Gen5            # Snapshots alle 50 Generationen
HunterPrey.exe benchmark --run Gen4 --every 100
HunterPrey.exe benchmark --run all             # alle Läufe
```
Bereits berechnete Generationen werden übersprungen. Ändert man die Gegnerliste, beginnt eine neue Messreihe, und die alte Datei wird als `benchmark_alt1.csv` aufgehoben.

Ein Hinweis: Ein Lauf, der selbst Prüfungs-Gegner stellt (z. B. Gen4), hat gegen seine eigenen Gehirne einen kleinen Heimvorteil. Die stärkste Aussagekraft hat der Benchmark für neue Läufe.

### Neu in v9: fairer Start, Zusatz-Eingaben, Ausbeuter-Liga

**Fairer Start (`[world] fair_start`):**
- **Das Problem vorher:** Die Jäger konnten irgendwo auf der Karte starten. In 29 % der Runden stand ein Jäger weiter von der Rettungszone entfernt als die Gejagten und konnte sie praktisch nicht mehr bewachen. In 31 % stand einer fast direkt auf der Zone.
- **Die neue Regel:** Jeder Jäger startet zwischen 0,5× und 1,0× der Zieldistanz der Gejagten.
- **Wirkung:** Die Balance verschiebt sich dadurch um etwa 5 Punkte zu den Jägern. Das Training gleicht das aus.
- **Für den Benchmark:** Er spielt auf den neu erzeugten, fairen Karten. Werte vor und nach der Umstellung sind deshalb nicht direkt vergleichbar. Mit `benchmark --run <lauf>` rechnest du alte Läufe unter den neuen Regeln nach (vorher deren `benchmark.csv` umbenennen).

**Zusatz-Eingaben (`[senses]`, nur für neue Läufe bzw. Weiterbildung):**

| Eingabe | Anzahl | Wozu |
|---|---|---|
| `role_input` | 1 | Eigene Nummer im Team. Damit ist feste Arbeitsteilung möglich, z. B. ein Treiber und ein Abfänger. |
| `enemy_velocity` | 2 × 2 | Beobachtete Bewegung der zwei nächsten bekannten Gegner, gemessen aus zwei aufeinanderfolgenden Sichtungen. Sie **bleibt nach Sichtverlust erhalten**: „er ist hinter dem Block nach links gelaufen“. |
| `map_grid` | 5 × 5 | Kartenraster um die Kreatur, gedreht in Blickrichtung: Anteil Hindernis bzw. Kartenrand je 60×60-Feld. Die KI weiß jetzt auch, was hinter ihr liegt und wo Verstecke sind. Das ist fair, ein Mensch sieht die Karte auch. |

Das Netz wächst dadurch von 77 auf 107 Eingänge.

Am besten nutzt du die Eingaben per Weiterbildung, zum Beispiel `train --run Gen9 --from Gen6`:
- Die alten Gehirne werden verlustfrei erweitert, getestet mit 200 von 200 identischen Spielen.
- Danach lernen sie, die neuen Eingänge zu nutzen.
- Ein *fortgesetzter* Lauf (`--resume`) behält dagegen sein altes Format.

Im Simulationsfenster zeigt die Seitenleiste das Kartenraster der ausgewählten Kreatur. Pfeile an den Teamwissen-Markierungen zeigen die beobachtete Gegnerbewegung.

**Ausbeuter-Liga (`[league]`):** Menschen gewinnen, indem sie eine Gewohnheit der KI finden und immer wieder ausnutzen. Die Liga automatisiert genau das:
- **Die Ausbeuter:** Je Seite gibt es eine kleine Nebenpopulation (20 Gehirne). Sie startet als Kopie des eigenen Champions und spielt **nur** gegen den aktuellen Champion der Gegenseite. Dabei lernt sie, dessen Schwächen zu finden.
- **Druck auf die Hauptpopulation:** 20 % ihrer Trainingsspiele (`share`) laufen gegen den besten Ausbeuter.
- **Prüfung:** Alle 5 Generationen spielt der beste Ausbeuter auf den Duell-Karten. Ist er dort um mehr als 15 Punkte (`margin`) besser als der eigene Champion gegen denselben Gegner, gilt das als gefundene Schwäche. Er kommt dann **dauerhaft in die Hall of Fame**, wird als `hunter_exploit_genXXXXX.brain` bzw. `prey_exploit_…` gespeichert, und die Suche beginnt neu.
- **Neustart:** Nach 150 Generationen ohne Fund wird ebenfalls neu begonnen.
- **Anzeige:** Konsole und Dashboard zeigen den Vorsprung der Ausbeuter. Sinkende Kurven bedeuten, dass die Champions schwerer auszunutzen sind.
- **Selbst anschauen:** Im Simulationsfenster lassen sich die Ausbeuter mit Q/E bzw. A/D auswählen. So siehst du, welche Lücke sie gefunden haben.

**Rechenzeit:** Alles zusammen kostet etwa 50 % mehr Zeit pro Generation. Davon entfallen ~30 % auf das größere Netz und ~15 % auf die Liga. Jede Funktion lässt sich einzeln abschalten.

**Weniger Glück bei der Auswahl:** `matches_per_genome` (Standard 5) bestimmt, wie viele Spiele ein Gehirn pro Generation bekommt. Mit 5 Spielen gewinnt oft der Glückspilz statt des besseren Gehirns. Ein Versuch mit 8–10 lohnt sich, ist aber entsprechend langsamer.

### Neu in v10: Balance-Test, weniger Rauschen, Rückkopplung, Neuronen-Crossover, ausgeblendete Hilfsbelohnungen, Wissen nur per Kommunikation

Alle Neuerungen sind in `config.ini` einzeln abschaltbar. Mit den Werten unten ist das Training **bit-genau wie in v9**. Das ist getestet: gleiche Gehirne nach gleichem Seed. Ältere Gehirne und Checkpoints bleiben gültig. Ein v9-Checkpoint lässt sich in v10 fortsetzen und behält sein altes Format.

| Neu | Schalter in `config.ini` | Wie es v9 verhält |
|---|---|---|
| Rückkopplung | `[network] recurrent = false` | kein neues Gedächtnis |
| Neuronen-Crossover | `[evolution] neuron_crossover = false`, `crossover_rate = 0.6` | altes Uniform-Crossover |
| Nachspielen der Besten | `racing_top = 0`, `racing_matches = 0` | aus |
| Regel-Gegner als Anker | `scripted_share = 0` | aus |
| Hilfsbelohnungen ausblenden | `shaping_start = 1`, `shaping_end = 1`, `shaping_anneal = 0` | konstant |
| Wissen nur per Kommunikation | `[senses] team_knowledge = 1`, `knowledge_anneal = 0` | Sichtungen werden gratis geteilt |

**1. Balance-Test (`HunterPrey balance`, Menü 9):**
- **Zweck:** Er beantwortet die Frage "Ist die Welt unfair, oder lernt eine Seite nur schneller?".
- **Ablauf:** Zwei einfache Regel-Teams ohne Lernen spielen gegeneinander. Die Regel-Jäger laufen zur bekannten Beute, sonst bewachen sie die Zone. Die Regel-Gejagten laufen direkt zur Zone und kennen sie von Anfang an. Beide weichen Hindernissen aus.
- **Weitere Paarungen:** Regel-Team gegen die neuesten gelernten Gehirne, gelernt gegen gelernt. Mit `--hunter` und `--prey` wählst du Gehirne aus.
- **Messwert:** Gewinnen schon die Regel-Gejagten fast immer (oder fast nie), ist die Welt einseitig. Dann helfen `goal_radius`, `prey_win_threshold` oder Tempo und Sichtfeld.
- **Ergebnis mit den Standardwerten:** Regel-Jäger gegen Regel-Gejagte gewinnen die Jäger in rund 55 % der Spiele. Die Welt ist also ausgewogen, und ein einseitiges Duell zu Trainingsbeginn kommt vom Lernen.

**Regel-Gegner als Anker (`scripted_share`):** 12 % der Trainingsspiele laufen gegen diese Regel-Teams.
- Die schwächere Seite bekommt so früh ein Lernsignal, auch wenn die Gegenseite schon davongezogen ist.
- Wer gegen die einfache Regel verliert, hat etwas verlernt. Das fällt im Training sofort auf.

**2. Hilfsbelohnungen ausblenden (`[fitness] shaping_*`):**
- **Betroffene Terme:** `prey_survive`, `prey_progress`, `prey_time`, `hunter_defend`, `hunter_chase`.
- **Vorher:** Sie lenken die Evolution am Anfang, können sie aber auf Zwischenziele festnageln, etwa "nur in der Nähe der Beute kreisen".
- **Jetzt:** Sie werden mit einem Faktor multipliziert, der in `shaping_anneal` Generationen von `shaping_start` auf `shaping_end` sinkt (Standard 1,0 auf 0,3 in 300 Generationen).
- **Immer voll:** Sieg, Geschwindigkeitsbonus, gefressene Beute und Rettungen (`win`, `speed_bonus`, `hunter_catch`, `prey_rescue`).
- **Wirkung auf die Kurven:** Die Fitness-Werte im Dashboard sinken dadurch über die Zeit, ohne dass die Gehirne schlechter werden. Vergleiche über Läufe hinweg laufen über Siegquote und Benchmark.

**3. Weniger Auswahl-Rauschen (`racing_top`, `racing_matches`):**
- **Ablauf:** Nach den normalen Spielen spielen die besten 25 % jeder Population noch 6 weitere Spiele. Alle auf denselben Karten gegen dieselben Gegner. Ihre Fitness ist dann ein Mittel aus allen Spielen.
- **Wirkung:** Gerade im Spitzenfeld, wo Selektion und Champion-Wahl entschieden werden, zählt weniger der Glückspilz.
- **Kosten:** etwa +25 % Rechenzeit.

**4. Rückkopplung (`[network] recurrent`):**
- **Ablauf:** Die 24 Neuronen der ersten versteckten Schicht werden im nächsten Schritt als zusätzliche Eingänge wieder ins Netz gespeist (Elman-Netz). Das ist ein Kurzzeitgedächtnis ohne Ventile und Schwellen: "Wohin bin ich gerade abgebogen, was habe ich eben gesehen?" Die Speicherzellen mit Ventilen bleiben zusätzlich bestehen.
- **Bestehende Gehirne:** Sie lassen sich per Weiterbildung (`--from`) verlustfrei übertragen. Die neuen Eingänge starten mit Gewicht 0, sie spielen anfangs also genau wie vorher.
- **Kosten:** etwa +10 % Rechenzeit (131 statt 107 Eingänge).
- **Hinweis:** Die Rückkopplung ist privat und wird vom Abhör-Test nicht stummgeschaltet.

**5. Neuronen-Crossover (`neuron_crossover`):**
- **Vorher:** Das Uniform-Crossover mischte Einzelgewichte und riss damit auseinander, was ein Neuron als Ganzes gelernt hat.
- **Jetzt:** Bias und alle Eingangsgewichte eines Neurons kommen vom selben Elternteil.
- **Rate:** `crossover_rate` sinkt auf 0,4, weil Crossover zwischen verschieden spezialisierten Netzen ohnehin oft schadet.

**6. Wissen nur per Kommunikation (`[senses] team_knowledge`):**
- **Das Problem:** Bis v9 teilt das Team jede Sichtung gratis. Dann muss sich niemand etwas mitteilen, und die Kurve „Nutzen der Kommunikation“ bleibt um 0.
- **Die Funktion:** `team_knowledge` ist der Anteil der Spiele, in denen das Team gratis teilt (1 = immer wie bisher, 0 = nie). Ohne Gratis-Teilen kennt jede Kreatur nur, was sie selbst gesehen hat (Gegner, Ziel, deren Bewegung). Alles andere kann nur über Teamsignal, Teamspeicher oder Fach ankommen.
- **Sanfter Einstieg:** `knowledge_start` und `knowledge_anneal` blenden den Anteil im Training von z. B. 100 % auf 0 % aus. Ob ein Spiel gratis teilt, wird für jedes Spiel aus dem Seed gewürfelt, alle Genome einer Generation spielen darum unter denselben Bedingungen.
- **Beispiel für einen Lauf, in dem Kommunikation nötig wird:**
  ```ini
  [senses]
  team_knowledge = 0.0
  knowledge_start = 1.0
  knowledge_anneal = 300
  knowledge_from = 0
  ```
  Setzt du einen **bestehenden Lauf fort**, trage bei `knowledge_from` die aktuelle Generation ein. Sonst wäre der Anteil bei Generation 301+ sofort bei 0 %.
- **Wo welche Regel gilt:**
  - Training, Duell, Abhör-Test, Wiederholungen und Liga laufen mit dem Anteil der aktuellen Generation. Die Kurve zeigt also, was das Team gerade wirklich nutzt.
  - Benchmark, Turnier, Balance-Test und Simulationsfenster laufen mit `team_knowledge`, also dem Endwert. Der Benchmark ist darum für Läufe mit anderem Endwert nicht direkt vergleichbar. Alte Prüfgegner sind ohne Gratis-Wissen im Nachteil.
  - Mit `--knowledge 0..1` überschreibst du den Wert auf der Kommandozeile, z. B. `tournament ... --knowledge 1`, um Gehirne unter den alten Bedingungen spielen zu lassen.
- **Anzeige im Fenster:** Die Teamwissen-Markierungen (Taste M) zeigen weiterhin das Teamwissen, auch wenn die Gehirne es in einem Spiel ohne Gratis-Teilen nicht nutzen.
- **Erwartung:** Ein Kommunikationsprotokoll von null zu entwickeln ist schwer. Der Abhör-Test zeigt, ob die Kanäle benutzt werden, nicht, ob wirklich sinnvolle Information fließt. Mit den Standardwerten (`team_knowledge = 1`) verhält sich alles wie bis v9.

**Gesamtkosten:** etwa +50 % Rechenzeit pro Generation gegenüber v9 mit allen Funktionen an. Die einzelnen Schalter lassen sich getrennt vergleichen, zum Beispiel zwei Läufe mit gleichem Seed, einmal mit und einmal ohne `recurrent`, danach der Benchmark.

### Neu in v11: Ping-Kanal, Fixes für Champion-Nachprüfung und Hall of Fame, Leiter

Alle Neuerungen sind in `config.ini` einzeln abschaltbar. Die Code-Standardwerte verhalten sich **bit-genau wie v10**. Das ist getestet: 8 Generationen mit gleichem Seed ergeben dieselben Zahlen. Die mitgelieferte `config.ini` schaltet die Fixes und den Ping-Kanal für **neue** Läufe ein. Ein fortgesetzter Lauf behält sein Gehirn-Format aus dem Checkpoint, ein v10-Checkpoint lässt sich also weiter fortsetzen, ohne dass sich etwas ändert, solange `config.ini` die neuen Schalter nicht setzt. Die Fixes `recheck_feeds_selection`, `keep_champion` und `hall_of_fame_reservoir` wirken allerdings auch auf fortgesetzte Läufe.

| Neu | Schalter in `config.ini` | Wie es v10 verhält |
|---|---|---|
| Ping-Kanal | `[senses] ping = false` | nicht vorhanden |
| Nachprüfung verfälscht die Fitness nicht mehr | `[evolution] recheck_feeds_selection = true` | die Nachprüfung ersetzt die Fitness der Top 5 |
| Champion bleibt erhalten | `[evolution] keep_champion = false` | der Champion kann aus der Elite fallen |
| Hall of Fame als Stichprobe der ganzen Geschichte | `[evolution] hall_of_fame_reservoir = false` | Zufalls-Ersatz (vergisst schnell) |
| Frühabbruch | `[world] early_decision = false` | Spiel läuft bis zum Ende |
| Entscheidung nur alle N Schritte | `[world] decision_interval = 1` | jeder Schritt |
| Leiter | Befehl `ladder`, Menü 10 | – |

**1. Ping-Kanal (`[senses] ping`):**
- **Das Problem:** Alle Eingänge sind egozentrisch, es gibt weder absolute Position noch absolute Blickrichtung. Eine Nachricht wie „das Ziel liegt dort“ lässt sich über Signal, Teamspeicher oder Fach darum nicht übertragen, denn der Empfänger kennt weder Blickrichtung noch Bezugssystem des Senders. Übertragbar waren nur Statussignale wie „komm mit“. Das erklärt vermutlich, warum die Gejagten ihre Kanäle kaum nutzen, denn ihre wichtigste Information ist die Lage des Ziels. Das ist eine Hypothese, kein Beweis.
- **Die Funktion:** Jede Kreatur hat 4 zusätzliche Ausgänge: Ventil, x, y, Entfernung. Bei offenem Ventil markiert sie einen Weltpunkt. x und y geben die Richtung relativ zur eigenen Blickrichtung an, die Entfernung ist in Karten-Diagonalen kodiert. Das ist **dieselbe Kodierung wie bei den Eingängen „Gegner relativ“ und „Ziel relativ“**. Ein Gehirn kann einen bekannten Punkt also einfach durchreichen: Eingang → Ausgang.
- **Der Empfang:** Die anderen Teammitglieder bekommen den neuesten Ping **in ihren eigenen Koordinaten**: gültig?, Richtung (cos/sin), Distanz, wie frisch (verblasst nach `memory_duration`). Der Ping wird wie Signal und Fach erst nach allen Entscheidungen des Schritts sichtbar.
- **Getestet:** Ein handgebautes Gehirn pingt Punkte in verschiedene Richtungen. Geprüft wurden die Geometrie (4 Fälle) und dass der Empfänger Richtung, Entfernung und Alter in seinen eigenen Koordinaten sieht. Stummgeschaltet kommt nichts an, und bei geschlossenem Ventil wird nichts gepingt.
- **Neue Läufe:** Das Ping-Ventil startet geschlossen, es gibt also kein Zufalls-Pingen am Anfang. Bestehende Gehirne lassen sich per Weiterbildung (`--from`) übertragen. Die neuen Eingänge starten mit Gewicht 0.
- **Abhör-Test:** Der Ping wird vom Abhör-Test stummgeschaltet wie Signal, Teamspeicher und Fach.
- **Kosten:** 5 Eingänge, 4 Ausgänge mehr (etwa +3 % Rechenzeit).
- **Erwartung:** Ob die Teams den Kanal wirklich nutzen, wird sich zeigen. Der Kanal macht die Information übertragbar, er garantiert sie nicht.

**2. Champion-Nachprüfung (`recheck_feeds_selection = false`):**
- **Das Problem (gemessen):** Die 5 besten Kandidaten spielen 20 Zusatzspiele gegen die Top 5 der Gegenseite. Der Mix ist härter als der Trainingsmix. Bis v10 ersetzte dieses Ergebnis die Fitness der Kandidaten. In 45 Test-Generationen sank sie um durchschnittlich 11–18 %, nur die Top 5 waren betroffen. Dadurch rutschten sie in der Rangliste hinter Genome auf Platz 6–20, die nicht nachgeprüft wurden. In 9 % (Jäger) bzw. 18 % (Gejagte) der Generationen fiel der Champion sogar aus der Elite.
- **Jetzt:** Die Nachprüfung zählt nur noch für die Champion-Wahl, die Fitness für die Zucht bleibt unverändert.
- **Anzeige:** „Fit“ im Dashboard ist weiter das Mittel aus Bewertung und Nachprüfung (wie bisher).

**3. Champion bleibt erhalten (`keep_champion = true`):** Der gewählte Champion kommt immer unverändert in die nächste Generation, auch wenn er knapp außerhalb der Elite lag.

**4. Hall of Fame (`hall_of_fame_reservoir = true`):**
- **Das Problem (gerechnet):** Bis v10 ersetzt jeder neue Champion einen zufälligen Eintrag. Bei 40 Plätzen überlebt ein Eintrag im Mittel nur etwa 27 Generationen. Nach 100 Generationen sind 8 % übrig, nach 200 nur noch 0,6 %. Die Hall of Fame besteht dann praktisch nur aus den letzten rund 100 Generationen, und das Wettrüsten kann im Kreis laufen, ohne dass es auffällt.
- **Jetzt:** Reservoir-Sampling: Jeder bisherige Champion ist mit gleicher Wahrscheinlichkeit enthalten. Nach 1000 Generationen stammen im Mittel 80 % der Einträge aus den ersten 800 (vorher 0,7 %).
- **Fortsetzen:** Ein älterer Checkpoint kennt die Zahl der bisher angebotenen Champions nicht. Sie wird dann aus der Generationszahl geschätzt.

**5. Leiter (`HunterPrey ladder --run <lauf> [--every 50] [--rounds 200]`, Menü 10):**
- **Ablauf:** Alle Snapshots eines Laufs (höchstens 11, gleichmäßig ausgedünnt, plus der neueste Champion) treten in einer Kreuztabelle gegeneinander an, zusätzlich ein Regel-Team als Fixpunkt. Alle Paarungen spielen auf denselben Karten.
- **Lesen:** Die Tabelle zeigt die Siegquote der Jäger (Zeile = Jäger, Spalte = Gejagte). Am Rand steht die Stärke jedes Snapshots: das Mittel gegen alle Gegner-Snapshots. Steigt sie mit der Generation, ist es echter Fortschritt. Schlägt ein Snapshot nur die älteren und verliert gegen die neuen, läuft das Wettrüsten im Kreis.
- **Ergebnis:** Die Tabelle wird auch als `brains/<lauf>/ladder.csv` gespeichert. Das ersetzt die manuellen Turniere mit fehlenden Diagonalen.
- **Teamwissen:** Die Leiter nutzt `team_knowledge` aus `config.ini`, mit `--knowledge 0..1` überschreibbar.

**6. Frühabbruch (`[world] early_decision`):**
- **Ablauf:** Das Spiel endet, sobald die Gejagten nicht mehr gewinnen können (gerettet + noch auf dem Feld < Schwelle).
- **Sieger:** Er bleibt identisch. Das ist getestet: 600 Runden mit denselben Gehirnen und Karten ergeben exakt dieselbe Siegquote.
- **Wirkung:** Die Rundendauer sinkt in diesen Tests um 5–7 %. „Alle gefressen“ wird dann nie gezählt, die Fälle erscheinen unter „zu wenige gerettet“.
- **Training:** Die Fitness ändert sich leicht: Der Geschwindigkeitsbonus der Jäger fällt höher aus, und die Gejagten verlieren die Hilfsbelohnungen der aussichtslosen Restzeit. Darum ist der Schalter in der mitgelieferten `config.ini` aus.

**7. Entscheidung nur alle N Schritte (`[world] decision_interval`):**
- **Ablauf:** Das Netz rechnet nur in jedem N-ten Schritt, dazwischen bleiben Lenkung, Schub, Signal und Ping gehalten.
- **Wirkung:** Die Netz-Rechnung macht etwa 70 % der Zeit aus. Mit 2 war in meinem Test die Trainingsphase etwa 1,4× und die ganze Generation etwa 1,3× schneller (Schritte/s je Thread 160–190k statt ~120k).
- **Hinweis:** Das ändert das Verhalten und gilt nur für neue Läufe. Mit anderem Wert trainierte Gehirne laufen mit einem anderen Wert schlechter.

**8. Benchmark-Aufschlüsselung (`HunterPrey benchmark --detail --run <lauf> [--every 50]`):**
- **Wozu:** Die Benchmark-Kurve ist ein Mittel über alle Prüfungs-Gegner. Sie versteckt, ob ein Plateau an einem einzelnen starken Gegner hängt, am Rauschen oder an einer echten Grenze.
- **Ausgabe:** Pro Snapshot die Siegquote gegen jeden einzelnen Prüfungs-Gegner (J1.. für die Jäger, G1.. für die Gejagten) und das Mittel. Dann die 95-%-Schwankung des Mittels.
- **Karten-Analyse:** Pro Gegner, wie viele der Karten **kein** Snapshot je gewinnt („nie“), wie viele **jeder** gewinnt („immer“) und wie viele wechseln. Daraus folgt eine Obergrenze für das Mittel. Dazu kommt, wie die Spiele des letzten Snapshots verloren gehen.
- **Genauigkeit:** Die Mittelwerte stimmen exakt mit der normalen Benchmark-Kurve überein (gleiche Karten, gleiche Seeds). Es wird nichts in `benchmark.csv` geschrieben. Mit `matches = 300` in `[benchmark]` sinkt das Rauschen von ±4,7 auf ±2,7 Punkte, ohne dass die alten Werte unvergleichbar werden.

**Vergleichstipp:** Gen21 (v10) und ein v11-Lauf mit denselben Einstellungen unterscheiden sich nur durch diese Schalter. Für einen sauberen Vergleich mehrere Seeds laufen lassen und danach `ladder` und `tournament` mit `--knowledge 0` nutzen.

## 3. Typischer Ablauf

1. **Training starten** (Menü 1). Das Dashboard `web/dashboard.html` öffnet sich im Browser und aktualisiert sich alle 3 Sekunden.
2. In der Konsole erscheint pro Generation eine Zeile mit Fitness und Siegquoten.
3. **Strg+C** beendet das Training sauber nach der laufenden Generation. Checkpoint und Gehirne werden gespeichert.
4. **Simulation ansehen** (Menü 4). Mit **Q/E** und **A/D** wählst du Gehirne aus verschiedenen Generationen. So kannst du z. B. Jäger aus Generation 300 gegen Gejagte aus Generation 20 antreten lassen.
5. **Training fortsetzen** (Menü 3) macht dort weiter, wo du aufgehört hast.

Erste sichtbare Strategien entstehen nach etwa 20–50 Generationen. Wirklich interessantes Teamverhalten braucht eher einige hundert Generationen. Auf einem 8-Kern-PC dauert eine Generation etwa 2–3 Sekunden.

### Kommandozeile

```
HunterPrey train [--generations N] [--resume] [--threads N] [--no-dashboard]
HunterPrey simulate [--hunter brains/hunter_gen00100.brain] [--prey brains/prey_gen00020.brain]
HunterPrey tournament [--hunter ...] [--prey ...] [--rounds 500]
HunterPrey replay [--hunter ...] [--prey ...] [--seed 42]     # Wiederholung fürs Dashboard
HunterPrey balance [--rounds N] [--hunter ...] [--prey ...]     # Regel-Teams: ist die Welt fair?
HunterPrey ladder --run <lauf> [--every 50] [--rounds 200]      # Kreuztabelle aller Snapshots eines Laufs
HunterPrey benchmark --detail --run <lauf> [--every 50]        # Benchmark pro Gegner und Karte aufgeschlüsselt
HunterPrey speedtest                                           # Geschwindigkeit: 1 Thread gegen alle (findet Debug/Debugger/Akku-Bremsen)
HunterPrey dashboard
Allgemein: --root <projektordner>  --config <datei.ini>
```

Programmargumente in Visual Studio setzt du über Rechtsklick auf `CMakeLists.txt` → „Debug- und Starteinstellungen hinzufügen“ (`"args": ["train", "--generations", "200"]`).

---

## 4. Das Simulationsfenster

| Taste | Funktion |
|---|---|
| Leertaste | Pause |
| Pfeil rechts | einen Schritt weiter (in der Pause) |
| Pfeil hoch / runter | Tempo ×2 / ÷2 (bis 64×) |
| N | neue Runde (neue Karte) |
| Enter | automatisch nächste Runde an/aus |
| R | Sehstrahlen: aus / ausgewählte Kreatur / alle |
| V | Sichtfeld der ausgewählten Kreatur |
| M | Teamwissen anzeigen |
| Tab / Mausklick | Kreatur auswählen |
| Q / E | voriges / nächstes Jäger-Gehirn (alte und alle Läufe) |
| A / D | voriges / nächstes Gejagten-Gehirn |
| L | Gehirnliste neu einlesen (neueste wählen), z. B. während das Training läuft |
| H | Hilfe ein/aus |
| K | Abhör-Test: Kommunikation stumm (Jäger / Gejagte / beide / aus) |
| **P** | **Menschen-Modus:** ausgewählte Kreatur selbst steuern / wieder abgeben |
| **W / Pfeil hoch** | (im Menschen-Modus) laufen |
| **A / D bzw. Pfeil links / rechts** | (im Menschen-Modus) drehen |
| **F** | (im Menschen-Modus) Nebel: aus / Team-Sicht / nur eigene Augen |

### Menschen-Modus: selbst mitspielen

1. Wähle mit **Tab** oder einem Mausklick eine Kreatur aus, Jäger oder Gejagter.
2. Drücke **P**. Die Kreatur trägt jetzt die Markierung **„DU“** und gehorcht deinen Tasten:
   - **W** läuft vorwärts.
   - **A / D** drehen.
   - Die Pfeiltasten gehen auch.
3. Das Spiel läuft dann automatisch in Echtzeit (1×). Die Tempo-Tasten sind gesperrt.
4. Du hast dieselbe Höchstgeschwindigkeit und Wendigkeit wie die KI.
5. Deine Mitspieler und Gegner bleiben KI.

Mit **F** stellst du ein, was du sehen darfst:
- **Nebel aus:** Du siehst alles. Das ist bequem, aber ein Vorteil gegenüber der KI.
- **Team-Sicht:** Gegner erscheinen nur, wenn dein Team sie gerade sieht. Erinnerte Positionen erscheinen als „?“. Die Rettungszone erscheint erst, wenn dein Team sie entdeckt hat. Das ist genau das Wissen, das die KI auch hat, also der faire Vergleich.
- **Nur eigene Augen:** Gegner erscheinen nur, wenn deine Kreatur sie selbst sieht. Das ist schwerer als für die KI.

Du sendest kein Teamsignal und schreibst nicht in den Teamspeicher. Deine KI-Mitspieler bekommen von dir also nur das mit, was du siehst (Teamwissen).

Die Seitenleiste zählt deine Bilanz getrennt nach Rolle: Siege, gefressene Gejagte als Jäger und gerettete Runden als Gejagter. Die Kontrolle bleibt über neue Runden hinweg bei derselben Kreatur. **P** gibt sie an die KI zurück.

**Was du siehst:**
- **Linien von der Kreatur:** die Sehstrahlen. Sie enden am ersten Hindernis, am Rand oder an einer Kreatur.
- **Ring mit Linie:** Ein Teammitglied sieht diesen Gegner gerade.
- **Ring mit „?“:** Das Team erinnert sich an diese Position, sieht den Gegner aber nicht mehr.
- **Punkt in der Kreatur:** ihr Teamsignal (weiß = positiv, blau = negativ).
- **Ziel:** halbtransparent, solange die Gejagten es noch nicht entdeckt haben, danach gefüllt.

---

## 5. Wie es funktioniert

### Wahrnehmung (Eingaben des Netzes)

| Eingabe | Anzahl | Bedeutung |
|---|---|---|
| Sehstrahlen | 11 × 4 | Pro Strahl die Nähe zu Wand/Hindernis, Gegner, Partner und Ziel. **Nichts hinter Hindernissen ist sichtbar.** |
| Eigene Geschwindigkeit | 1 | |
| Teamsignal | 1 | Mittelwert der Signale der Teammitglieder (gelernte Kommunikation) |
| Nächster Partner | 3 | Richtung (cos/sin) und Distanz |
| 2 nächste Gegner laut **Teamwissen** | 2 × 5 | bekannt?, Richtung, Distanz, wie frisch die Info ist |
| Ziel | 4 | bekannt?, Richtung, Distanz |
| Lage | 3 | Zeit, eigene und gegnerische Kreaturen auf dem Feld |
| Gerettet | 1 | Anteil geretteter Gejagter |
| Teamspeicher | 4 | aktueller Inhalt des geteilten Teamspeichers |
| Privater Speicher / Fach | 4 + 2 | siehe unten |
| Rolle (v9) | 1 | eigene Nummer im Team |
| Gegnerbewegung (v9) | 2 × 2 | beobachtete Bewegung der 2 nächsten bekannten Gegner, in Blickrichtung gedreht |
| Kartenraster (v9) | 5 × 5 | Anteil Hindernis/Rand je Feld rund um die Kreatur, vorne = erste Zeile |
| Ping (v11) | 5 | neuester Ping eines Teammitglieds in deinen Koordinaten: gültig?, Richtung (cos/sin), Distanz, wie frisch (nur mit `ping = true`) |
| Rückkopplung (v10) | 24 | letzte Aktivierung der ersten versteckten Schicht (nur mit `recurrent = true`) |

**Teamwissen:** Sieht *ein* Jäger einen Gejagten (Sichtfeld + Reichweite + freie Sichtlinie), kennt *jeder* Jäger dessen Position. Für die Gejagten gilt dasselbe. Erinnerungen verblassen nach `memory_duration` Sekunden. Das Ziel gilt für ein Team als bekannt, sobald irgendein Mitglied es einmal gesehen hat.

Teamverhalten wird so gefördert: Ein Späher kann den anderen den Weg zeigen, und die Jäger können eine Beute einkreisen, die nur einer von ihnen sieht.

### Ausgaben
Drehung, Schub und Teamsignal. Dazu kommen pro Speicherzelle ein **Wert** und ein **Schreib-Ventil**, insgesamt 3 + 2×4 = 11 Neuronen. Mit dem Ping-Kanal (v11) kommen 4 weitere Ausgänge dazu: Ventil, x, y, Entfernung.

### Speicher und Kommunikation im Überblick

| Kanal | Größe (Standard) | Wer schreibt | Wer liest | Abhör-Test schaltet stumm |
|---|---|---|---|---|
| Teamsignal | 1 pro Kreatur | jede Kreatur | Teammitglieder (Durchschnitt) | ja |
| Teamspeicher | 4 pro Team (`shared_memory`) | alle im Team | alle im Team | ja |
| Privater Speicher | 4 pro Kreatur (`private_memory`) | die Kreatur selbst | nur sie selbst | nein (ist Gedächtnis, keine Kommunikation) |
| Eigenes Fach | 2 pro Kreatur (`outbox`) | die Kreatur selbst | das **nächste** Teammitglied | ja |
| Ping (v11) | 1 Weltpunkt pro Kreatur (`ping`) | jede Kreatur | die anderen Teammitglieder (der neueste Ping) | ja |

Alle Speicher funktionieren gleich: pro Zelle ein Wert und ein Schreib-Ventil, und unter der Schwelle wird nichts geschrieben. Jeder Kanal lässt sich mit 0 abschalten. Das Netz hat damit standardmäßig 77 Eingänge und 23 Ausgänge.

### Geteilter Teamspeicher
Jedes Team hat 4 Speicherzellen (`shared_memory`), die alle Teammitglieder in jedem Schritt lesen. Jede Kreatur schlägt außerdem für jede Zelle einen Wert vor und gibt mit dem Ventil (0 bis 1) an, wie stark sie schreiben will:
- **Neuer Inhalt:** das Mittel der Vorschläge, gewichtet mit der Ventilstärke.
- **Wie stark er übernommen wird:** gemäß dem stärksten Ventil im Team.
- **Ventil 0 bei allen:** Die Zelle behält ihren Wert. So kann sich das Team Dinge über längere Zeit merken, z. B. „Plan A läuft“ oder „Angriff jetzt“.
- **Ventil unter `memory_gate_threshold` (0,1):** Es wird gar nichts geschrieben. Neue Gehirne starten mit geschlossenen Ventilen. Der Speicher bleibt darum leer, bis eine Kreatur bewusst schreibt, und es gibt kein Zufallsrauschen am Anfang. Läufe, die vor dieser Regel begonnen haben (z. B. Gen2, Gen4), behalten beim Fortsetzen ihre alte Regel.

Im Simulationsfenster siehst du den Teamspeicher der ausgewählten Kreatur als 4 Balken (weiß = positiv, blau = negativ).

### Netz
Feed-Forward-Netz (MLP): 77 → 24 → 16 → 23, tanh-Aktivierung, selbst implementiert. Es gibt keine externen Abhängigkeiten. Das alte Format war 66 → 24 → 16 → 3. Mit den v9-Zusatz-Eingaben sind es 107, mit der v10-Rückkopplung 131 Eingänge, mit dem v11-Ping-Kanal 136 Eingänge und 27 Ausgänge.

**Schnelles tanh (`fast_tanh = true`, ab v8):** Die Standardbibliothek brauchte fast 30 % der Rechenzeit allein für tanh. Jetzt rechnet eine eigene Näherung. Sie weicht höchstens 4·10⁻⁷ ab, das ist für das Verhalten bedeutungslos. Das Training wird dadurch rund 1,5× schneller, und die Ergebnisse sind auf allen Rechnern identisch. Mit `fast_tanh = false` rechnet alles wieder bit-genau wie bis v7. Gehirne und Checkpoints bleiben in beiden Fällen gültig.

### Training: Ko-Evolution (Neuroevolution)

**Vielfältiges Training** (`[variation]`): Jedes Trainingsspiel bekommt leicht andere Bedingungen:
- Tempo, Wendigkeit und Sichtweite je ±15 %
- Kartengröße ±15 %
- 3 Hindernisse mehr oder weniger
- 1–3 Jäger und 3–6 Gejagte; die Rettungs-Schwelle passt sich an (2 von 4 → z. B. 3 von 6)

Die Gehirne werden dadurch robuster gegen Ungewohntes, statt sich auf genau eine Spielsituation einzustellen. Die Bedingungen hängen an der Spielnummer, darum spielen alle Gehirne einer Generation unter denselben Bedingungen, und das Training bleibt reproduzierbar. **Duell, Abhör-Test, Benchmark und Turniere laufen weiter unter den Standardbedingungen**, damit alle Messungen mit älteren Läufen vergleichbar bleiben. Mit `tournament ... --vary` testest du, wie robust ein Gehirn unter variierten Bedingungen ist. Mit `enabled = false` läuft das Training exakt wie früher.

**Gegen Plateaus** (Einstellungen in `[evolution]`):
- **Starke Trainingsgegner** (`strong_opponents`): Jedes Genom spielt gegen den Champion, die Hall of Fame und die **10 Besten** der Gegenseite, nicht gegen zufällige, oft schwache Mutanten. Gute Gehirne erreichen dann nicht mehr alle die Höchstpunktzahl und bleiben unterscheidbar.
- **Champion-Nachprüfung** (`champion_recheck`): Die 5 besten Kandidaten jeder Generation spielen je 20 Zusatzspiele gegeneinander, erst dann wird der Champion gewählt. Die gespeicherten Gehirne werden dadurch verlässlicher.
- **Gemischte Mutation** (`mutation_mix`): Die Hälfte der Kinder bekommt nur feine Änderungen (Feinschliff), die andere Hälfte grobe (Erkunden).

Sind alle drei aus (`false` / `0`), läuft das Training exakt wie in früheren Versionen. Das eignet sich für Kontrollläufe. Kosten: etwa 25 % mehr Rechenzeit.
- Zwei Populationen (Standard je 80 Genome). Ein Genom steuert alle Kreaturen seines Teams (gemeinsames Gehirn).
- Jedes Genom spielt pro Generation mehrere Runden gegen
  - den Champion der Vorgeneration,
  - frühere Champions aus der **Hall of Fame** (verhindert, dass alte Tricks wieder funktionieren),
  - zufällige Gegner der aktuellen Population.
- Alle Genome einer Art spielen auf denselben Karten gegen dieselben Gegner. Das macht den Vergleich fair.
- Danach folgen Selektion (Turnier), Uniform-Crossover, Gauß-Mutation und Elitismus.
- **Fitness** (in `config.ini` → `[fitness]` gewichtet):
  - **Gejagte:** Sieg mit Bonus für Schnelligkeit, **jeder Gerettete** (`prey_rescue`), Überleben, Annäherung ans Ziel (jeder Einzelne zählt).
  - **Jäger:** Sieg mit Bonus für Schnelligkeit, gefressene Beute, Gejagte vom Ziel fernhalten, Nähe zur Beute.

Eine Ko-Evolution ist ein Wettrüsten. Die Fitness steigt darum nicht stetig: Wird die eine Seite besser, sinkt die Fitness der anderen. Die Kurve „Duell“ im Dashboard schwankt deshalb um 50 % und kippt mal zur einen, mal zur anderen Seite. Das ist gewollt.

---

## 6. Dateien

```
config.ini            alle Parameter (Welt, Sinne, Arten, Netz, Evolution, Fitness)
src/core/             Mathe, Zufall (plattformgleich), Konfiguration, Threads
src/nn/               neuronales Netz
src/evo/              Population, Mutation, Crossover, Hall of Fame
src/sim/World.*       Welt, Hindernisse, Sehstrahlen, Teamwissen, Physik, Regeln
src/sim/Match.*       eine Runde + Fitness + Aufzeichnung
src/train/            Trainer (Ko-Evolution, Checkpoints)
src/io/               Gehirn-Dateien, Export fürs Dashboard
src/viz/Viewer.cpp    Simulationsfenster (raylib)
src/app/              Menü und Befehle
web/dashboard.html    Browser-Dashboard (öffnet ohne Server per Doppelklick)
brains/<lauf>/        Gehirne, checkpoint.bin, config_used.ini pro Trainingslauf (wird erzeugt)
brains/*.brain        Gehirne aus der ersten Programmversion (weiter nutzbar)
web/data/             training.js, custom_replay.js            (wird erzeugt)
```

Gehirne werden als lesbare Textdatei gespeichert (`hunter_gen00100.brain`):
- `*_best.brain`: der jeweils neueste Champion.
- `*_genNNNNN.brain`: ein Snapshot alle `save_every` Generationen.

**Fortsetzen:** Ein fortgesetzter Lauf behält immer sein eigenes Gehirn-Format aus dem Checkpoint, also seine Speicher und seine Netzgröße. Die Speicher-Einstellungen in `config.ini` gelten nur für neue Läufe. Nur `rays` muss zum Lauf passen. Regeln, Geschwindigkeiten, Fitness usw. kannst du jederzeit ändern. Um einen bestehenden Lauf auf ein neues Format zu bringen, z. B. Gen4 mit privatem Speicher, nutzt du die Weiterbildung (`--from`).

## 7. Ideen zum Weiterbauen
- Evolutionsstrategien (OpenAI-ES) als Alternative zum genetischen Algorithmus
- Maussteuerung im Menschen-Modus (laufen, wohin die Maus zeigt)
- Liga: viele Läufe mit unterschiedlichen Belohnungen/Geschwindigkeiten trainieren, dann in einer einheitlichen Arena jeder gegen jeden (Heatmap + Elo)
- Weitere Geschwindigkeit: alle Kreaturen eines Teams in einem Netz-Durchgang rechnen
- GRU-Zellen statt der einfachen Rückkopplung (v10 hat eine Elman-Rückkopplung)
- Bewegliche Hindernisse oder mehrere Ziele
- Unterschiedliche Rollen im Team (getrennte Gehirne pro Kreatur)
- Reinforcement Learning (PPO) als Alternative zur Neuroevolution
