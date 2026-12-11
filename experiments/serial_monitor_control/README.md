# serial_monitor_control

- Código para controlar o motor pelo Serial Monitor. Mostra o RPM do motor.

## 1. Componentes

| Item | Usado neste projeto |
|---|---|
| Placa | ESP32 "ESP-32S v1.1" (na Arduino IDE: **NodeMCU-32S**), USB com chip CP2102 |
| ESC | Cyclone 45A, 2-6S LiPo |
| Firmware do ESC | Bluejay (layout `J_H_30`, chip EFM8BB21) |
| Motor | Brushless trifásico |
| Resistor | 1 kΩ a 2,2 kΩ (pull-up) |
| Resistor | 47 Ω (em série, entre o GPIO e o sinal do ESC) |

## 2. Conexões

```
                           3V3
                            |
                         [1k-2k2]   pull-up
                            |
ESP32 GPIO 16 ---[47R]------+---------- sinal do ESC
                 em série
ESP32 GND ---------------------- GND do ESC (fio fino do conector de sinal)

Bateria (+) e (-) -------------- alimentação do ESC
Motor (3 fios) ----------------- saídas do ESC

ESP32 USB ---------------------- computador
```

- O GND em comum é obrigatório.
- O pull-up é obrigatório no modo bidirecional: ele mantém a linha em nível alto quando nem o ESP32 nem o ESC estão puxando.
- O resistor em série protege o GPIO se o ESP32 e o ESC tentarem controlar a linha ao mesmo tempo. Não use valores altos, como 1 kΩ: junto com o pull-up, ele forma um divisor, e o nível baixo pode não ser reconhecido.
- Não ligue o 5 V do BEC no ESP32 enquanto ele estiver no USB.
- Para inverter o sentido do motor, troque dois dos três fios do motor.

## 3. Como testar

**Teste sem nada preso ao motor.**

Grave o `serial_monitor_control.ino` na NodeMCU-32S pelo Arduino IDE (pacote **esp32** 4.0.0).

0. Fazer as conexões como descrito anteriormente
1. Bateria do ESC desligada.
2. ESP32 no USB, Serial Monitor aberto em **115200** com **New Line**.
3. Aperte **EN** no ESP32.
4. Quando aparecer `Aguardando o ESC iniciar...`, ligue a bateria (há cerca de 3 segundos).
5. Espere os bipes e a mensagem `Pronto`.

A ordem importa: se o ESC ligar com o fio de sinal em nível alto, ele fica no bootloader (modo de gravação) e não dá bipe.
6. Digite `10` e Enter. Depois teste `r5`, `20`, `0` e `p`.

## 4. Resultados esperados

- O ESC bipa e aparece `Pronto. Digite 0 a 100.`
- Com `10`, o motor acelera aos poucos, sem tranco.
- A cada 0,2 s aparece `RPM: <valor>  (respostas OK: <n>%)`.
- Com `0`, o motor desacelera pela rampa; com `p`, para na hora.

## 5. Problemas comuns

| Sintoma | O que verificar |
|---|---|
| ESC não dá bipe | Siga a ordem de ligar; confira bateria e GND |
| `Sem resposta do ESC` | Resistor pull-up, GND, fio no GPIO 16. A linha `SINAL:` mostra os pulsos capturados (nível:duração em µs) |
| `port is busy` ao gravar | Feche o Serial Monitor ou outro programa usando a porta |
| Tranco só na partida | Reduza o **Startup power** do Bluejay no esc-configurator |
| RPM com valor estranho | Ajuste `POLOS_MOTOR` |

## 6. Como funciona

### DShot300

Cada comando é um quadro digital de 16 bits, a 300 kbit/s:

| 11 bits | 1 bit | 4 bits |
|---|---|---|
| acelerador (0 = parado, 48 a 2047) | pedido de telemetria (sempre 0 aqui) | CRC |

Os bits `0` e `1` se diferenciam pela largura do pulso (1,25 µs ou 2,5 µs, num período de 3,33 µs). O ESC precisa receber quadros continuamente, por isso o `loop()` envia um a cada ~1 ms.

### Modo bidirecional

- O sinal é invertido (repouso em nível alto) e o CRC também.
- O ESP32 transmite em **push-pull**, para as bordas serem rápidas.
- Ao terminar, passa o pino para **dreno aberto**, soltando a linha.
- Cerca de 30 µs depois, o ESC responde no mesmo fio, a 375 kbit/s.

O periférico **RMT** do ESP32 gera e captura os pulsos.

### Cálculo do RPM

A resposta tem 21 bits em código GCR. Depois de decodificada e conferida pelo CRC, ela traz o período de uma rotação elétrica:

```
eRPM = 60 000 000 / período em µs
RPM  = eRPM / (POLOS_MOTOR / 2)
```

### Rampa

`aplicarRampa()` aproxima o acelerador atual do valor pedido em pequenos passos, proporcionais ao tempo decorrido. Isso evita o tranco na aceleração e na desaceleração.

## 7. Outras notas

### 7.1 Comandos

| Comando | Efeito |
|---|---|
| `0` a `30` | Define o acelerador em %, chegando lá pela rampa |
| `0` | Desacelera pela rampa até parar |
| `r10` | Define a rampa em % por segundo (de 1 a 200; padrão 10) |
| `p` | Para imediatamente, sem rampa |

O motor mantém o último valor enviado, mesmo que o Serial Monitor seja fechado. Para parar, envie `p` ou desligue a bateria.

### 7.2 Configurações no código (`serial_monitor_control.ino`)

| Constante / variável | Padrão | Para que serve |
|---|---|---|
| `PINO_ESC` | `GPIO_NUM_16` | Pino de sinal |
| `BIDIRECIONAL` | `true` | `false` usa DShot comum, sem leitura de RPM (útil para diagnóstico) |
| `POLOS_MOTOR` | `14` | Número de ímãs do motor. Se estiver errado, o RPM sai errado |
| `LIMITE_PERCENT` | `30` | Acelerador máximo permitido |
| `rampa` | `10` | Rampa inicial em % por segundo |