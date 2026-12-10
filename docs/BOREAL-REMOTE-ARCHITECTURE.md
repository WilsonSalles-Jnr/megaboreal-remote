# Boreal Remote — Especificação Técnica e Guia de Implementação

> Documento de referência para agentes de desenvolvimento.  
> Objetivo: orientar arquitetura, implementação, decisões técnicas, segurança e critérios de aceite do Boreal Remote.

## 1. Visão geral

O **Boreal Remote** é uma aplicação de acesso remoto à área de trabalho Windows pela rede local. O computador Windows atua como host e o Xbox Series S como cliente, acessando a aplicação pelo navegador Microsoft Edge do console.

O usuário deverá conseguir:

- Visualizar a área de trabalho completa do Windows.
- Controlar mouse e teclado pelo controle do Xbox.
- Abrir aplicações autorizadas.
- Ouvir o áudio reproduzido pelo Windows.
- Ajustar qualidade e configurações da transmissão.
- Encerrar a sessão e revogar dispositivos pareados.

### 1.1 Requisitos iniciais

| Item | Decisão |
|---|---|
| Nome | Boreal Remote |
| Host | Windows 10/11, sessão de usuário interativa |
| Cliente | Xbox Series S, Microsoft Edge |
| Rede | Rede local (LAN), sem dependência de nuvem |
| Backend | Java 21 + Spring Boot 4.x |
| Build | Maven multi-module |
| Frontend | TypeScript + Vite |
| Captura de vídeo | Windows Desktop Duplication API (DXGI) |
| Captura de áudio | WASAPI Loopback |
| Codificação de vídeo | H.264 |
| Codificação de áudio | Opus, estéreo, 48 kHz |
| Transporte de mídia | WebRTC |
| Comunicação de comandos | WebSocket seguro |
| Automação Windows | User32 / SendInput, integrada por JNA |
| Controle virtual XInput | Gamepad API → `GAMEPAD_STATE` → adaptador ViGEmBus (protótipo) |
| Engine de mídia | Processo nativo C++ |
| Resolução inicial | 1920 × 1080 |
| Taxa inicial | 30 FPS |
| Bitrate inicial de vídeo | 6 Mbps, ajustável |
| Persistência inicial | Arquivos locais e memória; sem banco obrigatório |

**Importante:** versões exatas de Spring Boot, JNA, compilador C++, libwebrtc e demais dependências devem ser verificadas quanto à compatibilidade no momento da implementação. Não inventar versões nem presumir compatibilidade.

## 2. Objetivos e limites

### 2.1 Objetivos da primeira versão

1. Acessar o dashboard do host pelo Edge do Xbox.
2. Parear o Xbox com o host por PIN temporário.
3. Detectar o controle Xbox no navegador, se o Edge do console disponibilizar a Gamepad API.
4. Enviar comandos de controle ao backend.
5. Controlar mouse e teclado do Windows.
6. Capturar a tela em 1080p30.
7. Capturar áudio do sistema.
8. Transmitir vídeo e áudio por WebRTC.
9. Encerrar comandos com segurança em desconexões.

### 2.2 Fora do escopo inicial

- Acesso pela internet ou relay em nuvem.
- Multiusuário com controle simultâneo.
- Contorno de UAC, telas seguras ou mecanismos de proteção do Windows.
- Captura garantida de conteúdo protegido por DRM.
- Execução arbitrária de comandos ou scripts enviados pelo navegador.
- Compatibilidade garantida com todos os jogos e mecanismos de anti-cheat.

A primeira versão deve priorizar jogos e aplicações compatíveis com controle Xbox via dispositivo virtual. Mouse/teclado via `SendInput` permanece como modo desktop secundário.

## 3. Arquitetura

A arquitetura deve separar domínio, casos de uso, adaptadores, transporte web e engine nativa.

### 3.1 Componentes

- **Xbox / Edge:** interface, Gamepad API, WebRTC Player e comunicação WSS.
- **Spring Boot:** API, pareamento, sessões, autorização, sinalização WebRTC, comandos e configuração.
- **Engine C++:** captura DXGI, captura WASAPI, codificação e transporte WebRTC.
- **Windows:** desktop interativo, aplicações, áudio, mouse e teclado.

### 3.2 Responsabilidades por tecnologia

| Tecnologia | Responsabilidade |
|---|---|
| Java 21 | Lógica principal, domínio, sessões e orquestração |
| Spring Boot | API HTTP, segurança, configuração e ciclo de vida |
| Spring WebSocket | Comandos, eventos e sinalização |
| JNA | Integração Java com APIs nativas pontuais do Windows |
| User32 / SendInput | Entrada de mouse e teclado |
| DXGI Desktop Duplication | Captura acelerada da área de trabalho |
| WASAPI Loopback | Captura do áudio reproduzido pelo dispositivo padrão |
| C++ / Windows SDK | Engine de mídia nativa |
| libwebrtc | Negociação e transporte de tracks WebRTC |
| H.264 | Codificação de vídeo |
| Opus | Codificação de áudio |
| TypeScript + Vite | Frontend |
| Gamepad API | Leitura do controle no navegador |

### 3.3 Princípio de mídia

Não enviar frames JPEG ou vídeo bruto pelo WebSocket. WebSocket deve ser reservado a comandos, eventos, telemetria e sinalização.

Vídeo e áudio devem ser enviados como tracks WebRTC, com negociação de codecs, ICE, DTLS e SRTP.

A engine nativa deve implementar um endpoint WebRTC real. Não basta capturar vídeo e disponibilizar arquivos ou buffers ao Spring.

### 3.4 Isolamento da engine

Na primeira versão, executar a engine C++ como processo separado do processo Java.

Comunicação Java ↔ engine por Named Pipes do Windows, por exemplo:

`\\\\.\\pipe\\boreal-remote-media`

O IPC deve transportar somente comandos, estado e telemetria. Não transportar mídia bruta pelo pipe.

Essa separação permite reiniciar a engine sem reiniciar o backend e reduz o impacto de falhas nativas.

## 4. Estrutura do repositório

```text
boreal-remote/
├── pom.xml
├── README.md
├── CONTRIBUTING.md
├── SECURITY.md
├── .gitignore
│
├── boreal-remote-domain/
│   └── src/main/java/com/boreal/remote/domain/
│       ├── session/
│       ├── device/
│       ├── input/
│       ├── media/
│       ├── application/
│       ├── security/
│       └── exception/
│
├── boreal-remote-application/
│   └── src/main/java/com/boreal/remote/application/
│       ├── session/
│       ├── pairing/
│       ├── input/
│       ├── streaming/
│       ├── audio/
│       ├── launcher/
│       ├── system/
│       └── ports/
│
├── boreal-remote-infrastructure/
│   └── src/main/java/com/boreal/remote/infrastructure/
│       ├── windows/
│       │   ├── input/
│       │   ├── process/
│       │   └── display/
│       ├── media/
│       ├── ipc/
│       ├── security/
│       ├── websocket/
│       └── configuration/
│
├── boreal-remote-web/
│   └── src/main/java/com/boreal/remote/web/
│       ├── controller/
│       ├── websocket/
│       ├── dto/
│       ├── handler/
│       └── exception/
│
├── boreal-remote-app/
│   └── src/main/java/com/boreal/remote/
│       ├── BorealRemoteApplication.java
│       └── config/
│
├── boreal-remote-native/
│   ├── CMakeLists.txt
│   ├── include/
│   └── src/
│       ├── capture/
│       ├── audio/
│       ├── encoder/
│       ├── webrtc/
│       ├── ipc/
│       └── main.cpp
│
├── boreal-remote-frontend/
│   ├── package.json
│   ├── index.html
│   └── src/
│       ├── app/
│       ├── components/
│       ├── gamepad/
│       ├── input/
│       ├── media/
│       ├── services/
│       ├── stores/
│       └── styles/
│
├── boreal-remote-installer/
│   ├── scripts/
│   └── packaging/
│
└── docs/
    ├── ARCHITECTURE.md
    ├── SECURITY.md
    ├── PROTOCOLS.md
    ├── WINDOWS-INTEGRATION.md
    ├── XBOX-COMPATIBILITY.md
    └── DEVELOPMENT-PLAN.md
```

### 4.1 Dependências entre módulos Java

```text
boreal-remote-app
 ├── boreal-remote-web
 ├── boreal-remote-infrastructure
 └── boreal-remote-application

boreal-remote-web
 └── boreal-remote-application

boreal-remote-infrastructure
 └── boreal-remote-application

boreal-remote-application
 └── boreal-remote-domain
```

Regras obrigatórias:

- `domain` não depende de Spring, JNA, WebSocket ou infraestrutura.
- `application` define casos de uso e portas/interfaces.
- `infrastructure` implementa portas.
- `web` adapta HTTP/WebSocket aos casos de uso.
- `app` compõe e inicializa a aplicação.
- Frontend e engine nativa não são dependências Maven.
- Evitar dependências circulares.
- Não colocar regras de negócio em controllers.

## 5. Modelo de domínio

Entidades e objetos de valor iniciais:

```text
session/
  RemoteSession
  SessionId
  SessionStatus

device/
  RemoteDevice
  DeviceId
  DeviceStatus

input/
  InputCommand
  MouseCommand
  KeyboardCommand
  GamepadState

media/
  StreamingConfiguration
  MediaStatus

application/
  AllowedApplication

security/
  PairingCredential
```

A sessão deve ter estados explícitos, por exemplo:

`CREATED → AUTHENTICATED → CONNECTING → STREAMING → CLOSING → CLOSED`

Falhas devem levar a um estado terminal controlado, com liberação de entradas pressionadas e limpeza dos recursos.

## 6. Portas de aplicação

Criar interfaces no módulo `application`, sem expor tipos específicos de JNA ou C++.

Exemplos conceituais:

```java
public interface InputAutomationPort {
    void moveMouse(double deltaX, double deltaY);
    void mouseButton(MouseButton button, boolean pressed);
    void key(KeyCode key, boolean pressed);
    void scroll(double deltaX, double deltaY);
    void releaseAll();
}
```

```java
public interface MediaEnginePort {
    void start(StreamingConfiguration configuration);
    void stop();
    MediaEngineStatus status();
}
```

```java
public interface ApplicationLauncherPort {
    List<AllowedApplication> listAllowed();
    void launch(ApplicationId applicationId);
}
```

```java
public interface PairingPort {
    PairingChallenge createChallenge();
    PairingResult verify(String challengeId, String pin);
    void revoke(DeviceId deviceId);
}
```

As assinaturas podem ser refinadas durante a implementação, preservando o isolamento arquitetural.

## 7. Integração nativa Windows

### 7.1 Mouse e teclado

Usar `SendInput` como mecanismo preferencial de entrada. JNA pode ser utilizado para integrações pontuais, desde que estruturas e alinhamentos nativos sejam mapeados corretamente.

Não assumir que métodos de alto nível do JNA cobrem todas as estruturas necessárias de `SendInput`. Validar tamanhos, alinhamento, `INPUT`, `MOUSEINPUT` e `KEYBDINPUT` para a arquitetura alvo.

Requisitos:

- Movimento relativo e absoluto de mouse, com conversão correta de coordenadas.
- Clique pressionado e liberado.
- Teclas pressionadas e liberadas.
- Scroll vertical e horizontal.
- Controle de repetição.
- Liberação global de entradas mantidas ao encerrar ou perder a sessão.
- Lista permitida de teclas e botões.
- Limites de frequência e validação de payload.

**Limitação de segurança do Windows:** `SendInput` está sujeito à User Interface Privilege Isolation (UIPI). Não prometer controle de processos com nível de integridade superior, UAC ou desktop seguro. Não tentar contornar essas proteções.

### 7.2 Captura de tela

Implementar na engine C++ com Windows SDK e DXGI Desktop Duplication.

Fluxo:

1. Enumerar adaptadores e monitores.
2. Selecionar monitor.
3. Criar dispositivo D3D11.
4. Criar `IDXGIOutputDuplication`.
5. Adquirir frame com `AcquireNextFrame`.
6. Processar textura GPU.
7. Redimensionar conforme configuração.
8. Entregar frame ao encoder.
9. Liberar frame corretamente.
10. Recuperar a captura em mudanças de resolução, bloqueio ou perda do dispositivo.

Parâmetros iniciais:

| Parâmetro | Valor |
|---|---|
| Resolução de saída | 1920 × 1080 |
| FPS alvo | 30 |
| Codec | H.264 |
| Bitrate inicial | 6 Mbps |
| Perfil inicial | Perfil amplamente compatível |
| Aceleração | GPU, quando disponível |

Considerar fallback de codificação por software caso o hardware não suporte a configuração negociada.

### 7.3 Captura de áudio

Implementar WASAPI Loopback na engine nativa.

Etapas:

1. Identificar endpoint de renderização padrão.
2. Inicializar `IAudioClient` em modo compartilhado.
3. Habilitar `AUDCLNT_STREAMFLAGS_LOOPBACK`.
4. Ler buffers de áudio.
5. Converter formato para PCM aceito pelo encoder.
6. Codificar Opus.
7. Publicar track de áudio WebRTC.

Configuração:

| Parâmetro | Valor |
|---|---|
| Codec | Opus |
| Canais | 2 |
| Frequência | 48 kHz |
| Origem | Formato PCM do endpoint |
| Transporte | WebRTC |

Tratar mudança de dispositivo padrão, dispositivo indisponível, silêncio e reinicialização do endpoint.

## 8. Protocolo IPC da engine

Usar Named Pipes locais com ACL restrita ao usuário que executa o host. O pipe deve validar o processo/cliente e não aceitar conexões arbitrárias.

Mensagens JSON delimitadas por newline ou framing binário explícito. Definir tamanho máximo, timeout, versão do protocolo e validação de schema.

Comandos iniciais:

- `START_STREAM`
- `STOP_STREAM`
- `RESTART_STREAM`
- `SET_BITRATE`
- `SET_RESOLUTION`
- `SET_AUDIO_ENABLED`
- `GET_STATUS`
- `SHUTDOWN`

Exemplo:

```json
{
  "protocolVersion": 1,
  "requestId": "unique-request-id",
  "type": "START_STREAM",
  "payload": {
    "width": 1920,
    "height": 1080,
    "fps": 30,
    "videoCodec": "H264",
    "videoBitrate": 6000000,
    "audioCodec": "OPUS",
    "audioChannels": 2,
    "audioSampleRate": 48000
  }
}
```

Resposta:

```json
{
  "protocolVersion": 1,
  "requestId": "unique-request-id",
  "type": "ENGINE_STATUS",
  "payload": {
    "status": "RUNNING",
    "video": true,
    "audio": true
  }
}
```

Nunca enviar vídeo ou áudio bruto por esse canal.

## 9. Frontend Xbox

Usar TypeScript + Vite, sem framework obrigatório. Priorizar compatibilidade e simplicidade.

### 9.1 Estrutura

```text
src/
├── app/
│   ├── bootstrap.ts
│   └── router.ts
├── components/
│   ├── RemoteToolbar.ts
│   ├── ConnectionStatus.ts
│   ├── DesktopPlayer.ts
│   ├── VirtualKeyboard.ts
│   └── GamepadIndicator.ts
├── gamepad/
│   ├── GamepadManager.ts
│   ├── GamepadMapper.ts
│   ├── GamepadNavigation.ts
│   └── GamepadProfile.ts
├── input/
│   ├── MouseController.ts
│   ├── KeyboardController.ts
│   └── InputDispatcher.ts
├── media/
│   ├── WebRTCClient.ts
│   ├── AudioManager.ts
│   └── MediaStats.ts
├── services/
│   ├── ApiClient.ts
│   ├── WebSocketClient.ts
│   └── PairingService.ts
├── stores/
│   ├── SessionStore.ts
│   └── SettingsStore.ts
└── styles/
    ├── global.css
    ├── dashboard.css
    └── remote.css
```

### 9.2 Regras de UX

- Projetar primeiro para TV e proporção 16:9.
- Botões grandes e espaçados.
- Tipografia legível a distância.
- Foco visual sempre explícito.
- Toda ação principal acessível pelo controle.
- Não depender de hover ou mouse.
- Evitar menus pequenos e scroll excessivo.
- Incluir modo Desktop e modo Navegação.
- Permitir configuração de deadzone e velocidade do cursor.
- Tratar foco perdido, suspensão da página e retorno ao primeiro plano.

### 9.3 Gamepad API: risco obrigatório de validação

A disponibilidade da Gamepad API no Edge desktop não garante que o Edge do Xbox exponha o controle do console à página.

Antes de desenvolver o mapeamento completo, criar uma página de diagnóstico que:

- Chame `navigator.getGamepads()`.
- Registre `gamepadconnected` e `gamepaddisconnected`.
- Exiba quantidade de controles.
- Exiba `id`, `mapping`, `axes` e estado dos botões.
- Exiba valores analógicos em tempo real.
- Registre perda de foco e visibilidade.
- Permita testar D-pad, gatilhos e botões.

Se o controle não for exposto à página, investigar os eventos de navegação nativos do Edge no console e documentar a limitação. Não assumir que existe uma API alternativa sem teste.

### 9.4 Mapeamento inicial

| Controle | Ação |
|---|---|
| Analógico esquerdo | Movimento do cursor |
| Analógico direito | Scroll |
| A | Clique esquerdo |
| B | Clique direito / voltar, conforme contexto |
| X | Enter |
| Y | Escape |
| LB | Alt + Tab |
| RB | Win + Tab |
| LT | Clique direito contínuo |
| RT | Clique esquerdo contínuo |
| D-pad | Navegação de foco |
| Menu | Menu de ações |
| View | Alternar dashboard / desktop |

O mapeamento deve ser configurável e contextual. Não permitir que o mesmo botão gere simultaneamente uma ação de navegação e uma ação de desktop.

### 9.5 Gamepad polling

- Usar `requestAnimationFrame` enquanto a página estiver ativa.
- Não enviar estado completo do controle em taxa ilimitada.
- Aplicar deadzone configurável.
- Detectar transições de pressionado/liberado.
- Enviar eixos com frequência limitada e controlada.
- Enviar estados de botão de forma confiável.
- Ao desconectar, perder foco ou encerrar a sessão, enviar `RELEASE_ALL`.
- O servidor também deve aplicar timeout de segurança, pois o cliente pode não conseguir enviar a liberação.

## 10. API HTTP e WebSocket

### 10.1 REST

| Método | Endpoint | Finalidade |
|---|---|---|
| GET | `/api/v1/system/status` | Estado do host |
| POST | `/api/v1/pairing` | Validar pareamento |
| POST | `/api/v1/sessions` | Criar sessão |
| DELETE | `/api/v1/sessions/current` | Encerrar sessão |
| GET | `/api/v1/applications` | Listar aplicações autorizadas |
| POST | `/api/v1/applications/{id}/launch` | Abrir aplicação autorizada |
| GET | `/api/v1/settings` | Consultar configurações |
| PUT | `/api/v1/settings` | Atualizar configurações |

### 10.2 WebSocket

Endpoint proposto:

`wss://host-local:8085/ws/remote`

Tipos de mensagem:

- `MOUSE_MOVE`
- `MOUSE_BUTTON`
- `KEYBOARD`
- `SCROLL`
- `GAMEPAD_STATE`
- `RELEASE_ALL`
- `RTC_OFFER`
- `RTC_ANSWER`
- `ICE_CANDIDATE`
- `RTC_CONNECTED`
- `RTC_DISCONNECTED`
- `SESSION_STATUS`
- `ENGINE_STATUS`
- `ERROR`

Toda mensagem deve conter tipo, versão de protocolo, identificador de sessão e payload validado.

Exemplo:

```json
{
  "version": 1,
  "type": "MOUSE_MOVE",
  "sessionId": "session-id",
  "payload": {
    "deltaX": 12.5,
    "deltaY": -8.2
  }
}
```

Definir limites para tamanho de mensagem, frequência de eventos, tipos aceitos e valores numéricos. Rejeitar NaN, infinito, coordenadas fora dos limites e teclas não permitidas.

### 10.3 WebRTC

O WebSocket transporta somente a sinalização. A mídia deve trafegar por WebRTC.

Implementar:

- Offer/answer.
- ICE candidates.
- Negociação de codecs.
- Track de vídeo H.264.
- Track de áudio Opus.
- Métricas via `getStats()`.
- Reconexão e encerramento.
- Tratamento de `autoplay` e políticas de áudio do navegador.

Validar se o Edge do Xbox suporta os codecs e parâmetros negociados. Ter fallback documentado quando necessário.

## 11. Segurança

A aplicação controla a sessão Windows. Segurança é requisito central.

### 11.1 Pareamento

Fluxo:

1. O host gera PIN temporário.
2. O PIN é exibido localmente no Windows.
3. O Xbox informa o PIN.
4. O host valida o PIN com limite de tentativas.
5. O host cria credencial de dispositivo.
6. A sessão é autorizada.
7. O usuário pode revogar o dispositivo.

Requisitos:

- PIN aleatório, temporário e de uso limitado.
- Rate limiting e bloqueio temporário.
- Tokens aleatórios, revogáveis e armazenados com segurança.
- Sessão de controle exclusiva inicialmente.
- Nunca guardar token em `localStorage`.
- Cookies `HttpOnly`, `Secure` e `SameSite` quando aplicável.
- Validação estrita de Origin no WebSocket.
- Proteção CSRF nos endpoints autenticados por cookie.
- Segredos fora do repositório.
- Logs sem PIN, token ou dados sensíveis.

### 11.2 HTTPS local

Preparar HTTPS desde o início. APIs modernas de navegador podem exigir contexto seguro.

Não presumir que o Xbox confiará em uma CA criada pelo host. Validar experimentalmente:

- Abertura da URL HTTPS.
- Confiança do certificado.
- WebSocket seguro.
- WebRTC.
- Gamepad API.
- Reprodução de áudio.

Não orientar o usuário a ignorar avisos de certificado como solução de produção.

### 11.3 Rede

- Bind em interface LAN configurada, não expor por padrão à internet.
- Firewall do Windows limitado ao perfil/rede privada e porta necessária.
- Não abrir port forwarding no roteador.
- Não usar STUN/TURN externo na configuração local inicial.
- Documentar portas e regras de firewall.
- Preferir ICE host candidates para LAN, quando a topologia permitir.

### 11.4 Execução no Windows

Executar Java e engine nativa na sessão interativa do usuário logado. Não executar captura de desktop como serviço Windows na sessão 0.

Não tentar contornar UAC, desktop seguro, UIPI ou controles de acesso do Windows.

### 11.5 Launcher

Não criar endpoint de execução arbitrária, como `/api/execute`.

Manter catálogo de aplicações autorizadas, com ID, nome, caminho validado e estado habilitado. O cliente envia apenas o ID. O backend resolve o caminho a partir da configuração confiável e inicia o processo sem shell ou interpretação de comandos.

Exemplo de configuração:

```yaml
applications:
  - id: notepad
    name: Notepad
    executable: "C:/Windows/System32/notepad.exe"
    enabled: true
  - id: steam
    name: Steam
    executable: "C:/Program Files (x86)/Steam/steam.exe"
    enabled: true
```

Validar caminho, existência do executável e permissões. Não aceitar caminhos arbitrários enviados pelo cliente.

## 12. Configuração inicial

Exemplo conceitual de `application.yml`:

```yaml
server:
  address: 0.0.0.0
  port: 8085
  ssl:
    enabled: true

boreal:
  network:
    lan-only: true

  streaming:
    width: 1920
    height: 1080
    fps: 30
    video-codec: H264
    video-bitrate: 6000000
    audio-enabled: true
    audio-codec: OPUS
    audio-channels: 2
    audio-sample-rate: 48000

  input:
    enabled: true
    mouse-sensitivity: 1.0
    deadzone: 0.15
    max-events-per-second: 120

  session:
    max-controller-sessions: 1
    idle-timeout-seconds: 60

  native-engine:
    executable: "./native/boreal-media-engine.exe"
    pipe-name: "boreal-remote-media"
    startup-timeout-seconds: 15
```

O endereço `0.0.0.0` só deve ser utilizado com firewall e autenticação configurados. Em produção, oferecer seleção explícita da interface de rede e modo LAN restrito.

## 13. Desempenho e observabilidade

Metas iniciais, a validar em hardware real:

| Métrica | Meta |
|---|---:|
| Resolução | 1920 × 1080 |
| Captura | 30 FPS |
| Bitrate de vídeo | 6 Mbps |
| Áudio | Opus estéreo 48 kHz |
| Latência de comando na LAN | Alvo inferior a 50 ms |
| Reconexão | Automática e controlada |

Não tratar metas como garantias.

Exibir no dashboard de diagnóstico:

- FPS de captura.
- FPS de envio e reprodução.
- Bitrate de vídeo e áudio.
- Latência de entrada.
- RTT WebRTC.
- Jitter.
- Perda de pacotes.
- Uso de CPU e GPU.
- Estado da engine.
- Estado de áudio e vídeo.
- Motivo da última desconexão.

## 14. Plano de implementação

### Fase 1 — Fundação

- Criar Maven multi-module.
- Criar aplicação Spring Boot.
- Criar dashboard estático.
- Configurar acesso pela LAN.
- Implementar endpoint de saúde.
- Testar acesso pelo Edge do Xbox.

**Aceite:** dashboard acessível pelo console.

### Fase 2 — Prova de conceito Gamepad

- Criar página de diagnóstico.
- Ler `navigator.getGamepads()`.
- Exibir botões e eixos.
- Testar D-pad e gatilhos.
- Verificar eventos de conexão e desconexão.
- Documentar resultado real no Xbox.

**Aceite:** evidência de quais entradas do controle chegam ao JavaScript do Edge do console.

**Bloqueio:** não avançar para implementação completa do controle se o navegador não expuser os eventos necessários; investigar e documentar alternativas antes de prosseguir.

### Fase 3 — Automação Windows

- Implementar adaptador `SendInput`.
- Criar protocolo de comandos.
- Implementar movimento de mouse.
- Implementar clique e scroll.
- Implementar teclado.
- Implementar `RELEASE_ALL`.
- Criar launcher por allowlist.

**Aceite:** controlar o desktop pelo Xbox sem streaming.

### Fase 3.5 — Controle virtual XInput

- Enviar `GAMEPAD_STATE` com eixos, botões e timestamp.
- Criar porta `GamepadAutomationPort`.
- Implementar adaptador ViGEmBus/Xbox 360 como protótipo.
- Validar botões, analógicos e gatilhos em um teste de gamepad no Windows.
- Documentar substituição por driver mantido antes de distribuição.

**Aceite:** um jogo ou utilitário de teste reconhece o controle virtual como Xbox 360.

### Fase 4 — Captura e encoder

- Criar projeto C++ com CMake.
- Implementar DXGI.
- Capturar monitor.
- Redimensionar para 1080p.
- Codificar H.264.
- Implementar IPC.
- Integrar ciclo de vida pelo Java.

**Aceite:** engine captura e codifica 1080p30 de forma estável.

### Fase 5 — Áudio e WebRTC

- Implementar WASAPI Loopback.
- Codificar Opus.
- Integrar libwebrtc.
- Implementar sinalização.
- Negociar tracks.
- Reproduzir áudio e vídeo no Xbox.

**Aceite:** transmissão audiovisual simultânea no console.

### Fase 6 — Segurança e estabilidade

- Pareamento.
- Autenticação e revogação.
- HTTPS.
- Validação de Origin.
- Rate limiting.
- Recuperação da engine.
- Tratamento de desconexões.
- Liberação de entradas.

**Aceite:** sessão autorizada e recuperação segura de falhas.

### Fase 7 — Produto

- Launcher visual.
- Configurações de vídeo e áudio.
- Perfis de controle.
- Instalador.
- Inicialização automática opcional.
- Logs e diagnóstico.
- Documentação do usuário.

**Aceite:** aplicação utilizável no cotidiano.

## 15. Testes de aceitação

| Teste | Resultado esperado |
|---|---|
| Acesso LAN | Dashboard abre no Xbox |
| Pareamento correto | Sessão autorizada |
| PIN incorreto | Acesso negado e tentativa contabilizada |
| Gamepad conectado | Controle identificado, se suportado pelo Edge |
| Analógico esquerdo | Cursor movimenta |
| Analógico direito | Scroll funciona |
| Botão A | Clique esquerdo |
| Teclado virtual | Texto chega ao Windows |
| Captura DXGI | Frames atualizados |
| Áudio WASAPI | Áudio do sistema capturado |
| WebRTC | Áudio e vídeo reproduzidos |
| Perda de conexão | Entradas são liberadas |
| Revogação | Dispositivo perde acesso |
| Engine encerrada | Backend detecta falha e interrompe sessão |
| Aplicação não autorizada | Launcher rejeita execução |
| Entrada malformada | Comando rejeitado |

Teste obrigatório: desconectar o Xbox enquanto um botão ou tecla estiver pressionado. O host deve liberar as entradas por timeout de segurança, mesmo se o evento `RELEASE_ALL` não chegar.

## 16. Regras para o agente de desenvolvimento

O agente deve seguir estas regras durante todo o projeto:

1. Ler este documento antes de implementar ou alterar arquitetura.
2. Preservar a separação dos módulos Maven.
3. Não adicionar dependências sem justificar necessidade e compatibilidade.
4. Não colocar lógica de negócio em controllers.
5. Não permitir execução arbitrária de comandos do sistema.
6. Não enviar mídia bruta por WebSocket ou Named Pipe.
7. Não presumir compatibilidade do Edge do Xbox: validar no console.
8. Não presumir que a Gamepad API do Edge desktop funciona no Xbox.
9. Não executar captura de desktop na sessão 0.
10. Não contornar UAC, UIPI ou desktop seguro.
11. Implementar liberação de todas as entradas em desconexões e falhas.
12. Criar testes para regras de domínio, autorização e protocolos.
13. Documentar limitações de hardware, navegador e codecs.
14. Manter configurações sensíveis fora do Git.
15. Atualizar a documentação quando uma decisão arquitetural mudar.
16. Preferir implementações pequenas, testáveis e reversíveis.
17. Não declarar uma funcionalidade concluída sem executar os testes aplicáveis.
18. Registrar decisões relevantes em ADRs (`docs/adr/`).

### 16.1 Definition of Done

Uma tarefa só pode ser considerada concluída quando:

- O código compila.
- Os testes pertinentes passam.
- A validação de segurança foi realizada quando aplicável.
- Não há segredo ou credencial no repositório.
- A documentação foi atualizada.
- Limitações conhecidas estão registradas.
- O comportamento foi testado no ambiente aplicável.
- Não há promessa de compatibilidade não verificada.

## 17. Riscos técnicos conhecidos

| Risco | Mitigação |
|---|---|
| Gamepad não exposto no Edge Xbox | Prova de conceito na Fase 2 |
| Certificado local não confiável no Xbox | Testar HTTPS antes de depender de APIs seguras |
| Codec H.264/Opus incompatível | Validar negociação e manter fallback documentado |
| Falha DXGI após mudança de monitor | Detectar e recriar duplicação |
| Dispositivo WASAPI muda | Detectar endpoint e reinicializar captura |
| UIPI impede entrada | Documentar limitação; não contornar |
| Conteúdo DRM não capturado | Documentar restrição |
| Latência de rede | Métricas WebRTC e ajuste de bitrate |
| Engine nativa falha | Processo isolado, watchdog e encerramento seguro |
| Página perde foco | Suspender comandos e liberar entradas |

## 18. Referências oficiais

- Spring Boot — requisitos: https://docs.spring.io/spring-boot/system-requirements.html
- Windows Desktop Duplication API: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/desktop-dup-api
- Windows `SendInput`: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput
- WASAPI Loopback: https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording
- Gamepad API: https://developer.mozilla.org/en-US/docs/Web/API/Gamepad_API
- WebRTC API: https://developer.mozilla.org/en-US/docs/Web/API/WebRTC_API
- WebRTC codecs: https://developer.mozilla.org/en-US/docs/Web/Media/Guides/Formats/WebRTC_codecs
- JNA: https://github.com/java-native-access/jna
- CMake: https://cmake.org/documentation/
- WebRTC Native: https://webrtc.googlesource.com/src/

---

## 19. Diretriz final

O Boreal Remote deve ser desenvolvido incrementalmente, começando pela validação de acesso LAN e compatibilidade real do controle no Edge do Xbox.

A prioridade não é produzir rapidamente uma interface completa, mas provar os riscos técnicos centrais:

1. O Xbox consegue acessar o host.
2. O navegador consegue receber os comandos do controle.
3. O Windows consegue executar os comandos autorizados.
4. O host consegue capturar e codificar vídeo e áudio.
5. O Xbox consegue reproduzir os tracks WebRTC.

Somente depois dessas provas de conceito a implementação deve avançar para o produto completo.

**Princípio do projeto:** Java coordena e governa; a engine nativa captura e transmite; o navegador apresenta e recebe os comandos; o Windows executa somente ações autorizadas.
