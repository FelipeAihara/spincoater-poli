# controle_web

- Código para controlar o motor por meio de um website. Ele deve ter as seguintes features, pelo menos inicialmente:
    - fazer algo simples, do tipo: pede um RPM alvo e uma duração
    - (atualizado) a página define uma receita: deposição com o motor parado, rampa de subida, spinning e rampa de descida
    - mostrar o RPM e tempo restante em tempo real
    - ao fim da sessão, mostrar o gráfico de RPM por tempo

## 1. Componentes

Os mesmos do `serial_monitor_control`, mais um celular ou notebook com Wi-Fi.

| Item | Usado neste projeto |
|---|---|
| Placa | ESP32 "ESP-32S v1.1" (na Arduino IDE: **NodeMCU-32S**), USB com chip CP2102 |
| ESC | Cyclone 45A, 2-6S LiPo |
| Firmware do ESC | Bluejay (layout `J_H_30`, chip EFM8BB21) |
| Motor | Brushless trifásico, 14 polos |
| Resistor | 1 kΩ a 2,2 kΩ (pull-up) |
| Resistor | 47 Ω (em série, entre o GPIO e o sinal do ESC) |
| Celular ou notebook | Qualquer um com Wi-Fi e navegador |

## 2. Conexões

Iguais às do `serial_monitor_control`:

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
- O resistor em série protege o GPIO se o ESP32 e o ESC tentarem controlar a linha ao mesmo tempo. Não use valores altos, como 1 kΩ: junto com o pull-up, ele forma um divisor, e o nível baixo pode não ser reconhecido.
- Não ligue o 5 V do BEC no ESP32 enquanto ele estiver no USB.

## 3. Como testar

**Teste sem nada preso ao motor.**

Grave o `simple_web_control.ino` na NodeMCU-32S pelo Arduino IDE (pacote **esp32** 3.3.11).

1. Bateria do ESC desligada.
2. ESP32 no USB, Serial Monitor aberto em **115200**.
3. Aperte **EN** no ESP32.
4. Quando aparecer `Aguardando o ESC iniciar...`, ligue a bateria (há cerca de 3 segundos).
5. Espere os bipes e a mensagem `Pronto. Acesse: http://192.168.4.1`.
6. No celular, conecte-se à rede **SpinCoater** (senha `spincoater`) e abra `http://192.168.4.1`.
7. Confira a prévia da receita padrão (deposição 10 s, subida 10 s, 3000 RPM por 20 s, descida 10 s; total 50 s) e clique em **Iniciar**.
8. Durante a deposição o motor fica parado: é a hora de pingar a solução.
9. Espere a sessão terminar e o gráfico aparecer.
10. Clique em **Baixar SVG** e **Baixar CSV** e confira os arquivos.
11. Repita com outros valores, por exemplo subida `0` (sem rampa) e `2`, e teste o botão **Parar** no meio de uma sessão.

## 4. Resultados esperados

- Ao mudar os campos, a prévia do perfil e o tempo total se atualizam.
- Durante a sessão, a etapa atual, o RPM e o tempo restante se atualizam sozinhos a cada 0,5 s.
- Na deposição o motor fica parado. Depois o RPM acompanha a rampa de subida, fica perto do alvo no spinning e desce na rampa de descida.
- O tempo restante chega a 0 e o motor para sozinho.
- Cerca de 2 s depois do fim, aparece o gráfico com dois painéis:
  - em cima, o RPM medido (azul) seguindo a receita (laranja tracejado);
  - embaixo, o acelerador (%) enviado ao ESC;
  - a faixa azul-clara marca o período em que o motor estava ligado.
- Abaixo do gráfico aparece um resumo com o overshoot, o instante em que estabilizou (±2 % do alvo) e o RPM médio ± desvio no spinning.
- **Critério de aprovação:** overshoot menor que 5 %.
- **Baixar SVG** salva o gráfico; **Baixar CSV** salva os dados com as colunas `tempo_s, alvo_rpm, rpm, acelerador_pct`.
- **Parar** desliga o motor na hora, e o gráfico aparece 2 s depois.
- Valores fora dos limites (RPM acima de 6000, total acima de 60 s, tempo negativo ou spinning de 0 s) mostram uma mensagem de erro e o motor não liga.
- No fim da rampa de descida, com o alvo baixo, o motor pode não acompanhar: o PI não manda menos que o acelerador mínimo e o ESC pode parar de medir em rotações muito baixas.

## 5. Possíveis problemas

| Sintoma | O que verificar |
|---|---|
| Não funciona | Primeiro suspeito: **mau contato** |
| ESC não dá bipe | Siga a ordem de ligar; confira bateria e GND |
| RPM fica em 0 com o motor girando | A leitura de RPM não está funcionando. Teste antes com o `serial_monitor_control` |
| RPM não chega no alvo | O PI está limitado a `LIMITE_PERCENT` (30 %). Aumente com cuidado |
| RPM oscila em volta do alvo | Diminua `KP` e `KI` |
| RPM demora para chegar no alvo | Aumente `KI` |
| Ainda há overshoot | Aumente o tempo de subida ou diminua `KI` |
| Download não funciona no iPhone | O Safari pode abrir o arquivo numa aba: use "Compartilhar → Salvar em Arquivos" |
| A página não abre | Confira se o celular está na rede **SpinCoater** e não trocou sozinho para outra rede |
| Gráfico não aparece | A página precisa estar aberta durante a sessão inteira |

## 6. Como funciona

### Partes do código

- **DShot** (`iniciarDShot`, `enviar`, `decodificar`): copiadas sem mudanças do `serial_monitor_control`.
- **`tarefaMotor`**: roda separada do `loop()` e envia um quadro DShot por milissegundo, mesmo enquanto o ESP atende a página. Também calcula o RPM e roda o controle.
- **`loop()`**: atende a página e grava uma amostra a cada 20 ms (tempo, alvo, RPM e acelerador).
- **`pagina.h`**: a página (HTML, JavaScript e o desenho do gráfico).

### Comunicação com a página

O ESP cria a própria rede Wi-Fi e serve a página. A página conversa com ele por endereços simples:

| Endereço | O que faz |
|---|---|
| `/iniciar?dep=10&sub=10&rpm=3000&spin=20&desc=10` | Começa uma sessão com a receita (tempos em segundos) |
| `/parar` | Para o motor |
| `/estado` | Responde `rpm,tempo_restante,gravando` (a página pergunta a cada 0,5 s) |
| `/dados` | Responde a sessão em CSV: `tempo_s, alvo_rpm, rpm, acelerador_pct`, uma linha a cada 20 ms |

O tempo da sessão é controlado pelo ESP: se o Wi-Fi cair, a receita continua e o motor para no fim mesmo assim.

### Receita

O ESP guarda a receita como 5 pontos (tempo, RPM) e liga os pontos com retas:

```
RPM
 rpm |            ___________
     |           /           \
   0 |__________/             \____
     0        dep  +sub   +spin  +desc   tempo
```

A cada 10 ms, `alvoNoTempo()` calcula o alvo do PI para o instante atual. Enquanto o alvo é 0 (deposição), o motor fica parado e o PI não acumula nada.

### Controle de RPM (PI)

A cada 10 ms:

```
alvo       = alvoNoTempo(agora)       (se for 0, acelerador = 0)
erro       = alvo − RPM medido
integral += KI × erro × 0,01      (limitada entre 48 e o máximo)
acelerador = integral + KP × erro (limitado entre 48 e o máximo)
```

- O termo proporcional (`KP`) reage ao erro atual.
- O integral (`KI`) acumula o erro ao longo do tempo e elimina a diferença que sobraria só com o proporcional.
- Os ganhos são os mesmos da HackerFab, que também usa `Kd = 0`.
- O RPM medido passa por um filtro (`0,8 × anterior + 0,2 × novo`) para suavizar a leitura.
- **Rampa no alvo:** o alvo do PI sobe aos poucos em vez de saltar direto para o valor pedido. Assim o erro fica sempre pequeno e o termo integral não acumula demais na partida, que era a causa do overshoot.

### Gráfico

Ao fim da sessão, a página busca `/dados` e desenha o gráfico em SVG, sem bibliotecas externas, porque o celular fica sem internet na rede do ESP.

- Os números do resumo (overshoot, tempo até estabilizar, média e desvio no patamar) são calculados na própria página a partir do CSV.
- O alvo usado nos cálculos é o maior valor da coluna `alvo_rpm` (o RPM do spinning).
- "Estabilizou", a média e o desvio olham só o spinning (amostras em que o alvo está no patamar). "Estabilizou" é o instante a partir do qual o RPM fica dentro de ±2 % do alvo até o fim do spinning.
- Antes de iniciar, o mesmo gráfico mostra a prévia da receita.
- Os downloads são gerados no próprio celular ou notebook, então funcionam sem internet.

## 7. Outras notas

### Configurações no código (`simple_web_control.ino`)

| Constante | Padrão | Para que serve |
|---|---|---|
| `RPM_MAXIMO` | `6000` | Maior RPM aceito pela página |
| `DURACAO_MAXIMA` | `60` | Maior duração total da receita, em segundos |
| `MAX_AMOSTRAS` | `3200` | Tamanho do buffer do gráfico (60 s + 2 s, a cada 20 ms) |
| `KP`, `KI` | `0.02`, `0.15` | Ganhos do PI |
| `LIMITE_PERCENT` | `30` | Acelerador máximo que o PI pode usar |
| `POLOS_MOTOR` | `14` | Número de ímãs do motor. Se estiver errado, o RPM sai errado |
| `NOME_REDE`, `SENHA` | `SpinCoater`, `spincoater` | Rede Wi-Fi criada pelo ESP |

### Limitações conhecidas

- Se a leitura de RPM falhar durante a sessão, o PI não percebe e sobe o acelerador até `LIMITE_PERCENT`. Por isso o limite de 30 % continua ativo.
- A página não guarda os dados: se for recarregada, o gráfico da última sessão se perde. Baixe o SVG e o CSV antes.
- Com o acelerador em 0, o ESC para de comutar e pode deixar de medir o RPM. Por isso a desaceleração no fim do gráfico pode parecer mais rápida do que é de verdade.
- A página fica em `pagina.h`, e não dentro do `.ino`: o Arduino IDE confunde as funções JavaScript da página com funções C++ e a compilação falha.
