function res = identificar(arqAjuste, arqValid)
%IDENTIFICAR Curva estatica throttle x RPM e modelos P1D por degrau.
%   res = identificar("ensaio_s_....csv", "ensaio_v_....csv")
% O primeiro arquivo ajusta o modelo; o segundo (opcional) so valida.
% Resultado gravado em modelo.mat. Os modelos P1D exigem o System
% Identification Toolbox; sem ele, so a curva estatica e calculada.

arguments
    arqAjuste (1,1) string
    arqValid (1,1) string = ""
end

polos = 14;
Ts = 0.005;

d = carregar(arqAjuste, polos, Ts);
deg = segmentar(d, Ts);
assert(~isempty(deg), "Nenhum degrau encontrado em %s", arqAjuste);

res.Ts = Ts;
res.degraus = struct2table(deg, "AsArray", true);

%% Curva estatica (media do ultimo 1 s de cada patamar)
[res.curvaSubida,  uS, yS] = curva(deg, +1);
[res.curvaDescida, uD, yD] = curva(deg, -1);

figure("Name", "Curva estatica");
plot(uS, yS, "o-", uD, yD, "s--"); grid on
xlabel("throttle (%)"); ylabel("RPM");
legend("subida", "descida", "Location", "northwest");

%% P1D em cada degrau: G(s) = K e^(-Ls) / (tau s + 1)
n = numel(deg);
[K, tau, L, fit] = deal(nan(n, 1));
if exist("procest", "file")
    figure("Name", "Ajuste por degrau");
    tl = tiledlayout("flow");
    for i = 1:n
        j = deg(i).indices;
        dados = iddata(d.rpm(j) - deg(i).y0, d.u(j) - deg(i).u0, Ts);

        inicial = idproc("P1D");
        inicial.Structure.Kp.Value = (deg(i).y1 - deg(i).y0) / (deg(i).u1 - deg(i).u0);
        inicial.Structure.Tp1.Value = 0.1;
        inicial.Structure.Tp1.Maximum = 3;
        inicial.Structure.Td.Value = 0.01;
        inicial.Structure.Td.Maximum = 0.3;
        opt = procestOptions("InitialCondition", "zero", "DisturbanceModel", "none");
        m = procest(dados, inicial, opt);

        K(i) = m.Kp; tau(i) = m.Tp1; L(i) = m.Td;
        fit(i) = m.Report.Fit.FitPercent;

        nexttile
        t = (0:numel(j)-1) * Ts;
        ysim = sim(m, iddata([], dados.u, Ts));
        plot(t, dados.y, t, ysim.y); grid on
        title(sprintf("%.0f\\rightarrow%.0f%% (%.0f%%)", deg(i).u0, deg(i).u1, fit(i)));
    end
    title(tl, "Medido x P1D");
else
    warning("System Identification Toolbox ausente: modelos P1D nao calculados.");
end
res.degraus.K = K;
res.degraus.tau = tau;
res.degraus.L = L;
res.degraus.fit = fit;
res.degraus.indices = [];
disp(res.degraus)

%% Validacao com dados nao usados no ajuste
if arqValid ~= "" && all(~isnan(tau))
    v = carregar(arqValid, polos, Ts);
    ysim = simular(res, v);
    girando = v.u > 0;
    e = v.rpm(girando) - ysim(girando);
    res.validacao.fit = 100 * (1 - norm(e) / norm(v.rpm(girando) - mean(v.rpm(girando))));
    res.validacao.erroRMS = sqrt(mean(e.^2));

    figure("Name", "Validacao");
    t = (0:numel(v.u)-1) * Ts;
    plot(t, v.rpm, t, ysim); grid on
    xlabel("t (s)"); ylabel("RPM"); legend("medido", "modelo");
    title(sprintf("Validacao: fit %.1f%%, erro RMS %.0f RPM", ...
        res.validacao.fit, res.validacao.erroRMS));
end

save("modelo.mat", "res");
end

function d = carregar(arquivo, polos, Ts)
T = readtable(arquivo);
ruim = T.ok == 0;
fprintf("%s: %d amostras, %.2f%% com ok=0\n", arquivo, height(T), 100*mean(ruim));
[t, k] = unique(T.t_us * 1e-6);
u = T.throttle(k);
rpm = T.erpm(k) / (polos/2);
ok = ~ruim(k);
tg = (t(1):Ts:t(end))';
d.u = interp1(t, u, tg, "previous");
d.rpm = interp1(t(ok), rpm(ok), tg, "linear", "extrap");   % ignora ok=0
end

function deg = segmentar(d, Ts)
% Uma transicao comeca quando o throttle muda apos >= 0,5 s constante.
mudou = find(abs(diff(d.u)) > 1e-6);        % u muda entre k e k+1
if isempty(mudou), deg = []; return, end
inicios = mudou([true; diff(mudou) > 0.5/Ts]);
pre = round(0.5/Ts);
fins = [inicios(2:end); numel(d.u)];
deg = struct([]);
for i = 1:numel(inicios)
    j = (max(1, inicios(i) - pre + 1):fins(i))';
    u0 = d.u(inicios(i));
    u1 = d.u(fins(i));
    % ignora partida e parada (nao lineares) e trechos curtos
    if u0 < 3 || u1 < 3 ||numel(j) < 2/Ts || abs(u1 - u0) < 0.5, continue, end
    s.u0 = u0;
    s.u1 = u1;
    s.y0 = mean(d.rpm(j(1):inicios(i)));
    s.y1 = mean(d.rpm(fins(i) - round(1/Ts):fins(i)));
    s.sentido = sign(u1 - u0);
    s.indices = j;
    deg = [deg; s]; %#ok<AGROW>
end
end

function [c, u, y] = curva(deg, sentido)
% Patamares de um sentido; inclui o nivel de partida da sequencia (subida)
% e o pico (descida) para as duas curvas cobrirem a mesma faixa.
s = deg([deg.sentido] == sentido);
assert(~isempty(s), "Faltam degraus no sentido %d", sentido);
u = [s(1).u0; [s.u1]'];
y = [s(1).y0; [s.y1]'];
[u, k] = sort(u);
y = y(k);
[u, k] = unique(u);
y = y(k);
c.u = u;
c.rpm = y;
end

function y = simular(res, d)
% Modelo global: curva estatica + 1a ordem com tau e L dependentes da rotacao.
T = res.degraus;
n = numel(d.u);
y = zeros(n, 1);
y(1) = d.rpm(1);
sentido = 1;
for k = 1:n-1
    s = T(T.sentido == sentido, :);
    [r, i] = sort((s.y0 + s.y1) / 2);
    rq = min(max(y(k), r(1)), r(end));
    tau = max(interp1(r, s.tau(i), rq), res.Ts);
    L = interp1(r, s.L(i), rq);
    ku = max(1, k - round(L / res.Ts));
    u = d.u(ku);
    if ku > 1 && d.u(ku) ~= d.u(ku-1)
        sentido = sign(d.u(ku) - d.u(ku-1));
    end
    if sentido > 0, c = res.curvaSubida; else, c = res.curvaDescida; end
    if u <= 0
        yf = 0;
    else
        yf = interp1(c.u, c.rpm, u, "linear", "extrap");
    end
    y(k+1) = y(k) + (1 - exp(-res.Ts / tau)) * (yf - y(k));
end
end
