# ADR 0001 — Controle de jogos via gamepad virtual XInput

## Status

Aceito como protótipo.

## Contexto

O objetivo principal do Boreal Remote é transmitir jogos do Windows para o navegador do Xbox. Para muitos jogos, mouse/teclado via `SendInput` não é suficiente: eles esperam um dispositivo XInput reconhecido como controle Xbox.

## Decisão

- O frontend envia snapshots completos do Gamepad API no tipo `GAMEPAD_STATE`.
- O backend valida sessão e rate limit antes de despachar o estado.
- `GamepadAutomationPort` isola o dispositivo virtual de mouse/teclado.
- O primeiro adaptador implementado é `ViGEmX360GamepadAdapter`, usando ViGEmBus para expor um Xbox 360 Controller virtual.
- `/remote.html?mode=desktop` preserva o comportamento anterior de mouse/teclado via `SendInput`.

## Consequências

- Jogos compatíveis com XInput podem receber entrada nativa de gamepad.
- ViGEmBus está arquivado/EOL; o adaptador é propositalmente isolado para permitir substituição por `libvirtualhid`, HIDMaestro ou driver próprio.
- Compatibilidade com anti-cheat e todos os jogos não é garantida.
- O host precisa ter ViGEmBus e `vigemclient.dll` disponíveis para o modo `vigem-x360`.
