#include <WiFi.h>
#include <WebServer.h>

const char* NOME_REDE = "SpinCoater";
const char* SENHA = "spincoater";  // mínimo de 8 caracteres

WebServer server(80);

// Página que o celular/notebook vai abrir
const char PAGINA[] = R"html(
<!DOCTYPE html>
<html>
<head><meta charset="utf-8"><meta name="viewport" content="width=device-width"></head>
<body>
  <h2>Teste de Wi-Fi</h2>

  <p>RPM: <input id="rpm" type="number"> <button onclick="enviar()">Enviar</button></p>

  <p>Tempo desde que o ESP ligou: <b id="tempo">-</b> s</p>

  <script>
    function enviar() {
      fetch("/rpm?valor=" + document.getElementById("rpm").value);
    }
    function atualizar() {
      fetch("/tempo")
        .then(r => r.text())
        .then(t => document.getElementById("tempo").innerText = t);
    }
    setInterval(atualizar, 500);  // pede um dado novo a cada 0,5 s
  </script>
</body>
</html>
)html";

void setup() {
  Serial.begin(115200);

  WiFi.softAP(NOME_REDE, SENHA);  // o ESP cria a própria rede
  Serial.print("Rede criada. Acesse: http://");
  Serial.println(WiFi.softAPIP());  // normalmente 192.168.4.1

  // Abrir a página
  server.on("/", []() {
    server.send(200, "text/html", PAGINA);
  });

  // Receber o RPM digitado na página
  server.on("/rpm", []() {
    String valor = server.arg("valor");
    Serial.println("RPM recebido: " + valor);
    server.send(200, "text/plain", "ok");
  });

  // Enviar um dado em tempo real para a página
  server.on("/tempo", []() {
    server.send(200, "text/plain", String(millis() / 1000.0, 1));

    // Intervalo entre pedidos (deve ficar perto de 500 ms) -> ver no Serial Plotter
    static unsigned long ultimo = 0;
    Serial.print("intervalo_ms:");
    Serial.println(millis() - ultimo);
    ultimo = millis();
  });

  server.begin();
}

void loop() {
  server.handleClient();
}
