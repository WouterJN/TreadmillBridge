# Treadmill Bridge

[English](../README.md) · [Nederlands](README.nl.md) · [Deutsch](README.de.md) · **Español** · [Italiano](README.it.md) · [Polski](README.pl.md) · [Português (Portugal)](README.pt.md) · [Português (Brasil)](README.pt-br.md)

[![Última versión](https://img.shields.io/github/v/release/WouterJN/TreadmillBridge)](https://github.com/WouterJN/TreadmillBridge/releases/latest)
[![Instalador web](https://img.shields.io/badge/install-from%20your%20browser-38bdf8)](https://wouterjn.github.io/TreadmillBridge/)

**La navaja suiza para cintas de correr con Bluetooth.**

Un ESP32 de 5 € que se coloca entre tu cinta y todo lo demás, y lo conecta todo con todo: apps de entrenamiento, Zwift por
Wi-Fi, relojes deportivos, Home Assistant, una banda de pulso, Strava y tu navegador, **todo a la vez**.

La mayoría de las cintas aceptan una sola conexión Bluetooth, hablan un solo protocolo y se guardan sus datos. Treadmill Bridge
toma esa única conexión y la comparte. Más de 20 protocolos de cintas se convierten en FTMS estándar, así que también funcionan
Zwift y Kinomap. Sin app, sin nube y sin cuenta.

![Treadmill Bridge en acción: panel, modo tableta, programas, historial y ajustes](demo.gif)

> Esta es la versión abreviada en español. El [README en inglés](../README.md) está completo, con
> [todas las funciones](../README.md#everything-it-does), [todos los ajustes](../README.md#settings), la
> [API HTTP](../README.md#http-api) y la [información para desarrolladores](../README.md#development).

## Inicio rápido

1. **Consigue una placa ESP32** por unos pocos euros ([¿cuál?](#qué-esp32-comprar)) y comprueba que tu
   [cinta es compatible](#cintas-compatibles).
2. **Instala desde el navegador:** conecta la placa al ordenador, abre el
   **[instalador web](https://wouterjn.github.io/TreadmillBridge/)** en Chrome o Edge, haz clic en *Install* y elige tu Wi-Fi.
3. **Enciende la cinta** y abre `http://treadmill-bridge.local`. El bridge encuentra la cinta por sí solo; en tu app de
   entrenamiento, elige **"&lt;cinta&gt; Bridge"**.

## Qué puedes hacer

- **Usar Zwift o Kinomap en una cinta que no es compatible con ellos**, por Bluetooth o por Wi-Fi. Con las **cuestas de Zwift**
  (beta), la inclinación de la cinta sigue la ruta de Zwift.
- **Entrenar con un plan, sin móvil.** Intervalos, cuestas, 5 km a ritmo o "mantén mi pulso en 130": el bridge ajusta la
  velocidad y la inclinación. Puedes importar entrenamientos de Zwift y rutas GPX.
- **Usar tu app y Home Assistant al mismo tiempo.**
- **Dejar que tu reloj registre la distancia real.** El bridge funciona como footpod para Garmin, Polar, Coros y Suunto.
- **Tener cada entreno en Strava** (o intervals.icu, Runalyze, SportTracks, Smashrun) automáticamente, con un mensaje en el
  móvil al terminar.
- **Repasar tus entrenos.** Cada uno en un gráfico con velocidad, inclinación, pulso y tiempos por kilómetro; totales;
  exportación en TCX, FIT y CSV.
- **Automatizar tu sala de entrenamiento** con Home Assistant: un ventilador a partir de 8 km/h o tus kilómetros del año en un
  panel.
- **Controlar la cinta desde cualquier sitio:** iniciar, parar, pausar, reanudar, velocidad e inclinación, con límites de
  seguridad.
- **Usar una tableta vieja como pantalla grande**, con números enormes, el programa y botones grandes.
- **No olvidar el mantenimiento:** un aviso para lubricar la cinta.

Las páginas web están en español, inglés, neerlandés, alemán, italiano, polaco y portugués (de Portugal y de Brasil).

## Cintas compatibles

- **Protocolos estándar:** FTMS (Bluetooth Fitness Machine Service) y FitShow, también los módulos FitShow "SW".
- **Protocolos de marca:** entre otros, WalkingPad, KingSmith, PitPat, Sperax, Merach, Domyos (Decathlon), Spirit, Sole, Echelon,
  LifeSpan, Wahoo KICKR RUN, Technogym MyRun y Bowflex.
- **Cintas y walking pads de la app PitPat** (nombre Bluetooth a menudo `PitPat-T01`): DeerRun (Q2 Urban, Z10, Z20), Superun/SupeRun, MJWW;
  modelos BA04, BA06-B1, BA09-B, BA10-B, BA16-B (desde la versión 0.21.4, ahora en beta).
- **Por Wi-Fi:** ProForm y NordicTrack con una consola iFit Wi-Fi antigua.
- **Cualquier otra cinta** con un sensor de zancada como Stryd, Zwift RunPod o Polar Stride: solo medir, no controlar.

No todas las cintas se pueden controlar por completo por Bluetooth. La
**[tabla completa (en inglés)](../README.md#supported-treadmills)** indica para cada modelo si funcionan la lectura (*Read*),
iniciar y parar (*Start / stop*), la velocidad (*Speed*) y la inclinación (*Incline*).

## Qué ESP32 comprar

| Placa | Busca | Conviene saber |
|---|---|---|
| **ESP32-S3 DevKit con PSRAM** (recomendada) | "ESP32-S3 DevKitC-1 N16R8" o "ESP32-S3-WROOM-1 N8R2" | La que más memoria tiene. Para una placa R8, usa el botón de instalación para 8 MB de PSRAM. |
| **ESP32 DevKit** (ESP32 clásico) | "ESP32 DevKitC", "ESP32-WROOM-32 development board" | Barata y fácil de encontrar. Suficiente para todo lo que hace hoy el bridge. |
| **ESP32-C3 mini** | "ESP32-C3 SuperMini" | Diminuta y muy barata. Antena pequeña: déjala a pocos metros de la cinta. |

No sirven: **ESP8266** y **ESP32-S2** (sin Bluetooth), **ESP32-C6 / H2** (aún sin firmware) ni las placas con menos de 4 MB de
flash. Para la primera instalación usa un **cable USB de datos**, no uno que solo cargue. Después vale cualquier cargador USB.
Coloca el bridge a una distancia de 2 a 5 metros de la cinta, no dentro de una estructura metálica.

## Primeros pasos

### 1. Instalar

Abre el **[instalador web](https://wouterjn.github.io/TreadmillBridge/)** en Chrome o Edge, conecta el ESP32 con un cable USB y
haz clic en *Install*. Después, el instalador te pide tu Wi-Fi y abre la página de configuración del bridge. ¿Prefieres `esptool`
o compilarlo tú? Consulta las [instrucciones en inglés](../README.md#1-flash-the-firmware).

### 2. Conectar al Wi-Fi

Si usaste el instalador web, ya está hecho. Si no, el bridge abre un punto de acceso sin contraseña, **`TreadmillBridge-XXXX`**.
Conecta el móvil; la página de configuración se abre sola (o ve a `http://192.168.4.1/setup`). Elige tu red, escribe su contraseña
y crea una **contraseña de administrador** de 8 a 64 caracteres para las páginas web.

Si más adelante el bridge pasa 45 segundos sin poder conectarse al Wi-Fi, el punto de acceso vuelve para que puedas arreglarlo.

### 3. Abrir el panel

Ve a `http://treadmill-bridge.local` o a la IP del bridge e inicia sesión como **`admin`** con tu contraseña. Las páginas usan
`http://`, es decir, sin cifrado: mantén el bridge en tu propia red y no lo hagas accesible desde internet.

Enciende la cinta; el bridge la encuentra por sí solo. Si hay varias cintas cerca, elige la tuya en
**Ajustes → Cinta y seguridad → Buscar**.

**¿No encuentra la cinta?** Comprueba que está encendida y que no está conectada a su propia app ni a otro móvil. Si sigue sin
aparecer, abre **Bridge → Informe de la cinta**, pulsa **Crear informe** (y **Examinar un dispositivo…**) y envíalo con
**Abrir un issue en GitHub**. No hace falta más para poder añadir tu cinta.

### 4. Home Assistant

En **Ajustes → Home Assistant** introduce tu broker MQTT, usuario y contraseña, guarda y reinicia. Aparece un dispositivo
**Treadmill Bridge** con sensores, controles, totales, programas, mantenimiento y actualizaciones de firmware. No hace falta YAML.

### 5. Apps

Conecta tu app de entrenamiento a **"&lt;cinta&gt; Bridge"** en lugar de a la propia cinta. Funciona con apps FTMS como Zwift y
Kinomap. La app de FitShow sigue funcionando con una cinta que hable FitShow. Si el FTMS de tu cinta es limitado, elige
**traducir siempre** en **Ajustes → Apps y relojes → FTMS para apps**.

### 6. Reloj deportivo (opcional)

Activa **Ajustes → Apps y relojes → Footpod para relojes**, guarda y reinicia. Enciende primero la cinta: el bridge solo es visible
mientras está conectado a ella. Después añade en el reloj un sensor de tipo *footpod* (*podómetro* en algunos relojes), elige el
bridge y pon el footpod como fuente de velocidad y distancia. No pueden usarlo los relojes que solo admiten footpods ANT+ ni el
Apple Watch.

El ESP32 admite 3 conexiones Bluetooth a la vez: la cinta y dos más entre app, reloj, banda de pulso y sensor de zancada.

### 7. Programas

Abre la pestaña **Programas**. Hay doce ejemplos incluidos. Pulsa **Iniciar**, o **Editar** para ver y cambiar un programa. También
puedes importar archivos `.zwo`, `.gpx`, `.xml` y `.txt`. Una línea consta de una duración o distancia, una velocidad y, si
quieres, una inclinación:

```
name: Cuestas e intervalos
5:00 5 1            5 minutos a 5 km/h, 1 % de inclinación
repeat 6
 1:00 9             seis veces 1 minuto a 9 km/h …
 2:00 5.5           … y 2 minutos a 5,5 km/h
end
10:00 6-8 2-6       progresivo: de 6 a 8 km/h y del 2 al 6 %
1km 10              un kilómetro a 10 km/h
20:00 hr 135 max 8  20 minutos a 135 pulsaciones, nunca a más de 8 km/h
5:00 4.5 0
```

### 8. Subidas y notificaciones (opcional)

En **Ajustes → Subidas y compartir**, abre un servicio y sigue los pasos: **Strava**, **intervals.icu**, **Runalyze**,
**SportTracks**, **Smashrun**, un **webhook** propio o una notificación por **ntfy**, **Pushover** o **Telegram**. Para Strava
necesitas tu propia aplicación de API, y desde junio de 2026 solo se puede crear con una suscripción de pago a Strava.
intervals.icu y Runalyze funcionan con una cuenta gratuita.

Los entrenos de 1 minuto o más se envían unos 2 minutos después de parar la cinta, cuando ya no hay ninguna app conectada. Para
algunos servicios el bridge se reinicia un momento y se queda unos 30 segundos sin Bluetooth.

### 9. Zwift por Wi-Fi y cuestas de Zwift (opcional)

- **Zwift por Wi-Fi:** actívalo en **Ajustes → Apps y relojes → Zwift por Wi-Fi**, guarda y reinicia. El bridge aparece entonces en
  la pantalla de emparejamiento de Zwift como una cinta en la red.
- **Cuestas de Zwift** (beta): activa **Ajustes → Apps y relojes → Cuestas de Zwift** y elige la **intensidad de las cuestas** (el
  50 % convierte una subida del 10 % en una inclinación del 5 %). Empareja el bridge en Zwift por Bluetooth, también como
  dispositivo controlable si Zwift lo ofrece. Zwift decide qué cuentas tienen esta función.

### Modo tableta

Toca **Tableta** en el menú o abre `http://treadmill-bridge.local/#tablet`. El modo tableta le pide al móvil o a la tableta que
mantenga la pantalla encendida. Si lo abres desde un marcador, puede que antes tengas que tocar la pantalla una vez. Si aun así se
apaga, pon el tiempo de apagado de pantalla del dispositivo en "nunca" mientras entrenas.

### Actualizaciones

El bridge busca una versión nueva cada semana. En **Bridge → Firmware** puedes comprobarlo al momento, instalar con un clic o elegir
el canal **beta**. Home Assistant muestra la misma actualización. Los cambios de cada versión están en el
[registro de cambios (en inglés)](../CHANGELOG.md).

## Capturas de pantalla

![Panel con un programa en marcha](screenshots/workout.png)

| Programas | Modo tableta |
|---|---|
| ![Programas y el editor](screenshots/programs.png) | ![Modo tableta](screenshots/tablet.png) |

![Un entreno anterior: gráfico, resumen y tiempos por kilómetro](screenshots/workout-chart.png)

## Seguridad

Estás controlando a distancia una cinta en movimiento. Por eso:

- Lleva la **llave de seguridad** de la cinta sujeta a la ropa y al alcance de la mano. El botón de parada de la consola y la llave
  de seguridad funcionan siempre, con independencia del bridge.
- **STOP** funciona sin contraseña en la página web (también con espacio o Esc), en el modo tableta, en Home Assistant y en las
  apps.
- **Hay cintas que el bridge no puede parar.** Si en la [tabla](../README.md#supported-treadmills) aparece — en *Start / stop*,
  STOP, la parada automática y el tiempo máximo no tienen efecto sobre la cinta: usa la consola. Una **Wahoo KICKR RUN** no se
  para hasta que empujas su palanca.
- **Parada automática** (**Ajustes → Cinta y seguridad**, desactivada de fábrica): si la cinta se inició desde el bridge, se para
  sola cuando la página o Home Assistant dejan de responder durante el tiempo que elijas. Actívala si un móvil o una tableta
  controlan la cinta y puede que nadie esté atento.
- Inicia la cinta a distancia solo si hay alguien encima o al lado.

## Cómo ayudar

- **Tu cinta, app, reloj o placa:** ¿funciona? Cuéntalo en un
  [informe de la cinta](https://github.com/WouterJN/TreadmillBridge/issues/new?template=treadmill_report.yml) o en las
  [conversaciones](https://github.com/WouterJN/TreadmillBridge/discussions).
- **Traducción:** ¿algo no suena bien? Las correcciones son bienvenidas. Los textos de las páginas web están en
  `firmware/web/i18n/es.json` y esta página es `docs/README.es.md`.
- **Ideas:** abre una [petición](https://github.com/WouterJN/TreadmillBridge/issues/new?template=feature_request.yml).

## Aviso legal y licencia

Este es un proyecto personal e independiente. No está afiliado a FitShow, Zwift, Kinomap, Strava ni a ningún fabricante de cintas,
ni cuenta con su respaldo. Todos los nombres de productos son marcas de sus propietarios. Úsalo bajo tu propia responsabilidad.
Licencia: [MIT](../LICENSE).
