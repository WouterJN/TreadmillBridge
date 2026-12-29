# Treadmill Bridge

[English](../README.md) · [Nederlands](README.nl.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Italiano](README.it.md) · [Polski](README.pl.md) · **Português (Portugal)** · [Português (Brasil)](README.pt-br.md)

[![Última versão](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![Instalador web](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**O canivete suíço para passadeiras com Bluetooth.**

Um ESP32 de 5 € que fica entre a sua passadeira e tudo o resto, e liga tudo a tudo: apps de treino, Zwift por Wi-Fi, relógios
desportivos, Home Assistant, uma cinta cardíaca, Strava e o seu navegador, **tudo ao mesmo tempo**.

A maioria das passadeiras aceita uma única ligação Bluetooth, fala um único protocolo e guarda os dados para si. O Treadmill Bridge
fica com essa única ligação e partilha-a. Mais de 20 protocolos de passadeiras passam a FTMS padrão, por isso o Zwift e o Kinomap
também funcionam. Sem app, sem nuvem e sem conta.

![Treadmill Bridge em ação: painel, modo tablet, programas, histórico e definições](demo.gif)

> Esta é a versão resumida em português. O [README em inglês](../README.md) está completo, com
> [todas as funções](../README.md#everything-it-does), [todas as definições](../README.md#settings), a
> [API HTTP](../README.md#http-api) e as [informações para programadores](../README.md#development).

## Início rápido

1. **Arranje uma placa ESP32** por poucos euros ([qual?](#que-esp32-comprar)) e confirme que a sua
   [passadeira é compatível](#passadeiras-compatíveis).
2. **Instale a partir do navegador:** ligue a placa ao computador, abra o
   **[instalador web](https://wouterjn.github.io/TreadmillBridge/)** no Chrome ou no Edge, clique em *Install* e escolha o seu Wi-Fi.
3. **Ligue a passadeira** e abra `http://treadmill-bridge.local`. O bridge encontra a passadeira sozinho; na sua app de treino,
   escolha **"&lt;passadeira&gt; Bridge"**.

## O que pode fazer

- **Usar o Zwift ou o Kinomap numa passadeira que não os suporta**, por Bluetooth ou por Wi-Fi. Com as **subidas do Zwift** (beta), a
  inclinação da passadeira segue o percurso do Zwift.
- **Treinar com um plano, sem telemóvel.** Intervalos, subidas, 5 km a bom ritmo ou "mantém a minha pulsação em 130": o bridge ajusta a
  velocidade e a inclinação. Pode importar treinos do Zwift e percursos GPX.
- **Usar a sua app e o Home Assistant ao mesmo tempo.**
- **Deixar o relógio registar a distância real.** O bridge funciona como footpod para Garmin, Polar, Coros e Suunto.
- **Ter cada treino no Strava** (ou intervals.icu, Runalyze, SportTracks, Smashrun) automaticamente, com uma mensagem no telemóvel
  quando terminar.
- **Rever os treinos.** Cada um num gráfico com velocidade, inclinação, pulsação e tempos por quilómetro; totais; exportação em TCX,
  FIT e CSV.
- **Automatizar a sala de treino** com o Home Assistant: uma ventoinha acima dos 8 km/h ou os quilómetros do ano num painel.
- **Controlar o tapete a partir de qualquer lugar:** iniciar, parar, pausar, retomar, velocidade e inclinação, com limites de
  segurança.
- **Usar um tablet antigo como ecrã grande**, com números enormes, o programa e botões grandes.
- **Não esquecer a manutenção:** um lembrete para lubrificar o tapete.

As páginas web estão em português (de Portugal e do Brasil), inglês, neerlandês, alemão, espanhol, italiano e polaco.

## Passadeiras compatíveis

- **Protocolos padrão:** FTMS (Bluetooth Fitness Machine Service) e FitShow, incluindo os módulos FitShow "SW".
- **Protocolos de marca:** entre outros, WalkingPad, KingSmith, PitPat, Sperax, Merach, Domyos (Decathlon), Spirit, Sole, Echelon,
  LifeSpan, Wahoo KICKR RUN, Technogym MyRun e Bowflex.
- **Passadeiras e walking pads da app PitPat** (nome Bluetooth muitas vezes `PitPat-T01`): DeerRun (Q2 Urban, Z10, Z20), Superun/SupeRun, MJWW;
  modelos BA04, BA06-B1, BA09-B, BA10-B, BA16-B (a partir da versão 0.21.4, agora em beta).
- **Por Wi-Fi:** ProForm e NordicTrack com uma consola iFit Wi-Fi mais antiga.
- **Qualquer outra passadeira** com um sensor de passada como o Stryd, o Zwift RunPod ou o Polar Stride: só medir, sem controlar.

Nem todas as passadeiras podem ser totalmente controladas por Bluetooth. A
**[tabela completa (em inglês)](../README.md#supported-treadmills)** mostra, para cada modelo, se funcionam a leitura (*Read*), iniciar
e parar (*Start / stop*), a velocidade (*Speed*) e a inclinação (*Incline*).

## Que ESP32 comprar

| Placa | Procure por | Convém saber |
|---|---|---|
| **ESP32-S3 DevKit com PSRAM** (recomendada) | "ESP32-S3 DevKitC-1 N16R8" ou "ESP32-S3-WROOM-1 N8R2" | A que tem mais memória. Numa placa R8, use o botão de instalação para 8 MB de PSRAM. |
| **ESP32 DevKit** (ESP32 clássico) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | Barata e fácil de encontrar. Chega para tudo o que o bridge faz hoje. |
| **ESP32-C3 mini** | "ESP32-C3 SuperMini" | Minúscula e muito barata. Antena pequena: mantenha-a a poucos metros da passadeira. |

Não servem: **ESP8266** e **ESP32-S2** (sem Bluetooth), **ESP32-C6 / H2** (ainda sem firmware) e placas com menos de 4 MB de flash. Para
a primeira instalação use um **cabo USB de dados**, não um que só carregue. Depois serve qualquer carregador USB. Coloque o bridge a uma
distância de 2 a 5 metros da passadeira, não dentro de uma estrutura metálica.

## Primeiros passos

### 1. Instalar

Abra o **[instalador web](https://wouterjn.github.io/TreadmillBridge/)** no Chrome ou no Edge, ligue o ESP32 com um cabo USB e clique em
*Install*. A seguir, o instalador pede o seu Wi-Fi e abre a página de configuração do bridge. Prefere o `esptool` ou compilar? Veja as
[instruções em inglês](../README.md#1-flash-the-firmware).

### 2. Ligar ao Wi-Fi

Se usou o instalador web, já está feito. Caso contrário, o bridge abre um ponto de acesso sem palavra-passe, **`TreadmillBridge-XXXX`**.
Ligue o telemóvel; a página de configuração abre sozinha (ou vá a `http://192.168.4.1/setup`). Escolha a sua rede, introduza a
palavra-passe e crie uma **palavra-passe de administrador** de 8 a 64 caracteres para as páginas web.

Se mais tarde o bridge ficar 45 segundos sem conseguir chegar ao Wi-Fi, o ponto de acesso volta para poder resolver.

### 3. Abrir o painel

Vá a `http://treadmill-bridge.local` ou ao IP do bridge e entre como **`admin`** com a sua palavra-passe. As páginas usam `http://`, ou
seja, sem encriptação: mantenha o bridge na sua própria rede e não o torne acessível a partir da internet.

Ligue a passadeira; o bridge encontra-a sozinho. Se houver várias por perto, escolha a sua em
**Definições → Passadeira e segurança → Procurar**.

**Passadeira não encontrada?** Confirme que está ligada e que não está ligada à sua própria app nem a outro telemóvel. Se mesmo assim não
aparecer, abra **Bridge → Relatório da passadeira**, prima **Criar relatório** (e **Examinar um dispositivo…**) e envie-o com
**Abrir um issue no GitHub**. Não é preciso mais nada para se poder acrescentar a sua passadeira.

### 4. Home Assistant

Em **Definições → Home Assistant** introduza o seu broker MQTT, utilizador e palavra-passe, guarde e reinicie. Aparece um dispositivo
**Treadmill Bridge** com sensores, controlos, totais, programas, manutenção e atualizações de firmware. Não é preciso YAML.

### 5. Apps

Ligue a sua app de treino a **"&lt;passadeira&gt; Bridge"** em vez de à própria passadeira. Funciona com apps FTMS como o Zwift e o Kinomap.
A app FitShow continua a funcionar com uma passadeira que fale FitShow. Se o FTMS da sua passadeira for limitado, escolha
**traduzir sempre** em **Definições → Apps e relógios → FTMS para apps**.

### 6. Relógio desportivo (opcional)

Ative **Definições → Apps e relógios → Footpod para relógios**, guarde e reinicie. Ligue primeiro a passadeira: o bridge só é visível
enquanto está ligado a ela. Depois acrescente no relógio um sensor do tipo *footpod*, escolha o bridge e defina o footpod como fonte de
velocidade e distância. Os relógios que só suportam footpods ANT+ e o Apple Watch não o podem usar.

O ESP32 aguenta 3 ligações Bluetooth ao mesmo tempo: a passadeira e mais duas entre app, relógio, cinta cardíaca e sensor de passada.

### 7. Programas

Abra o separador **Programas**. Há doze exemplos incluídos. Prima **Iniciar**, ou **Editar** para ver e alterar um programa. Também pode
importar ficheiros `.zwo`, `.gpx`, `.xml` e `.txt`. Uma linha tem uma duração ou distância, uma velocidade e, se quiser, uma inclinação:

```
name: Subidas e intervalos
5:00 5 1            5 minutos a 5 km/h, 1 % de inclinação
repeat 6
 1:00 9             seis vezes 1 minuto a 9 km/h …
 2:00 5.5           … e 2 minutos a 5,5 km/h
end
10:00 6-8 2-6       progressivo: de 6 a 8 km/h e de 2 a 6 %
1km 10              um quilómetro a 10 km/h
20:00 hr 135 max 8  20 minutos com a pulsação a 135, nunca acima de 8 km/h
5:00 4.5 0
```

### 8. Envios e notificações (opcional)

Em **Definições → Envios e partilha**, abra um serviço e siga os passos: **Strava**, **intervals.icu**, **Runalyze**, **SportTracks**,
**Smashrun**, um **webhook** seu ou uma notificação por **ntfy**, **Pushover** ou **Telegram**. Para o Strava precisa da sua própria
aplicação de API e, desde junho de 2026, só é possível criá-la com uma subscrição paga do Strava. O intervals.icu e o Runalyze funcionam
com uma conta gratuita.

Os treinos de 1 minuto ou mais são enviados cerca de 2 minutos depois de o tapete parar, quando já não há nenhuma app ligada. Para alguns
serviços o bridge reinicia por um momento e fica cerca de 30 segundos sem Bluetooth.

### 9. Zwift por Wi-Fi e subidas do Zwift (opcional)

- **Zwift por Wi-Fi:** ative-o em **Definições → Apps e relógios → Zwift por Wi-Fi**, guarde e reinicie. O bridge aparece então no ecrã de
  emparelhamento do Zwift como uma passadeira na rede.
- **Subidas do Zwift** (beta): ative **Definições → Apps e relógios → Subidas do Zwift** e escolha a **intensidade das subidas** (50 %
  transforma uma subida de 10 % numa inclinação de 5 %). Emparelhe o bridge no Zwift por Bluetooth, também como dispositivo controlável
  se o Zwift o oferecer. É o Zwift que decide que contas têm esta função.

### Modo tablet

Toque em **Tablet** no menu ou abra `http://treadmill-bridge.local/#tablet`. O modo tablet pede ao telemóvel ou tablet que mantenha o ecrã
ligado. Se o abrir a partir de um marcador, pode ser preciso tocar primeiro uma vez no ecrã. Se o ecrã se desligar mesmo assim, defina o
tempo limite do ecrã do dispositivo como "nunca" enquanto treina.

### Atualizações

O bridge procura uma nova versão todas as semanas. Em **Bridge → Firmware** pode verificar de imediato, instalar com um clique ou escolher o
canal **beta**. O Home Assistant mostra a mesma atualização. As alterações de cada versão estão no
[registo de alterações (em inglês)](../CHANGELOG.md).

## Capturas de ecrã

![Painel com um programa em curso](screenshots/workout.png)

| Programas | Modo tablet |
|---|---|
| ![Programas e o editor](screenshots/programs.png) | ![Modo tablet](screenshots/tablet.png) |

![Um treino anterior: gráfico, resumo e tempos por quilómetro](screenshots/workout-chart.png)

## Segurança

Está a controlar à distância um tapete em movimento. Por isso:

- Mantenha a **chave de segurança** da passadeira presa à roupa e ao alcance da mão. O botão de paragem da consola e a chave de segurança
  funcionam sempre, independentemente do bridge.
- O **STOP** funciona sem palavra-passe na página web (também com espaço ou Esc), no modo tablet, no Home Assistant e nas apps.
- **Há passadeiras que o bridge não consegue parar.** Se na [tabela](../README.md#supported-treadmills) houver — em *Start / stop*, o STOP,
  a paragem automática e o tempo máximo não têm efeito no tapete: use a consola. Uma **Wahoo KICKR RUN** só para depois de empurrar a sua
  alavanca.
- **Paragem automática** (**Definições → Passadeira e segurança**, desativada de origem): se o tapete foi iniciado pelo bridge, para sozinho
  quando a página ou o Home Assistant deixam de responder durante o tempo definido. Ative-a se um telemóvel ou tablet controlar o tapete e
  talvez ninguém esteja a vigiar.
- Inicie o tapete à distância apenas quando estiver alguém em cima da passadeira ou ao lado.

## Como ajudar

- **A sua passadeira, app, relógio ou placa:** funciona? Conte num
  [relatório da passadeira](https://github.com/WouterJN/TreadmillBridge/issues/new?template=treadmill_report.yml) ou nas
  [discussões](https://github.com/WouterJN/TreadmillBridge/discussions).
- **Tradução:** há algo que não soa bem? As correções são bem-vindas. Os textos das páginas web estão em `firmware/web/i18n/pt.json` e esta
  página é `docs/README.pt.md`.
- **Ideias:** abra um [pedido](https://github.com/WouterJN/TreadmillBridge/issues/new?template=feature_request.yml).

## Aviso legal e licença

Este é um projeto pessoal e independente. Não está associado ao FitShow, Zwift, Kinomap, Strava nem a qualquer fabricante de passadeiras, nem
é apoiado por eles. Todos os nomes de produtos são marcas dos respetivos proprietários. A utilização é por sua conta e risco. Licença:
[MIT](../LICENSE).
