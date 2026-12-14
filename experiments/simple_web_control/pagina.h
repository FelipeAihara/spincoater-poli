#pragma once
// Página servida pelo ESP32. Fica num .h separado porque o Arduino IDE confunde
// as funções JavaScript com funções C++ se o texto estiver dentro do .ino.

const char PAGINA[] = R"html(
<!DOCTYPE html>
<html>
<head><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<style>
  body { font-family: Arial, Helvetica, sans-serif; max-width: 820px; margin: 16px auto; padding: 0 12px; }
  input { width: 70px; }
  td { padding: 2px 8px 2px 0; }
  button { padding: 6px 14px; }
</style></head>
<body>
  <h2>Spin coater</h2>
  <table>
    <tr><td>Deposição, motor parado (s)</td><td><input id="dep" type="number" value="10" min="0" oninput="previa()"></td></tr>
    <tr><td>Tempo de subida (s)</td><td><input id="sub" type="number" value="10" min="0" oninput="previa()"></td></tr>
    <tr><td>RPM do spinning</td><td><input id="rpm" type="number" value="3000" max="6000" oninput="previa()"></td></tr>
    <tr><td>Tempo de spinning (s)</td><td><input id="spin" type="number" value="20" min="1" oninput="previa()"></td></tr>
    <tr><td>Tempo de descida (s)</td><td><input id="desc" type="number" value="10" min="0" oninput="previa()"></td></tr>
    <tr><td>Total</td><td><b id="total">-</b> s (máx. 60)</td></tr>
  </table>
  <p><button onclick="iniciar()">Iniciar</button> <button onclick="fetch('/parar')">Parar</button>
     <span id="msg"></span></p>
  <p>Etapa: <b id="vetapa">-</b> &nbsp; RPM: <b id="vrpm">-</b> &nbsp; Tempo restante: <b id="vrest">-</b> s</p>

  <svg id="graf" xmlns="http://www.w3.org/2000/svg" viewBox="0 0 800 560" width="100%"
       font-family="Arial, Helvetica, sans-serif" font-size="12"></svg>
  <div id="resumo" style="margin: 8px 0"></div>
  <p id="botoes" style="display:none">
    <button onclick="baixar(new XMLSerializer().serializeToString(graf), 'image/svg+xml', '.svg')">Baixar SVG</button>
    <button onclick="baixar(csv, 'text/csv', '.csv')">Baixar CSV</button>
  </p>

  <script>
    let gravando = false, csv = "", nome = "sessao", receita = null;

    // Lê o formulário: tempos (s) de cada etapa e o RPM do spinning
    function lerReceita() {
      const r = { dep: +dep.value, sub: +sub.value, rpm: +rpm.value, spin: +spin.value, desc: +desc.value };
      r.total = r.dep + r.sub + r.spin + r.desc;
      // cantos do perfil: [tempo_s, rpm]
      r.pontos = [[0, 0], [r.dep, 0], [r.dep + r.sub, r.rpm], [r.dep + r.sub + r.spin, r.rpm], [r.total, 0]];
      return r;
    }

    function previa() {
      const r = lerReceita();
      total.innerText = r.total;
      desenhar(r.pontos.map(p => [p[0], p[1], 0, 0]), true);
    }

    function iniciar() {
      const r = lerReceita();
      fetch(`/iniciar?dep=${r.dep}&sub=${r.sub}&rpm=${r.rpm}&spin=${r.spin}&desc=${r.desc}`)
        .then(x => x.text()).then(t => {
          msg.innerText = t == "ok" ? "" : t;
          if (t == "ok") receita = r;
        });
    }

    function etapa(restante) {
      if (!receita || restante <= 0) return "-";
      const t = receita.total - restante, p = receita.pontos;
      if (t < p[1][0]) return "deposição (pingue a solução)";
      if (t < p[2][0]) return "subida";
      if (t < p[3][0]) return "spinning";
      return "descida";
    }

    function atualizar() {
      fetch("/estado").then(r => r.text()).then(t => {
        const [r, rest, g] = t.split(",");
        vrpm.innerText = r;
        vrest.innerText = rest;
        vetapa.innerText = etapa(+rest);
        if (gravando && g == "0") buscarDados();  // a sessão acabou de terminar
        gravando = g == "1";
      });
    }

    function buscarDados() {
      fetch("/dados").then(r => r.text()).then(t => {
        csv = t;
        // cada linha: [tempo_s, alvo_rpm, rpm, acelerador_pct]
        const d = t.trim().split("\n").slice(1).map(l => l.split(",").map(Number));
        if (d.length) desenhar(d, false);
      });
    }

    function baixar(conteudo, tipo, extensao) {
      const a = document.createElement("a");
      a.href = URL.createObjectURL(new Blob([conteudo], { type: tipo }));
      a.download = nome + extensao;
      a.click();
    }

    // Espaçamento "redondo" da grade (1, 2 ou 5 x 10^n) para ter no máximo n divisões
    function passo(max, n) {
      const p = Math.pow(10, Math.floor(Math.log10(max / n)));
      return [1, 2, 5, 10].map(m => m * p).find(s => max / s <= n);
    }

    // d: linhas [tempo_s, alvo_rpm, rpm, acelerador_pct]; ehPrevia: desenha só o alvo
    function desenhar(d, ehPrevia) {
      // ---- números da sessão ----
      const alvo = Math.max(1, ...d.map(x => x[1]));
      const ligado = d.filter(x => x[3] > 0);
      const tIni = ehPrevia ? d[1][0] :(ligado.length ? ligado[0][0] : 0);
      const tFim = ehPrevia ? d[d.length - 1][0] : (ligado.length ? ligado[ligado.length - 1][0] : 0);
      // spinning: amostras em que o alvo já está no patamar
      const spinning = d.filter(x => x[1] >= alvo && x[3] > 0);
      const pico = ligado.reduce((a, x) => x[2] > a[2] ? x : a, [0, 0, 0, 0]);
      const overshoot = Math.max(0, (pico[2] - alvo) / alvo * 100);
      // estabilizou: a partir de quando o RPM fica dentro de ±2% do alvo até o fim do spinning
      let k = spinning.length;
      while (k > 0 && Math.abs(spinning[k - 1][2] - alvo) <= 0.02 * alvo) k--;
      const patamar = spinning.slice(k);
      const media = patamar.reduce((s, x) => s + x[2], 0) / (patamar.length || 1);
      const desvio = Math.sqrt(patamar.reduce((s, x) => s + (x[2] - media) ** 2, 0) / (patamar.length || 1));
      const quando = new Date().toLocaleString("pt-BR");
      if (!ehPrevia) nome = "sessao_" + alvo + "rpm_" + quando.replace(/[\/:, ]+/g, "-");

      // ---- escalas ----
      const L = 70, R = 780, xmax = Math.max(1, d[d.length - 1][0]);
      const ymax = Math.max(pico[2], alvo) * 1.1, amax = Math.max(10, ...d.map(x => x[3])) * 1.2;
      const xs = passo(xmax, 10), ys = passo(ymax, 6), as = passo(amax, 4);
      const X = s => L + s / xmax * (R - L);
      const Y1 = v => 340 - v / ymax * 280;   // painel do RPM: y de 60 a 340
      const Y2 = v => 500 - v / amax * 100;   // painel do acelerador: y de 400 a 500
      const fmt = v => +v.toFixed(2);
      const s = [];

      s.push(`<rect width="800" height="560" fill="white"/>`);
      s.push(ehPrevia
        ? `<text x="${L}" y="30" font-size="18" font-weight="bold">Prévia da receita — total ${fmt(xmax)} s</text>`
        : `<text x="${L}" y="30" font-size="18" font-weight="bold">Spinning ${alvo} RPM — motor ligado ${(tFim - tIni).toFixed(1)} s</text>` +
          `<text x="${R}" y="30" fill="#666" text-anchor="end">${quando}</text>`);

      // período com o motor ligado
      s.push(`<rect x="${X(tIni)}" y="60" width="${X(tFim) - X(tIni)}" height="280" fill="#eef4ff"/>`);
      s.push(`<rect x="${X(tIni)}" y="400" width="${X(tFim) - X(tIni)}" height="100" fill="#eef4ff"/>`);

      // grade e números dos eixos
      for (let i = 0; i * ys <= ymax; i++) {
        const v = i * ys;
        s.push(`<line x1="${L}" x2="${R}" y1="${Y1(v)}" y2="${Y1(v)}" stroke="#ddd"/>`);
        s.push(`<text x="${L - 8}" y="${Y1(v) + 4}" text-anchor="end">${fmt(v)}</text>`);
      }
      for (let i = 0; i * as <= amax; i++) {
        const v = i * as;
        s.push(`<line x1="${L}" x2="${R}" y1="${Y2(v)}" y2="${Y2(v)}" stroke="#ddd"/>`);
        s.push(`<text x="${L - 8}" y="${Y2(v) + 4}" text-anchor="end">${fmt(v)}</text>`);
      }
      for (let i = 0; i * xs <= xmax; i++) {
        const x = X(i * xs);
        s.push(`<line x1="${x}" x2="${x}" y1="60" y2="340" stroke="#ddd"/>`);
        s.push(`<line x1="${x}" x2="${x}" y1="400" y2="500" stroke="#ddd"/>`);
        s.push(`<text x="${x}" y="518" text-anchor="middle">${fmt(i * xs)}</text>`);
      }
      s.push(`<rect x="${L}" y="60" width="${R - L}" height="280" fill="none" stroke="#333"/>`);
      s.push(`<rect x="${L}" y="400" width="${R - L}" height="100" fill="none" stroke="#333"/>`);
      s.push(`<text x="18" y="200" transform="rotate(-90 18 200)" text-anchor="middle" font-size="14">RPM</text>`);
      s.push(`<text x="18" y="450" transform="rotate(-90 18 450)" text-anchor="middle" font-size="14">Acelerador (%)</text>`);
      s.push(`<text x="${(L + R) / 2}" y="545" text-anchor="middle" font-size="14">Tempo (s)</text>`);

      // curvas
      const curva = (col, Y) => d.map(x => X(x[0]).toFixed(1) + "," + Y(x[col]).toFixed(1)).join(" ");
      s.push(`<polyline points="${curva(1, Y1)}" fill="none" stroke="#f59e0b" stroke-width="2" stroke-dasharray="6 4"/>`);
      if (!ehPrevia) {
        s.push(`<polyline points="${curva(2, Y1)}" fill="none" stroke="#2563eb" stroke-width="2"/>`);
        s.push(`<polyline points="${curva(3, Y2)}" fill="none" stroke="#16a34a" stroke-width="2"/>`);
      }

      // pico
      if (!ehPrevia && overshoot > 0) {
        s.push(`<circle cx="${X(pico[0])}" cy="${Y1(pico[2])}" r="4" fill="#dc2626"/>`);
        s.push(`<text x="${X(pico[0]) + 8}" y="${Y1(pico[2]) - 6}" fill="#dc2626">pico ${pico[2]} RPM (+${overshoot.toFixed(1)}%)</text>`);
      }

      // legenda
      s.push(`<line x1="${L}" x2="${L + 25}" y1="48" y2="48" stroke="#f59e0b" stroke-width="2" stroke-dasharray="6 4"/><text x="${L + 30}" y="52">alvo (receita)</text>`);
      if (!ehPrevia) {
        s.push(`<line x1="${L + 130}" x2="${L + 155}" y1="48" y2="48" stroke="#2563eb" stroke-width="2"/><text x="${L + 160}" y="52">RPM medido</text>`);
        s.push(`<line x1="${L + 250}" x2="${L + 275}" y1="48" y2="48" stroke="#16a34a" stroke-width="2"/><text x="${L + 280}" y="52">acelerador</text>`);
      }

      graf.innerHTML = s.join("");
      if (ehPrevia) {
        resumo.innerHTML = "";
        botoes.style.display = "none";
        return;
      }
      resumo.innerHTML =
        `<b>Overshoot:</b> ${overshoot.toFixed(1)}% &nbsp; ` +
        (patamar.length > 1
          ? `<b>Estabilizou (±2%) em:</b> t = ${patamar[0][0].toFixed(2)} s &nbsp; <b>No spinning:</b> ${media.toFixed(0)} ± ${desvio.toFixed(0)} RPM`
          : `<b>Não estabilizou dentro de ±2% do alvo</b>`);
      botoes.style.display = "block";
    }

    previa();
    setInterval(atualizar, 500);
  </script>
</body>
</html>
)html";
