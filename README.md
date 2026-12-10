# Boreal Remote

Aplicação para acessar jogos e a área de trabalho Windows pela rede local. O computador Windows atua como host e o Xbox Series S como cliente, acessando a aplicação pelo navegador Microsoft Edge do console. O foco principal é transmitir vídeo/áudio e enviar o estado do gamepad para um controle virtual XInput no host.

> **Status:** dashboard, diagnóstico de gamepad, controle por `SendInput`, engine nativa e sinalização WebRTC implementados. O modo principal agora é gamepad → controle virtual XInput; áudio WebRTC e pareamento ainda estão pendentes.

## Arquitetura

| Componente | Tecnologia |
|---|---|
| Backend | Java 21 + Spring Boot 4.x (Maven multi-module) |
| Frontend | HTML/CSS/JS estático (servido pelo backend) |
| Captura de vídeo | Windows Desktop Duplication API (DXGI) — engine C++ |
| Captura de áudio | WASAPI Loopback — engine C++ (PCM capturado; feed WebRTC pendente) |
| Mídia | WebRTC — sinalização implementada; vídeo em validação, áudio pendente |
| Comandos | WebSocket (autenticação/HTTPS pendentes) |
| Automação Windows | User32 / SendInput via JNA (modo desktop) |
| Controle de jogos | Gamepad API → `GAMEPAD_STATE` → controle virtual XInput |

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

> **Atenção:** se a página indicar que a Gamepad API não está disponível, o controle do console não poderá ser lido pela web — isso é uma limitação do Edge no Xbox e deve ser documentada antes de depender do controle remoto.

### Sessão remota

`/remote.html` é o modo principal para jogos: o frontend envia `GAMEPAD_STATE` com eixos/botões em tempo real e o host traduz esse estado para um controle virtual XInput.

Para o modo legado de desktop (mouse/teclado via `SendInput`), use:

```text
/remote.html?mode=desktop
```

### Controle virtual XInput

O modo `vigem-x360` usa ViGEmBus para criar um controle Xbox 360 virtual. É necessário instalar o ViGEmBus no host e disponibilizar `vigemclient.dll` para o JNA — neste checkout de desenvolvimento, a DLL compilada está em `native/vigemclient.dll` e `boreal.gamepad.library` aponta para ela. Para desativar o controle virtual, configure:

```yaml
boreal:
  gamepad:
    mode: disabled
```

ViGEmBus está arquivado/upstream EOL; trate esse adaptador como protótipo e avalie uma alternativa mantida antes de distribuição.

Neste checkout, `native/vigemclient.dll` foi compilada localmente a partir do `ViGEmClient` v1.21.222.0 (`Release_DLL|x64`) e copiada para `native/`. Em outra máquina, instale o driver pelo winget (`ViGEm.ViGEmBus`) e aponte `boreal.gamepad.library` para uma `vigemclient.dll` compatível.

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
  gamepad:
    mode: vigem-x360   # disabled | vigem-x360
    library: ./native/vigemclient.dll
    max-events-per-second: 120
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
- **Vídeo WebRTC em validação** — a engine nativa compilada com `BOREAL_WEBRTC=ON` existe, mas a reprodução no Xbox ainda precisa ser confirmada.
- **Áudio WebRTC pendente** — WASAPI captura PCM, mas `WebRtcTransport::pushAudio()` ainda não alimenta a track; o áudio pode sair como silêncio.
- **Controle virtual é protótipo** — `vigem-x360` depende de ViGEmBus/EOL; compatibilidade com jogos e anti-cheat não está garantida.
- **Modo desktop preservado** — `/remote.html?mode=desktop` continua enviando mouse/teclado via `SendInput`.

## Documentação

- `docs/BOREAL-REMOTE-ARCHITECTURE.md` — especificação técnica e plano de implementação
- `docs/BOREAL-REMOTE-BEHAVIOR.md` — requisitos funcionais e comportamentais
