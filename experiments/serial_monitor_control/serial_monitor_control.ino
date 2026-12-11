// DShot300 bidirecional no ESP32: controla o ESC e lê o RPM pelo mesmo fio.
// Requer Arduino core ESP32 3.x e ESC com Bluejay, BLHeli_32 ou AM32.
// Serial (115200): 0 a 100 = acelerador em % | r10 = rampa de 10%/s | p = parar já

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

uint16_t acelerador = 0;   // valor DShot enviado ao ESC
float alvo = 0;            // % pedido
float atual = 0;           // % aplicado agora
float rampa = 10;          // velocidade da rampa em % por segundo

void lerSerial() {
  static String linha;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') {
      linha += c;
      continue;
    }
    linha.trim();
    if (linha == "p") {                 // parada imediata, sem rampa
      alvo = atual = 0;
      Serial.println("PARADO");
    } else if (linha.startsWith("r")) {  // ex.: r5 = 5% por segundo
      rampa = constrain(linha.substring(1).toFloat(), 1.0f, 200.0f);
      Serial.printf("Rampa: %.0f%% por segundo\n", rampa);
    } else if (linha.length()) {
      alvo = constrain(linha.toInt(), 0, LIMITE_PERCENT);
      Serial.printf("Alvo: %.0f%%\n", alvo);
    }
    linha = "";
  }
}

// Aproxima o acelerador do alvo aos poucos
void aplicarRampa() {
  static uint32_t anterior = 0;
  uint32_t agora = micros();
  float dt = min((agora - anterior) / 1000000.0f, 0.01f);
  anterior = agora;

  float passo = rampa * dt;
  atual += constrain(alvo - atual, -passo, passo);
  acelerador = atual <= 0 ? 0 : 48 + (uint16_t)((2047 - 48) * atual / 100);
}

void setup() {
  Serial.begin(115200);

  // Sinal em nível baixo no início: se o ESC ligar com o fio em nível alto,
  // ele fica no bootloader (modo de gravação) e não dá bipe.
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
  Serial.println("Pronto. Digite 0 a 100.");
}

void loop() {
  lerSerial();
  aplicarRampa();

  static int32_t erpm = 0;
  static uint32_t boas = 0, total = 0, ultimoPrint = 0;

  int32_t r = enviar(acelerador);
  total++;
  if (r >= 0) { erpm = r; boas++; }

  if (millis() - ultimoPrint >= 200) {
    ultimoPrint = millis();
    if (!BIDIRECIONAL)
      Serial.printf("DShot comum, valor enviado: %u\n", acelerador);
    else if (boas > 0)
      Serial.printf("RPM: %ld  (respostas OK: %lu%%)\n",
                    (long)(erpm / (POLOS_MOTOR / 2)), (unsigned long)(boas * 100 / total));
    else
      Serial.printf("Sem resposta do ESC  (capturou: %d, simbolos: %u)\n",
                    (int)rxPronto, (unsigned)(rxPronto ? simbolosRecebidos : 0));
    boas = total = 0;
  }
  // Diagnóstico: a cada 2 s mostra o sinal capturado (nível:duração em us)
  static uint32_t ultimoDump = 0;
  if (BIDIRECIONAL && r < 0 && rxPronto && millis() - ultimoDump >= 2000) {
    ultimoDump = millis();
    Serial.print("SINAL:");
    for (size_t i = 0; i < simbolosRecebidos && i < 64; i++)
      Serial.printf(" %d:%.1f %d:%.1f", (int)bufferRx[i].level0, bufferRx[i].duration0 / 40.0,
                    (int)bufferRx[i].level1, bufferRx[i].duration1 / 40.0);
    Serial.println();
  }

  delayMicroseconds(800);  // o ESC precisa receber quadros continuamente
}