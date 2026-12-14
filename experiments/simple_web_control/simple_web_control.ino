// Controle do spin coater por uma página web.
// O ESP cria a rede "SpinCoater"; acesse http://192.168.4.1
// Pede RPM alvo e duração, mostra RPM e tempo restante, e no fim desenha o gráfico RPM x tempo.
// A parte de DShot (iniciarDShot, decodificar, enviar) é a mesma do serial_monitor_control.

#include <WiFi.h>
#include <WebServer.h>
#include <esp_private/gpio.h>
#include <driver/rmt_tx.h>
#include <driver/rmt_rx.h>
#include <driver/gpio.h>

const gpio_num_t PINO_ESC = GPIO_NUM_16;
const bool BIDIRECIONAL = true;  // false = DShot comum, sem RPM
const int POLOS_MOTOR = 14;      // número de ímãs do motor
const int LIMITE_PERCENT = 30;   // trava de segurança para os primeiros testes

const uint32_t RESOLUCAO = 40000000;        // 40 MHz = 25 ns por tick
const uint16_t BIT_TICKS = 133;             // DShot300: 3,33 us
const uint16_t T1H = 100;                   // pulso do bit 1
const uint16_t T0H = 50;                    // pulso do bit 0
const float BIT_RESPOSTA = RESOLUCAO / 375000.0f;  // resposta vem a 375 kbit/s

rmt_channel_handle_t canalTx, canalRx;
rmt_encoder_handle_t encoder;
rmt_symbol_word_t bufferRx[64];
volatile size_t simbolosRecebidos = 0;
volatile bool rxPronto = false;

static bool IRAM_ATTR aoReceber(rmt_channel_handle_t, const rmt_rx_done_event_data_t *e, void *) {
  simbolosRecebidos = e->num_symbols;
  rxPronto = true;
  return false;
}

void iniciarDShot() {
  // RX precisa ser criado antes do TX para dividir o mesmo pino
  rmt_rx_channel_config_t rx = {};
  rx.gpio_num = PINO_ESC;
  rx.clk_src = RMT_CLK_SRC_DEFAULT;
  rx.resolution_hz = RESOLUCAO;
  rx.mem_block_symbols = 64;
  ESP_ERROR_CHECK(rmt_new_rx_channel(&rx, &canalRx));

  rmt_tx_channel_config_t tx = {};
  tx.gpio_num = PINO_ESC;
  tx.clk_src = RMT_CLK_SRC_DEFAULT;
  tx.resolution_hz = RESOLUCAO;
  tx.mem_block_symbols = 64;
  tx.trans_queue_depth = 1;
  tx.flags.init_level = BIDIRECIONAL;  // repouso: alto se bidirecional, baixo se comum
  ESP_ERROR_CHECK(rmt_new_tx_channel(&tx, &canalTx));
  if (BIDIRECIONAL) {
    ESP_ERROR_CHECK(gpio_od_enable(PINO_ESC));     // dreno aberto: o ESC consegue responder
    ESP_ERROR_CHECK(gpio_input_enable(PINO_ESC));  // o RX lê o mesmo pino
    ESP_ERROR_CHECK(gpio_pullup_en(PINO_ESC));
  }

  rmt_copy_encoder_config_t enc = {};
  ESP_ERROR_CHECK(rmt_new_copy_encoder(&enc, &encoder));

  rmt_rx_event_callbacks_t cb = {};
  cb.on_recv_done = aoReceber;
  ESP_ERROR_CHECK(rmt_rx_register_event_callbacks(canalRx, &cb, NULL));
  ESP_ERROR_CHECK(rmt_enable(canalRx));
  ESP_ERROR_CHECK(rmt_enable(canalTx));
}

// Decodifica a resposta do ESC. Retorna o eRPM, ou -1 se for inválida.
int32_t decodificar(size_t n) {
  uint32_t bits = 0;
  int qtd = 0;
  bool naResposta = false;

  // A captura contém o nosso quadro, uma pausa de ~30 us e a resposta
  for (size_t i = 0; i < n * 2 && qtd < 21; i++) {
    const rmt_symbol_word_t &s = bufferRx[i / 2];
    uint32_t duracao = (i & 1) ? s.duration1 : s.duration0;
    uint32_t nivel = (i & 1) ? s.level1 : s.level0;

    if (!naResposta) {
      if (nivel == 1 && duracao > 10 * (RESOLUCAO / 1000000)) naResposta = true;
      continue;
    }
    if (duracao == 0) break;  // fim da captura
    int repeticoes = (int)(duracao / BIT_RESPOSTA + 0.5f);
    while (repeticoes-- > 0 && qtd < 21) {
      bits = (bits << 1) | nivel;
      qtd++;
    }
  }
  if (qtd < 12) return -1;
  while (qtd < 21) { bits = (bits << 1) | 1; qtd++; }  // linha em repouso = 1

  // transições -> GCR de 20 bits -> 4 nibbles
  uint32_t gcr = (bits ^ (bits >> 1)) & 0xFFFFF;
  static const uint8_t TABELA[16] = {0x19, 0x1B, 0x12, 0x13, 0x1D, 0x15, 0x16, 0x17,
                                     0x1A, 0x09, 0x0A, 0x0B, 0x1E, 0x0D, 0x0E, 0x0F};
  uint16_t valor = 0;
  for (int q = 3; q >= 0; q--) {
    uint8_t cinco = (gcr >> (q * 5)) & 0x1F;
    int nibble = -1;
    for (int k = 0; k < 16; k++)
      if (TABELA[k] == cinco) { nibble = k; break; }
    if (nibble < 0) return -1;
    valor = (valor << 4) | nibble;
  }
  if (((valor ^ (valor >> 4) ^ (valor >> 8) ^ (valor >> 12)) & 0xF) != 0xF) return -1;

  uint16_t dado = valor >> 4;
  if (dado == 0x0FFF) return 0;  // motor parado
  uint32_t periodoUs = (uint32_t)(dado & 0x1FF) << (dado >> 9);
  if (periodoUs == 0) return -1;
  return 60000000UL / periodoUs;
}

// Envia um quadro (0 = parado, 48..2047 = acelerador) e lê a resposta.
int32_t enviar(uint16_t acelerador) {
  uint16_t v = acelerador << 1;
  uint16_t crc = v ^ (v >> 4) ^ (v >> 8);
  if (BIDIRECIONAL) crc = ~crc;  // CRC invertido = bidirecional
  crc &= 0xF;
  uint16_t quadro = (v << 4) | crc;

  static rmt_symbol_word_t simbolos[16];
  for (int i = 0; i < 16; i++) {
    uint16_t alto = (quadro & (0x8000 >> i)) ? T1H : T0H;
    simbolos[i].level0 = !BIDIRECIONAL;  // bidirecional usa o sinal invertido
    simbolos[i].duration0 = alto;
    simbolos[i].level1 = BIDIRECIONAL;
    simbolos[i].duration1 = BIT_TICKS - alto;
  }

  rmt_receive_config_t cfgRx = {};
  cfgRx.signal_range_min_ns = 500;
  cfgRx.signal_range_max_ns = 80000;  // maior que a pausa antes da resposta
  rmt_transmit_config_t cfgTx = {};
  cfgTx.flags.eot_level = BIDIRECIONAL;

  if (!BIDIRECIONAL) {
    rmt_transmit(canalTx, encoder, simbolos, sizeof(simbolos), &cfgTx);
    rmt_tx_wait_all_done(canalTx, 2);
    return -1;
  }

  rxPronto = false;
  if (rmt_receive(canalRx, bufferRx, sizeof(bufferRx), &cfgRx) != ESP_OK) return -1;
  // Transmite em push-pull (bordas rápidas) e solta a linha logo depois,
  // para o ESC responder. Só com o pull-up, os bits 1 chegam deformados.
  gpio_od_disable(PINO_ESC);
  rmt_transmit(canalTx, encoder, simbolos, sizeof(simbolos), &cfgTx);
  rmt_tx_wait_all_done(canalTx, 2);
  gpio_od_enable(PINO_ESC);

  uint32_t inicio = micros();
  while (!rxPronto) {
    if (micros() - inicio > 2000) {  // travou: reinicia o receptor
      rmt_disable(canalRx);
      rmt_enable(canalRx);
      return -1;
    }
  }
  return decodificar(simbolosRecebidos);
}

// ======================= parte nova: controle web =======================

const char* NOME_REDE = "SpinCoater";
const char* SENHA = "spincoater";

const float RPM_MAXIMO = 6000;      // limites dos primeiros testes
const float DURACAO_MAXIMA = 60;    // duração total da receita, em segundos
const float KP = 0.02;              // ganhos do PI (mesmos da HackerFab)
const float KI = 0.15;
const uint16_t ACEL_MAXIMO = 48 + (2047 - 48) * LIMITE_PERCENT / 100;

// Receita: 5 pontos (tempo em ms, RPM) ligados por retas
//   0 → deposição (parado) → subida → spinning → descida → 0
float pontoT[5], pontoR[5];

// Sessão (escrita pela página, lida pela tarefa do motor)
volatile bool ativo = false;
volatile uint32_t inicioMs = 0;
volatile uint32_t fimMs = 0;
// Valores atuais (escritos pela tarefa do motor, lidos pelo loop)
volatile float rpmAtual = 0;
volatile float alvoAtual = 0;       // alvo da receita neste instante
volatile uint16_t acelAtual = 0;    // valor DShot enviado

// Registro para o gráfico: uma amostra a cada 20 ms
struct Amostra { uint16_t t, alvo, rpm, acel; };
const int MAX_AMOSTRAS = 3200;      // 60 s + 2 s de desaceleração = 3100
Amostra amostras[MAX_AMOSTRAS];
int nAmostras = 0;
bool gravando = false;

WebServer server(80);

// Alvo da receita no instante t (ms desde o início): interpolação linear entre os pontos
float alvoNoTempo(uint32_t t) {
  for (int i = 1; i < 5; i++) {
    if (t <= pontoT[i]) {
      float dt = pontoT[i] - pontoT[i - 1];
      return dt > 0 ? pontoR[i - 1] + (pontoR[i] - pontoR[i - 1]) * (t - pontoT[i - 1]) / dt : pontoR[i];
    }
  }
  return 0;
}

// Roda separada do loop(): manda um quadro por ms, mesmo enquanto a página é atendida.
void tarefaMotor(void*) {
  uint16_t acel = 0;
  float integral = 48, alvo = 0;
  uint32_t ultimoPI = 0;
  for (;;) {
    int32_t erpm = enviar(acel);
    if (erpm >= 0) rpmAtual = 0.8 * rpmAtual + 0.2 * (erpm / (POLOS_MOTOR / 2));

    bool rodando = ativo && (int32_t)(fimMs - millis()) > 0;
    if (!rodando) {
      ativo = false;
      acel = 0;
      integral = 48;
      alvo = 0;
    } else if (millis() - ultimoPI >= 10) {  // PI a cada 10 ms
      ultimoPI = millis();
      alvo = alvoNoTempo(millis() - inicioMs);
      if (alvo <= 0) {                       // deposição: motor parado
        acel = 0;
        integral = 48;
      } else {
        float erro = alvo - rpmAtual;
        integral = constrain(integral + KI * erro * 0.01, 48, ACEL_MAXIMO);
        acel = constrain(integral + KP * erro, 48, ACEL_MAXIMO);
      }
    }
    alvoAtual = alvo;
    acelAtual = acel;
    vTaskDelay(1);
  }
}

#include "pagina.h"

void setup() {
  Serial.begin(115200);

  // Mesma ordem do serial_monitor_control: sinal baixo enquanto o ESC liga
  pinMode(PINO_ESC, OUTPUT);
  digitalWrite(PINO_ESC, LOW);
  Serial.println("Aguardando o ESC iniciar...");
  delay(3000);

  iniciarDShot();

  Serial.println("Armando ESC...");
  uint32_t t = millis();
  while (millis() - t < 3000) {
    enviar(0);
    delayMicroseconds(800);
  }
  xTaskCreatePinnedToCore(tarefaMotor, "motor", 4096, NULL, 2, NULL, 1);

  WiFi.softAP(NOME_REDE, SENHA);
  Serial.print("Pronto. Acesse: http://");
  Serial.println(WiFi.softAPIP());

  server.on("/", []() { server.send(200, "text/html", PAGINA); });

  // /iniciar?dep=10&sub=10&rpm=3000&spin=20&desc=10  (tempos em segundos)
  server.on("/iniciar", []() {
    float dep = server.arg("dep").toFloat(), sub = server.arg("sub").toFloat();
    float rpm = server.arg("rpm").toFloat(), spin = server.arg("spin").toFloat();
    float desc = server.arg("desc").toFloat();
    float total = dep + sub + spin + desc;
    if (rpm <= 0 || rpm > RPM_MAXIMO || dep < 0 || sub < 0 || spin <= 0 || desc < 0 || total > DURACAO_MAXIMA) {
      server.send(200, "text/plain", "Confira: RPM de 1 a 6000, tempos positivos e total até 60 s");
      return;
    }
    if (ativo) {
      server.send(200, "text/plain", "Já existe uma sessão em andamento");
      return;
    }
    float t[5] = {0, dep, dep + sub, dep + sub + spin, total};
    float r[5] = {0, 0, rpm, rpm, 0};
    for (int i = 0; i < 5; i++) { pontoT[i] = t[i] * 1000; pontoR[i] = r[i]; }

    nAmostras = 0;
    gravando = true;
    inicioMs = millis();
    fimMs = inicioMs + total * 1000;
    ativo = true;
    server.send(200, "text/plain", "ok");
  });

  server.on("/parar", []() {
    ativo = false;
    fimMs = millis();
    server.send(200, "text/plain", "ok");
  });

  // "rpm,tempo_restante_s,gravando"
  server.on("/estado", []() {
    float restante = ativo ? (int32_t)(fimMs - millis()) / 1000.0 : 0;
    server.send(200, "text/plain",
                String((int)rpmAtual) + "," + String(max(restante, 0.0f), 1) + "," + String(gravando));
  });

  // CSV com todas as amostras da última sessão, enviado em blocos para não ocupar muita memória
  server.on("/dados", []() {
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "text/csv", "tempo_s,alvo_rpm,rpm,acelerador_pct\n");
    String bloco;
    char linha[48];
    for (int i = 0; i < nAmostras; i++) {
      const Amostra &a = amostras[i];
      float pct = a.acel ? (a.acel - 48) / 19.99 : 0;
      snprintf(linha, sizeof(linha), "%.3f,%u,%u,%.1f\n", a.t / 1000.0, a.alvo, a.rpm, pct);
      bloco += linha;
      if (bloco.length() > 1400) { server.sendContent(bloco); bloco = ""; }
    }
    if (bloco.length()) server.sendContent(bloco);  // um bloco vazio encerraria a resposta antes da hora
    server.sendContent("");  // fim da resposta
  });

  server.begin();
}

void loop() {
  server.handleClient();

  // Grava a cada 20 ms; continua 2 s depois do fim para mostrar a desaceleração
  static uint32_t ultimaAmostra = 0;
  if (gravando && millis() - ultimaAmostra >= 20) {
    ultimaAmostra = millis();
    if (nAmostras < MAX_AMOSTRAS)
      amostras[nAmostras++] = {(uint16_t)(millis() - inicioMs), (uint16_t)alvoAtual,
                               (uint16_t)rpmAtual, acelAtual};
    if ((int32_t)(millis() - fimMs) > 2000 || nAmostras >= MAX_AMOSTRAS) gravando = false;
  }
}
