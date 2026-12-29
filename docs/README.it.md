# Treadmill Bridge

[English](../README.md) · [Nederlands](README.nl.md) · [Deutsch](README.de.md) · [Español](README.es.md) · **Italiano** · [Polski](README.pl.md) · [Português (Portugal)](README.pt.md) · [Português (Brasil)](README.pt-br.md)

[![Ultima versione](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![Installer web](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**Il coltellino svizzero per i tapis roulant con Bluetooth.**

Un ESP32 da 5 € che si mette tra il tuo tapis roulant e tutto il resto, e collega tutto con tutto: app di allenamento, Zwift via
Wi-Fi, orologi sportivi, Home Assistant, una fascia cardio, Strava e il tuo browser, **tutto insieme**.

La maggior parte dei tapis roulant accetta una sola connessione Bluetooth, parla un solo protocollo e tiene i dati per sé.
Treadmill Bridge prende quell'unica connessione e la condivide. Più di 20 protocolli diventano FTMS standard, così funzionano anche
Zwift e Kinomap. Nessuna app, nessun cloud, nessun account.

![Treadmill Bridge in azione: dashboard, modalità tablet, programmi, cronologia e impostazioni](demo.gif)

> Questa è la versione breve in italiano. Il [README in inglese](../README.md) è completo, con
> [tutte le funzioni](../README.md#everything-it-does), [tutte le impostazioni](../README.md#settings),
> l'[API HTTP](../README.md#http-api) e le [informazioni per gli sviluppatori](../README.md#development).

## Per iniziare subito

1. **Procurati una scheda ESP32** per pochi euro ([quale?](#quale-esp32)) e controlla che il tuo
   [tapis roulant sia supportato](#tapis-roulant-supportati).
2. **Installa dal browser:** collega la scheda al computer, apri
   l'**[installer web](https://wouterjn.github.io/TreadmillBridge/)** in Chrome o Edge, fai clic su *Install* e scegli il tuo Wi-Fi.
3. **Accendi il tapis roulant** e apri `http://treadmill-bridge.local`. Il bridge trova il tapis roulant da solo; nella tua app di
   allenamento scegli **"&lt;tapis roulant&gt; Bridge"**.

## Cosa puoi farci

- **Usare Zwift o Kinomap su un tapis roulant che non li supporta**, via Bluetooth o Wi-Fi. Con le **salite di Zwift** (beta) la
  pendenza del tapis roulant segue il percorso di Zwift.
- **Allenarti con un programma, senza telefono.** Intervalli, salite, 5 km a ritmo sostenuto o "tieni la mia frequenza a 130": il
  bridge imposta da solo velocità e pendenza. Puoi importare allenamenti di Zwift e percorsi GPX.
- **Usare la tua app e Home Assistant nello stesso momento.**
- **Far registrare all'orologio la distanza reale.** Il bridge funziona come footpod per Garmin, Polar, Coros e Suunto.
- **Avere ogni allenamento su Strava** (o intervals.icu, Runalyze, SportTracks, Smashrun) in automatico, con un messaggio sul
  telefono quando hai finito.
- **Rivedere gli allenamenti.** Ognuno in un grafico con velocità, pendenza, frequenza cardiaca e tempi per chilometro; totali;
  esportazione in TCX, FIT e CSV.
- **Automatizzare la stanza degli allenamenti** con Home Assistant: un ventilatore sopra gli 8 km/h o i chilometri dell'anno su una
  dashboard.
- **Comandare il nastro da ovunque:** avvio, stop, pausa, ripresa, velocità e pendenza, con limiti di sicurezza.
- **Usare un vecchio tablet come grande schermo**, con numeri enormi, il programma e pulsanti grandi.
- **Non dimenticare la manutenzione:** un promemoria per lubrificare il nastro.

Le pagine web sono in italiano, inglese, olandese, tedesco, spagnolo, polacco e portoghese (del Portogallo e del Brasile).

## Tapis roulant supportati

- **Protocolli standard:** FTMS (Bluetooth Fitness Machine Service) e FitShow, anche i moduli FitShow "SW".
- **Protocolli di marca:** tra gli altri WalkingPad, KingSmith, PitPat, Sperax, Merach, Domyos (Decathlon), Spirit, Sole, Echelon,
  LifeSpan, Wahoo KICKR RUN, Technogym MyRun e Bowflex.
- **Tapis roulant e walking pad dell'app PitPat** (nome Bluetooth spesso `PitPat-T01`): DeerRun (Q2 Urban, Z10, Z20), Superun/SupeRun, MJWW;
  modelli BA04, BA06-B1, BA09-B, BA10-B, BA16-B (dalla versione 0.21.4, ora in beta).
- **Via Wi-Fi:** ProForm e NordicTrack con una vecchia console iFit Wi-Fi.
- **Qualsiasi altro tapis roulant** con un sensore da scarpa come Stryd, Zwift RunPod o Polar Stride: solo misura, nessun comando.

Non tutti i tapis roulant si possono comandare del tutto via Bluetooth. La
**[tabella completa (in inglese)](../README.md#supported-treadmills)** mostra per ogni modello se funzionano lettura (*Read*),
avvio e arresto (*Start / stop*), velocità (*Speed*) e pendenza (*Incline*).

## Quale ESP32

| Scheda | Cerca | Buono a sapersi |
|---|---|---|
| **ESP32-S3 DevKit con PSRAM** (consigliata) | "ESP32-S3 DevKitC-1 N16R8" o "ESP32-S3-WROOM-1 N8R2" | Ha più memoria di tutte. Per una scheda R8 usa il pulsante di installazione per 8 MB di PSRAM. |
| **ESP32 DevKit** (ESP32 classico) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | Economica e facile da trovare. Basta per tutto ciò che il bridge fa oggi. |
| **ESP32-C3 mini** | "ESP32-C3 SuperMini" | Minuscola e molto economica. Antenna piccola: tienila a pochi metri dal tapis roulant. |

Non adatte: **ESP8266** e **ESP32-S2** (senza Bluetooth), **ESP32-C6 / H2** (ancora senza firmware) e le schede con meno di 4 MB di
flash. Per la prima installazione usa un **cavo USB dati**, non uno solo per la ricarica. Poi va bene qualsiasi caricatore USB.
Metti il bridge a 2-5 metri dal tapis roulant, non dentro un telaio di metallo.

## Primi passi

### 1. Installare

Apri l'**[installer web](https://wouterjn.github.io/TreadmillBridge/)** in Chrome o Edge, collega l'ESP32 con un cavo USB e fai clic
su *Install*. Poi l'installer chiede il tuo Wi-Fi e apre la pagina di configurazione del bridge. Preferisci `esptool` o compilare da
te? Vedi le [istruzioni in inglese](../README.md#1-flash-the-firmware).

### 2. Collegare al Wi-Fi

Se hai usato l'installer web, è già fatto. Altrimenti il bridge apre un hotspot senza password, **`TreadmillBridge-XXXX`**. Collega
il telefono; la pagina di configurazione si apre da sola (oppure vai a `http://192.168.4.1/setup`). Scegli la tua rete, inserisci la
password e crea una **password di amministratore** da 8 a 64 caratteri per le pagine web.

Se in seguito il bridge non raggiunge il Wi-Fi per 45 secondi, l'hotspot torna attivo così puoi sistemare.

### 3. Aprire la dashboard

Vai a `http://treadmill-bridge.local` o all'indirizzo IP del bridge e accedi come **`admin`** con la tua password. Le pagine usano
`http://`, quindi senza crittografia: tieni il bridge nella tua rete e non renderlo raggiungibile da internet.

Accendi il tapis roulant; il bridge lo trova da solo. Se ce ne sono altri vicino, scegli il tuo in
**Impostazioni → Tapis roulant e sicurezza → Cerca**.

**Tapis roulant non trovato?** Controlla che sia acceso e non collegato alla sua app o a un altro telefono. Se ancora non compare,
apri **Bridge → Rapporto sul tapis roulant**, premi **Crea rapporto** (e **Esamina un dispositivo…**) e invialo con
**Apri una issue su GitHub**. Non serve altro per poter aggiungere il tuo tapis roulant.

### 4. Home Assistant

In **Impostazioni → Home Assistant** inserisci broker MQTT, utente e password, salva e riavvia. Compare un dispositivo
**Treadmill Bridge** con sensori, comandi, totali, programmi, manutenzione e aggiornamenti del firmware. YAML non serve.

### 5. App

Collega la tua app di allenamento a **"&lt;tapis roulant&gt; Bridge"** invece che al tapis roulant stesso. Funziona con le app FTMS
come Zwift e Kinomap. L'app FitShow continua a funzionare con un tapis roulant che parla FitShow. Se l'FTMS del tuo tapis roulant è
limitato, scegli **traduci sempre** in **Impostazioni → App e orologi → FTMS per le app**.

### 6. Orologio sportivo (opzionale)

Attiva **Impostazioni → App e orologi → Footpod per orologi**, salva e riavvia. Accendi prima il tapis roulant: il bridge è visibile
solo mentre è collegato al tapis roulant. Poi aggiungi sull'orologio un sensore di tipo *footpod*, scegli il bridge e imposta il
footpod come fonte di velocità e distanza. Non possono usarlo gli orologi che supportano solo footpod ANT+ né l'Apple Watch.

L'ESP32 regge 3 connessioni Bluetooth insieme: il tapis roulant più due tra app, orologio, fascia cardio e sensore da scarpa.

### 7. Programmi

Apri la scheda **Programmi**. Ci sono dodici esempi pronti. Premi **Avvia**, oppure **Modifica** per vedere e cambiare un programma.
Puoi anche importare file `.zwo`, `.gpx`, `.xml` e `.txt`. Una riga è fatta di una durata o distanza, una velocità e, se vuoi, una
pendenza:

```
name: Salite e intervalli
5:00 5 1            5 minuti a 5 km/h, pendenza 1 %
repeat 6
 1:00 9             sei volte 1 minuto a 9 km/h …
 2:00 5.5           … e 2 minuti a 5,5 km/h
end
10:00 6-8 2-6       progressivo: da 6 a 8 km/h e dal 2 al 6 %
1km 10              un chilometro a 10 km/h
20:00 hr 135 max 8  20 minuti a frequenza cardiaca 135, mai oltre 8 km/h
5:00 4.5 0
```

### 8. Caricamenti e notifiche (opzionale)

In **Impostazioni → Caricamenti e condivisione** apri un servizio e segui i passaggi: **Strava**, **intervals.icu**, **Runalyze**,
**SportTracks**, **Smashrun**, un tuo **webhook** o una notifica con **ntfy**, **Pushover** o **Telegram**. Per Strava ti serve una tua
applicazione API, e da giugno 2026 si può creare solo con un abbonamento Strava a pagamento. intervals.icu e Runalyze funzionano con
un account gratuito.

Gli allenamenti di almeno 1 minuto vengono inviati circa 2 minuti dopo l'arresto del nastro, quando nessuna app è più collegata. Per
alcuni servizi il bridge si riavvia per un momento e resta circa 30 secondi senza Bluetooth.

### 9. Zwift via Wi-Fi e salite di Zwift (opzionale)

- **Zwift via Wi-Fi:** attivalo in **Impostazioni → App e orologi → Zwift via Wi-Fi**, salva e riavvia. Il bridge compare allora nella
  schermata di abbinamento di Zwift come tapis roulant sulla rete.
- **Salite di Zwift** (beta): attiva **Impostazioni → App e orologi → Salite di Zwift** e scegli l'**intensità delle salite** (il 50 %
  trasforma una salita del 10 % in una pendenza del 5 %). Abbina il bridge in Zwift via Bluetooth, anche come dispositivo
  controllabile se Zwift lo propone. È Zwift a decidere quali account hanno questa funzione.

### Modalità tablet

Tocca **Tablet** nel menu o apri `http://treadmill-bridge.local/#tablet`. La modalità tablet chiede al telefono o al tablet di tenere
lo schermo acceso. Se la apri da un segnalibro, può servire prima un tocco sullo schermo. Se lo schermo si spegne lo stesso, imposta
lo spegnimento dello schermo del dispositivo su "mai" mentre ti alleni.

### Aggiornamenti

Il bridge cerca una nuova versione ogni settimana. In **Bridge → Firmware** puoi controllare subito, installare con un clic o scegliere
il canale **beta**. Home Assistant mostra lo stesso aggiornamento. Le novità di ogni versione sono nel
[registro delle modifiche (in inglese)](../CHANGELOG.md).

## Schermate

![Dashboard con un programma in corso](screenshots/workout.png)

| Programmi | Modalità tablet |
|---|---|
| ![Programmi ed editor](screenshots/programs.png) | ![Modalità tablet](screenshots/tablet.png) |

![Un allenamento passato: grafico, riepilogo e tempi per chilometro](screenshots/workout-chart.png)

## Sicurezza

Stai comandando a distanza un nastro in movimento. Perciò:

- Tieni la **chiave di sicurezza** del tapis roulant agganciata ai vestiti e a portata di mano. Il pulsante di stop della console e la
  chiave di sicurezza funzionano sempre, indipendentemente dal bridge.
- **STOP** funziona senza password dalla pagina web (anche con spazio o Esc), dalla modalità tablet, da Home Assistant e dalle app.
- **Alcuni tapis roulant non possono essere fermati dal bridge.** Se nella [tabella](../README.md#supported-treadmills) c'è — sotto
  *Start / stop*, STOP, l'arresto automatico e la durata massima non hanno effetto sul nastro: usa la console. Un **Wahoo KICKR RUN**
  si ferma solo dopo una spinta sulla sua leva.
- **Arresto automatico** (**Impostazioni → Tapis roulant e sicurezza**, disattivato in partenza): se il nastro è stato avviato dal
  bridge, si ferma da solo quando la pagina o Home Assistant non rispondono per il tempo che hai scelto. Attivalo se un telefono o un
  tablet comanda il nastro mentre forse nessuno lo sta guardando.
- Avvia il nastro a distanza solo se qualcuno è sul tapis roulant o lì accanto.

## Come aiutare

- **Il tuo tapis roulant, la tua app, il tuo orologio o la tua scheda:** funziona? Raccontalo in un
  [rapporto sul tapis roulant](https://github.com/WouterJN/TreadmillBridge/issues/new?template=treadmill_report.yml) o nelle
  [discussioni](https://github.com/WouterJN/TreadmillBridge/discussions).
- **Traduzione:** qualcosa suona male? Le correzioni sono benvenute. I testi delle pagine web sono in
  `firmware/web/i18n/it.json`, questa pagina è `docs/README.it.md`.
- **Idee:** apri una [richiesta](https://github.com/WouterJN/TreadmillBridge/issues/new?template=feature_request.yml).

## Avvertenze e licenza

Questo è un progetto amatoriale indipendente. Non è affiliato a FitShow, Zwift, Kinomap, Strava o ad alcun produttore di tapis
roulant, né approvato da loro. Tutti i nomi dei prodotti sono marchi dei rispettivi proprietari. L'uso è a tuo rischio. Licenza:
[MIT](../LICENSE).
