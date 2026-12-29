# Treadmill Bridge

[English](../README.md) · [Nederlands](README.nl.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Italiano](README.it.md) · [Polski](README.pl.md) · [Português (Portugal)](README.pt.md) · **Português (Brasil)**

[![Última versão](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![Instalador web](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**O canivete suíço para esteiras com Bluetooth.**

Um ESP32 de 5 € que fica entre a sua esteira e todo o resto, e conecta tudo com tudo: apps de treino, Zwift por Wi-Fi, relógios
esportivos, Home Assistant, uma cinta cardíaca, Strava e o seu navegador, **tudo ao mesmo tempo**.

A maioria das esteiras aceita uma única conexão Bluetooth, fala um único protocolo e guarda os dados para si. O Treadmill Bridge pega essa
única conexão e a compartilha. Mais de 20 protocolos de esteiras viram FTMS padrão, então o Zwift e o Kinomap também funcionam. Sem app,
sem nuvem e sem conta.

![Treadmill Bridge em ação: painel, modo tablet, programas, histórico e ajustes](demo.gif)

> Esta é a versão resumida em português. O [README em inglês](../README.md) é completo, com
> [todas as funções](../README.md#everything-it-does), [todos os ajustes](../README.md#settings), a
> [API HTTP](../README.md#http-api) e as [informações para desenvolvedores](../README.md#development).

## Início rápido

1. **Compre uma placa ESP32**, que custa pouco ([qual?](#qual-esp32-comprar)), e confira se a sua
   [esteira é compatível](#esteiras-compatíveis).
2. **Instale pelo navegador:** conecte a placa ao computador, abra o
   **[instalador web](https://wouterjn.github.io/TreadmillBridge/)** no Chrome ou no Edge, clique em *Install* e escolha o seu Wi-Fi.
3. **Ligue a esteira** e abra `http://treadmill-bridge.local`. O bridge encontra a esteira sozinho; no seu app de treino, escolha
   **"&lt;esteira&gt; Bridge"**.

## O que você pode fazer

- **Usar o Zwift ou o Kinomap em uma esteira que não é compatível com eles**, por Bluetooth ou por Wi-Fi. Com as **subidas do Zwift** (beta),
  a inclinação da esteira segue o percurso do Zwift.
- **Treinar com um plano, sem celular.** Intervalos, subidas, 5 km em ritmo forte ou "mantenha meus batimentos em 130": o bridge ajusta a
  velocidade e a inclinação. Você pode importar treinos do Zwift e percursos GPX.
- **Usar o seu app e o Home Assistant ao mesmo tempo.**
- **Deixar o relógio registrar a distância real.** O bridge funciona como footpod para Garmin, Polar, Coros e Suunto.
- **Ter cada treino no Strava** (ou intervals.icu, Runalyze, SportTracks, Smashrun) automaticamente, com uma mensagem no celular quando
  terminar.
- **Rever os treinos.** Cada um em um gráfico com velocidade, inclinação, batimentos e tempos por quilômetro; totais; exportação em TCX, FIT
  e CSV.
- **Automatizar a sala de treino** com o Home Assistant: um ventilador acima de 8 km/h ou os quilômetros do ano em um painel.
- **Controlar a esteira de qualquer lugar:** iniciar, parar, pausar, retomar, velocidade e inclinação, com limites de segurança.
- **Usar um tablet antigo como tela grande**, com números enormes, o programa e botões grandes.
- **Não esquecer a manutenção:** um lembrete para lubrificar a lona.

As páginas web estão em português (do Brasil e de Portugal), inglês, holandês, alemão, espanhol, italiano e polonês.

## Esteiras compatíveis

- **Protocolos padrão:** FTMS (Bluetooth Fitness Machine Service) e FitShow, inclusive os módulos FitShow "SW".
- **Protocolos de marca:** entre outros, WalkingPad, KingSmith, PitPat, Sperax, Merach, Domyos (Decathlon), Spirit, Sole, Echelon, LifeSpan,
  Wahoo KICKR RUN, Technogym MyRun e Bowflex.
- **Esteiras e walking pads do app PitPat** (nome Bluetooth geralmente `PitPat-T01`): DeerRun (Q2 Urban, Z10, Z20), Superun/SupeRun, MJWW;
  modelos BA04, BA06-B1, BA09-B, BA10-B, BA16-B (a partir da versão 0.21.4, agora em beta).
- **Por Wi-Fi:** ProForm e NordicTrack com um console iFit Wi-Fi mais antigo.
- **Qualquer outra esteira** com um sensor de passada como o Stryd, o Zwift RunPod ou o Polar Stride: só medir, sem controlar.

Nem toda esteira pode ser totalmente controlada por Bluetooth. A **[tabela completa (em inglês)](../README.md#supported-treadmills)** mostra,
para cada modelo, se funcionam a leitura (*Read*), iniciar e parar (*Start / stop*), a velocidade (*Speed*) e a inclinação (*Incline*).

## Qual ESP32 comprar

| Placa | Procure por | Bom saber |
|---|---|---|
| **ESP32-S3 DevKit com PSRAM** (recomendada) | "ESP32-S3 DevKitC-1 N16R8" ou "ESP32-S3-WROOM-1 N8R2" | A que tem mais memória. Em uma placa R8, use o botão de instalação para 8 MB de PSRAM. |
| **ESP32 DevKit** (ESP32 clássico) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | Barata e fácil de achar. Dá conta de tudo o que o bridge faz hoje. |
| **ESP32-C3 mini** | "ESP32-C3 SuperMini" | Minúscula e muito barata. Antena pequena: deixe a poucos metros da esteira. |

Não servem: **ESP8266** e **ESP32-S2** (sem Bluetooth), **ESP32-C6 / H2** (ainda sem firmware) e placas com menos de 4 MB de flash. Na
primeira instalação use um **cabo USB de dados**, não um que só carrega. Depois serve qualquer carregador USB. Coloque o bridge a uma
distância de 2 a 5 metros da esteira, não dentro de uma estrutura de metal.

## Primeiros passos

### 1. Instalar

Abra o **[instalador web](https://wouterjn.github.io/TreadmillBridge/)** no Chrome ou no Edge, conecte o ESP32 com um cabo USB e clique em
*Install*. Em seguida, o instalador pede o seu Wi-Fi e abre a página de configuração do bridge. Prefere o `esptool` ou compilar você mesmo?
Veja as [instruções em inglês](../README.md#1-flash-the-firmware).

### 2. Conectar ao Wi-Fi

Se você usou o instalador web, já está feito. Senão, o bridge abre um ponto de acesso sem senha, **`TreadmillBridge-XXXX`**. Conecte o
celular; a página de configuração abre sozinha (ou acesse `http://192.168.4.1/setup`). Escolha a sua rede, digite a senha dela e crie uma
**senha de administrador** de 8 a 64 caracteres para as páginas web.

Se mais tarde o bridge ficar 45 segundos sem conseguir acessar o Wi-Fi, o ponto de acesso volta para você poder resolver.

### 3. Abrir o painel

Acesse `http://treadmill-bridge.local` ou o IP do bridge e entre como **`admin`** com a sua senha. As páginas usam `http://`, ou seja, sem
criptografia: mantenha o bridge na sua própria rede e não o deixe acessível pela internet.

Ligue a esteira; o bridge a encontra sozinho. Se houver várias por perto, escolha a sua em **Ajustes → Esteira e segurança → Buscar**.

**Esteira não encontrada?** Confira se ela está ligada e se não está conectada ao próprio app nem a outro celular. Se mesmo assim ela não
aparecer, abra **Bridge → Relatório da esteira**, aperte **Criar relatório** (e **Examinar um dispositivo…**) e envie com
**Abrir uma issue no GitHub**. Não é preciso mais nada para a sua esteira poder ser adicionada.

### 4. Home Assistant

Em **Ajustes → Home Assistant** informe o seu broker MQTT, usuário e senha, salve e reinicie. Aparece um dispositivo **Treadmill Bridge** com
sensores, controles, totais, programas, manutenção e atualizações de firmware. Não precisa de YAML.

### 5. Apps

Conecte o seu app de treino a **"&lt;esteira&gt; Bridge"** em vez da própria esteira. Funciona com apps FTMS como o Zwift e o Kinomap. O app
FitShow continua funcionando com uma esteira que fala FitShow. Se o FTMS da sua esteira for limitado, escolha **sempre traduzir** em
**Ajustes → Apps e relógios → FTMS para apps**.

### 6. Relógio esportivo (opcional)

Ative **Ajustes → Apps e relógios → Footpod para relógios**, salve e reinicie. Ligue primeiro a esteira: o bridge só fica visível enquanto
está conectado a ela. Depois adicione no relógio um sensor do tipo *footpod*, escolha o bridge e defina o footpod como fonte de velocidade e
distância. Relógios que só aceitam footpods ANT+ e o Apple Watch não podem usar isso.

O ESP32 aguenta 3 conexões Bluetooth ao mesmo tempo: a esteira e mais duas entre app, relógio, cinta cardíaca e sensor de passada.

### 7. Programas

Abra a aba **Programas**. Há doze exemplos incluídos. Aperte **Iniciar**, ou **Editar** para ver e mudar um programa. Você também pode
importar arquivos `.zwo`, `.gpx`, `.xml` e `.txt`. Uma linha tem uma duração ou distância, uma velocidade e, se quiser, uma inclinação:

```
name: Subidas e intervalos
5:00 5 1            5 minutos a 5 km/h, 1 % de inclinação
repeat 6
 1:00 9             seis vezes 1 minuto a 9 km/h …
 2:00 5.5           … e 2 minutos a 5,5 km/h
end
10:00 6-8 2-6       progressivo: de 6 a 8 km/h e de 2 a 6 %
1km 10              um quilômetro a 10 km/h
20:00 hr 135 max 8  20 minutos com 135 batimentos, nunca acima de 8 km/h
5:00 4.5 0
```

### 8. Envios e notificações (opcional)

Em **Ajustes → Envios e compartilhamento**, abra um serviço e siga os passos: **Strava**, **intervals.icu**, **Runalyze**, **SportTracks**,
**Smashrun**, um **webhook** seu ou uma notificação por **ntfy**, **Pushover** ou **Telegram**. Para o Strava você precisa do seu próprio
aplicativo de API e, desde junho de 2026, só dá para criá-lo com uma assinatura paga do Strava. O intervals.icu e o Runalyze funcionam com
uma conta gratuita.

Treinos de 1 minuto ou mais são enviados cerca de 2 minutos depois que a esteira para, quando não há mais nenhum app conectado. Para alguns
serviços o bridge reinicia por um momento e fica cerca de 30 segundos sem Bluetooth.

### 9. Zwift por Wi-Fi e subidas do Zwift (opcional)

- **Zwift por Wi-Fi:** ative em **Ajustes → Apps e relógios → Zwift por Wi-Fi**, salve e reinicie. O bridge aparece então na tela de
  pareamento do Zwift como uma esteira na rede.
- **Subidas do Zwift** (beta): ative **Ajustes → Apps e relógios → Subidas do Zwift** e escolha a **intensidade das subidas** (50 % transforma
  uma subida de 10 % em uma inclinação de 5 %). Pareie o bridge no Zwift por Bluetooth, também como dispositivo controlável se o Zwift
  oferecer. É o Zwift que decide quais contas têm essa função.

### Modo tablet

Toque em **Tablet** no menu ou abra `http://treadmill-bridge.local/#tablet`. O modo tablet pede ao celular ou tablet que mantenha a tela
ligada. Se você abrir por um favorito, talvez precise tocar uma vez na tela primeiro. Se a tela apagar mesmo assim, defina o tempo de tela
do aparelho como "nunca" enquanto treina.

### Atualizações

O bridge procura uma versão nova toda semana. Em **Bridge → Firmware** você pode verificar na hora, instalar com um clique ou escolher o canal
**beta**. O Home Assistant mostra a mesma atualização. As mudanças de cada versão estão no
[registro de mudanças (em inglês)](../CHANGELOG.md).

## Capturas de tela

![Painel com um programa em andamento](screenshots/workout.png)

| Programas | Modo tablet |
|---|---|
| ![Programas e o editor](screenshots/programs.png) | ![Modo tablet](screenshots/tablet.png) |

![Um treino anterior: gráfico, resumo e tempos por quilômetro](screenshots/workout-chart.png)

## Segurança

Você está controlando à distância uma esteira em movimento. Por isso:

- Mantenha a **chave de segurança** da esteira presa à roupa e ao alcance da mão. O botão de parada do console e a chave de segurança
  funcionam sempre, independentemente do bridge.
- O **STOP** funciona sem senha na página web (também com espaço ou Esc), no modo tablet, no Home Assistant e nos apps.
- **Há esteiras que o bridge não consegue parar.** Se na [tabela](../README.md#supported-treadmills) houver — em *Start / stop*, o STOP, a
  parada automática e o tempo máximo não têm efeito na esteira: use o console. Uma **Wahoo KICKR RUN** só para depois de um empurrão na
  alavanca dela.
- **Parada automática** (**Ajustes → Esteira e segurança**, desligada de fábrica): se a esteira foi iniciada pelo bridge, ela para sozinha
  quando a página ou o Home Assistant deixam de responder pelo tempo definido. Ative se um celular ou tablet controla a esteira e talvez
  ninguém esteja de olho.
- Só inicie a esteira à distância quando houver alguém em cima dela ou ao lado.

## Como ajudar

- **Sua esteira, app, relógio ou placa:** funciona? Conte em um
  [relatório da esteira](https://github.com/WouterJN/TreadmillBridge/issues/new?template=treadmill_report.yml) ou nas
  [discussões](https://github.com/WouterJN/TreadmillBridge/discussions).
- **Tradução:** algo soa estranho? Correções são bem-vindas. Os textos das páginas web estão em `firmware/web/i18n/pt-br.json` e esta página é
  `docs/README.pt-br.md`.
- **Ideias:** abra um [pedido](https://github.com/WouterJN/TreadmillBridge/issues/new?template=feature_request.yml).

## Aviso legal e licença

Este é um projeto pessoal e independente. Não é afiliado ao FitShow, Zwift, Kinomap, Strava nem a nenhum fabricante de esteiras, nem é
endossado por eles. Todos os nomes de produtos são marcas de seus proprietários. Use por sua conta e risco. Licença: [MIT](../LICENSE).
