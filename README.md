# Boreal Remote

Acesso remoto à área de trabalho Windows pela rede local. O computador Windows atua como host e o Xbox Series S como cliente, acessando a aplicação pelo navegador Microsoft Edge do console.

> **Status:** Fase 1–2 implementadas. Dashboard, endpoint de status e página de diagnóstico de gamepad disponíveis. Pareamento, controle e streaming ainda não implementados.

## Arquitetura

| Componente | Tecnologia |
|---|---|
| Backend | Java 21 + Spring Boot 4.x (Maven multi-module) |
| Frontend | HTML/CSS/JS estático (servido pelo backend) |
| Captura de vídeo | Windows Desktop Duplication API (DXGI) — engine C++ (pendente) |
| Captura de áudio | WASAPI Loopback — engine C++ (pendente) |
| Mídia | WebRTC — H.264 + Opus (pendente) |
| Comandos | WebSocket seguro (pendente) |
| Automação Windows | User32 / SendInput via JNA (pendente) |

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

## Uso pelo Xbox

1. Descubra o IP do host na rede local (`ipconfig` → IPv4).
2. No Xbox, abra o **Microsoft Edge**.
3. Acesse `http://<ip-do-host>:8085`.

### Dashboard

A tela inicial exibe o estado do host, sessão, vídeo, áudio e configuração de transmissão, com atualização automática a cada 3 segundos.

### Diagnóstico de gamepad

Acesse `/gamepad.html` (botão **Diagnóstico** no dashboard) para validar se o Edge do Xbox expõe a Gamepad API:

- Mostra `navigator.getGamepads()` disponível ou não
- Lista controles conectados com `id` e `mapping`
- Eixos e botões em tempo real
- Log de conexão/desconexão e eventos de foco/visibilidade

> **Atenção:** se a página indicar que a Gamepad API não está disponível, o controle do console não poderá ser lido pela web — isso é uma limitação do Edge no Xbox e deve ser documentada antes de implementar o controle remoto.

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
    width: 1920
    height: 1080
    fps: 30
    video-codec: H264
    video-bitrate: 6000000
    audio-enabled: true
  session:
    max-controller-sessions: 1
```

## Engine nativa (boreal-remote-native)

A engine C++ (`boreal-media-engine.exe`) é responsável por captura DXGI, encode H.264 e, na Fase 5, WASAPI + WebRTC. O backend Java a gerencia como subprocesso e fala com ela por **dois named pipes unidirecionais** derivados de `boreal.native-engine.pipe-name`:

- `\\.\pipe\<nome>-cmd` — comandos JSON-lines do Java para a engine (inclui `SIGNAL` para WebRTC)
- `\\.\pipe\<nome>-evt` — respostas, `ENGINE_STATUS` e `WEBRTC_EVENT` da engine para o Java

Separar as direções evita o deadlock de leitura/escrita concorrentes num único handle de pipe síncrono. Mídia nunca trafega por esses pipes.

### Build da engine (requer MSVC + CMake)

```powershell
cd boreal-remote-native
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
# gera build/Release/boreal-media-engine.exe
```

Para incluir o transporte WebRTC (libwebrtc) e o caminho de áudio WASAPI, compile com `-DBOREAL_WEBRTC=ON` e aponte `WEBRTC_SDK_ROOT` para um SDK libwebrtc pré-compilado.

Copie o `.exe` para `boreal-remote-app/native/` ou ajuste `boreal.native-engine.executable`.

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
- **Sem vídeo real ainda** — a engine C++ está escrita mas não compilada nesta máquina (falta MSVC/CMake); o fake-engine simula o protocolo.
- **Sinalização WebRTC implementada** — `/remote.html` já cria `RTCPeerConnection` e troca SDP/ICE via `/ws/remote` → pipe → engine; falta apenas a engine real com libwebrtc (`BOREAL_WEBRTC=ON`) para a mídia fluir de fato.
- **Controle já funciona** — `/remote.html` envia mouse/teclado/gamepad via WebSocket + SendInput (Fase 3).

## Documentação

- `docs/BOREAL-REMOTE-ARCHITECTURE.md` — especificação técnica e plano de implementação
- `docs/BOREAL-REMOTE-BEHAVIOR.md` — requisitos funcionais e comportamentais
