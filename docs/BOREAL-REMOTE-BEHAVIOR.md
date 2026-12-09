# Boreal Remote — Especificação Funcional e Comportamental

> Documento de requisitos funcionais e comportamentais do Boreal Remote.  
> Público-alvo: agentes de desenvolvimento, QA e responsáveis pela evolução do produto.  
> Complementa `BOREAL-REMOTE-ARCHITECTURE.md`. Em caso de divergência técnica, preservar a arquitetura segura e registrar a decisão em ADR.

## 1. Propósito do documento

Este documento define **como o Boreal Remote deve se comportar para o usuário e diante de eventos do sistema**. Ele descreve fluxos, estados, regras de interação, respostas esperadas, tratamento de erros e critérios de aceite.

Não é apenas uma lista de funcionalidades. O agente deve implementar o comportamento descrito, incluindo estados intermediários, feedback visual, recuperação de falhas e proteção contra comandos acidentais.

## 2. Visão do produto

O Boreal Remote transforma um computador Windows em um host de desktop remoto acessível pela rede local. O usuário utiliza o navegador Microsoft Edge do Xbox Series S para visualizar e controlar o computador com o controle do console.

O produto deve parecer uma experiência de console, e não um painel administrativo feito para mouse e teclado.

### 2.1 Princípios de experiência

1. **Controle pelo gamepad primeiro:** toda função essencial deve ser utilizável sem mouse.
2. **Estado sempre visível:** conexão, sessão, áudio, vídeo e controle devem ter indicação clara.
3. **Ações previsíveis:** o mesmo botão não deve executar ações conflitantes no mesmo contexto.
4. **Segurança por padrão:** nenhuma conexão controla o Windows antes de ser autorizada.
5. **Falha segura:** desconexão ou erro deve interromper entradas e liberar teclas/botões mantidos.
6. **Recuperação compreensível:** explicar o que aconteceu e oferecer uma ação segura.
7. **Baixa latência sem sacrificar estabilidade:** evitar filas de comandos e buffers desnecessários.
8. **Configuração persistente:** preferências não sensíveis devem sobreviver a reinicializações.
9. **LAN sem nuvem:** o funcionamento básico não deve depender de serviços externos.
10. **Compatibilidade comprovada:** não apresentar como suportada uma função ainda não testada no Edge do Xbox.

## 3. Perfis e atores

### 3.1 Host Windows

É o computador que executa o backend Java e a engine nativa. O host:

- Exibe o PIN de pareamento.
- Autoriza ou rejeita dispositivos.
- Captura tela e áudio.
- Recebe comandos remotos.
- Executa somente ações autorizadas.
- Gerencia sessões e encerra conexões.
- Exibe diagnóstico e logs locais.

### 3.2 Cliente Xbox

É o navegador Edge do Xbox Series S. O cliente:

- Abre o endereço LAN do host.
- Realiza o pareamento.
- Reproduz áudio e vídeo.
- Lê o controle, caso a plataforma exponha a Gamepad API.
- Envia comandos de entrada.
- Exibe estado e mensagens.
- Permite encerrar a sessão.

### 3.3 Usuário local do Windows

É a pessoa diante do computador. Deve manter controle sobre o host e poder:

- Consultar conexões ativas.
- Encerrar imediatamente uma sessão.
- Revogar um dispositivo.
- Desabilitar controle remoto.
- Verificar erros e estado da engine.

A pessoa diante do Windows sempre deve ter uma forma local de interromper o controle remoto.

## 4. Estrutura de navegação e telas

A aplicação deve possuir as seguintes áreas:

1. **Inicialização e conexão**
2. **Pareamento**
3. **Dashboard**
4. **Desktop remoto**
5. **Launcher de aplicações**
6. **Configurações**
7. **Diagnóstico**
8. **Dispositivos autorizados**
9. **Ajuda e informações**

A interface deve usar navegação por foco, com destaque visual inequívoco do elemento selecionado.

### 4.1 Dashboard

O dashboard deve apresentar:

- Nome do host.
- Endereço local e porta.
- Estado do host.
- Estado da sessão.
- Estado do vídeo.
- Estado do áudio.
- Estado do controle.
- Resolução e FPS configurados.
- Ação principal para conectar ou retomar.
- Atalhos para Desktop, Aplicações, Configurações e Diagnóstico.

Não exibir token, PIN completo após expiração ou qualquer segredo.

### 4.2 Desktop remoto

A tela Desktop deve:

- Ocupar a maior área possível.
- Preservar a proporção da imagem.
- Exibir o cursor remoto.
- Evitar barras e elementos sobre o vídeo quando não necessários.
- Mostrar controles rápidos por sobreposição discreta.
- Permitir abrir o menu de sessão.
- Indicar quando o vídeo está pausado, reconectando ou sem sinal.
- Manter o foco e os comandos de gamepad sob controle explícito.

### 4.3 Launcher

O launcher deve apresentar apenas aplicações configuradas e autorizadas no host.

Cada item deve conter nome, ícone opcional, estado habilitado e ação de abrir. Se o aplicativo já estiver em execução, a interface poderá indicar esse estado quando o host conseguir identificá-lo com segurança.

Não permitir que o cliente digite ou envie caminhos de executáveis.

### 4.4 Configurações

Organizar as configurações por categorias:

- Transmissão.
- Áudio.
- Controle.
- Sessão.
- Rede.
- Segurança.
- Interface.

Alterações que possam interromper a sessão devem exibir aviso e pedir confirmação.

### 4.5 Diagnóstico

Exibir informações técnicas de leitura:

- Estado do backend.
- Estado da engine nativa.
- Estado do WebSocket.
- Estado do WebRTC.
- Estado da captura DXGI.
- Estado da captura WASAPI.
- FPS de captura e reprodução.
- Bitrate.
- RTT, jitter e perda de pacotes.
- Uso de CPU e GPU, quando disponível.
- Estado e identificação do gamepad, quando expostos pelo navegador.
- Último erro relevante.

Não mostrar informações sensíveis ou conteúdo de mensagens de autenticação.

## 5. Ciclo de vida da aplicação

### 5.1 Inicialização do host

Ao iniciar, o Boreal Remote deve executar a seguinte sequência:

1. Carregar configuração local.
2. Validar configuração e caminhos.
3. Verificar se o sistema operacional é suportado.
4. Inicializar serviços Java.
5. Preparar armazenamento local de credenciais e dispositivos.
6. Iniciar API e interface web.
7. Detectar interfaces de rede elegíveis.
8. Preparar a engine nativa, sem necessariamente iniciar captura.
9. Verificar disponibilidade da engine.
10. Exibir estado `READY` quando os componentes essenciais estiverem prontos.

Se um componente opcional falhar, o host deve informar a limitação sem encerrar serviços que ainda possam funcionar. Se um componente essencial falhar, o host deve entrar em `DEGRADED` ou `ERROR`, conforme a gravidade.

### 5.2 Estados do host

| Estado | Significado |
|---|---|
| `STARTING` | Inicializando |
| `READY` | Pronto para receber conexão |
| `PAIRING` | Pareamento em andamento |
| `SESSION_ACTIVE` | Sessão remota ativa |
| `DEGRADED` | Operação parcial, com limitação |
| `STOPPING` | Encerrando |
| `ERROR` | Falha que impede operação segura |

### 5.3 Encerramento do host

Ao encerrar:

1. Bloquear novas sessões.
2. Marcar sessão ativa como encerrando.
3. Liberar todas as entradas de mouse e teclado.
4. Encerrar tracks WebRTC.
5. Parar captura de áudio e vídeo.
6. Encerrar engine nativa de forma controlada.
7. Fechar WebSocket e conexões.
8. Persistir configurações e estado necessário.
9. Encerrar o backend.

Se a engine não responder, aplicar timeout e finalizar o processo filho de forma controlada. Registrar a falha.

## 6. Fluxo de acesso pelo Xbox

### 6.1 Primeiro acesso

1. O usuário inicia o Boreal Remote no Windows.
2. O host apresenta o endereço LAN para acesso.
3. O usuário abre o Edge no Xbox.
4. O usuário informa o endereço do host.
5. O navegador carrega a tela inicial.
6. A aplicação verifica conectividade com a API.
7. Se não houver dispositivo pareado, direciona para o pareamento.
8. Se já houver credencial válida, apresenta o dashboard ou a etapa de autenticação definida pelo mecanismo de sessão.

A interface não deve iniciar controle remoto automaticamente apenas por carregar a página.

### 6.2 Verificação de conectividade

A aplicação deve distinguir:

- Host inacessível.
- API disponível, mas engine indisponível.
- WebSocket indisponível.
- Certificado inválido ou não confiável.
- Sessão expirada.
- Dispositivo não autorizado.

Cada estado deve possuir mensagem específica e orientação prática. Não exibir apenas “Erro de conexão”.

## 7. Pareamento e autorização

### 7.1 Exibição do PIN

O host local gera PIN temporário e apresenta:

- PIN atual.
- Tempo restante.
- Estado de pareamento.
- Botão para cancelar ou gerar novo PIN.

O PIN deve expirar automaticamente e não pode ser reutilizado após sucesso ou expiração.

### 7.2 Inserção no Xbox

A tela de pareamento deve:

- Exibir campos ou teclado numérico amigável ao controle.
- Permitir apagar dígitos.
- Mostrar quantidade de dígitos inseridos sem expor o PIN do host.
- Permitir confirmar ou cancelar.
- Mostrar carregamento enquanto valida.
- Informar sucesso ou motivo genérico de rejeição.

Não revelar se um PIN específico está parcialmente correto.

### 7.3 Resultado do pareamento

Em caso de sucesso:

1. Criar credencial de dispositivo.
2. Associar dispositivo ao host.
3. Estabelecer sessão autenticada.
4. Redirecionar ao dashboard.
5. Registrar data e estado do pareamento no host.

Em caso de falha:

- Não criar sessão.
- Incrementar contador de tentativas.
- Aplicar limitação ou bloqueio temporário.
- Informar que a tentativa falhou sem revelar detalhes úteis a um atacante.

### 7.4 Dispositivos autorizados

No host, o usuário local deve poder:

- Ver dispositivos autorizados.
- Consultar nome amigável, data de pareamento e último acesso.
- Revogar um dispositivo.
- Revogar todos os dispositivos.
- Renomear um dispositivo, sem alterar sua identidade criptográfica.

A revogação deve invalidar imediatamente as sessões desse dispositivo.

## 8. Gerenciamento de sessão

### 8.1 Criação

A sessão somente pode ser criada se:

- O dispositivo estiver autorizado.
- O host estiver `READY`.
- Não existir outra sessão de controle exclusiva.
- A engine estiver disponível ou puder ser inicializada.
- A configuração de mídia for válida.

A aplicação deve criar um identificador de sessão aleatório e associar a identidade autenticada do dispositivo.

### 8.2 Estados da sessão

```text
IDLE
  └── CONNECTING
       ├── ACTIVE
       │    ├── RECONNECTING
       │    ├── CLOSING
       │    └── FAILED
       └── FAILED

CLOSING
  └── CLOSED
```

Significado:

| Estado | Comportamento |
|---|---|
| `IDLE` | Nenhuma sessão ativa |
| `CONNECTING` | Autenticação, sinalização e negociação |
| `ACTIVE` | Controle e mídia disponíveis |
| `RECONNECTING` | Tentativa limitada de recuperar conexão |
| `CLOSING` | Bloqueio de entradas e limpeza |
| `CLOSED` | Sessão encerrada normalmente |
| `FAILED` | Sessão interrompida por falha |

### 8.3 Sessão exclusiva

Na primeira versão, somente um cliente poderá controlar o host por vez.

Outros dispositivos autorizados poderão receber uma mensagem de sessão ocupada, mas não poderão assumir o controle automaticamente.

A transferência de controle deverá exigir ação explícita no host ou encerramento da sessão anterior.

### 8.4 Encerramento normal

Ao selecionar “Encerrar sessão”:

1. Exibir confirmação se houver risco de encerrar uma operação ativa.
2. Bloquear novos comandos.
3. Liberar teclas e botões pressionados.
4. Encerrar WebRTC.
5. Parar captura, caso não haja outra finalidade ativa.
6. Fechar WebSocket.
7. Invalidar o identificador de sessão.
8. Voltar ao dashboard.

O encerramento da sessão não deve desligar o Windows nem fechar aplicações abertas.

## 9. Streaming de vídeo

### 9.1 Início da transmissão

Ao iniciar Desktop remoto:

1. Validar sessão e autorização.
2. Verificar engine.
3. Selecionar monitor conforme configuração.
4. Iniciar captura DXGI.
5. Aplicar resolução e FPS configurados.
6. Codificar H.264.
7. Negociar WebRTC.
8. Aguardar track de vídeo no cliente.
9. Exibir o desktop quando o primeiro frame chegar.

Antes do primeiro frame, exibir estado “Conectando ao desktop”, não uma tela preta sem explicação.

### 9.2 Comportamento durante a transmissão

- Preservar proporção da imagem.
- Não esticar a imagem para preencher a tela.
- Manter o último frame apenas durante transições breves.
- Indicar perda de sinal se o fluxo parar.
- Atualizar métricas sem bloquear a reprodução.
- Priorizar frames recentes; não acumular fila antiga.
- Descartar frames atrasados quando necessário para manter baixa latência.

### 9.3 Mudança de resolução ou monitor

Se o usuário mudar monitor ou resolução:

1. Validar a nova configuração.
2. Informar que a transmissão poderá ser interrompida.
3. Reconfigurar captura e encoder.
4. Renegociar ou atualizar mídia conforme suporte da engine.
5. Retomar a reprodução.
6. Exibir erro e restaurar configuração anterior se falhar.

### 9.4 Falha de captura

Se DXGI falhar:

- Interromper o track afetado.
- Tentar recuperação limitada.
- Detectar mudança de display ou dispositivo.
- Informar o usuário.
- Não continuar indicando que o streaming está ativo quando não há frames.

## 10. Streaming de áudio

### 10.1 Comportamento padrão

O áudio do sistema deve estar habilitado por padrão.

Configuração inicial:

- Opus.
- Estéreo.
- 48 kHz.
- Transporte WebRTC.

O usuário deve poder silenciar o áudio na interface sem encerrar o vídeo.

### 10.2 Falha de áudio

Se a captura WASAPI falhar:

- Manter vídeo ativo, se possível.
- Indicar “Áudio indisponível”.
- Permitir tentar novamente.
- Detectar alteração do dispositivo de saída.
- Reinicializar captura com segurança.

### 10.3 Reprodução no navegador

A aplicação deve tratar políticas de autoplay. Se o navegador bloquear áudio:

- Exibir ação clara “Ativar áudio”.
- Solicitar interação explícita do usuário.
- Não considerar áudio ativo antes de confirmar reprodução.
- Não reiniciar o vídeo desnecessariamente.

## 11. Controle do desktop

### 11.1 Modos de operação

O produto terá dois modos principais:

**Modo Navegação**
- Navegar por cards, menus, botões e configurações da interface Boreal.
- Não enviar comandos de mouse/teclado ao Windows.
- Manter foco visual previsível.

**Modo Desktop**
- Exibir o desktop remoto.
- Direcionar analógicos e botões mapeados ao controle remoto.
- Permitir abrir o menu de ações sem perder a sessão.
- Exibir cursor e estado de entrada.

A mudança entre os modos deve ser explícita e visualmente indicada.

### 11.2 Cursor

O cursor deve:

- Mover-se proporcionalmente ao analógico.
- Ter velocidade configurável.
- Aplicar deadzone.
- Respeitar limites da área remota.
- Não saltar para posições aleatórias após reconexão.
- Ser ocultado ou suavizado quando o controle estiver inativo, se isso não prejudicar a usabilidade.

O movimento deve ser baseado em delta e limitado por taxa máxima.

### 11.3 Botões e cliques

- Clique curto gera pressionamento e liberação.
- Gatilho configurado como botão contínuo gera down enquanto pressionado e up ao soltar.
- Soltar o botão físico deve sempre liberar o botão remoto.
- Perder conexão deve liberar todos os botões.
- Repetição de eventos idênticos não deve criar cliques duplicados.
- O servidor deve ignorar comandos de sessão inválida.

### 11.4 Teclado

A aplicação deve oferecer:

- Mapeamento de botões para teclas comuns.
- Teclado virtual para texto.
- Atalhos predefinidos e seguros.
- Envio de pressionar e soltar.
- Limpeza de teclas mantidas ao trocar de modo.

O teclado virtual deve ser utilizável com foco e gamepad. O agente não deve enviar strings arbitrárias como comandos de shell.

### 11.5 Scroll

O analógico direito deve gerar scroll vertical e, se configurado, horizontal.

- Aplicar deadzone.
- Controlar velocidade.
- Evitar scroll excessivo em pequenos movimentos.
- Permitir inverter eixo nas configurações.

### 11.6 Mapeamento inicial do controle

| Entrada | Ação padrão |
|---|---|
| Analógico esquerdo | Mover cursor |
| Analógico direito | Scroll |
| A | Clique esquerdo |
| B | Clique direito / voltar conforme contexto |
| X | Enter |
| Y | Escape |
| LB | Alt + Tab |
| RB | Win + Tab |
| LT | Clique direito mantido |
| RT | Clique esquerdo mantido |
| D-pad | Navegação por foco ou ação contextual |
| Menu | Abrir menu de sessão |
| View | Alternar Dashboard / Desktop |

As ações são configuráveis. O agente deve evitar conflito entre navegação do navegador, navegação da interface e controle do desktop.

### 11.7 Perda de gamepad

Se o controle desconectar ou deixar de ser detectado:

1. Suspender envio de comandos.
2. Enviar `RELEASE_ALL` se a conexão permitir.
3. O host aplica timeout e libera entradas mesmo se a mensagem não chegar.
4. Mostrar “Controle desconectado”.
5. Continuar vídeo e áudio, se ativos.
6. Permitir reconectar sem recriar toda a sessão quando possível.

## 12. Launcher de aplicações

### 12.1 Listagem

O launcher deve carregar a lista permitida pelo host.

Cada aplicação pode apresentar:

- Nome.
- Ícone opcional.
- Descrição opcional.
- Estado habilitado.
- Estado em execução, quando confiável.

### 12.2 Abertura

Ao selecionar uma aplicação:

1. Enviar somente o ID cadastrado.
2. Validar sessão e permissão.
3. Resolver o executável na configuração local do host.
4. Validar caminho e existência.
5. Iniciar sem shell e sem argumentos arbitrários do cliente.
6. Retornar resultado.
7. Exibir “Aplicação iniciada” ou mensagem de falha.

### 12.3 Falhas

Tratar explicitamente:

- Aplicação desabilitada.
- Executável inexistente.
- Acesso negado.
- Falha ao iniciar.
- Aplicação já em execução.
- Caminho de configuração inválido.

Nunca revelar caminhos locais desnecessários ao cliente.

## 13. Menu rápido e ações do sistema

O menu rápido deve conter somente ações seguras e claramente identificadas:

- Voltar ao dashboard.
- Alternar modo de controle.
- Silenciar/ativar áudio.
- Mostrar/ocultar indicadores.
- Abrir teclado virtual.
- Encerrar sessão.

Operações de energia do Windows, como desligar e reiniciar, não devem estar no menu padrão da primeira versão. Se adicionadas futuramente, exigir confirmação explícita e autorização local configurável.

## 14. Configurações comportamentais

### 14.1 Vídeo

Valores iniciais:

- 1920 × 1080.
- 30 FPS.
- H.264.
- 6 Mbps.

O usuário pode ajustar bitrate e, futuramente, resolução/FPS conforme capacidade do host e cliente.

A interface deve indicar quando uma alteração exige reinicialização ou renegociação.

### 14.2 Áudio

- Áudio habilitado por padrão.
- Controle de mute independente do vídeo.
- Estado de dispositivo de saída.
- Opção para tentar reinicializar captura.

### 14.3 Controle

- Sensibilidade do cursor.
- Deadzone dos analógicos.
- Velocidade de scroll.
- Perfil de mapeamento.
- Inversão de eixos.
- Ação dos botões configurável dentro de uma lista permitida.

### 14.4 Persistência

Persistir preferências não sensíveis em arquivo local. Segredos, chaves e tokens devem ser protegidos por armazenamento adequado ao Windows, preferencialmente DPAPI ou mecanismo equivalente.

Se um arquivo de configuração estiver inválido:

- Não sobrescrever silenciosamente.
- Criar backup do arquivo inválido.
- Carregar defaults seguros.
- Informar o usuário e registrar o erro.

## 15. Desconexões e recuperação

### 15.1 Perda de WebSocket

- Suspender imediatamente novos comandos.
- Liberar entradas no host por timeout.
- Manter mídia somente se a política de sessão permitir e a autenticação continuar válida.
- Tentar reconectar com backoff limitado.
- Revalidar sessão antes de aceitar comandos.
- Se exceder o limite, encerrar a sessão.

### 15.2 Perda de WebRTC

- Manter interface e WebSocket se disponíveis.
- Mostrar “Reconectando transmissão”.
- Tentar renegociação limitada.
- Não enviar comandos de controle se o usuário não puder ver o desktop, salvo ação explícita de recuperação.
- Encerrar a sessão se não recuperar no prazo configurado.

### 15.3 Queda da engine nativa

- Backend detecta processo encerrado ou IPC indisponível.
- Interrompe a sessão de mídia.
- Libera entradas remotas.
- Marca engine como indisponível.
- Tenta reiniciar uma vez ou conforme política configurada.
- Informa o usuário.
- Não entrar em loop infinito de reinicialização.

### 15.4 Queda do backend

O cliente deve informar que o host deixou de responder. Não continuar enviando comandos em fila para execução posterior. Ao recuperar conexão, exigir validação da sessão e descartar comandos antigos.

### 15.5 Retomada

Uma reconexão não deve executar ações que foram enviadas antes da queda. Somente comandos novos, autenticados e associados à sessão atual podem ser processados.

## 16. Segurança comportamental

Regras que não podem ser flexibilizadas:

- Nenhum controle antes de pareamento e autorização.
- Nenhuma execução arbitrária de comandos.
- Nenhum acesso a caminhos de executáveis enviados pelo cliente.
- Nenhum comando de sessão antiga.
- Nenhum evento de entrada sem limite de taxa.
- Nenhuma tecla ou botão pode permanecer pressionado após timeout.
- Revogação encerra sessões imediatamente.
- Sessão exclusiva por padrão.
- Operações sensíveis exigem confirmação.
- Não contornar UAC, UIPI, desktop seguro ou DRM.
- Não expor tokens, PINs ou segredos em logs.
- Não abrir acesso remoto à internet por padrão.

## 17. Mensagens e estados visuais

Usar linguagem simples, curta e acionável.

| Situação | Mensagem sugerida |
|---|---|
| Host disponível | “Computador disponível” |
| Pareamento necessário | “Conecte este dispositivo ao Boreal Remote” |
| PIN incorreto | “Não foi possível validar o código” |
| Sessão ocupada | “O computador já está sendo controlado” |
| Conectando | “Conectando ao computador…” |
| Primeiro frame pendente | “Preparando transmissão…” |
| Streaming ativo | “Transmitindo” |
| Áudio indisponível | “Vídeo ativo; áudio indisponível” |
| Controle não detectado | “Controle não detectado pelo navegador” |
| Reconectando | “Conexão interrompida. Tentando reconectar…” |
| Sessão encerrada | “Sessão encerrada” |
| Dispositivo revogado | “Este dispositivo não está mais autorizado” |
| Certificado não confiável | “O navegador não confia no certificado deste host” |
| Engine indisponível | “O serviço de captura não está disponível” |

Mensagens não devem expor stack traces, caminhos internos, detalhes de tokens ou informações que facilitem ataques.

## 18. Acessibilidade e usabilidade em TV

- Elementos focáveis com ordem lógica.
- Foco visual com contraste suficiente.
- Área clicável grande.
- Texto legível a distância.
- Nenhuma função essencial dependente de hover.
- Navegação consistente com D-pad e analógicos.
- Feedback visual e sonoro opcional para ações.
- Evitar animações que prejudiquem desempenho.
- Respeitar preferências de movimento reduzido quando disponíveis.
- Manter botões de ação em posições consistentes.
- Exibir confirmação para ações destrutivas ou que encerram a sessão.

## 19. Telemetria e logs

Registrar eventos operacionais:

- Inicialização e encerramento.
- Pareamento bem-sucedido ou rejeitado.
- Criação e término de sessão.
- Mudança de estado da engine.
- Falhas de captura e áudio.
- Estado de WebRTC.
- Desconexões e reconexões.
- Revogação de dispositivo.
- Erros de launcher.

Não registrar:

- PIN em texto claro.
- Token de sessão.
- Cookies.
- Chaves privadas.
- Conteúdo digitado pelo usuário.
- Payloads sensíveis.

Os logs devem possuir níveis (`ERROR`, `WARN`, `INFO`, `DEBUG`) e rotação/tamanho máximo configuráveis.

## 20. Critérios de aceite por fluxo

### Fluxo A — Acesso inicial

- Host iniciado e pronto.
- Xbox abre URL LAN.
- Aplicação informa que precisa de pareamento.
- Nenhum comando remoto é aceito antes da autorização.

### Fluxo B — Pareamento

- PIN válido autoriza dispositivo.
- PIN expirado ou incorreto é rejeitado.
- Tentativas são limitadas.
- Dispositivo aparece na lista local do host.
- Dispositivo pode ser revogado.

### Fluxo C — Controle

- O navegador identifica o controle, se suportado.
- Interface exibe estado dos botões e analógicos.
- Comandos válidos chegam ao backend.
- Mouse e teclado executam ações autorizadas.
- Desconexão libera entradas pressionadas.

### Fluxo D — Streaming

- Captura inicia após autorização.
- Primeiro frame é exibido.
- Vídeo mantém proporção.
- Áudio é reproduzido após interação necessária.
- Métricas refletem o estado real.
- Falha de áudio não derruba vídeo desnecessariamente.

### Fluxo E — Launcher

- Apenas aplicações autorizadas aparecem.
- Cliente envia ID, não caminho.
- Host valida e inicia aplicação.
- Falhas são apresentadas sem expor detalhes internos.

### Fluxo F — Encerramento

- Usuário encerra sessão.
- Comandos são bloqueados.
- Entradas são liberadas.
- Tracks e recursos são encerrados.
- Host volta a `READY`.
- Aplicações abertas no Windows permanecem abertas.

### Fluxo G — Falha de rede

- Comandos param imediatamente.
- Entradas são liberadas por mecanismo de segurança do host.
- Comandos antigos não são reproduzidos após reconexão.
- Sessão é retomada somente após reautenticação/validação.

## 21. Estratégia de testes

### 21.1 Testes unitários

Cobrir:

- Transições de estado de sessão.
- Validação de comandos.
- Autorização e revogação.
- Regras do launcher.
- Timeout de sessão.
- Configuração e defaults.
- Mapeamento de botões.
- Liberação de entradas.

### 21.2 Testes de integração

Cobrir:

- REST e WebSocket.
- Autenticação.
- IPC com engine simulada.
- Reinício da engine.
- Falha e reconexão.
- Persistência de configurações.
- Limites de mensagens e rate limiting.

### 21.3 Testes de hardware

Executar em Windows real:

- Captura DXGI em diferentes monitores.
- Mudança de resolução.
- Bloqueio e desbloqueio da sessão.
- Mudança do dispositivo de áudio.
- WASAPI Loopback.
- Codificação H.264 por hardware e software.
- Liberação de entradas.

### 21.4 Testes obrigatórios no Xbox

Não substituir por testes no Edge desktop.

Validar fisicamente:

- Abertura HTTP/HTTPS.
- Confiança do certificado.
- `navigator.getGamepads()`.
- Eventos de conexão e desconexão.
- Botões, D-pad, eixos e gatilhos.
- Navegação por foco.
- Reprodução de H.264 e Opus via WebRTC.
- Autoplay e ativação de áudio.
- WebSocket seguro.
- Perda de foco e retorno à página.

Registrar modelo de console, versão do sistema/navegador quando disponível, data do teste e resultados. Não assumir suporte futuro sem nova validação.

## 22. Ordem de implementação orientada ao comportamento

1. Criar tela de diagnóstico e validar acesso pelo Xbox.
2. Validar se o controle é exposto à página.
3. Implementar navegação por foco.
4. Implementar pareamento e autorização.
5. Implementar sessão e estados visuais.
6. Implementar comandos de mouse e teclado.
7. Implementar liberação e timeout de entradas.
8. Implementar launcher com allowlist.
9. Implementar captura DXGI.
10. Implementar captura WASAPI.
11. Implementar WebRTC e reprodução.
12. Implementar recuperação, telemetria e configurações.
13. Refinar UX e empacotamento.

A validação do gamepad deve ocorrer antes de assumir que o controle será a única forma de navegação no Xbox.

## 23. Instruções obrigatórias para o agente

Antes de implementar uma funcionalidade:

1. Identificar o fluxo de usuário afetado.
2. Identificar estados e transições envolvidos.
3. Verificar autorização e limites de segurança.
4. Definir comportamento de sucesso, falha, timeout e desconexão.
5. Criar ou atualizar testes.
6. Implementar feedback visual correspondente.
7. Atualizar documentação.

Ao concluir:

- Informar quais comportamentos foram implementados.
- Informar testes executados e resultados.
- Informar limitações não validadas em hardware real.
- Não afirmar que o Xbox suporta uma API sem teste no console.
- Não remover mecanismos de segurança para facilitar testes.
- Não simular sucesso de operação nativa que não foi realmente executada.

### Definition of Done

Uma funcionalidade está concluída somente quando:

- O fluxo feliz funciona.
- Erros e desconexões possuem comportamento definido.
- Nenhuma entrada fica presa após falha.
- A autorização é aplicada no servidor, não apenas no frontend.
- Os testes pertinentes passam.
- O feedback visual corresponde ao estado real.
- A documentação foi atualizada.
- Compatibilidade específica do Xbox foi validada ou explicitamente marcada como pendente.

## 24. Referências relacionadas

- Especificação técnica e arquitetura: `BOREAL-REMOTE-ARCHITECTURE.md`
- Windows Desktop Duplication: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/desktop-dup-api
- Windows SendInput: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput
- WASAPI Loopback: https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording
- Gamepad API: https://developer.mozilla.org/en-US/docs/Web/API/Gamepad_API
- WebRTC: https://developer.mozilla.org/en-US/docs/Web/API/WebRTC_API

---

## 25. Diretriz final de comportamento

O Boreal Remote deve proporcionar uma experiência de desktop remoto simples e previsível no Xbox:

1. O usuário abre o endereço local.
2. Pareia o console de forma segura.
3. Visualiza o estado do computador.
4. Inicia a transmissão de tela e áudio.
5. Alterna para o modo Desktop.
6. Controla o Windows pelo gamepad.
7. Abre aplicações autorizadas.
8. Encerra a sessão quando desejar.

Em qualquer falha, o sistema deve priorizar a segurança do host: interromper comandos, liberar entradas, encerrar recursos comprometidos e explicar ao usuário o que ocorreu.

**Regra central:** a interface nunca deve indicar que uma ação foi executada antes de receber confirmação do componente responsável; o estado apresentado deve refletir o estado real do host, da sessão, da engine e da mídia.
