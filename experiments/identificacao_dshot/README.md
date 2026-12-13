# identificacao_dshot

Ensaio de degraus de throttle para modelar o conjunto ESC + motor + prato. Grava CSV pela serial (`t_us,throttle,erpm,ok`) a 200 Hz.

**Estado: ainda não compilado nem testado na placa.**

## Como usar

1. Primeiro teste sem nada preso ao motor. Depois, prato com lâmina presa, sem líquido e com a tampa fechada.
2. Grave `identificacao_dshot.ino` e feche o Serial Monitor.
3. No MATLAB, em `experiments/modelagem_controle/` (precisa do System Identification e do Control System Toolbox):

```matlab
serialportlist
a = capturar_ensaio("COM5", "s");   % ensaio A, ajuste
b = capturar_ensaio("COM5", "v");   % ensaio B, validação
res = identificar(a, b);
```

`p` (ou o botão PARAR) para na hora. Em emergência, desligue a fonte.

## Fonte de 24 V

A frenagem devolve energia e a fonte pode não absorvê-la. A descida é limitada a 5 %/s; meça a tensão no ESC.

O sketch aborta acima de 7500 RPM, após 200 ms sem telemetria ou 2 s com o motor parado.
