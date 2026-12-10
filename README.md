# Boreal Remote

Aplicação para acessar jogos e a área de trabalho Windows pela rede local. O computador Windows atua como host e o Xbox Series S (ou celular) como cliente, acessando a aplicação pelo navegador. O foco principal é transmitir vídeo/áudio via WebRTC e enviar o estado do gamepad para um controle virtual XInput no host.

> **Status:** streaming WebRTC funcional — vídeo 720p, áudio Opus e gamepad → controle virtual X360 validados no Xbox Edge e navegadores mobile. Pendentes: pareamento, reconexão de sessão e migração do adaptador ViGEm (EOL).

## Como usar

### 1. Preparar o host (Windows)

```powershell
# Build completo (Java + engine nativa já compilada em native/)
.\mvnw.cmd clean install

# Subir a aplicação (porta 8085)
java -jar boreal-remote-app/target/boreal-remote-app-0.0.1-SNAPSHOT.jar
```

Libere a porta no firewall (perfil **privado** apenas):

```powershell
New-NetFirewallRule -DisplayName "Boreal Remote" -Direction Inbound -LocalPort 8085 -Protocol TCP -Profile Private -Action Allow
```

Para jogos, instale o **ViGEmBus** (`winget install ViGEm.ViGEmBus`) e mantenha `native/vigemclient.dll` no lugar — sem isso o gamepad não vira controle virtual.

### 2. Conectar o cliente

1. Descubra o IP do host: `ipconfig` → IPv4 (ex.: `192.168.1.117`).
2. No Xbox, abra o **Microsoft Edge** (ou no celular, o navegador).
3. Acesse `http://<ip-do-host>:8085/remote.html` — **sem parâmetros** para modo gamepad.
4. **Clique uma vez na tela** (ou pressione um botão do controle) para desbloquear o áudio — política de autoplay do navegador.

### 3. Modos de uso

| URL | Modo | Entrada |
|---|---|---|
| `/remote.html` | **Jogos** (padrão) | Gamepad → controle virtual XInput |
| `/remote.html?mode=desktop` | Desktop | Mouse/teclado via `SendInput` |
| `/gamepad.html` | Diagnóstico | Mostra se a Gamepad API está exposta |

No modo jogos, o status do gamepad mostra `Detectado: <nome> · TX n` — o contador `TX` confirma que os estados estão chegando ao host. Para validar o controle virtual no Windows: `Win+R` → `joy.cpl` → deve aparecer "Controlador XBOX 360 para Windows".

### 4. Boas práticas

- **Jogo em borderless/janela** — o DXGI não captura fullscreen exclusivo (tela preta). No Project64/N64, use modo janela sem bordas.
- **Feche o Edge completamente** ao trocar de versão — a página pode vir do cache.
- **Áudio**: ganho de software 0.5× aplicado no host (`kAudioGain` em `main.cpp`); se ficar alto/baixo, ajuste lá.
- **Resolução**: atualmente 720p@30 / 4 Mbps para teste de latência (`application.yml`); reverter para 1920x1080 / 6 Mbps quando desejado.

## Arquitetura

| Componente | Tecnologia |
|---|---|
| Backend | Java 21 + Spring Boot 4.x (Maven multi-module) |
| Frontend | HTML/CSS/JS estático (servido pelo backend) |
| Captura de vídeo | Windows Desktop Duplication API (DXGI) — engine C++ |
| Captura de áudio | WASAPI Loopback (float32/int16/int32) — engine C++ |
| Mídia | WebRTC (vídeo VP8/Opus, ADM customizado alimentado por WASAPI) |
| Comandos | WebSocket (autenticação/HTTPS pendentes) |
| Automação Windows | User32 / SendInput via JNA (modo desktop) |
| Controle de jogos | Gamepad API → `GAMEPAD_STATE` → ViGEmBus → XInput |

## Módulos

```
boreal-remote-domain/         Modelo de domínio (sem Spring)
boreal-remote-application/    Casos de uso e portas (interfaces)
boreal-remote-infrastructure/ Adaptadores: Windows, IPC, segurança
boreal-remote-web/            REST, WebSocket, frontend estático
boreal-remote-app/            Composition root (main + application.yml)
```

## Pré-requisitos

- **JDK 21+** (testado com Java 26)
- **Maven** (ou usar `./mvnw.cmd`)
- Windows 10/11 para as funções de captura/controle (o dashboard funciona em qualquer SO)

## Build

```bash
# Windows
.\mvnw.cmd clean install

# Linux/macOS
./mvnw clean install
```

O executável é gerado em `boreal-remote-app/target/boreal-remote-app-0.0.1-SNAPSHOT.jar`.

## Execução

```bash
java -jar boreal-remote-app/target/boreal-remote-app-0.0.1-SNAPSHOT.jar
```

A aplicação sobe em `http://<ip-do-host>:8085` e fica disponível na rede local (`0.0.0.0`).

### Liberar o firewall do Windows

Libere a porta **8085** apenas no perfil de rede **privada**:

```powershell
New-NetFirewallRule -DisplayName "Boreal Remote" -Direction Inbound -LocalPort 8085 -Protocol TCP -Profile Private -Action Allow
```

## Dashboard e diagnóstico

- `/` — dashboard com estado do host, sessão, vídeo, áudio e configuração de transmissão (auto-refresh 3s).
- `/gamepad.html` — diagnóstico da Gamepad API do navegador: lista controles, eixos/botões em tempo real e eventos de foco. Use para confirmar que o Edge do Xbox expõe o controle antes de depender dele.

## API

| Método | Endpoint | Descrição |
|---|---|---|
| GET | `/api/v1/system/status` | Estado do host, sessão, mídia e transmissão |
| GET | `/api/v1/health` | Alias do status (health check) |

Exemplo de resposta:

```json
{
  "hostStatus": "READY",
  "sessionStatus": null,
  "mediaStatus": "IDLE",
  "video": false,
  "audio": false,
  "streamingResolution": "1920x1080",
  "streamingFps": 30,
  "lastError": null
}
```

## Configuração

`boreal-remote-app/src/main/resources/application.yml`:

```yaml
server:
  address: 0.0.0.0   # acesso LAN; restringir via firewall
  port: 8085

boreal:
  streaming:
    width: 1280     # 720p temporário p/ teste de latência; usar 1920 p/ 1080p
    height: 720
    fps: 30
    video-codec: H264
    video-bitrate: 4000000   # 6000000 em 1080p
    audio-enabled: true
    audio-codec: OPUS
    audio-channels: 2
    audio-sample-rate: 48000
  input:
    enabled: true
    mouse-sensitivity: 1.0
    deadzone: 0.15
    max-events-per-second: 120
  gamepad:
    mode: vigem-x360   # disabled | vigem-x360
    library: ./native/vigemclient.dll
    max-events-per-second: 120
  session:
    max-controller-sessions: 1
    idle-timeout-seconds: 60
  native-engine:
    executable: "./native/boreal-media-engine.exe"
    pipe-name: "boreal-remote-media"
    startup-timeout-seconds: 15
```

## Engine nativa (boreal-remote-native)

A engine C++ (`boreal-media-engine.exe`) é responsável por captura DXGI, encode de vídeo, WASAPI loopback e o transporte WebRTC (vídeo + áudio Opus). O backend Java a gerencia como subprocesso e fala com ela por **dois named pipes unidirecionais** derivados de `boreal.native-engine.pipe-name`:

- `\\.\pipe\<nome>-cmd` — comandos JSON-lines do Java para a engine (inclui `SIGNAL` para WebRTC)
- `\\.\pipe\<nome>-evt` — respostas, `ENGINE_STATUS` e `WEBRTC_EVENT` da engine para o Java

Separar as direções evita o deadlock de leitura/escrita concorrentes num único handle de pipe síncrono. Mídia nunca trafega por esses pipes.

### Build da engine com WebRTC (requer MSVC + CMake + SDK libwebrtc)

O build com libwebrtc usa o diretório `build-webrtc` já configurado neste checkout (`WEBRTC_SDK_ROOT=C:/Users/WinADM/third_party/webrtc-sdk/webrtc`):

```powershell
cd boreal-remote-native
cmake --build build-webrtc --config Release --target boreal-media-engine
# gera build-webrtc/Release/boreal-media-engine.exe
```

Após compilar, copie o exe para `native/` na raiz do projeto (ou ajuste `boreal.native-engine.executable`) e reinicie a aplicação.

O áudio passa por um `AudioDeviceModule` customizado (`BorealAudioDeviceModule` em `WebRtcTransport.cpp`) alimentado pelo `WasapiLoopback`; features de APM para voz (EC/NS/AGC/highpass) ficam desabilitadas via `AudioOptions` para não suprimir música/áudio de jogo.

### Engine fake para desenvolvimento

Sem toolchain nativo, é possível testar o IPC com o fake-engine em Node.js:

```powershell
java -jar boreal-remote-app/target/boreal-remote-app-0.0.1-SNAPSHOT.jar `
  --boreal.native-engine.executable="C:\Program Files\nodejs\node.exe" `
  --boreal.native-engine.args="C:\caminho\boreal-remote-native\tools\fake-engine.js"
```

Ele implementa o mesmo protocolo (`START_STREAM`, `STOP_STREAM`, `GET_STATUS`, `SET_BITRATE`, `SHUTDOWN`) e reporta status simulado — útil para validar o adapter, o watchdog e o `/api/v1/system/status` sem captura real.

## Limitações conhecidas

- **HTTP apenas** — HTTPS será adicionado antes de depender de APIs que exigem contexto seguro.
- **Sem pareamento ainda** — qualquer dispositivo na LAN pode criar sessão (pareamento é Fase 6).
- **Fullscreen exclusivo não capturado** — jogos em fullscreen true (sem borderless) ficam pretos no DXGI; usar modo janela/borderless.
- **Autoplay de áudio** — o navegador exige um gesto do usuário (clique/botão) antes de tocar o áudio.
- **WebSocket sem reconexão** — se o WS cair, a sessão morre e a página precisa ser recarregada (o peer WebRTC reconecta sozinho, mas a sessão Java não).
- **Controle virtual é protótipo** — `vigem-x360` depende de ViGEmBus/EOL; compatibilidade com jogos e anti-cheat não está garantida.
- **Modo desktop preservado** — `/remote.html?mode=desktop` continua enviando mouse/teclado via `SendInput`.

## Documentação

- `docs/BOREAL-REMOTE-ARCHITECTURE.md` — especificação técnica e plano de implementação
- `docs/BOREAL-REMOTE-BEHAVIOR.md` — requisitos funcionais e comportamentais
