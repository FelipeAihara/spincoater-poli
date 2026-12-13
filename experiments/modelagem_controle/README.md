# modelagem_controle

Simulação da planta e do controle (perfil de RPM, feedforward e PI com anti-windup).

**Os parâmetros da planta são estimativas, não medidas.** Os resultados mostram o comportamento da estrutura de controle, não o desempenho do motor real.

| Arquivo | Para que serve |
|---|---|
| `criar_modelos.m` | Monta e simula `spin_planta.slx` e `spin_controle.slx` (precisa do Simulink) |
| `capturar_ensaio.m` | Grava o CSV do sketch `identificacao_dshot` |
| `identificar.m` | Curva estática, modelos de primeira ordem com atraso e validação |

Uso: abra esta pasta no MATLAB e rode `criar_modelos`. `tau` (inércia) e `atrito` podem ser alterados no workspace antes de simular de novo.
