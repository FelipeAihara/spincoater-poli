// Ensaio de identificacao: degraus de acelerador e CSV pela serial.
// Separado do esp32_dshot.ino (o codigo DShot foi copiado de la).
// Serial 115200:
//   s   = ensaio A (ajuste)
//   v   = ensaio B (validacao, niveis intermediarios)
//   p   = parada imediata (nao precisa de Enter)
//   d5  = descida limitada a 5 %/s (d0 = degrau puro; ver aviso sobre a fonte)

#include <driver/rmt_tx.h>
#include <driver/rmt_rx.h>
#include <driver/gpio.h>
#include <esp_private/gpio.h>

const gpio_num_t PINO_ESC = GPIO_NUM_16;
const int POLOS_MOTOR = 14;

// ---------- configuracao do ensaio ----------
const float SEQ_A[] = {4, 6, 8, 12, 16, 20, 25, 20, 16, 12, 8, 6, 4};
const float SEQ_B[] = {5, 7, 10, 14, 18, 23, 18, 14, 10, 7, 5};
const float PERCENT_MAXIMO = 30;
const float RPM_MAXIMO = 7500;          // aborta acima disso
const uint32_t DURACAO_DEGRAU_US = 3000000;
const uint32_t DURACAO_PARTIDA_US = 5000000;  // primeiro nivel (partida do motor)
const uint32_t PERIODO_QUADRO_US = 1000;
const int QUADROS_POR_AMOSTRA = 5;      // 1 kHz / 5 = 200 Hz
float descidaPercentPorS = 5;           // 0 = degrau puro

// ---------- DShot300 bidirecional ----------
const uint32_t RESOLUCAO = 40000000;
const uint16_t BIT_TICKS = 133;
const uint16_t T1H = 100;
const uint16_t T0H = 50;
const float BIT_RESPOSTA = RESOLUCAO / 375000.0f;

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
  tx.flags.init_level = 1;
  ESP_ERROR_CHECK(rmt_new_tx_channel(&tx, &canalTx));
  ESP_ERROR_CHECK(gpio_od_enable(PINO_ESC));
  ESP_ERROR_CHECK(gpio_input_enable(PINO_ESC));
  ESP_ERROR_CHECK(gpio_pullup_en(PINO_ESC));

  rmt_copy_encoder_config_t enc = {};
  ESP_ERROR_CHECK(rmt_new_copy_encoder(&enc, &encoder));

  rmt_rx_event_callbacks_t cb = {};
  cb.on_recv_done = aoReceber;
  ESP_ERROR_CHECK(rmt_rx_register_event_callbacks(canalRx, &cb, NULL));
  ESP_ERROR_CHECK(rmt_enable(canalRx));
  ESP_ERROR_CHECK(rmt_enable(canalTx));
}

// Retorna o eRPM, ou -1 se a resposta for invalida.
int32_t decodificar(size_t n) {
  uint32_t bits = 0;
  int qtd = 0;
  bool naResposta = false;

  for (size_t i = 0; i < n * 2 && qtd < 21; i++) {
    const rmt_symbol_word_t &s = bufferRx[i / 2];
    uint32_t duracao = (i & 1) ? s.duration1 : s.duration0;
    uint32_t nivel = (i & 1) ? s.level1 : s.level0;

    if (!naResposta) {
      if (nivel == 1 && duracao > 10 * (RESOLUCAO / 1000000)) naResposta = true;
      continue;
    }
    if (duracao == 0) break;
    int repeticoes = (int)(duracao / BIT_RESPOSTA + 0.5f);
    while (repeticoes-- > 0 && qtd < 21) {
      bits = (bits << 1) | nivel;
      qtd++;
    }
  }
  if (qtd < 12) return -1;
  while (qtd < 21) { bits = (bits << 1) | 1; qtd++; }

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
  if (dado == 0x0FFF) return 0;
  uint32_t periodoUs = (uint32_t)(dado & 0x1FF) << (dado >> 9);
  if (periodoUs == 0) return -1;
  return 60000000UL / periodoUs;
}

int32_t enviar(uint16_t acelerador) {
  uint16_t v = acelerador << 1;
  uint16_t crc = ~(v ^ (v >> 4) ^ (v >> 8)) & 0xF;
  uint16_t quadro = (v << 4) | crc;

  static rmt_symbol_word_t simbolos[16];
  for (int i = 0; i < 16; i++) {
    uint16_t alto = (quadro & (0x8000 >> i)) ? T1H : T0H;
    simbolos[i].level0 = 0;
    simbolos[i].duration0 = alto;
    simbolos[i].level1 = 1;
    simbolos[i].duration1 = BIT_TICKS - alto;
  }

  rmt_receive_config_t cfgRx = {};
  cfgRx.signal_range_min_ns = 500;
  cfgRx.signal_range_max_ns = 80000;
  rmt_transmit_config_t cfgTx = {};
  cfgTx.flags.eot_level = 1;

  rxPronto = false;
  if (rmt_receive(canalRx, bufferRx, sizeof(bufferRx), &cfgRx) != ESP_OK) return -1;
  gpio_od_disable(PINO_ESC);
  rmt_transmit(canalTx, encoder, simbolos, sizeof(simbolos), &cfgTx);
  rmt_tx_wait_all_done(canalTx, 2);
  gpio_od_enable(PINO_ESC);

  uint32_t inicio = micros();
  while (!rxPronto) {
    if (micros() - inicio > 2000) {
      rmt_disable(canalRx);
      rmt_enable(canalRx);
      return -1;
    }
  }
  return decodificar(simbolosRecebidos);
}

// ---------- ensaio ----------
const float *seq = nullptr;  // nullptr = parado
int nDegraus = 0, degrau = 0;
float atual = 0;             // % aplicado
uint32_t t0 = 0, inicioDegrau = 0;
int32_t erpm = 0;
uint32_t ultimaBoa = 0, ultimoGirando = 0;
int acimaDoLimite = 0, contadorAmostra = 0;

void parar(const char *motivo) {
  seq = nullptr;
  atual = 0;
  Serial.printf("# %s\n", motivo);
}

void iniciar(const float *s, int n) {
  if (seq) return;
  seq = s;
  nDegraus = n;
  degrau = 0;
  atual = 0;
  acimaDoLimite = contadorAmostra = 0;
  t0 = inicioDegrau = ultimaBoa = ultimoGirando = micros();
  Serial.printf("# INICIO ensaio %c, descida %.1f %%/s, polos %d\n",
                s == SEQ_A ? 'A' : 'B', descidaPercentPorS, POLOS_MOTOR);
  Serial.println("t_us,throttle,erpm,ok");
}

void lerSerial() {
  static String linha;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'p' || c == 'P') {  // parada imediata
      parar("ABORTADO pelo usuario");
      linha = "";
    } else if (c != '\n' && c != '\r') {
      linha += c;
    } else {
      linha.trim();
      if (linha == "s") iniciar(SEQ_A, sizeof(SEQ_A) / sizeof(SEQ_A[0]));
      else if (linha == "v") iniciar(SEQ_B, sizeof(SEQ_B) / sizeof(SEQ_B[0]));
      else if (linha.startsWith("d") && !seq) {
        descidaPercentPorS = constrain(linha.substring(1).toFloat(), 0.0f, 200.0f);
        Serial.printf("# Descida: %.1f %%/s\n", descidaPercentPorS);
      }
      linha = "";
    }
  }
}

// Atualiza o acelerador (% aplicado) conforme o degrau atual
void atualizarSequencia(uint32_t agora, float dt) {
  if (!seq) return;
  uint32_t duracao = degrau == 0 ? DURACAO_PARTIDA_US : DURACAO_DEGRAU_US;
  if (agora - inicioDegrau >= duracao) {
    degrau++;
    inicioDegrau = agora;
  }
  // Depois do ultimo nivel, desce ate zero
  float alvo = degrau < nDegraus ? min(seq[degrau], PERCENT_MAXIMO) : 0;

  if (alvo >= atual || descidaPercentPorS <= 0) atual = alvo;
  else atual = max(alvo, atual - descidaPercentPorS * dt);

  if (degrau >= nDegraus && atual <= 0) parar("FIM");
}

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);

  pinMode(PINO_ESC, OUTPUT);
  digitalWrite(PINO_ESC, LOW);
  Serial.println("# Aguardando o ESC iniciar... ligue a fonte agora");
  delay(3000);

  iniciarDShot();

  Serial.println("# Armando ESC...");
  uint32_t t = millis();
  while (millis() - t < 3000) {
    enviar(0);
    delayMicroseconds(800);
  }
  Serial.println("# Pronto. s = ensaio A, v = ensaio B, p = parar");
}

void loop() {
  static uint32_t proximo = micros();
  lerSerial();
  if ((int32_t)(micros() - proximo) < 0) return;
  uint32_t agora = micros();
  proximo += PERIODO_QUADRO_US;
  if ((int32_t)(agora - proximo) > 0) proximo = agora + PERIODO_QUADRO_US;  // atrasou

  static uint32_t anterior = 0;
  float dt = min((agora - anterior) / 1e6f, 0.01f);
  anterior = agora;
  atualizarSequencia(agora, dt);

  uint16_t valor = atual <= 0 ? 0 : 48 + (uint16_t)((2047 - 48) * atual / 100);
  int32_t r = enviar(valor);
  uint32_t tResposta = micros();
  if (r >= 0) erpm = r;
  if (!seq) return;

  // Protecoes
  if (r >= 0) {
    ultimaBoa = tResposta;
    if (r > 0 || atual < 3) ultimoGirando = tResposta;  // na parada final pode zerar
    float rpm = r / (POLOS_MOTOR / 2.0f);
    acimaDoLimite = rpm > RPM_MAXIMO ? acimaDoLimite + 1 : 0;
    if (acimaDoLimite >= 3) { parar("ABORTADO: RPM acima do limite"); return; }
  }
  if (tResposta - ultimaBoa > 200000) { parar("ABORTADO: sem telemetria"); return; }
  if (tResposta - ultimoGirando > 2000000) { parar("ABORTADO: motor nao gira"); return; }

  if (++contadorAmostra >= QUADROS_POR_AMOSTRA) {
    contadorAmostra = 0;
    float aplicado = valor == 0 ? 0 : (valor - 48) * 100.0f / (2047 - 48);
    Serial.printf("%lu,%.3f,%ld,%d\n", (unsigned long)(tResposta - t0), aplicado,
                  (long)erpm, r >= 0 ? 1 : 0);
  }
}
